// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// refcomp_vst3.cpp — envoltorio VST3 del compresor de referencia (m9/fm4).
//
// Para que sirve: es el SUJETO de paridad. El DSP es el mismo que el del .clap
// (tests/refdsp/refcomp_dsp.h); si el Chirimbolo lee las mismas cifras en los dos, lo que
// esta probado es el HOST (buses, colas de parametros, activacion), no la suerte.
//
// Esta ESCRITO A MANO sobre las cabeceras del SDK (no usa public.sdk ni el macro
// BEGIN_FACTORY): asi el envoltorio cabe en ~250 lineas legibles y el build sigue siendo
// de segundos. Lo que hay que enlazar son los .cpp minimos de iids (los mismos que usa
// el host; ver tests/refdsp/build.sh).
//
// Cosas del ABI que se ven aqui y que no son obvias:
//  - Dos clases exportadas: el EFFECT (IComponent + IAudioProcessor) y el CONTROLLER
//    (IEditController), cada una con su CID; el componente declara el CID del controller
//    en getControllerClassId(). Un "single component" (un solo objeto que implementa
//    todo) tambien vale, pero asi se ejercita el apretón de manos de verdad.
//  - Las dos clases implementan IConnectionPoint: el host las conecta entre si (sin eso,
//    muchos controllers devuelven 0 parametros; medido con plugins reales en fm1).
//  - queryInterface/addRef/release se implementan UNA sola vez por clase: cuando dos
//    bases distintas (IComponent e IConnectionPoint) derivan de FUnknown, una sola
//    definicion en la clase derivada resuelve los dos subobjetos.
//  - El processor recibe los knobs NORMALIZADOS (0..1) por inputParameterChanges y el
//    controller por setParamNormalized; aqui ambos los convierten con las tablas de
//    refcomp_dsp.h, que son las unidades naturales (dB/ms/ratio) del .clap.
//  - canProcessSampleSize recibe el tamano SIMBOLICO (kSample32), no el tamano de bloque.
#include "refcomp_dsp.h"

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"    // IConnectionPoint

#include <cstdio>
#include <cstring>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

// CIDs de nuestras dos clases (16 bytes arbitrarios y unicos; el host los compara con memcmp)
const TUID kRefCompCID = { (char)0xD0, (char)0xEF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 'r','e','f','c','m','p' };
const TUID kRefCtrlCID = { (char)0xD0, (char)0xEF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 'r','e','f','c','t','l' };

static bool cidEq(FIDString a, const TUID b) { return a && !std::memcmp(a, b, sizeof(TUID)); }
// String128 = TChar[128] (UTF-16). Aqui solo hay ASCII, copiamio byte a byte.
static void toU16(const char *s, TChar *out, int cap = 128) {
  int i = 0;
  for (; s && s[i] && i < cap - 1; i++) out[i] = static_cast<TChar>(static_cast<unsigned char>(s[i]));
  out[i] = 0;
}

// ======================================================================== CONTROLLER ---
class RefController final : public IEditController, public IConnectionPoint {
public:
  refdsp::RefCompDsp dsp;                 // copia de knobs en unidades naturales
  IComponentHandler *handler_ = nullptr;

  // --- FUnknown ---
  tresult PLUGIN_API queryInterface(FIDString id, void **obj) override {
    if (!obj) return kInvalidArgument;
    *obj = nullptr;
    if (iidIs(id, FUnknown::iid) || iidIs(id, IPluginBase::iid)) {
      *obj = static_cast<IPluginBase *>(this); addRef(); return kResultOk; }
    if (iidIs(id, IEditController::iid)) {
      *obj = static_cast<IEditController *>(this); addRef(); return kResultOk; }
    if (iidIs(id, IConnectionPoint::iid)) {
      *obj = static_cast<IConnectionPoint *>(this); addRef(); return kResultOk; }
    return kNoInterface;
  }
  uint32 PLUGIN_API addRef() override { return ++refs_; }
  uint32 PLUGIN_API release() override { if (--refs_ == 0) delete this; return refs_; }

