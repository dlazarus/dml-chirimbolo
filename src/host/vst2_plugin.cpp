// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// Backend VST2 nativo de Linux. Ver notas en vst2_plugin.h y en
// src/host/vst2_abi.h (ABI verificada contra el SDK de Steinberg).
#include "host/vst2_plugin.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace chirimbolo {

Vst2Plugin *Vst2Plugin::self_ = nullptr;

// Servicios SWELL/Cockos que el host debe ofrecer a los FX propios de REAPER.
// Curva del "slider" de Cockos: db = 24*log10(y/(1-y))  ↔  y = 1/(1+10^(-db/24)).
// stub genérico: devuelve 0. Firmaagnostic bajo ABI SysV (el llamador limpia), así
// que es seguro aunque el plugin la llame con argumentos.
static long chirimbolo_swell_stub() { return 0; }

static double chirimbolo_db2slider(double x) { return 1.0 / (1.0 + pow(10.0, -x / 24.0)); }
static double chirimbolo_slider2db(double y) {
  if (y <= 0.0) return -1e30;
  if (y >= 1.0) return  1e30;
  return 24.0 * log(y / (1.0 - y)) / log(10.0);
}

vst_iptr Vst2Plugin::masterTramp(AEffect *, vst_i32 op, vst_i32 index,
                                 vst_iptr value, void *ptr, float opt) {
  return self_ ? self_->master(op, index, value, ptr, opt) : 0;
}

// ---------------------------------------------------------------------------
// callback host <- plugin (audioMasterCallback)
// ---------------------------------------------------------------------------
// nombre de opcode del host (para depurar plugins que pitan al host en la carga)
static const char *masterOpName(vst_i32 op) {
  switch (op) {
    case msAutomate: return "automate";
    case msVersion: return "version";
    case msCurrentId: return "currentId";
    case msIdle: return "idle";
    case msPinConnected: return "pinConnected";
    case msWantMidi: return "wantMidi";
    case msGetTime: return "getTime";
    case msProcessEvents: return "processEvents";
    case msGetSampleRate: return "getSampleRate";
    case msGetBlockSize: return "getBlockSize";
    case msGetInputLatency: return "getInputLatency";
    case msGetOutputLatency: return "getOutputLatency";
    case msGetCurrentProcessLevel: return "getProcessLevel";
    case msGetAutomationState: return "getAutomationState";
    case msGetVendorString: return "getVendorString(host)";
    case msGetProductString: return "getProductString(host)";
    case msGetVendorVersion: return "getVendorVersion(host)";
    case msCanDo: return "canDo";
    case msGetDirectory: return "getDirectory";
    case msGetLanguage: return "getLanguage";
    case msSizeWindow: return "sizeWindow";
    case msIOChanged: return "ioChanged";
    case msOpenWindow: return "openWindow";
    case msCloseWindow: return "closeWindow";
    case msOpenFileSelector: return "openFileSelector";
    case msGetChunkFile: return "getChunkFile";
    case msVendorSpecific: return "vendorSpecific";
    default: return nullptr;
  }
}

