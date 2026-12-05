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
//  - la GUI (fm5): con fHasEditor el host llama a opEditGetRect / opEditOpen / opEditIdle /
//    opEditClose. EN LINUX el ptr de effEditOpen es el XID (Window) de la ventana contenedora:
//    el plugin crea su editor como HIJO de ese XID (no hay XEmbed en VST2 puro). El tamaño se
//    pide al host con audioMasterSizeWindow(index=ancho, value=alto). El host bombea los
//    eventos X11 desde effEditIdle (el Chirimbolo lo llama cada 33 ms desde tickPoll).
//  - audioMasterAutomate: el valor normalizado viaja en `opt` (float), NO en `value` — así lo
//    declara el aeffect.h oficial 2.4: "[index]: parameter index [opt]: parameter value".
#include "refcomp_dsp.h"
#include "../../src/host/vst2_abi.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <cstring>
#include <cstdint>

namespace {

// Editor X11 del sujeto (fm5): ventana hija del XID que pasa el host + barras por parámetro.
// Se dibuja con Xlib pelada (sin VSTGUI/SWELL): lo que se prueba aquí es el REPARENTEO y el
// diálogo sizeWindow/automate con el host, no la estética.
struct XEditor {
  Display *dpy = nullptr;
  Window win = 0;
  GC gc = 0;
  XFontStruct *font = nullptr;
  VstRect rect{0, 0, 0, 0};            // lo rellena RefVst2 al construir (top,left,bottom,right)
  bool dragging = false;
  int dragIdx = -1;
};

struct RefVst2 {
  // layout del editor
  static constexpr int ED_W = 460, ED_H = 40 + refdsp::P_COUNT * 24 + 12;
  static constexpr int BAR_X = 170, BAR_W = 160, ROW0 = 40, ROW_H = 24;

  refdsp::RefCompDsp dsp;
  AEffect eff;
  audio_master_cb master = nullptr;    // el callback del host (lo guarda VSTPluginMain)
  XEditor edit;
  bool mains = false;