  // --- IPluginBase ---
  tresult PLUGIN_API initialize(FUnknown *) override { return kResultOk; }
  tresult PLUGIN_API terminate() override { return kResultOk; }

  // --- IEditController ---
  int32 PLUGIN_API getParameterCount() override { return refdsp::P_COUNT; }
  tresult PLUGIN_API getParameterInfo(int32 idx, ParameterInfo &info) override {
    if (idx < 0 || idx >= refdsp::P_COUNT) return kInvalidArgument;
    info.id = (ParamID)idx;
    toU16(refdsp::paramName(idx), info.title, 128);
    toU16(refdsp::paramName(idx), info.shortTitle, 128);
    toU16(refdsp::paramUnit(idx), info.units, 128);
    info.stepCount = 0;                                  // 0 = continuo
    info.flags = ParameterInfo::kCanAutomate;
    info.unitId = 0;
    info.defaultNormalizedValue = (ParamValue)refdsp::plainToNorm(idx, refdsp::paramDef(idx));
    return kResultOk;
  }
  ParamValue PLUGIN_API normalizedParamToPlain(ParamID id, ParamValue v) override {
    return (ParamValue)refdsp::normToPlain((int)id, v);
  }
  ParamValue PLUGIN_API plainParamToNormalized(ParamID id, ParamValue p) override {
    return (ParamValue)refdsp::plainToNorm((int)id, p);
  }
  ParamValue PLUGIN_API getParamNormalized(ParamID id) override {
    if (id >= refdsp::P_COUNT) return 0.0;
    return (ParamValue)dsp.getParamNorm((int)id);
  }
  tresult PLUGIN_API setParamNormalized(ParamID id, ParamValue value) override {
    if (id >= refdsp::P_COUNT) return kInvalidArgument;
    dsp.setParamNorm((int)id, (double)value);
    return kResultOk;
  }
  // Texto del knob en UNIDADES NATURALES: el Chirimbolo lo imprime en su tabla (paramText).
  tresult PLUGIN_API getParamStringByValue(ParamID id, ParamValue v, String128 out) override {
    if (id >= refdsp::P_COUNT) return kInvalidArgument;
    char buf[64];
    snprintf(buf, sizeof buf, "%.2f %s", refdsp::normToPlain((int)id, v), refdsp::paramUnit((int)id));
    toU16(buf, out, 128);
    return kResultOk;
  }
  tresult PLUGIN_API getParamValueByString(ParamID, TChar *, ParamValue &) override {
    return kNotImplemented;
  }
  tresult PLUGIN_API setComponentHandler(IComponentHandler *h) override { handler_ = h; return kResultOk; }
  IPlugView *PLUGIN_API createView(FIDString) override { return nullptr; }  // patron sin GUI
  tresult PLUGIN_API setComponentState(IBStream *) override { return kResultOk; }
  tresult PLUGIN_API setState(IBStream *) override { return kResultOk; }
  tresult PLUGIN_API getState(IBStream *) override { return kResultOk; }

  // --- IConnectionPoint (el host conecta componente <-> controller) ---
  tresult PLUGIN_API connect(IConnectionPoint *) override { return kResultTrue; }
  tresult PLUGIN_API disconnect(IConnectionPoint *) override { return kResultTrue; }
  tresult PLUGIN_API notify(IMessage *) override { return kResultOk; }

private:
  static bool iidIs(FIDString a, const FUID &b) {
    return a && !std::memcmp(a, b.toTUID(), sizeof(TUID));
  }
  uint32 refs_ = 1;
};

// ======================================================================== EFECTO ---
class RefComponent final : public IComponent, public IAudioProcessor, public IConnectionPoint {
public:
  refdsp::RefCompDsp dsp;
  FUnknown *host_ = nullptr;
  bool active_ = false, processing_ = false;
  SpeakerArrangement arrIn_ = SpeakerArr::kStereo, arrOut_ = SpeakerArr::kStereo;