vst_iptr Vst2Plugin::master(vst_i32 op, vst_i32 index, vst_iptr value, void *ptr, float opt) {
  (void)opt;
  if (getenv("CHIRIMBOLO_DEBUG")) {
    const char *nm = masterOpName(op);
    if (op == msCanDo && ptr) fprintf(stderr, "[vst2] master canDo(«%s»)\n", (const char *)ptr);
    else if (op == (vst_i32)0xDEADBEEF && ptr) fprintf(stderr, "[vst2] master swell-svc(«%s»)\n", (const char *)ptr);
    else fprintf(stderr, "[vst2] master %s%s op=%d idx=%d val=%ld ptr=%p\n",
                 nm ? nm : "?", "", (int)op, (int)index, (long)value, ptr);
  }
  // Consulta de servicios SWELL/Cockos (opcode 0xDEADBEEF, idx 0xDEADF00D, ptr=nombre).
  // Los FX propios de REAPER (ReaEQ, ReaComp…) EXIGEN DB2SLIDER y SLIDER2DB:
  // si devuelven 0, VSTPluginMain aborta y devuelve null (visto en el desensamblado).
  // Curva del "slider" de Cockos: 0..1 ↔ dB con pendiente de 24 dB/década (0 dB en 0.5).
  if (op == (vst_i32)0xDEADBEEF) {
    if (!ptr) return 0;
    const char *svc = (const char *)ptr;
    if (!std::strcmp(svc, "DB2SLIDER")) return (vst_iptr)&chirimbolo_db2slider;
    if (!std::strcmp(svc, "SLIDER2DB")) return (vst_iptr)&chirimbolo_slider2db;
    // __mergesort / WDL_fft_* / GetTooltipWindow / get_ini_file / GetWindowDPIScaling…
    // REAPER se los exporta; hay FX que ABORTAN si faltan. Devolvemos un stub no nulo
    // (seguro: firma genérica SysV, devuelve 0). Serviría para medir el DSP; la parte
    // que los usa (espectro del plugin,.ini, tooltips) queda degradada.
    if (getenv("CHIRIMBOLO_SWELL_STUBS") && *getenv("CHIRIMBOLO_SWELL_STUBS"))
      return (vst_iptr)&chirimbolo_swell_stub;
    return 0;
  }
  switch (op) {
    case msVersion:      return VST_HOST_VER;             // decimos host 2.4
    case msCurrentId:    return (vst_iptr)eff_->uniqueID;
    case msPinConnected: return 0;
    case msWantMidi:     return 0;
    case msIdle:         guiIdle(); return 0;
    case msGetTime:
      time_.sampleRate = sampleRate_;
      time_.samplePos  = 0;
      time_.flags      = tiRunning | tiSamplePosValid | tiTempoValid;
      return (vst_iptr)&time_;
    case msGetSampleRate: return (vst_iptr)(float)sampleRate_;
    case msGetBlockSize:  return (vst_iptr)blockSize_;
    case msGetInputLatency:  return 0;
    case msGetOutputLatency: return 0;
    case msGetCurrentProcessLevel: return running_ ? 1 : 0;   // 1 = processReplacing
    case msGetAutomationState: return 3;                      // readWrite
    case msWillReplaceOrAccumulate: return 1;                 // reemplaza
    case msGetNumAutomatableParameters: return (vst_iptr)params_.size();
    case msGetParameterQuantization: return 0;
    case msGetLanguage: return 0;                              // inglés
    case msGetDirectory: return (vst_iptr)dirBuf_;
    case msIOChanged: return 1;                                // aceptamos cambio de sr/block
    case msUpdateDisplay: return 0;
    case msGetVendorString:
      if (ptr) { std::strncpy((char *)ptr, vendor_.c_str(), MAX_VENDOR_STR - 1); return 1; }
      return 0;
    case msGetProductString:
      if (ptr) { std::strncpy((char *)ptr, name_.c_str(), MAX_PRODUCT_STR - 1); return 1; }
      return 0;
    case msGetVendorVersion: return (vst_iptr)vstVer_;
    case msCanDo:
      // El host admite lo que el plugin pregunte, salvo lo que no podemos dar.
      if (ptr) {
        const char *s = (const char *)ptr;
        if (!std::strcmp(s, "wantTopLevelDrawing") || !std::strcmp(s, "hiWordLen") ||
            !std::strcmp(s, "receiveTimeInfo")    || !std::strcmp(s, "sizeWindow") ||
            !std::strcmp(s, "automate")           || !std::strcmp(s, "beginEdit") ||
            !std::strcmp(s, "endEdit")            || !std::strcmp(s, "scaleAutomatedParamsToFloat"))
          return 1;
        if (!std::strcmp(s, "plugInIsRunning") || !std::strcmp(s, "events")) return 1;
        return 1;
      }
      return 0;
    case msAutomate: {
      // el plugin notifica un cambio de parámetro (arrastre de un knob).
      // El valor NORMALIZADO viaja en `opt` (float), NO en `value`: lo declara el
      // aeffect.h oficial 2.4 — "audioMasterAutomate: [index]: index of parameter,
      // [opt]: parameter value" (verificado contra el SDK 2.4 el 05-dic; leer `value`
      // se llevaba siempre 0). `value` queda a 0 por la convención del SDK.
      std::lock_guard<std::mutex> g(mtx_);
      pending_.clear();                       // si automatiza, ignora nuestra cola
      paramBatchActive_ = false;
      fromPlugin_.push_back({(uint32_t)index, (double)opt});
      return 1;
    }
    case msBeginEdit: case msEndEdit: {
      std::lock_guard<std::mutex> g(mtx_);
      paramBatchActive_ = false;
      return 1;
    }
    case msSizeWindow:                        // el editor pide (index x value)
      reqW_ = (uint32_t)index; reqH_ = (uint32_t)value; sizeDirty_ = true;
      if (getenv("CHIRIMBOLO_DEBUG"))
        fprintf(stderr, "[vst2] sizeWindow %ux%u\n", reqW_, reqH_);
      return 1;
    case msOpenWindow: case msCloseWindow: return 1;
    case msOpenFileSelector: return 0;
    case msGetChunkFile: return 0;
    case msVendorSpecific: return 0;
    default: return 0;
  }
}