  RefVst2() {
    edit.rect = VstRect{0, 0, (int16_t)ED_H, (int16_t)ED_W};
    std::memset(&eff, 0, sizeof eff);
    eff.magic = (vst_i32)0x56737450;          // 'VstP'
    eff.dispatcher = &dispatch;
    eff.setParameter = &setParam;
    eff.getParameter = &getParam;
    eff.numPrograms = 1;
    eff.numParams = refdsp::P_COUNT;
    eff.numInputs = 2;
    eff.numOutputs = 2;
    eff.flags = fCanReplacing | fHasEditor;   // fm5: el sujeto ya trae editor X11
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

  // ------------------------------------------------------------------ editor X11
  // abre la ventana HIJA del XID que pasa el host (convención VST2 en Linux) y pide tamaño.
  // Devuelve 0 = OK (la convención de effEditOpen; el host la comprueba así).
  vst_iptr editOpen(uint64_t parentXid) {
    if (edit.dpy) return 0;                       // ya abierto
    edit.dpy = XOpenDisplay(nullptr);
    if (!edit.dpy) return -1;
    XSetWindowAttributes a{};
    a.background_pixel = 0x14141c;
    a.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask |
                   PointerMotionMask | StructureNotifyMask;
    edit.win = XCreateWindow(edit.dpy, (Window)parentXid, 0, 0, ED_W, ED_H, 0,
                             CopyFromParent, InputOutput, CopyFromParent,
                             CWBackPixel | CWEventMask, &a);
    XStoreName(edit.dpy, edit.win, "DML refcomp VST2 editor");
    edit.gc = XCreateGC(edit.dpy, edit.win, 0, nullptr);
    edit.font = XLoadQueryFont(edit.dpy, "fixed");   // core font; si falta, dibujamos solo barras
    XMapWindow(edit.dpy, edit.win);
    XSync(edit.dpy, False);
    editDraw();
    // el tamaño definitivo se PEDIR al host (audioMasterSizeWindow: index=ancho, value=alto),
    // igual que hace un plugin real con VSTGUI; el Chirimbolo lo recoge y reencaja la ventana.
    if (master) master(&eff, msSizeWindow, ED_W, ED_H, nullptr, 0.f);
    return 0;
  }

  void editClose() {
    if (!edit.dpy) return;
    if (edit.win) XDestroyWindow(edit.dpy, edit.win);
    XCloseDisplay(edit.dpy);
    edit = XEditor{};
  }

  void text(const char *s, int x, int y, unsigned long color) {
    if (!edit.dpy || !edit.font) return;
    XSetFont(edit.dpy, edit.gc, edit.font->fid);
    XSetForeground(edit.dpy, edit.gc, color);
    XDrawString(edit.dpy, edit.win, edit.gc, x, y, s, (int)std::strlen(s));
  }

  void editDraw() {
    if (!edit.dpy) return;
    XSetForeground(edit.dpy, edit.gc, 0x14141c);
    XFillRectangle(edit.dpy, edit.win, edit.gc, 0, 0, ED_W, ED_H);
    text("DML refcomp - editor VST2 (X11 hijo del XID del host)", 12, 22, 0xe8e8f0);
    for (int i = 0; i < refdsp::P_COUNT; ++i) {
      int y = ROW0 + i * ROW_H;
      double norm = dsp.getParamNorm(i);
      text(shortName(i), 12, y + 14, 0xc8c8d8);
      XSetForeground(edit.dpy, edit.gc, 0x2a2a38);                    // pista
      XFillRectangle(edit.dpy, edit.win, edit.gc, BAR_X, y + 2, BAR_W, 14);
      XSetForeground(edit.dpy, edit.gc, i == edit.dragIdx ? 0x7fc3ff : 0x4fa3ff);
      XFillRectangle(edit.dpy, edit.win, edit.gc, BAR_X, y + 2,
                     (int)(norm * BAR_W + 0.5), 14);                  // relleno = knob
      char buf[48];
      std::snprintf(buf, sizeof buf, "%.2f %s", refdsp::normToPlain(i, norm), refdsp::paramUnit(i));
      text(buf, BAR_X + BAR_W + 12, y + 14, 0xe8e8f0);
    }
    text("arrastra una barra: el knob cambia el audio medido en vivo", 12, ED_H - 8, 0x8888a0);
    XFlush(edit.dpy);
  }

  // fila bajo el cursor (-1 fuera). La barra se puede pisar tambien en el nombre.
  int rowAt(int x, int y) const {
    if (x < 8 || x > BAR_X + BAR_W + 10) return -1;
    int i = (y - ROW0) / ROW_H;
    if (i < 0 || i >= refdsp::P_COUNT) return -1;
    if (y - ROW0 - i * ROW_H > ROW_H - 2) return -1;
    return i;
  }

  void editApply(int idx, int x) {
    double norm = ((double)(x - BAR_X)) / BAR_W;
    if (norm < 0) norm = 0; if (norm > 1) norm = 1;
    dsp.setParamNorm(idx, norm);
    // audioMasterAutomate: el valor normalizado va en `opt` (aeffect.h 2.4), con begin/endEdit
    if (master) master(&eff, msAutomate, idx, 0, nullptr, (float)norm);
    editDraw();
  }

  // effEditIdle: el host llama aqui periodica­mente; bombeanos los eventos de NUESTRA ventana.
  void editIdle() {
    if (!edit.dpy || !edit.win) return;
    XEvent ev;
    while (XCheckWindowEvent(edit.dpy, edit.win,
                             ExposureMask | ButtonPressMask | ButtonReleaseMask |
                             PointerMotionMask, &ev)) {
      switch (ev.type) {
        case Expose:
          editDraw();
          break;
        case ButtonPress:
          if (ev.xbutton.button == 1) {
            int i = rowAt(ev.xbutton.x, ev.xbutton.y);
            if (i >= 0) {
              edit.dragging = true; edit.dragIdx = i;
              if (master) master(&eff, msBeginEdit, i, 0, nullptr, 0.f);
              editApply(i, ev.xbutton.x);
            }
          }
          break;
        case MotionNotify:
          if (edit.dragging) editApply(edit.dragIdx, ev.xmotion.x);
          break;
        case ButtonRelease:
          if (edit.dragging && ev.xbutton.button == 1) {
            edit.dragging = false;
            if (master) master(&eff, msEndEdit, edit.dragIdx, 0, nullptr, 0.f);
            edit.dragIdx = -1;
          }
          break;
        default:
          break;
      }
    }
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
      // --- editor X11 (fm5): opEditDraw/Mouse/Key estan obsoletos; el plugin gestiona su
      // ventana y el host solo da el XID, llama a idle y cierra.
      case opEditGetRect:  if (ptr) *(VstRect **)ptr = &m->edit.rect; return 0;
      case opEditOpen:     return m->editOpen((uint64_t)(uintptr_t)ptr);
      case opEditClose:    m->editClose(); return 0;
      case opEditIdle:     m->editIdle(); return 0;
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
  if (!gInst) gInst = new RefVst2();  // no se borra nunca: ver keepLibraryLoaded()
  gInst->master = master;             // el editor llama a sizeWindow/automate por aqui
  return &gInst->eff;
}
}

// El clasico de Linux/macOS: los VST2 tambien exportaban `main` (nuestro host lo prueba
// como respaldo). En C++ no se puede definir una funcion llamada main que no devuelva int,
// asi que el alias se crea con ensamblador ELF. RTLD_LOCAL (como usa el host) evita que
// este simbolo interfiera con el main del ejecutable.
asm(".globl main\n.set main, VSTPluginMain");