  // --- FUnknown ---
  tresult PLUGIN_API queryInterface(FIDString id, void **obj) override {
    if (!obj) return kInvalidArgument;
    *obj = nullptr;
    if (iidIs(id, FUnknown::iid) || iidIs(id, IPluginBase::iid)) {
      *obj = static_cast<IPluginBase *>(this); addRef(); return kResultOk; }
    if (iidIs(id, IComponent::iid)) {
      *obj = static_cast<IComponent *>(this); addRef(); return kResultOk; }
    if (iidIs(id, IAudioProcessor::iid)) {
      *obj = static_cast<IAudioProcessor *>(this); addRef(); return kResultOk; }
    if (iidIs(id, IConnectionPoint::iid)) {
      *obj = static_cast<IConnectionPoint *>(this); addRef(); return kResultOk; }
    return kNoInterface;
  }
  uint32 PLUGIN_API addRef() override { return ++refs_; }
  uint32 PLUGIN_API release() override { if (--refs_ == 0) delete this; return refs_; }

  // --- IPluginBase ---
  tresult PLUGIN_API initialize(FUnknown *context) override { host_ = context; return kResultOk; }
  tresult PLUGIN_API terminate() override { return kResultOk; }

  // --- IComponent ---
  tresult PLUGIN_API getControllerClassId(TUID classId) override {
    if (!classId) return kInvalidArgument;
    std::memcpy(classId, kRefCtrlCID, sizeof(TUID));       // el host crea el controller con esto
    return kResultOk;
  }
  tresult PLUGIN_API setIoMode(IoMode) override { return kResultOk; }
  int32 PLUGIN_API getBusCount(MediaType type, BusDirection dir) override {
    if (type != kAudio) return 0;
    return dir == kInput ? 1 : 1;                          // 1 bus de entrada + 1 de salida
  }
  tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index, BusInfo &info) override {
    if (type != kAudio || index != 0) return kInvalidArgument;
    info.mediaType = kAudio;
    info.direction = dir;
    info.channelCount = 2;
    toU16("Stereo", info.name, 128);
    info.busType = kMain;
    info.flags = BusInfo::kDefaultActive;   // en 3.7 no hay kSupportsSpeakerArrangement
    return kResultOk;
  }
  tresult PLUGIN_API getRoutingInfo(RoutingInfo &, RoutingInfo &) override { return kResultFalse; }
  tresult PLUGIN_API activateBus(MediaType type, BusDirection dir, int32 index, TBool state) override {
    if (type != kAudio || index != 0) return kInvalidArgument;
    (void)dir; (void)state;
    return kResultOk;
  }
  tresult PLUGIN_API setActive(TBool state) override { active_ = state != 0; return kResultOk; }
  tresult PLUGIN_API setState(IBStream *) override { return kResultOk; }
  tresult PLUGIN_API getState(IBStream *) override { return kResultOk; }

  // --- IAudioProcessor ---
  tresult PLUGIN_API setBusArrangements(SpeakerArrangement *inputs, int32 numIn,
                                        SpeakerArrangement *outputs, int32 numOut) override {
    if (numIn > 0 && inputs) arrIn_ = inputs[0];
    if (numOut > 0 && outputs) arrOut_ = outputs[0];
    return kResultTrue;
  }
  tresult PLUGIN_API getBusArrangement(BusDirection dir, int32 index, SpeakerArrangement &arr) override {
    if (index != 0) return kInvalidArgument;
    arr = dir == kInput ? arrIn_ : arrOut_;
    return kResultTrue;
  }
  tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) override {
    return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;  // OJO: simbolico
  }
  uint32 PLUGIN_API getLatencySamples() override { return 0; }
  tresult PLUGIN_API setupProcessing(ProcessSetup &setup) override {
    dsp.setSampleRate((double)setup.sampleRate);
    return kResultOk;
  }
  tresult PLUGIN_API setProcessing(TBool state) override {
    processing_ = state != 0;
    dsp.reset();
    return kResultOk;
  }
  uint32 PLUGIN_API getTailSamples() override { return kNoTail; }

  tresult PLUGIN_API process(ProcessData &data) override {
    // 1) knobs que el host haya encolado para este bloque (NORMALIZADOS -> unidades naturales)
    if (data.inputParameterChanges) {
      const int32 n = data.inputParameterChanges->getParameterCount();
      for (int32 i = 0; i < n; i++) {
        IParamValueQueue *q = data.inputParameterChanges->getParameterData(i);
        if (!q) continue;
        const int32 id = (int32)q->getParameterId();
        const int32 pts = q->getPointCount();
        if (pts <= 0) continue;
        int32 off = 0; ParamValue v = 0;
        if (q->getPoint(pts - 1, off, v) == kResultOk && id >= 0 && id < refdsp::P_COUNT)
          dsp.setParamNorm(id, (double)v);          // el ultimo punto gana (bloque pequeno)
      }
    }
    // 2) el DSP compartido con los otros tres formatos
    if (data.numInputs < 1 || data.numOutputs < 1) return kResultOk;
    const int32 nch = data.inputs[0].numChannels, nco = data.outputs[0].numChannels;
    if (nch <= 0 || nco <= 0 || data.numSamples <= 0) return kResultOk;
    dsp.process(data.inputs[0].channelBuffers32, data.outputs[0].channelBuffers32,
                (uint32_t)data.numSamples, (uint32_t)nch, (uint32_t)nco);
    return kResultOk;
  }

  // --- IConnectionPoint ---
  tresult PLUGIN_API connect(IConnectionPoint *) override { return kResultTrue; }
  tresult PLUGIN_API disconnect(IConnectionPoint *) override { return kResultTrue; }
  tresult PLUGIN_API notify(IMessage *) override { return kResultOk; }