vst_iptr Vst2Plugin::disp(vst_i32 op, vst_i32 index, vst_iptr value, void *ptr, float opt) {
  if (!eff_ || !eff_->dispatcher) return 0;
  return eff_->dispatcher(eff_, op, index, value, ptr, opt);
}

// ---------------------------------------------------------------------------
// carga / descarga
// ---------------------------------------------------------------------------
bool Vst2Plugin::load(const std::string &path, std::string &err) {
  unload();
  lib_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!lib_) { const char *e = dlerror();   // UNA sola llamada: la siguiente ya da null
    err = std::string(e ? e : "dlopen falló"); return false; }

  // SWELL (plugins de Cockos/REAPER) necesita que el host llame a sus shims de
  // módulo ANTES de crear el efecto. Son opcionales.
  if (void *sw = dlsym(lib_, "SWELL_dllMain")) {
    using fn = vst_iptr (*)(void *, const char *);
    ((fn)sw)(lib_, path.c_str());
  }
  if (void *dm = dlsym(lib_, "DllMain")) {
    using fn = vst_iptr (*)(void *, uint32_t, void *);
    ((fn)dm)(lib_, 1 /*DLL_PROCESS_ATTACH*/, nullptr);
  }

  main_fn mfn = (main_fn)dlsym(lib_, "VSTPluginMain");
  if (!mfn) mfn = (main_fn)dlsym(lib_, "main");
  if (!mfn) { err = "no exporta VSTPluginMain ni main"; unload(); return false; }

  self_ = this;
  eff_ = mfn(&Vst2Plugin::masterTramp);
  if (!eff_) { err = "VSTPluginMain devolvió null"; unload(); return false; }
  if (eff_->magic != (vst_i32)0x56737450 /* 'VstP' */) {
    err = "magic de AEffect incorrecto (no es VST2)"; eff_ = nullptr; unload(); return false;
  }
  // (en VST2.x el callback del host NO está en AEffect: el plugin lo guarda en su
  // objeto; se lo pasamos a VSTPluginMain y ya está — ver aeffect.h del SDK)
  eff_->resvd1 = 0; eff_->resvd2 = 0;   // el host debe dejarlos a 0

  path_ = path;
  size_t s = path.find_last_of('/');
  std::string dir = (s == std::string::npos) ? std::string(".") : path.substr(0, s);
  std::strncpy(dirBuf_, dir.c_str(), sizeof dirBuf_ - 1);

  char buf[256] = {0};
  disp(opOpen, 0, 0, nullptr);
  std::memset(buf, 0, sizeof buf);
  if (disp(opGetEffectName, 0, 0, buf)) name_ = buf;
  if (name_.empty()) name_ = "VST2 plugin";
  std::memset(buf, 0, sizeof buf);
  if (disp(opGetVendorString, 0, 0, buf)) vendor_ = buf;
  if (vendor_.empty()) vendor_ = "desconocido";
  vstVer_ = (uint32_t)disp(opGetVstVersion, 0, 0, nullptr);
  uniqueId_ = (uint32_t)eff_->uniqueID;

  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[vst2] %s id=%08x vst=%u params=%d in=%d out=%d flags=0x%x\n",
            name_.c_str(), uniqueId_, vstVer_, eff_->numParams, eff_->numInputs,
            eff_->numOutputs, eff_->flags);
  refreshParams();
  return true;
}

