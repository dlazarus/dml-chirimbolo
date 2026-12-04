// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// vst3_smoke — sonda del backend VST3 (m9/fm0-fm1)
//
// Doble purpose:
//   1) SIN argumentos: test de COMPILACION y ENLACE de las cabeceras VST3 vendorizadas
//      (third_party/vst3-include). Demuestra que hablamos con el ABI real de Steinberg.
//   2) CON la ruta de un .vst3: SONDA REAL — recorre el ciclo de vida completo que hara
//      fm1 en el backend: factory → componente → initialize(IHostApplication) →
//      controller → params → buses → setupProcess → process() de un bloque de silencio.
//      Cada paso imprime el tresult, asi que un fallo dice exactamente donde duele.
//
// La secuencia esta copiada del host de referencia del propio SDK
// (public.sdk/source/vst/hosting/plugprovider.cpp: setupPlugin) y del editorhost
// (samples/vst-hosting/editorhost: attached(ptr, kPlatformTypeX11EmbedWindowID)).
//
// Uso:
//   ./build/vst3-smoke
//   ./build/vst3-smoke ~/.vst3/"TDR Nova.vst3"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <dlfcn.h>
#include <dirent.h>
#include <sys/stat.h>

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/futils.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"   // IConnectionPoint (apreton componente<->controller)
#include "pluginterfaces/vst/ivstparameterchanges.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

typedef IPluginFactory *(*get_factory_fn)();

static const char *tr(tresult r) {
  switch (r) {
    case kResultOk: return "OK";         // kResultTrue es el MISMO valor (0)
    case kResultFalse: return "false";
    case kInvalidArgument: return "ARG_INVALIDO";
    case kNotImplemented: return "NO_IMPLEMENTADO";
    case kInternalError: return "ERROR_INTERNO";
    case kNoInterface: return "SIN_INTERFAZ";
    case kNotInitialized: return "NO_INICIALIZADO";
    default: return "?";
  }
}

static void printFuid(const TUID id) {
  FUID u = FUID::fromTUID(id);
  FUID::String s; u.toString(s);
  printf("%.8s-%.8s-%.8s-%.8s", s, s + 8, s + 16, s + 24);
}

// char16 (BMP) -> utf8 en buffer propio (evita enlazar base/source/fstring.cpp)
static void u16ToUtf8(const char16 *s, char *out, size_t n) {
  size_t o = 0;
  for (int i = 0; s[i] && o + 4 < n; i++) {
    uint32_t c = s[i];
    if (c < 0x80) out[o++] = (char)c;
    else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 0x3F)); }
    else { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
           out[o++] = (char)(0x80 | (c & 0x3F)); }
  }
  out[o] = 0;
}

static void utf8ToU16(const char *s, String128 out) {
  int i = 0;
  for (; s[i] && i < 127; i++) out[i] = (char16)s[i];
  out[i] = 0;
}

// --- IHostApplication: lo que un plugin espera de su host en initialize() ---------
// (el SDK lo llama PluginContext en hostclasses.cpp; aqui es un FUnknown que responde
// a IHostApplication::iid, que es lo que los plugins consultan)
class HostApp final : public IHostApplication {
public:
  explicit HostApp(const char *nm) : name_(nm) {}
  tresult PLUGIN_API getName(String128 n) override { utf8ToU16(name_, n); return kResultOk; }
  // Ojo: en este SDK IHostApplication tiene getName + createInstance (NO getVersion).
  tresult PLUGIN_API createInstance(TUID cid, TUID iidReq, void **obj) override {
    (void)cid; (void)iidReq; if (obj) *obj = nullptr; return kNoInterface;
  }

  // FUnknown a mano (sin los macros/RTTI del SDK, para no arrastrar base/)
  tresult PLUGIN_API queryInterface(FIDString id, void **obj) override {
    if (!id || !obj) return kInvalidArgument;
    if (iidEqual(id, FUnknown::iid.toTUID()) || iidEqual(id, IHostApplication::iid.toTUID())) {
      *obj = static_cast<IHostApplication *>(this); addRef(); return kResultOk;
    }
    *obj = nullptr; return kNoInterface;
  }
  uint32 PLUGIN_API addRef() override { return ++refs_; }
  uint32 PLUGIN_API release() override { if (--refs_ == 0) { delete this; return 0; } return refs_; }
  FUID iid;

private:
  static bool iidEqual(FIDString a, const TUID b) { return memcmp(a, b, 16) == 0; }
  const char *name_;
  uint32 refs_ = 1;
};

