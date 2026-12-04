// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — backend VST3 (m9/fm1). Ver cabecera vst3_plugin.h para las trampas del ABI.
#include "host/vst3_plugin.h"

#include "pluginterfaces/vst/ivsthostapplication.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace chirimbolo {

// ---------------------------------------------------------------- utilidades ---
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
static std::string u16Str(const String128 s) {
  char buf[256]; u16ToUtf8(s, buf, sizeof buf); return buf;
}
static void utf8ToU16(const char *s, String128 out) {
  int i = 0;
  for (; s[i] && i < 127; i++) out[i] = (char16)s[i];
  out[i] = 0;
}
static bool iidEq(FIDString a, const TUID b) { return a && b && memcmp(a, b, 16) == 0; }
static bool isDir(const std::string &p) {
  struct stat st; return !stat(p.c_str(), &st) && S_ISDIR(st.st_mode);
}

// Un .vst3 es un DIRECTORIO. Layout verificado: Contents/x86_64-linux/<x>.so
// (tambien se acepta el viejo x86_64/ y un .so suelto).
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

// ------------------------------------------------- IHostApplication del host ---
// Algunos plugins bifurcan segun el nombre del host; lo decimos claro.
class HostApp final : public IHostApplication {
public:
  tresult PLUGIN_API getName(String128 n) override { utf8ToU16("DML Chirimbolo", n); return kResultOk; }
  // OJO: en el SDK 3.7 IHostApplication = getName + createInstance (no getVersion)
  tresult PLUGIN_API createInstance(TUID cid, TUID iidReq, void **obj) override {
    (void)cid; (void)iidReq; if (obj) *obj = nullptr; return kNoInterface;
  }
  tresult PLUGIN_API queryInterface(FIDString id, void **obj) override {
    if (!obj) return kInvalidArgument;
    if (iidEq(id, FUnknown::iid.toTUID()) || iidEq(id, IHostApplication::iid.toTUID())) {
      *obj = static_cast<IHostApplication *>(this); return kResultOk;
    }
    *obj = nullptr; return kNoInterface;
  }
  uint32 PLUGIN_API addRef() override { return 1; }
  uint32 PLUGIN_API release() override { return 1; }
  FUID iid;
};

// ------------------------------------------------- IComponentHandler del host ---
// El controller llama aqui cuando algo cambia dentro del plugin (knob de su GUI,
// presets...). Muchos plugins lo usan sin comprobar si es null: si no se lo damos,
// petan al cambiar ciertos parametros (nos paso con TDR Nova y Band 1 Ratio).
class HostHandler final : public IComponentHandler, public IComponentHandler2 {
public:
  explicit HostHandler(Vst3Plugin *owner) : owner_(owner) {}
  // IComponentHandler
  tresult PLUGIN_API beginEdit(ParamID id) override { (void)id; return kResultOk; }
  tresult PLUGIN_API performEdit(ParamID id, ParamValue value) override {
    owner_->noteParamFromPlugin((uint32_t)id, (double)value); return kResultOk; }
  tresult PLUGIN_API endEdit(ParamID id) override { (void)id; return kResultOk; }
  tresult PLUGIN_API restartComponent(int32 flags) override { (void)flags; return kResultOk; }
  // IComponentHandler2
  tresult PLUGIN_API setDirty(TBool s) override { (void)s; return kResultOk; }
  tresult PLUGIN_API requestOpenEditor(FIDString name) override { (void)name; return kNotImplemented; }
  tresult PLUGIN_API startGroupEdit() override { return kResultOk; }
  tresult PLUGIN_API finishGroupEdit() override { return kResultOk; }
  // FUnknown: herencia multiple -> hay que resolver cada interfaz por su cuenta
  tresult PLUGIN_API queryInterface(FIDString id, void **obj) override {
    if (!obj) return kInvalidArgument;
    if (iidEq(id, IComponentHandler::iid.toTUID()) || iidEq(id, FUnknown::iid.toTUID())) {
      *obj = static_cast<IComponentHandler *>(this); return kResultOk; }
    if (iidEq(id, IComponentHandler2::iid.toTUID())) {
      *obj = static_cast<IComponentHandler2 *>(this); return kResultOk; }
    *obj = nullptr; return kNoInterface;
  }
  uint32 PLUGIN_API addRef() override { return 1; }
  uint32 PLUGIN_API release() override { return 1; }
  FUID iid;
private:
  Vst3Plugin *owner_;
};