void Vst2Plugin::unload() {
  if (eff_) {
    guiDestroy();
    disp(opMainsChanged, 0, 0, nullptr);      // mains off
    disp(opStopProcess, 0, 0, nullptr);
    disp(opClose, 0, 0, nullptr);
  }
  eff_ = nullptr;
  self_ = nullptr;
  if (lib_) keepLibraryLoaded(lib_);   // SIN dlclose: ver plugin_backend.h
  lib_ = nullptr;
  params_.clear();
  name_.clear(); vendor_.clear(); path_.clear();
  active_ = running_ = false;
  inMem_.clear(); outMem_.clear(); inPtr_.clear(); outPtr_.clear();
  { std::lock_guard<std::mutex> g(mtx_); pending_.clear(); fromPlugin_.clear(); }
}

std::string Vst2Plugin::pluginId() const {
  char b[32]; snprintf(b, sizeof b, "vst2:%08x", uniqueId_);
  return b;
}

// ---------------------------------------------------------------------------
// activación / proceso
// ---------------------------------------------------------------------------
bool Vst2Plugin::activateAt(double sr, uint32_t minF, uint32_t maxF) {
  if (!eff_) return false;
  sampleRate_ = sr; minFrames_ = minF; maxFrames_ = maxF;
  if (blockSize_ > maxF) blockSize_ = maxF;
  if (blockSize_ < minF) blockSize_ = minF;
  if (blockSize_ < 16)   blockSize_ = 16;

  disp(opMainsChanged, 0, 0, nullptr);           // effSuspend
  disp(opSetSampleRate, (vst_i32)sr, 0, nullptr, (float)sr);
  disp(opSetBlockSize, (vst_i32)blockSize_, 0, nullptr);
  disp(opSetProcessPrecision, 0, 0, nullptr);    // float32
  disp(opStartProcess, 0, 0, nullptr);
  disp(opMainsChanged, 1, 0, nullptr);           // effResume

  // buffers propios SOLO si el plugin pide más canales de los que el motor da
  uint32_t chIn = std::max<uint32_t>(1, audioInputs()), chOut = std::max<uint32_t>(1, audioOutputs());
  if (chIn > 2 || chOut > 2) {
    inMem_.assign((size_t)chIn * maxFrames_, 0.f);
    outMem_.assign((size_t)chOut * maxFrames_, 0.f);
    inPtr_.resize(chIn); outPtr_.resize(chOut);
    for (uint32_t i = 0; i < chIn; ++i)  inPtr_[i]  = inMem_.data()  + (size_t)i * maxFrames_;
    for (uint32_t i = 0; i < chOut; ++i) outPtr_[i] = outMem_.data() + (size_t)i * maxFrames_;
  } else { inMem_.clear(); outMem_.clear(); inPtr_.clear(); outPtr_.clear(); }

  active_ = true;
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[vst2] activate sr=%g block=%u in=%u out=%u lat=%d\n",
            sr, blockSize_, audioInputs(), audioOutputs(), (int)eff_->initialDelay);
  return true;
}