static bool isDir(const std::string &p) {
  struct stat st; return !stat(p.c_str(), &st) && S_ISDIR(st.st_mode);
}

// Un .vst3 es un DIRECTORIO. Layout verificado en este equipo:
// <Nombre>.vst3/Contents/x86_64-linux/<Nombre>.so (tambien se acepta x86_64/ y .so suelto)
static std::string resolveBinary(std::string path) {
  if (!path.empty() && path.back() == '/') path.pop_back();
  size_t len = path.size();
  if (len >= 5 && path.compare(len - 5, 5, ".vst3") == 0 && isDir(path)) {
    const char *subs[] = { "Contents/x86_64-linux", "x86_64", "" };
    for (const char *sub : subs) {
      std::string dir = sub[0] ? path + "/" + sub : path;
      DIR *d = opendir(dir.c_str());
      if (!d) continue;
      std::string found; struct dirent *e;
      while ((e = readdir(d))) {
        std::string nm = e->d_name;
        if (nm.size() > 3 && nm.compare(nm.size() - 3, 3, ".so") == 0) { found = dir + "/" + nm; break; }
      }
      closedir(d);
      if (!found.empty()) return found;
    }
    return "";
  }
  return path;
}

static void dumpParams(IEditController *ctl) {
  int32 np = ctl->getParameterCount();
  printf("  params del controller: %d\n", np);
  for (int32 i = 0; i < np && i < 12; i++) {
    ParameterInfo pi{};
    if (ctl->getParameterInfo(i, pi) != kResultOk) continue;
    char title[256], unit[64];
    u16ToUtf8(pi.title, title, sizeof title);
    u16ToUtf8(pi.units, unit, sizeof unit);   // OJO: se llama `units`, no `unitImage`
    printf("    [%2d] id=%-10u %-22s unidad=%-8s def=%.3f stepCnt=%d flags=%08x%s%s\n",
           i, (unsigned)pi.id, title, unit[0] ? unit : "-", pi.defaultNormalizedValue,
           pi.stepCount, (unsigned)pi.flags,
           (pi.flags & ParameterInfo::kCanAutomate) ? " autom" : "",
           (pi.flags & ParameterInfo::kIsBypass) ? " BYPASS" : "");
  }
  if (np > 12) printf("    ... (%d en total)\n", np);
}