// --------------------------------------------- IParameterChanges a mano ---
tresult Vst3ParamQueue::queryInterface(FIDString id, void **obj) {
  if (!obj) return kInvalidArgument;
  if (iidEq(id, FUnknown::iid.toTUID()) || iidEq(id, IParamValueQueue::iid.toTUID())) {
    *obj = static_cast<IParamValueQueue *>(this); return kResultOk;
  }
  *obj = nullptr; return kNoInterface;
}

tresult Vst3ParamChanges::queryInterface(FIDString id, void **obj) {
  if (!obj) return kInvalidArgument;
  if (iidEq(id, FUnknown::iid.toTUID()) || iidEq(id, IParameterChanges::iid.toTUID())) {
    *obj = static_cast<IParameterChanges *>(this); return kResultOk;
  }
  *obj = nullptr; return kNoInterface;
}

IParamValueQueue *Vst3ParamChanges::add(ParamID id) {
  for (size_t i = 0; i < queues_.size(); i++)
    if (queues_[i]->getParameterId() == id) return queues_[i];
  owned_.push_back(std::unique_ptr<Vst3ParamQueue>(new Vst3ParamQueue(id)));
  queues_.push_back(owned_.back().get());
  return queues_.back();
}

IParamValueQueue *Vst3ParamChanges::addParameterData(const ParamID &id, int32 &index) {
  IParamValueQueue *q = add(id);
  for (size_t i = 0; i < queues_.size(); i++)
    if (queues_[i] == q) { index = (int32)i; break; }
  return q;
}

// IMPORTANTE: clear() NO destruye las colas. Un plugin puede guardarse el puntero que
// le dimos en addParameterData y reutilizarlo en bloques siguientes; si lo destruimos,
// el bloque siguiente pisa memoria libre (crash dentro del plugin).
void Vst3ParamChanges::clear() { for (auto *q : queues_) q->clear(); }

// ------------------------------------------------------------------ carga ---
Vst3Plugin::~Vst3Plugin() { unload(); }

bool Vst3Plugin::load(const std::string &path, std::string &err) {
  path_ = path;
  std::string bin = resolveBinary(path);
  if (bin.empty()) { err = "no hay .so dentro del bundle .vst3"; return false; }

  lib_ = dlopen(bin.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!lib_) { const char *e = dlerror();          // UNA sola llamada: la siguiente ya da null
    err = std::string("dlopen: ") + (e ? e : "?"); return false; }
  auto getFactory = (IPluginFactory *(*)())dlsym(lib_, "GetPluginFactory");
  if (!getFactory) { err = "el .so no exporta GetPluginFactory (¿es un VST3?)"; closeLibrary(); return false; }
  factory_ = getFactory();
  if (!factory_) { err = "GetPluginFactory devolvio null"; closeLibrary(); return false; }
  factory_->queryInterface(IPluginFactory3::iid.toTUID(), (void **)&factory3_);

  PFactoryInfo fi{};
  if (factory_->getFactoryInfo(&fi) == kResultOk) vendor_ = fi.vendor;

  // buscar la clase de audio (categoria kVstAudioEffectClass = "Audio Module Class")
  int32 n = factory_->countClasses();
  bool found = false;
  for (int32 i = 0; i < n && !found; i++) {
    PClassInfo ci{};
    if (factory_->getClassInfo(i, &ci) != kResultOk) continue;
    if (strcmp(ci.category, kVstAudioEffectClass) != 0) continue;
    memcpy(classId_, ci.cid, sizeof(TUID));
    name_ = ci.name;
    if (factory3_) {
      PClassInfoW cw{};
      if (factory3_->getClassInfoUnicode(i, &cw) == kResultOk) {
        name_ = u16Str(cw.name);
        if (cw.vendor[0])  vendor_  = u16Str(cw.vendor);
        if (cw.version[0]) version_ = u16Str(cw.version);
      }
    }
    found = true;
  }
  if (!found) { err = "el modulo no exporta ninguna clase 'Audio Module Class'"; closeLibrary(); return false; }

  // componente + initialize(IHostApplication)
  tresult r = factory_->createInstance(classId_, IComponent::iid.toTUID(), (void **)&component_);
  if (r != kResultOk || !component_) { err = "createInstance(IComponent) fallo"; closeLibrary(); return false; }

  host_ = new HostApp();
  IPluginBase *pb = nullptr;
  if (component_->queryInterface(IPluginBase::iid.toTUID(), (void **)&pb) == kResultOk && pb) {
    r = pb->initialize((FUnknown *)host_);
    pb->release();
    if (r != kResultOk) { err = "initialize(component) fallo"; closeLibrary(); return false; }
  }

  component_->queryInterface(IAudioProcessor::iid.toTUID(), (void **)&processor_);
  if (!processor_) { err = "el componente no expone IAudioProcessor"; closeLibrary(); return false; }

  // controller: primero query (single-component); si no, por su CID con IEditController
  if (component_->queryInterface(IEditController::iid.toTUID(), (void **)&controller_) != kResultOk) {
    controller_ = nullptr;
    TUID ctrlCid{};
    if (component_->getControllerClassId(ctrlCid) == kResultOk) {
      tresult rc = factory_->createInstance(ctrlCid, IEditController::iid.toTUID(), (void **)&controller_);
      if (rc != kResultOk || !controller_) controller_ = nullptr;
    }
  }
  if (controller_) {
    handler_ = new HostHandler(this);
    controller_->setComponentHandler(static_cast<IComponentHandler *>(handler_));
    IPluginBase *cb = nullptr;
    if (controller_->queryInterface(IPluginBase::iid.toTUID(), (void **)&cb) == kResultOk && cb) {
      cb->initialize((FUnknown *)host_);
      cb->release();
    }
    controller_->queryInterface(IEditControllerHostEditing::iid.toTUID(), (void **)&hostEdit_);
  }

  if (!connectComponentAndController(err)) { closeLibrary(); return false; }

  refreshParams();

  // valores iniciales desde el controller (normalizados)
  for (size_t i = 0; i < vstIds_.size() && controller_; i++)
    values_[i] = controller_->getParamNormalized((ParamID)vstIds_[i]);

  return true;
}