bool Vst2Plugin::start() { running_ = true; return true; }
void Vst2Plugin::stop()  { running_ = false; }

void Vst2Plugin::reset() {
  if (!eff_) return;
  disp(opMainsChanged, 0, 0, nullptr);
  disp(opSetSampleRate, (vst_i32)sampleRate_, 0, nullptr, (float)sampleRate_);
  disp(opSetBlockSize, (vst_i32)blockSize_, 0, nullptr);
  disp(opMainsChanged, 1, 0, nullptr);
  if (eff_->numPrograms > 0) disp(opSetProgram, 0, 0, nullptr);
}

void Vst2Plugin::deactivate() {
  if (!eff_) return;
  disp(opMainsChanged, 0, 0, nullptr);
  disp(opStopProcess, 0, 0, nullptr);
  active_ = running_ = false;
}

uint32_t Vst2Plugin::latency() const {
  if (!eff_) return 0;
  vst_iptr v = const_cast<Vst2Plugin *>(this)->disp(opGetTailSize, 0, 0, nullptr);
  return v > 0 ? (uint32_t)v : (uint32_t)std::max(0, eff_->initialDelay);
}

void Vst2Plugin::flushParams() {
  std::vector<ParamEvent> ev;
  { std::lock_guard<std::mutex> g(mtx_); ev.swap(pending_); paramBatchActive_ = false; }
  for (auto &e : ev)
    if (eff_ && e.id < (uint32_t)std::max(0, eff_->numParams) && eff_->setParameter)
      eff_->setParameter(eff_, (vst_i32)e.id, (float)e.value);
}

void Vst2Plugin::process(float *const *inCh, float *const *outCh, uint32_t frames) {
  if (!eff_ || !eff_->processReplacing) return;
  flushParams();
  uint32_t chIn = audioInputs(), chOut = audioOutputs();
  if (!inPtr_.empty()) {
    // canales > 2: copiamos los que da el motor y dejamos 0 el resto
    for (uint32_t i = 0; i < chIn && i < 2; ++i)
      std::copy(inCh[i], inCh[i] + frames, inPtr_[i]);
    for (uint32_t i = 2; i < chIn; ++i) std::fill(inPtr_[i], inPtr_[i] + frames, 0.f);
    eff_->processReplacing(eff_, inPtr_.data(), outPtr_.data(), (vst_i32)frames);
    for (uint32_t i = 0; i < chOut && i < 2; ++i)
      std::copy(outPtr_[i], outPtr_[i] + frames, outCh[i]);
  } else {
    // el SDK declara float**; el motor nos da float* const* (no escribe los punteros)
    eff_->processReplacing(eff_, (float **)inCh, (float **)outCh, (vst_i32)frames);
  }
}

// ---------------------------------------------------------------------------
// parámetros
// ---------------------------------------------------------------------------
void Vst2Plugin::refreshParams() {
  params_.clear();
  if (!eff_) return;
  int n = std::max(0, eff_->numParams);
  params_.resize(n);
  for (int i = 0; i < n; ++i) {
    char nm[MAX_LABEL + 1] = {0}, lab[MAX_PARAM_STR + 1] = {0};
    disp(opGetParamName, i, 0, nm);
    disp(opGetParamLabel, i, 0, lab);
    nm[MAX_LABEL] = 0; lab[MAX_PARAM_STR] = 0;
    ParamInfo &p = params_[i];
    p.id = (uint32_t)i;
    p.name = nm[0] ? nm : ("param " + std::to_string(i));
    p.unit = lab;
    p.min = 0; p.max = 1;
    p.def = eff_->getParameter ? eff_->getParameter(eff_, i) : 0.0;
    p.discrete = false;
    p.automatable = true;
    // propiedades (flags: flagIsSwitch/flagIsCanNotAutomate...)
    // VstParameterProperties.flags (SDK 2.4): flagIsSwitch=1<<0, flagIsButton=1<<1,
    // flagIsFractional=1<<2, flagIsInteger=1<<3, flagIsEnumerated=1<<4,
    // flagCanAutomate=1<<9, flagIsReadOnly=1<<10
    ParamProperties pp{};
    if (disp(opGetParameterProperties, i, 0, &pp) && pp.flags) {
      if (pp.flags & ((1 << 3) | (1 << 4))) p.discrete = true;
      p.automatable = (pp.flags & (1 << 9)) != 0 && !(pp.flags & (1 << 10));
    }
  }
}