static int probe(const char *arg) {
  std::string bin = resolveBinary(arg);
  if (bin.empty()) { fprintf(stderr, "ERROR: no encuentro el .so dentro de %s\n", arg); return 2; }
  printf("bundle : %s\nbinario: %s\n", arg, bin.c_str());

  void *lib = dlopen(bin.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!lib) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 2; }
  get_factory_fn getFactory = (get_factory_fn)dlsym(lib, "GetPluginFactory");
  if (!getFactory) { fprintf(stderr, "dlsym GetPluginFactory: no existe\n"); dlclose(lib); return 2; }
  IPluginFactory *f = getFactory();
  if (!f) { fprintf(stderr, "GetPluginFactory devolvio null\n"); dlclose(lib); return 2; }

  PFactoryInfo fi{};
  if (f->getFactoryInfo(&fi) == kResultOk)
    printf("factoria: vendor=%s unicode=%s\n", fi.vendor,
           (fi.flags & PFactoryInfo::kUnicode) ? "si" : "no");

  HostApp *host = new HostApp("DML Chirimbolo");

  int32 n = f->countClasses();
  printf("clases: %d\n", n);
  for (int32 i = 0; i < n; i++) {
    PClassInfo ci{};
    if (f->getClassInfo(i, &ci) != kResultOk) continue;
    printf("\n[%d] %-24s cat=%s cid=", i, ci.name, ci.category);
    printFuid(ci.cid); printf("\n");

    if (strcmp(ci.category, kVstAudioEffectClass) != 0) continue;  // solo el componente de audio

    // --- 1) componente + initialize(hostContext) : plugprovider.cpp:setupPlugin ---
    IComponent *comp = nullptr;
    tresult r = f->createInstance(ci.cid, IComponent::iid.toTUID(), (void **)&comp);
    printf("  createInstance(IComponent)      %s\n", tr(r));
    if (r != kResultOk || !comp) continue;

    IPluginBase *pb = nullptr;
    if (comp->queryInterface(IPluginBase::iid.toTUID(), (void **)&pb) == kResultOk && pb) {
      printf("  initialize(IHostApplication)    %s\n", tr(pb->initialize(host)));
      pb->release();
    } else printf("  SIN IPluginBase\n");

    IAudioProcessor *ap = nullptr;
    printf("  queryInterface(IAudioProcessor) %s\n",
           tr(comp->queryInterface(IAudioProcessor::iid.toTUID(), (void **)&ap)));

    // --- 2) controller: primero query (single-component), luego su CID ----------
    IEditController *ctl = nullptr;
    if (comp->queryInterface(IEditController::iid.toTUID(), (void **)&ctl) == kResultOk && ctl) {
      printf("  controller: mismo componente (single-component)\n");
    } else {
      ctl = nullptr;
      TUID ctrlCid{};
      if (comp->getControllerClassId(ctrlCid) == kResultOk) {
        printf("  controllerCID                   "); printFuid(ctrlCid); printf("\n");
        tresult rc = f->createInstance(ctrlCid, IEditController::iid.toTUID(), (void **)&ctl);
        printf("  createInstance(IEditController) %s\n", tr(rc));
        if (rc == kResultOk && ctl) {
          IPluginBase *cb = nullptr;
          if (ctl->queryInterface(IPluginBase::iid.toTUID(), (void **)&cb) == kResultOk && cb) {
            printf("  initialize(controller)          %s\n", tr(cb->initialize(host)));
            cb->release();
          }
        } else ctl = nullptr;
      } else printf("  getControllerClassId: no tiene controller propio\n");
    }
    if (ctl) printf("  ANTES del apreton: params=%d\n", (int)ctl->getParameterCount());

    // --- 2b) apreton componente<->controller (IConnectionPoint) -----------------
    // El SDK lo hace con ConnectionProxy (hosting/plugprovider.cpp connectComponents):
    //   compICP->connect(contrICP) y contrICP->connect(compICP).
    // Sin esto muchos plugins NO exponen sus parametros (medido: params=0).
    IConnectionPoint *cpComp = nullptr, *cpCtrl = nullptr;
    tresult rc1 = comp->queryInterface(IConnectionPoint::iid.toTUID(), (void **)&cpComp);
    tresult rc2 = ctl ? ctl->queryInterface(IConnectionPoint::iid.toTUID(), (void **)&cpCtrl)
                      : kNoInterface;
    printf("  IConnectionPoint comp/ctrl    %s / %s\n", tr(rc1), tr(rc2));
    if (rc1 == kResultOk && cpComp && rc2 == kResultOk && cpCtrl) {
      printf("  connect(comp -> ctrl)         %s\n", tr(cpComp->connect(cpCtrl)));
      printf("  connect(ctrl -> comp)         %s\n", tr(cpCtrl->connect(cpComp)));
    }
    if (ctl) printf("  DESPUES del apreton: params=%d\n", (int)ctl->getParameterCount());
    if (ctl) dumpParams(ctl);

    // --- 3) buses de audio ------------------------------------------------------
    // Ojo: kAudio/kInput/kOutput/kMain son enumeradores LLANOS del namespace Vst
    // (no `MediaTypes::kAudio` ni `BusTypes::kInput`: eso no compila en este SDK).
    int32 nIn  = comp->getBusCount(kAudio, kInput);
    int32 nOut = comp->getBusCount(kAudio, kOutput);
    printf("  buses audio: in=%d out=%d\n", nIn, nOut);
    int32 chIn = 0, chOut = 0;
    for (int32 b = 0; b < nIn; b++) {
      BusInfo bi{};
      if (comp->getBusInfo(kAudio, kInput, b, bi) == kResultOk) {
        char bn[64]; u16ToUtf8(bi.name, bn, sizeof bn);
        printf("    in  [%d] %-12s canales=%d principal=%s\n", b, bn, bi.channelCount,
               (bi.busType == kMain) ? "si" : "no");
        if (bi.busType == kMain) chIn = bi.channelCount;
      }
    }
    for (int32 b = 0; b < nOut; b++) {
      BusInfo bo{};
      if (comp->getBusInfo(kAudio, kOutput, b, bo) == kResultOk) {
        char bn[64]; u16ToUtf8(bo.name, bn, sizeof bn);
        printf("    out [%d] %-12s canales=%d principal=%s\n", b, bn, bo.channelCount,
               (bo.busType == kMain) ? "si" : "no");
        if (bo.busType == kMain) chOut = bo.channelCount;
      }
    }
    if (!chIn) chIn = 2; if (!chOut) chOut = 2;

    // --- 4) ciclo de proceso: setupProcess → process(silencio) → stopProcess ----
    if (ap) {
      // Los arreglos son bitsets: kStereo = kSpeakerL|kSpeakerR (vstspeaker.h)
      SpeakerArrangement aIn  = (chIn  >= 2) ? SpeakerArr::kStereo : SpeakerArr::kMono,
                       aOut = (chOut >= 2) ? SpeakerArr::kStereo : SpeakerArr::kMono;
      printf("  setBusArrangements              %s\n",
             tr(ap->setBusArrangements(&aIn, 1, &aOut, 1)));
      printf("  canProcessSampleSize(kSample32) %s\n", tr(ap->canProcessSampleSize(kSample32)));   // ojo: recibe el TAMANO SIMBOLICO, no el bloque

      // En este SDK el ciclo es setupProcessing + setProcessing(bool):
      // NO existen startProcess/stopProcess (eso lo escribi de memoria y no es asi).
      ProcessSetup ps{};
      ps.processMode = kRealtime; ps.symbolicSampleSize = kSample32;
      ps.sampleRate = 48000.0; ps.maxSamplesPerBlock = 256;
      printf("  setupProcessing(realtime,256)   %s\n", tr(ap->setupProcessing(ps)));
      printf("  activateBus(out 0)              %s\n",
             tr(comp->activateBus(kAudio, kOutput, 0, true)));
      printf("  activateBus(in 0)               %s\n",
             tr(comp->activateBus(kAudio, kInput, 0, true)));
      printf("  setActive(true)                 %s\n", tr(comp->setActive(true)));
      printf("  setProcessing(true)             %s\n", tr(ap->setProcessing(true)));

      std::vector<float> mem((size_t)(chIn + chOut) * 256, 0.0f);
      std::vector<float *> inP(chIn), outP(chOut);
      for (int32 c = 0; c < chIn; c++) inP[c] = mem.data() + (size_t)c * 256;
      for (int32 c = 0; c < chOut; c++) outP[c] = mem.data() + ((size_t)(chIn + c) * 256);

      // ProcessData lleva AudioBusBuffers POR BUS (un bus estereo = 1 bus con
      // numChannels=2 y channelBuffers32 = array de 2 punteros), no un bus por canal.
      AudioBusBuffers inB{}, outB{};
      inB.numChannels = chIn;   inB.channelBuffers32 = inP.data();
      outB.numChannels = chOut; outB.channelBuffers32 = outP.data();

      ProcessData pd{};
      pd.processMode = kRealtime; pd.symbolicSampleSize = kSample32;
      pd.numSamples = 256;
      pd.inputs = &inB;  pd.numInputs = 1;
      pd.outputs = &outB; pd.numOutputs = 1;
      tresult rp = ap->process(pd);
      printf("  process(256 silencios)          %s | latencia=%u muestras | tail=%u\n",
             tr(rp), (unsigned)ap->getLatencySamples(), (unsigned)ap->getTailSamples());

      printf("  setProcessing(false)            %s\n", tr(ap->setProcessing(false)));
      printf("  setActive(false)                %s\n", tr(comp->setActive(false)));
      if (cpComp && cpCtrl) { cpComp->disconnect(cpCtrl); cpCtrl->disconnect(cpComp); }
      printf("  setupProcessing(kOffline)       %s\n", [&] {
        ProcessSetup po{}; po.processMode = kOffline; po.symbolicSampleSize = kSample32;
        po.sampleRate = 48000.0; po.maxSamplesPerBlock = 4096;
        return tr(ap->setupProcessing(po));
      }());
      ap->release();
    }

    if (cpCtrl) cpCtrl->release();
    if (cpComp) cpComp->release();
    if (ctl) ctl->release();
    comp->terminate();
    comp->release();
  }

  host->release();
  f->release();
  dlclose(lib);
  printf("\nRESULTADO: OK\n");
  return 0;
}

int main(int argc, char **argv) {
  if (argc > 1) return probe(argv[1]);
  printf("Cabeceras VST3 vendorizadas: compilan y enlazan\n");
  printf("  sizeof(Vst::ProcessData)   = %zu\n", sizeof(Vst::ProcessData));
  printf("  sizeof(Vst::ProcessSetup)  = %zu\n", sizeof(Vst::ProcessSetup));
  printf("  (3.7.14: setupProcessing + setProcessing, NO startProcess/stopProcess)\n");
  printf("  sizeof(Vst::ParameterInfo) = %zu\n", sizeof(Vst::ParameterInfo));
  printf("  sizeof(IPlugView)          = %zu\n", sizeof(IPlugView));
  printf("  iids enlazados             = %s\n",
         (Vst::IComponent::iid != FUnknown::iid) ? "SI" : "NO");
  printf("  (ejecuta con la ruta de un .vst3 para la sonda real)\n");
  printf("RESULTADO: OK\n");
  return 0;
}