bool Vst3Plugin::connectComponentAndController(std::string &err) {
  // Sin esto, getParameterCount() = 0 en plugins reales (medido 02-dic con vst3-smoke).
  // El SDK usa ConnectionProxy para no crear ciclos de refcount; aqui los punteros son
  // miembros de la instancia y addRef/release no destruyen nada, asi que conectamos directo.
  if (!controller_) return true;   // single-component: no hay que conectar
  component_->queryInterface(IConnectionPoint::iid.toTUID(), (void **)&connComp_);
  controller_->queryInterface(IConnectionPoint::iid.toTUID(), (void **)&connCtrl_);
  if (!connComp_ || !connCtrl_) {
    err = "no hay IConnectionPoint (componente/controller sin conectar)";
    return false;
  }
  if (connComp_->connect(connCtrl_) != kResultTrue || connCtrl_->connect(connComp_) != kResultTrue) {
    err = "IConnectionPoint::connect fallo";
    return false;
  }
  return true;
}

void Vst3Plugin::refreshParams() {
  params_.clear(); vstIds_.clear(); values_.clear();
  if (!controller_) return;
  int32 np = controller_->getParameterCount();
  params_.reserve(np);
  for (int32 i = 0; i < np; i++) {
    ParameterInfo pi{};
    if (controller_->getParameterInfo(i, pi) != kResultOk) continue;
    ParamInfo p;
    p.id   = (uint32_t)params_.size();          // la interfaz trabaja por INDICE
    p.name = u16Str(pi.title);
    if (p.name.empty()) p.name = u16Str(pi.shortTitle);
    p.unit = u16Str(pi.units);
    p.min  = 0.0; p.max = 1.0;                  // VST3 habla en normalizado 0..1
    p.def  = pi.defaultNormalizedValue;
    p.discrete     = pi.stepCount > 0;
    p.automatable  = (pi.flags & ParameterInfo::kCanAutomate) != 0;
    params_.push_back(p);
    vstIds_.push_back((uint32_t)pi.id);
    values_.push_back(pi.defaultNormalizedValue);
  }
}