double Vst2Plugin::getParam(uint32_t id) {
  if (!eff_ || !eff_->getParameter || (int)id >= std::max(0, eff_->numParams)) return 0;
  return eff_->getParameter(eff_, (vst_i32)id);
}

void Vst2Plugin::queueParam(uint32_t id, double v) {
  std::lock_guard<std::mutex> g(mtx_);
  pending_.push_back({id, v});
  paramBatchActive_ = true;
}

std::string Vst2Plugin::paramText(uint32_t id, double v) {
  if (!eff_) return "";
  char buf[MAX_PARAM_STR + 8] = {0};
  disp(opGetParamDisplay, (vst_i32)id, 0, buf, (float)v);
  buf[sizeof buf - 1] = 0;
  std::string s = buf;
  // los plugins rellenan el buffer a espacios: recortar
  size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
  if (a == std::string::npos) return "";
  return s.substr(a, b - a + 1);
}

std::vector<ParamEvent> Vst2Plugin::drainPluginEvents() {
  std::lock_guard<std::mutex> g(mtx_);
  std::vector<ParamEvent> out; out.swap(fromPlugin_); return out;
}

// ---------------------------------------------------------------------------
// estado (chunks)
// ---------------------------------------------------------------------------
bool Vst2Plugin::saveState(std::string &out) {
  if (!eff_) return false;
  void *chunk = nullptr;
  vst_iptr n = disp(opGetChunk, (eff_->flags & fProgramChunks) ? 1 : 0, 0, &chunk);
  if (n <= 0 || !chunk) return false;
  out.assign((const char *)chunk, (size_t)n);
  return true;
}

bool Vst2Plugin::loadState(const std::string &in) {
  if (!eff_ || in.empty()) return false;
  disp(opSetChunk, (eff_->flags & fProgramChunks) ? 1 : 0, (vst_iptr)in.size(), (void *)in.data());
  refreshParams();
  return true;
}

// ---------------------------------------------------------------------------
// GUI X11
// ---------------------------------------------------------------------------
// VST2 en Linux: el host pasa en effEditOpen el XID (Window) de la ventana
// contenedora. Algunos plugins (SWELL/REAPER) crean su ventana como TOP-LEVEL
// y hacen caso omiso: en ese caso la "secuestramos" localizando la ventana
// nueva del proceso y reparenteándola en nuestro contenedor.
static std::vector<Window> topLevelWindows(Display *d) {
  std::vector<Window> out;
  if (!d) return out;
  Window root = RootWindow(d, DefaultScreen(d)), rParent, *kids = nullptr;
  unsigned nk = 0;
  if (XQueryTree(d, root, &rParent, &root, &kids, &nk) && kids) {
    for (unsigned i = 0; i < nk; ++i) out.push_back(kids[i]);
    XFree(kids);
  }
  return out;
}

bool Vst2Plugin::guiSupportsX11(bool floating) const {
  (void)floating;
  return eff_ && (eff_->flags & fHasEditor) && eff_->dispatcher != nullptr;
}

bool Vst2Plugin::guiCreate(bool) {
  if (!eff_ || !guiSupportsX11()) return false;
  rect_ = nullptr;
  vst_iptr ok = disp(opEditGetRect, 0, 0, &rect_);
  if (ok || rect_) {
    if (rect_) { guiW_ = (uint32_t)std::max(0, (int)rect_->right - (int)rect_->left);
                 guiH_ = (uint32_t)std::max(0, (int)rect_->bottom - (int)rect_->top); }
  }
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[vst2] gui create rect=%p %ux%u\n", (void *)rect_, guiW_, guiH_);
  return rect_ != nullptr || ok != 0;
}

