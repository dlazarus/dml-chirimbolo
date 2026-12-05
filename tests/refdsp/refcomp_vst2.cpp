// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// refcomp_vst2.cpp — envoltorio VST2 del compresor de referencia (m9/fm4-fm5).
//
// Sirve de SUJETO para el backend VST2, que hasta hoy no tenia NI UN plugin que probar
// (no hay ningun .vst.so de terceros en este equipo; los Rea* de Cockos no son hospedables
// fuera de REAPER). Con esto la tabla de paridad tiene fila de VST2 y el backend deja de
// ser codigo virgen.
//
// VST2 es mucho mas simple que VST3: un AEffect con punteros a funcion. Lo que hay que
// saber (cotejado con src/host/vst2_abi.h, que es nuestra copia del aeffect.h de Steinberg):
//  - se exporta `VSTPluginMain(audio_master_cb)` (o `main`); devuelve el AEffect*, con
//    magic 'VstP' (0x56737450).
//  - los knobs son SIEMPRE normalizados 0..1 (setParameter/getParameter); los nombres y
//    etiquetas salen por dispatcher (opGetParamName / opGetParamLabel / opGetParamDisplay),
//    en buffers cortos al estilo VST2 (16 / 8 / 8 caracteres).
//  - el audio va por processReplacing (flag fCanReplacing); el host avisa con
//    opSetSampleRate / opSetBlockSize / opStartProcess / opMainsChanged.
//  - el host deja resvd1/resvd2 a 0 y NO espera editor: sin fHasEditor no llamamos a edit*.
#include "refcomp_dsp.h"
#include "../../src/host/vst2_abi.h"

#include <cstdio>
#include <cstring>

namespace {

struct RefVst2 {
  refdsp::RefCompDsp dsp;
  AEffect eff;
  bool mains = false;

  RefVst2() {
    std::memset(&eff, 0, sizeof eff);
    eff.magic = (vst_i32)0x56737450;          // 'VstP'
    eff.dispatcher = &dispatch;
    eff.setParameter = &setParam;
    eff.getParameter = &getParam;
    eff.numPrograms = 1;
    eff.numParams = refdsp::P_COUNT;
    eff.numInputs = 2;
    eff.numOutputs = 2;
    eff.flags = fCanReplacing;                // sin fHasEditor: patron sin GUI
    eff.initialDelay = 0;
    eff.uniqueID = 0x444D4C52;                // 'DMLR'
    eff.version = 2400;                       // VST 2.4
    eff.object = this;
    eff.user = this;
    eff.processReplacing = &processRep;
  }

  static RefVst2 *self(AEffect *e) { return static_cast<RefVst2 *>(e->user); }
  static vst_iptr fourcc(char a, char b, char c, char d) {
    return ((vst_iptr)a << 24) + ((vst_iptr)b << 16) + ((vst_iptr)c << 8) + (vst_iptr)d;
  }

  static void setParam(AEffect *e, vst_i32 i, float v) { self(e)->dsp.setParamNorm(i, v); }
  static float getParam(AEffect *e, vst_i32 i) {
    return i >= 0 && i < refdsp::P_COUNT ? (float)self(e)->dsp.getParamNorm(i) : 0.0f;
  }

  static void processRep(AEffect *e, float **in, float **out, vst_i32 frames) {
    RefVst2 *m = self(e);
    if (frames <= 0) return;
    m->dsp.process(in, out, (uint32_t)frames, 2u, 2u);
  }

  static vst_iptr dispatch(AEffect *e, vst_i32 op, vst_i32 index, vst_iptr value,
                           void *ptr, float opt) {
    RefVst2 *m = self(e);
    switch (op) {
      case opOpen:                    return 1;
      case opClose:                   return 1;
      case opGetEffectName:           std::snprintf((char *)ptr, 64, "%s", "DML refcomp"); return 1;
      case opGetVendorString:         std::snprintf((char *)ptr, 64, "%s", "DML"); return 1;
      case opGetProductString:        std::snprintf((char *)ptr, 64, "%s", "refcomp (VST2)"); return 1;
      case opGetVendorVersion:        return 1;
      case opGetVstVersion:           return 2400;
      case opCanDo:                   return ptr && !std::strcmp((const char *)ptr, "receiveVstEvents") ? 0 : 1;
      case opGetTailSize:             return 0;
      case opSetSampleRate:           m->dsp.setSampleRate(opt > 0 ? (double)opt : (double)value); return 0;
      case opSetBlockSize:            return 0;
      case opSetProcessPrecision:     return value == 0 ? 0 : -1;   // solo float32
      case opStartProcess:            return 1;
      case opStopProcess:             return 1;
      case opMainsChanged:            m->mains = value != 0; if (!m->mains) m->dsp.reset(); return 0;
      case opSetProgram:              return 0;
      case opGetProgram:              return 0;
      case opSetProgramName:          return 0;
      case opGetProgramName:          std::snprintf((char *)ptr, 32, "%s", "ref tau 20/100"); return 0;
      case opGetParamName:            std::snprintf((char *)ptr, 16, "%s", shortName(index)); return 1;
      case opGetParamLabel:           std::snprintf((char *)ptr, 8, "%s", refdsp::paramUnit(index)); return 1;
      // Ojo: el host pasa el valor NORMALIZADO en `opt`; aqui se imprime la unidad natural
      // (dB / ms / ratio) para que la lectura coincida con la del .clap y el .vst3.
      case opGetParamDisplay:         std::snprintf((char *)ptr, 8, "%.2f",
                                    (double)refdsp::normToPlain(index, (double)opt)); return 0;
      case opGetParameterProperties:  return 0;   // sin propiedades: continuo y automatizable
      // kPlugEffect de VST2 = 'plug' + 'ext' como cuatro caracteres por lado
      case opGetPlugCategory:         return fourcc('p','l','u','g') + fourcc('e','f','x','t');
      default:                        return 0;
    }
  }

  // Los nombres VST2 caben en 16 caracteres: forma corta, y el orden/los rangos son los
  // mismos que en refcomp_dsp.h (los mismo knobs que el .clap).
  static const char *shortName(int i) {
    switch (i) {
      case refdsp::P_THRESH:  return "Threshold";
      case refdsp::P_RATIO:   return "Ratio";
      case refdsp::P_ATTACK:  return "Attack";
      case refdsp::P_RELEASE: return "Release";
      case refdsp::P_DOMAIN:  return "Domain";
      case refdsp::P_MAKEUP:  return "Makeup";
      default:                return "";
    }
  }
};

RefVst2 *gInst = nullptr;

}  // namespace

extern "C" {
__attribute__((visibility("default")))
AEffect *VSTPluginMain(audio_master_cb master) {
  (void)master;                       // el patron no necesita llamar al host
  if (!gInst) gInst = new RefVst2();  // no se borra nunca: ver keepLibraryLoaded()
  return &gInst->eff;
}
}

// El clasico de Linux/macOS: los VST2 tambien exportaban `main` (nuestro host lo prueba
// como respaldo). En C++ no se puede definir una funcion llamada main que no devuelva int,
// asi que el alias se crea con ensamblador ELF. RTLD_LOCAL (como usa el host) evita que
// este simbolo interfiera con el main del ejecutable.
asm(".globl main\n.set main, VSTPluginMain");