void Vst3Plugin::closeLibrary() {
  if (processor_)  { processor_->release();  processor_  = nullptr; }
  if (hostEdit_)   { hostEdit_->release();   hostEdit_   = nullptr; }
  if (handler_)    { delete static_cast<HostHandler *>(handler_); handler_ = nullptr; }
  if (connCtrl_)   { connCtrl_->release();   connCtrl_   = nullptr; }
  if (connComp_)   { connComp_->release();   connComp_   = nullptr; }
  if (controller_) { controller_->release(); controller_ = nullptr; }
  if (component_)  { component_->terminate(); component_->release(); component_ = nullptr; }
  if (factory3_)   { factory3_->release();   factory3_   = nullptr; }
  if (factory_)    { factory_->release();    factory_    = nullptr; }
  if (host_)       { delete host_; host_ = nullptr; }
  if (lib_)        { keepLibraryLoaded(lib_); lib_ = nullptr; }  // SIN dlclose: ver plugin_backend.h
}

void Vst3Plugin::unload() {
  guiDestroy();      // la vista del controller se despega ANTES de desactivar/destruir nada
  deactivate();
  closeLibrary();
  params_.clear(); vstIds_.clear(); values_.clear();
  name_.clear(); vendor_.clear();
}

std::string Vst3Plugin::pluginId() const {
  FUID u = FUID::fromTUID(classId_);
  FUID::String s; u.toString(s);
  return std::string("vst3:") + s;
}

// ------------------------------------------------------ activacion / proceso ---
bool Vst3Plugin::activateAt(double sr, uint32_t minFrames, uint32_t maxFrames) {
  if (!processor_ || !component_) return false;
  sampleRate_ = sr > 0 ? sr : 48000.0;
  blockMax_   = std::max<uint32_t>(256, std::min<uint32_t>(maxFrames ? maxFrames : 256, 4096u));
  (void)minFrames;

  // buses principales (el motor espera 2 in / 2 out siempre)
  nInBuses_  = (uint32_t)component_->getBusCount(kAudio, kInput);
  nOutBuses_ = (uint32_t)component_->getBusCount(kAudio, kOutput);
  chIn_ = 2; chOut_ = 2;
  for (uint32_t b = 0; b < nInBuses_; b++) {
    BusInfo bi{};
    if (component_->getBusInfo(kAudio, kInput, (int32)b, bi) == kResultOk && bi.busType == kMain)
      chIn_ = (uint32_t)bi.channelCount;
  }
  for (uint32_t b = 0; b < nOutBuses_; b++) {
    BusInfo bo{};
    if (component_->getBusInfo(kAudio, kOutput, (int32)b, bo) == kResultOk && bo.busType == kMain)
      chOut_ = (uint32_t)bo.channelCount;
  }
  SpeakerArrangement aIn  = chIn_  >= 2 ? SpeakerArr::kStereo : (chIn_  == 1 ? SpeakerArr::kMono : SpeakerArr::kEmpty);
  SpeakerArrangement aOut = chOut_ >= 2 ? SpeakerArr::kStereo : (chOut_ == 1 ? SpeakerArr::kMono : SpeakerArr::kEmpty);
  processor_->setBusArrangements(&aIn, 1, &aOut, 1);

  ProcessSetup ps{};
  ps.processMode = kRealtime; ps.symbolicSampleSize = kSample32;
  ps.sampleRate = sampleRate_; ps.maxSamplesPerBlock = (int32)blockMax_;
  if (processor_->setupProcessing(ps) != kResultOk) return false;

  if (nInBuses_  > 0) component_->activateBus(kAudio, kInput,  0, true);
  if (nOutBuses_ > 0) component_->activateBus(kAudio, kOutput, 0, true);
  component_->setActive(true);
  processor_->setProcessing(true);
  active_ = running_ = true;

  inMem_.assign((size_t)std::max<uint32_t>(chIn_, 1) * blockMax_, 0.f);
  outMem_.assign((size_t)std::max<uint32_t>(chOut_, 1) * blockMax_, 0.f);
  inPtr_.assign(std::max<uint32_t>(chIn_, 1), nullptr);
  outPtr_.assign(std::max<uint32_t>(chOut_, 1), nullptr);
  for (size_t c = 0; c < inPtr_.size();  c++) inPtr_[c]  = inMem_.data()  + c * blockMax_;
  for (size_t c = 0; c < outPtr_.size(); c++) outPtr_[c] = outMem_.data() + c * blockMax_;
  return true;
}

bool Vst3Plugin::start() { if (!active_) return false; running_ = true; return true; }
void Vst3Plugin::stop()  { running_ = false; }