bool Vst2Plugin::guiAttachX11(uint64_t parentXid) {
  if (!eff_ || !guiSupportsX11()) return false;
  parentXid_ = parentXid;

  Display *d = XOpenDisplay(nullptr);
  std::vector<Window> before;
  if (d) { before = topLevelWindows(d); }

  vst_iptr r = disp(opEditOpen, 0, 0, (void *)(uintptr_t)parentXid);
  guiOpen_ = (r == 0);
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[vst2] effEditOpen(xid=%llu) -> %ld\n",
            (unsigned long long)parentXid, (long)r);

  // ¿el plugin creó una ventana TOP-LEVEL nuestra (SWELL)? la reparenteamos
  if (d) {
    std::vector<Window> after = topLevelWindows(d);
    Window found = 0;
    for (Window w : after) {
      if (std::find(before.begin(), before.end(), w) == before.end()) { found = w; break; }
    }
    if (found) {
      char *nm = nullptr;
      if (XFetchName(d, found, &nm) && nm) {
        if (getenv("CHIRIMBOLO_DEBUG")) fprintf(stderr, "[vst2] ventana nueva: «%s»\n", nm);
        XFree(nm);
      }
      XSelectInput(d, found, StructureNotifyMask);
      XReparentWindow(d, found, (Window)parentXid, 0, 0);
      XMapWindow(d, found);
      XSync(d, False);
      editorWin_ = found;
      reparented_ = true;
      guiOpen_ = true;
      XCloseDisplay(d);
    } else {
      XCloseDisplay(d);
    }
  }

  // tamaño definitivo (muchos plugins lo ajustan al abrir)
  rect_ = nullptr;
  if (disp(opEditGetRect, 0, 0, &rect_) || rect_) {
    if (rect_) {
      uint32_t w = (uint32_t)std::max(1, (int)rect_->right - (int)rect_->left);
      uint32_t h = (uint32_t)std::max(1, (int)rect_->bottom - (int)rect_->top);
      if (w && h) { guiW_ = w; guiH_ = h; }
    }
  }
  return guiOpen_;
}

bool Vst2Plugin::requestedSize(uint32_t &w, uint32_t &h) const {
  // lo que el plugin pidio con audioMasterSizeWindow (0 si no pidio nunca)
  w = reqW_; h = reqH_;
  return reqW_ != 0 && reqH_ != 0;
}

bool Vst2Plugin::guiGetSize(uint32_t &w, uint32_t &h) const {
  if (reqW_ && reqH_) { w = reqW_; h = reqH_; return true; }
  if (!guiW_ || !guiH_) return false;
  w = guiW_; h = guiH_; return true;
}

bool Vst2Plugin::guiShow() {
  if (!guiOpen_) return false;
  disp(opEditTop, 0, 0, nullptr);
  if (editorWin_) {
    Display *d = XOpenDisplay(nullptr);
    if (d) { XMapWindow(d, editorWin_); XSync(d, False); XCloseDisplay(d); }
  }
  return true;
}

bool Vst2Plugin::guiHide() {
  if (!guiOpen_) return false;
  if (editorWin_) {
    Display *d = XOpenDisplay(nullptr);
    if (d) { XUnmapWindow(d, editorWin_); XSync(d, False); XCloseDisplay(d); }
  }
  return true;
}

void Vst2Plugin::guiDestroy() {
  if (!eff_ || !guiOpen_) { guiOpen_ = false; return; }
  disp(opEditClose, 0, 0, nullptr);
  guiOpen_ = false;
  editorWin_ = 0;
  reparented_ = false;
  rect_ = nullptr;
}

void Vst2Plugin::guiIdle() {
  if (!eff_ || !guiOpen_) return;
  disp(opEditIdle, 0, 0, nullptr);
}

}  // namespace chirimbolo