private:
  static bool iidIs(FIDString a, const FUID &b) {
    return a && !std::memcmp(a, b.toTUID(), sizeof(TUID));
  }
  uint32 refs_ = 1;
};

// ======================================================================== FACTORY ---
class RefFactory final : public IPluginFactory3 {
public:
  tresult PLUGIN_API queryInterface(FIDString id, void **obj) override {
    if (!obj) return kInvalidArgument;
    *obj = nullptr;
    if (iidIs(id, FUnknown::iid) || iidIs(id, IPluginFactory::iid)) {
      *obj = static_cast<IPluginFactory *>(this); addRef(); return kResultOk; }
    if (iidIs(id, IPluginFactory2::iid)) {
      *obj = static_cast<IPluginFactory2 *>(this); addRef(); return kResultOk; }
    if (iidIs(id, IPluginFactory3::iid)) {
      *obj = static_cast<IPluginFactory3 *>(this); addRef(); return kResultOk; }
    return kNoInterface;
  }
  // El host enlaza y descarga la libreria a su antojo: el singleton NO se borra nunca.
  uint32 PLUGIN_API addRef() override { return 1; }
  uint32 PLUGIN_API release() override { return 1; }

  tresult PLUGIN_API getFactoryInfo(PFactoryInfo *info) override {
    if (!info) return kInvalidArgument;
    std::snprintf(info->vendor, sizeof(info->vendor), "%s", "DML");
    std::snprintf(info->url, sizeof(info->url), "%s", "");
    std::snprintf(info->email, sizeof(info->email), "%s", "");
    info->flags = PFactoryInfo::kNoFlags;
    return kResultOk;
  }
  int32 PLUGIN_API countClasses() override { return 2; }
  tresult PLUGIN_API getClassInfo(int32 index, PClassInfo *info) override {
    if (!info || index < 0 || index > 1) return kInvalidArgument;
    *info = PClassInfo{};    // (memset sobre tipos con ctor avisa)
    info->cardinality = PClassInfo::kManyInstances;
    if (index == 0) { std::memcpy(info->cid, kRefCompCID, sizeof(TUID));
                      std::snprintf(info->category, sizeof(info->category), "%s", kVstAudioEffectClass);
                      std::snprintf(info->name, sizeof(info->name), "%s", "DML refcomp (VST3)"); }
    else            { std::memcpy(info->cid, kRefCtrlCID, sizeof(TUID));
                      std::snprintf(info->category, sizeof(info->category), "%s", kVstComponentControllerClass);
                      std::snprintf(info->name, sizeof(info->name), "%s", "DML refcomp Controller"); }
    return kResultOk;
  }
  tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2 *info) override {
    if (!info) return kInvalidArgument;
    PClassInfo ci{};
    if (getClassInfo(index, &ci) != kResultOk) return kInvalidArgument;
    *info = PClassInfo2{};    // (memset sobre tipos con ctor avisa)
    std::memcpy(info->cid, ci.cid, sizeof(TUID));
    info->cardinality = ci.cardinality;
    std::snprintf(info->category, sizeof(info->category), "%s", ci.category);
    std::snprintf(info->name, sizeof(info->name), "%s", ci.name);
    std::snprintf(info->vendor, sizeof(info->vendor), "%s", "DML");
    std::snprintf(info->version, sizeof(info->version), "%s", "0.1");
    std::snprintf(info->subCategories, sizeof(info->subCategories), "%s", "Fx,Compression");
    return kResultOk;
  }
  tresult PLUGIN_API getClassInfoUnicode(int32 index, PClassInfoW *info) override {
    if (!info) return kInvalidArgument;
    PClassInfo2 ci2{};
    if (getClassInfo2(index, &ci2) != kResultOk) return kInvalidArgument;
    *info = PClassInfoW{};    // (memset sobre tipos con ctor avisa)
    std::memcpy(info->cid, ci2.cid, sizeof(TUID));
    info->cardinality = ci2.cardinality;
    std::snprintf(info->category, sizeof(info->category), "%s", ci2.category);
    toU16(ci2.name, info->name, PClassInfo::kNameSize);
    toU16(ci2.vendor, info->vendor, PClassInfoW::kVendorSize);
    toU16(ci2.version, info->version, PClassInfoW::kVersionSize);
    std::snprintf(info->subCategories, sizeof(info->subCategories), "%s", ci2.subCategories);
    toU16("VST3 3.7 (chirimbolo refdsp)", info->sdkVersion, PClassInfoW::kVersionSize);
    return kResultOk;
  }
  tresult PLUGIN_API setHostContext(FUnknown *) override { return kResultOk; }

  tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void **obj) override {
    if (!obj) return kInvalidArgument;
    *obj = nullptr;
    FUnknown *inst = nullptr;
    if (cidEq(cid, kRefCompCID))      inst = static_cast<IPluginBase *>(new RefComponent());
    else if (cidEq(cid, kRefCtrlCID)) inst = static_cast<IPluginBase *>(new RefController());
    else return kInvalidArgument;   // el CID no es de este modulo
    const tresult r = inst->queryInterface(iid, obj);   // queryInterface da la referencia al cliente
    inst->release();                                    // y suelta la nuestra
    return r;
  }

private:
  static bool iidIs(FIDString a, const FUID &b) {
    return a && !std::memcmp(a, b.toTUID(), sizeof(TUID));
  }
};

RefFactory gFactory;   // singleton: la libreria no se descarga (ver host keepLibraryLoaded)

}  // namespace

extern "C" {
__attribute__((visibility("default")))
IPluginFactory *PLUGIN_API GetPluginFactory() { return &gFactory; }
__attribute__((visibility("default")))
tresult PLUGIN_API InitModule() { return kResultOk; }
__attribute__((visibility("default")))
void PLUGIN_API DeinitModule() {}
}