void Vst3Plugin::reset() {
  if (!processor_) return;
  processor_->setProcessing(false);
  processor_->setProcessing(true);
}

void Vst3Plugin::deactivate() {
  if (!active_) return;
  if (processor_)  processor_->setProcessing(false);
  if (component_)  component_->setActive(false);
  active_ = running_ = false;
}

uint32_t Vst3Plugin::latency() const {
  return processor_ ? (uint32_t)processor_->getLatencySamples() : 0;
}

void Vst3Plugin::flushParams(ProcessData &pd) {
  inChanges_.clear();
  std::lock_guard<std::recursive_mutex> g(mtx_);
  for (auto &pe : pending_) {
    if (pe.first >= vstIds_.size()) continue;
    ParamID pid = (ParamID)vstIds_[pe.first];
    // Gestos de edicion desde el host (IEditController): los plugins con hebras
    // internas (TDR Nova tiene "NovaFFT") los usan para serializar el cambio.
    // Camino completo de un cambio de param (host -> processor y host -> controller):
    //  1) gestos IEditControllerHostEditing (plugins con hebras internas los usan para
    //     serializar; TDR Nova tiene una hebra suya que se llama "NovaFFT")
    //  2) setParamNormalized en el controller (de ahi va al processor por IDataExchange)
    //  3) punto en inputParameterChanges para el processor
    if (hostEdit_)   hostEdit_->beginEditFromHost(pid);
    if (controller_) controller_->setParamNormalized(pid, (ParamValue)pe.second);
    IParamValueQueue *q = inChanges_.add(pid);
    int32 w = 0;
    q->addPoint(0, (ParamValue)pe.second, w);
    values_[pe.first] = pe.second;
    if (hostEdit_)   hostEdit_->endEditFromHost(pid);
  }
  pending_.clear();
  pd.inputParameterChanges  = inChanges_.getParameterCount()  > 0 ? &inChanges_  : nullptr;
  pd.outputParameterChanges = &outChanges_;
}

// El plugin emite cambios de parametro (arrastre de knob en su GUI) -> fromPlugin_
void Vst3Plugin::harvestParams() {
  if (outChanges_.getParameterCount() <= 0) return;
  std::lock_guard<std::recursive_mutex> g(mtx_);
  for (int32 i = 0; i < outChanges_.getParameterCount(); i++) {
    IParamValueQueue *q = outChanges_.getParameterData(i);
    if (!q) continue;
    ParamID pid = q->getParameterId();
    int32 npts = q->getPointCount();
    if (npts <= 0) continue;
    int32 off = 0; ParamValue val = 0.0;
    if (q->getPoint(npts - 1, off, val) != kResultOk) continue;   // el ultimo gana
    for (size_t k = 0; k < vstIds_.size(); k++) {
      if (vstIds_[k] != (uint32_t)pid) continue;
      values_[k] = (double)val;
      fromPlugin_.push_back({(uint32_t)k, (double)val});
      break;
    }
  }
  outChanges_.clear();
}

void Vst3Plugin::process(float *const *inCh, float *const *outCh, uint32_t frames) {
  if (!processor_ || !active_ || frames == 0 || frames > blockMax_) {
    if (outCh) { if (outCh[0]) std::fill(outCh[0], outCh[0] + frames, 0.f);
                 if (outCh[1]) std::fill(outCh[1], outCh[1] + frames, 0.f); }
    return;
  }

  // El motor de medicion siempre da 2 canales de entrada y espera 2 de salida.
  // Adaptamos al numero real de canales del bus principal del plugin.
  std::fill(inMem_.begin(), inMem_.end(), 0.f);
  std::fill(outMem_.begin(), outMem_.end(), 0.f);
  const uint32_t fl = frames;
  if (chIn_ >= 1 && inCh && inCh[0]) std::copy(inCh[0], inCh[0] + fl, inPtr_[0]);
  if (chIn_ >= 2 && inCh && inCh[1]) std::copy(inCh[1], inCh[1] + fl, inPtr_[1]);

  AudioBusBuffers inB{}, outB{};
  inB.numChannels  = (int32)inPtr_.size();  inB.channelBuffers32  = inPtr_.data();
  outB.numChannels = (int32)outPtr_.size(); outB.channelBuffers32 = outPtr_.data();

  ProcessData pd{};
  pd.processMode = kRealtime; pd.symbolicSampleSize = kSample32; pd.numSamples = (int32)fl;
  pd.inputs  = inPtr_.empty()  ? nullptr : &inB;   pd.numInputs  = inPtr_.empty()  ? 0 : 1;
  pd.outputs = outPtr_.empty() ? nullptr : &outB;  pd.numOutputs = outPtr_.empty() ? 0 : 1;
  flushParams(pd);

  processor_->process(pd);
  harvestParams();

  // Devolver al motor 2 canales (mono -> se duplica; 0 salidas -> silencio)
  if (outCh && outCh[0]) {
    if (!outPtr_.empty()) std::copy(outPtr_[0], outPtr_[0] + fl, outCh[0]);
    else std::fill(outCh[0], outCh[0] + fl, 0.f);
    if (outCh[1]) {
      if (outPtr_.size() >= 2) std::copy(outPtr_[1], outPtr_[1] + fl, outCh[1]);
      else if (!outPtr_.empty()) std::copy(outPtr_[0], outPtr_[0] + fl, outCh[1]);
      else std::fill(outCh[1], outCh[1] + fl, 0.f);
    }
  }
}

// ----------------------------------------------------------------- params ---
double Vst3Plugin::getParam(uint32_t id) {
  if (id >= values_.size()) return 0.0;
  std::lock_guard<std::recursive_mutex> g(mtx_);
  return values_[id];
}

void Vst3Plugin::queueParam(uint32_t id, double value) {
  if (id >= vstIds_.size()) return;
  std::lock_guard<std::recursive_mutex> g(mtx_);
  pending_.push_back({id, value});
}

// Mapeo índice ↔ ParamID real, para imprimirlo en la tabla (m9/fm2).
std::string Vst3Plugin::nativeParamId(uint32_t index) const {
  if (index >= vstIds_.size()) return {};
  char buf[32];
  snprintf(buf, sizeof buf, "0x%04X", vstIds_[index]);
  return buf;
}

std::string Vst3Plugin::paramText(uint32_t id, double v) {
  if (controller_ && id < vstIds_.size()) {
    String128 buf{};
    if (controller_->getParamStringByValue((ParamID)vstIds_[id], (ParamValue)v, buf) == kResultOk) {
      std::string s = u16Str(buf);
      if (!s.empty()) return s;
    }
  }
  char alt[64]; snprintf(alt, sizeof alt, "%.3f", v);
  return alt;
}

// Un cambio venido del plugin (GUI, preset): lo apuntamos como evento para el host.
void Vst3Plugin::noteParamFromPlugin(uint32_t vstId, double v) {
  std::lock_guard<std::recursive_mutex> g(mtx_);
  for (size_t k = 0; k < vstIds_.size(); k++) {
    if (vstIds_[k] != vstId) continue;
    values_[k] = v;
    fromPlugin_.push_back({(uint32_t)k, v});
    return;
  }
}

std::vector<ParamEvent> Vst3Plugin::drainPluginEvents() {
  std::lock_guard<std::recursive_mutex> g(mtx_);
  std::vector<ParamEvent> out; out.swap(fromPlugin_);
  return out;
}

// ------------------------------------------------------------------- GUI (fm3) ---
// Secuencia, sacada de las cabeceras (iplugview.h) y del editorhost de muestra del SDK:
//   controller_->createView(ViewType::kEditor)        -> IPlugView (nosotros lo poseemos)
//   view->isPlatformTypeSupported("X11EmbedWindowID")  -> aqui solo sabemos X11/XEmbed
//   view->setFrame(hostPlugFrame)                     -> el plugin puede pedir resize
//   view->getSize(&rect)                              -> tamano pedido (pixeles fisicos)
//   view->attached((void*)xid, "X11EmbedWindowID")    -> XEmbed dentro de nuestro XID
//   view->removed() + view->release()                 -> al expulsar/destruir
// OJO: createView la da el CONTROLLER (no el processor), y en 3.7 attached() NO lleva
// factor de escala ni platformType con defecto: son (void* parent, FIDString type).

class HostPlugFrame final : public IPlugFrame {
public:
  explicit HostPlugFrame(Vst3Plugin *owner) : owner_(owner) {}
  // El plugin la llama al crear su vista (tamano optimo) y cuando el usuario la redimensiona.
  // Solo apuntamos el numero; lo recoge la UI por polling (fitPluginWindow), para no tocar
  // GTK desde la hebra del plugin.
  tresult PLUGIN_API resizeView(IPlugView *view, ViewRect *newSize) override {
    (void)view;
    if (!newSize || newSize->getWidth() <= 0 || newSize->getHeight() <= 0) return kInvalidArgument;
    owner_->noteViewSize((uint32_t)newSize->getWidth(), (uint32_t)newSize->getHeight());
    return kResultOk;
  }
  tresult PLUGIN_API queryInterface(FIDString id, void **obj) override {
    if (!obj) return kInvalidArgument;
    if (iidEq(id, FUnknown::iid.toTUID()) || iidEq(id, IPlugFrame::iid.toTUID())) {
      *obj = static_cast<IPlugFrame *>(this); return kResultOk; }
    *obj = nullptr; return kNoInterface;
  }
  uint32 PLUGIN_API addRef() override { return 1; }
  uint32 PLUGIN_API release() override { return 1; }
  FUID iid;
private:
  Vst3Plugin *owner_;
};

void Vst3Plugin::noteViewSize(uint32_t w, uint32_t h) {
  if (!w || !h) return;
  std::lock_guard<std::recursive_mutex> g(mtx_);
  guiW_ = w; guiH_ = h; sizeDirty_ = true;
}

bool Vst3Plugin::guiSupportsX11(bool floating) const {
  (void)floating;
  // La vista la da el controller: sin controller no hay editor (instrumentos/efectos sin UI
  // reportan aqui mismo false al no poder crear la vista). No creamos la vista en un metodo
  // const: los efectos secundarios (crear una ventana) van en guiCreate.
  return controller_ != nullptr;
}

bool Vst3Plugin::guiCreate(bool floating) {
  (void)floating;                    // el XEmbed de GTK3 no maneja ventanas flotantes
  if (view_) return true;
  if (!controller_) return false;
  IPlugView *v = controller_->createView(ViewType::kEditor);
  if (!v) return false;              // el plugin no ofrece editor
  if (v->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID) != kResultTrue) {
    v->release();                    // solo sabe de Cocoa/Win: no lo podemos incrustar
    return false;
  }
  if (!plugFrame_) plugFrame_ = new HostPlugFrame(this);
  v->setFrame(static_cast<IPlugFrame *>(plugFrame_));
  ViewRect r{};
  if (v->getSize(&r) == kResultOk && r.getWidth() > 0 && r.getHeight() > 0) {
    guiW_ = (uint32_t)r.getWidth(); guiH_ = (uint32_t)r.getHeight();
  }
  view_ = v;                         // createView lo entrega con refcount 1: lo poseemos
  return true;
}

bool Vst3Plugin::guiAttachX11(uint64_t xid) {
  if (!view_) return false;
  // El XID (32 bits) se pasa como puntero, igual que hacen los hosts de referencia.
  if (view_->attached((void *)(uintptr_t)xid, kPlatformTypeX11EmbedWindowID) != kResultOk)
    return false;
  ViewRect r{};                      // tras el attach muchas vistas rectican su tamano
  if (view_->getSize(&r) == kResultOk && r.getWidth() > 0 && r.getHeight() > 0) {
    guiW_ = (uint32_t)r.getWidth(); guiH_ = (uint32_t)r.getHeight();
  }
  return true;
}

bool Vst3Plugin::guiGetSize(uint32_t &w, uint32_t &h) const {
  if (!view_ || !guiW_ || !guiH_) return false;
  w = guiW_; h = guiH_;
  return true;
}

// IPlugView no tiene show/hide: al hacer attached() la vista del plugin ya se mapea, y la
// UI de Chirimbolo lo que oculta es su ventana GTK (que se lleva la incrustada dentro).
bool Vst3Plugin::guiShow() { return view_ != nullptr; }
bool Vst3Plugin::guiHide() { return view_ != nullptr; }

void Vst3Plugin::guiDestroy() {
  if (view_) {
    view_->removed();                // el plugin despega su ventana de la nuestra
    view_->release();
    view_ = nullptr;
  }
  if (plugFrame_) { delete static_cast<HostPlugFrame *>(plugFrame_); plugFrame_ = nullptr; }
  guiW_ = guiH_ = 0; sizeDirty_ = false;
}

}  // namespace chirimbolo
