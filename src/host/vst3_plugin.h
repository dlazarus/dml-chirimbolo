// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — backend VST3 (m9/fm1)
// Implementa PluginBackend sobre las CABECERAS del SDK de Steinberg vendorizadas en
// third_party/vst3-include (no se compila el SDK; solo se enlazan los .cpp de iids).
// El ciclo de vida y el apreton componente<->controller estan copiados del host de
// referencia del SDK (public.sdk/source/vst/hosting/plugprovider.cpp) y verificados con
// tests/vst3_smoke.cpp contra 6 plugins reales.
//
// Cosas que NO son como uno supone (ver tabla en docs/PLAN.md, fm0):
//  - el controller se instancia con IEditController, no con IComponent
//  - sin IConnectionPoint::connect en las dos direcciones, getParameterCount() = 0
//  - setupProcessing()/setProcessing(bool); no existen startProcess/stopProcess
//  - canProcessSampleSize() recibe el TAMANO SIMBOLICO (kSample32), no el de bloque
//  - el valor de un param lo mueve el PROCESADOR via ProcessData.inputParameterChanges;
//    el controller solo describe (info/nombre) y normaliza
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include <memory>
#include <dlfcn.h>

#include "host/plugin_backend.h"

// Cabeceras del SDK (vendorizadas). Los tipos van en namespace Steinberg / Steinberg::Vst.
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/gui/iplugview.h"   // fm3: IPlugView + IPlugFrame (XEmbed por X11)

namespace chirimbolo {

// Los tipos del SDK viven en namespace Steinberg; sin estos `using` hay que escribir
// Steinberg::int32 / Steinberg::tresult en cada firma de las interfaces que implementamos.
using Steinberg::int32;
using Steinberg::uint32;
using Steinberg::tresult;
using Steinberg::FIDString;
using Steinberg::FUID;

// --- IParameterChanges escrito a mano (el SDK lo trae en hosting/parameterchanges.cpp,
//     pero arrastraria base/; aqui son dos clases pequenas con refcount fijo: son
//     miembros de la instancia, nunca se borran) ---
class Vst3ParamQueue : public Steinberg::Vst::IParamValueQueue {
public:
  explicit Vst3ParamQueue(Steinberg::Vst::ParamID id) : id_(id) {}

  Steinberg::Vst::ParamID PLUGIN_API getParameterId() override { return id_; }
  int32 PLUGIN_API getPointCount() override { return (int32)pts_.size(); }
  tresult PLUGIN_API getPoint(int32 index, Steinberg::int32 &sampleOffset,
                              Steinberg::Vst::ParamValue &value) override {
    if (index < 0 || index >= (int32)pts_.size()) return Steinberg::kInvalidArgument;
    sampleOffset = pts_[index].first; value = pts_[index].second; return Steinberg::kResultOk;
  }
  tresult PLUGIN_API addPoint(Steinberg::int32 sampleOffset, Steinberg::Vst::ParamValue value,
                              Steinberg::int32 &writeIndex) override {
    // el ultimo punto gana: el motor mete cambios sueltos por bloque, no rampas
    if (!pts_.empty() && pts_.back().first == sampleOffset) pts_.back().second = value;
    else pts_.push_back({sampleOffset, value});
    writeIndex = (Steinberg::int32)pts_.size() - 1;
    return Steinberg::kResultOk;
  }
  void clear() { pts_.clear(); }   // solo los puntos: el OBJETO vive siempre (el plugin
                                   // puede guardar el puntero de la cola entre bloques)

  // FUnknown (objeto propiedad de la instancia: addRef/release no lo borran)
  Steinberg::tresult PLUGIN_API queryInterface(Steinberg::FIDString id, void **obj) override;
  Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
  Steinberg::uint32 PLUGIN_API release() override { return 1; }
  Steinberg::FUID iid;

private:
  Steinberg::Vst::ParamID id_;
  std::vector<std::pair<int32, Steinberg::Vst::ParamValue>> pts_;
};

class Vst3ParamChanges : public Steinberg::Vst::IParameterChanges {
public:
  // anade (o reutiliza) la cola de un param y la devuelve
  Steinberg::Vst::IParamValueQueue *add(Steinberg::Vst::ParamID id);
  void clear();

  int32 PLUGIN_API getParameterCount() override { return (int32)queues_.size(); }
  Steinberg::Vst::IParamValueQueue *PLUGIN_API getParameterData(Steinberg::int32 index) override {
    if (index < 0 || index >= (int32)queues_.size()) return nullptr;
    return queues_[index];
  }
  Steinberg::Vst::IParamValueQueue *PLUGIN_API addParameterData(
      const Steinberg::Vst::ParamID &id, Steinberg::int32 &index) override;

  Steinberg::tresult PLUGIN_API queryInterface(Steinberg::FIDString id, void **obj) override;
  Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
  Steinberg::uint32 PLUGIN_API release() override { return 1; }
  Steinberg::FUID iid;

private:
  std::vector<Vst3ParamQueue *> queues_;              // poseidos por esta clase
  std::vector<std::unique_ptr<Vst3ParamQueue>> owned_;
};

class Vst3Plugin : public PluginBackend {
public:
  Vst3Plugin() = default;
  ~Vst3Plugin() override;
  Vst3Plugin(const Vst3Plugin &) = delete;
  Vst3Plugin &operator=(const Vst3Plugin &) = delete;

  // --- carga ---
  bool load(const std::string &path, std::string &err) override;
  void unload() override;
  bool isLoaded() const override { return component_ != nullptr; }

  const char *backendName() const override { return "VST3"; }
  std::string pluginName() const override { return name_; }
  std::string pluginId() const override;
  std::string vendor() const override { return vendor_; }

  // --- activacion / proceso ---
  bool activateAt(double sampleRate, uint32_t minFrames, uint32_t maxFrames) override;
  bool start() override;
  void stop() override;
  void reset() override;
  void deactivate() override;
  bool isActive() const override { return active_; }
  double sampleRate() const override { return sampleRate_; }
  uint32_t audioInputs() const override { return nInBuses_; }
  uint32_t audioOutputs() const override { return nOutBuses_; }
  uint32_t channelsIn() const override { return chIn_; }
  uint32_t channelsOut() const override { return chOut_; }
  uint32_t latency() const override;

  // Cambios que llegan del plugin (via IComponentHandler::performEdit o
  // outputParameterChanges). Publico porque HostHandler lo necesita.
  void noteParamFromPlugin(uint32_t vstId, double v);

  void process(float *const *inCh, float *const *outCh, uint32_t frames) override;

  // --- params (id = INDICE; value normalizado 0..1) ---
  const std::vector<ParamInfo> &params() const override { return params_; }
  // Los ParamID de VST3 son uint32 ARBITRARIOS: la interfaz habla por índice, así que
  // aquí se imprime el id real (en hexadecimal, como lo muestran los editores) para que
  // el usuario sepa qué knob está tocando (m9/fm2).
  std::string nativeParamId(uint32_t index) const override;
  double getParam(uint32_t id) override;
  void   queueParam(uint32_t id, double value) override;
  std::string paramText(uint32_t id, double v) override;
  std::vector<ParamEvent> drainPluginEvents() override;

  // --- GUI X11 (fm3: IPlugView del controller incrustada por XEmbed) ---
  bool guiSupportsX11(bool floating = false) const override;
  bool guiCreate(bool floating = false) override;
  bool guiAttachX11(uint64_t parentWindowXid) override;
  bool guiGetSize(uint32_t &w, uint32_t &h) const override;
  bool guiShow() override;
  bool guiHide() override;
  void guiDestroy() override;
  bool guiCreated() const override { return view_ != nullptr; }
  void guiIdle() override {}

  // El plugin pide cambiar el tamano de su vista (IPlugFrame::resizeView): lo apunta aqui y
  // la UI lo recoge con guiGetSize (fitPluginWindow), igual que con VST2. Llamar a GTK
  // desde la hebra del plugin seria peligroso; guardar un numero no lo es.
  void noteViewSize(uint32_t w, uint32_t h);

private:
  void closeLibrary();
  bool connectComponentAndController(std::string &err);
  void refreshParams();

  void flushParams(Steinberg::Vst::ProcessData &pd);
  void harvestParams();

  void *lib_ = nullptr;
  Steinberg::IPluginFactory   *factory_  = nullptr;
  Steinberg::IPluginFactory3  *factory3_ = nullptr;
  Steinberg::Vst::IComponent        *component_  = nullptr;
  Steinberg::Vst::IAudioProcessor   *processor_  = nullptr;
  Steinberg::Vst::IEditController   *controller_ = nullptr;
  // beginEditFromHost/endEditFromHost no son de IEditController: son de otra interfaz
  // (IEditControllerHostEditing) que hay que queryear aparte
  Steinberg::Vst::IEditControllerHostEditing *hostEdit_ = nullptr;
  // Handler del host (IComponentHandler + IComponentHandler2). Muchos plugins lo usan
  // para notificar cambios de param al host; si no se los das, algunos lo dereferencian
  // y petan (medido con TDR Nova al cambiar Band 1 Ratio).
  void *handler_ = nullptr;   // HostHandler (definido en el .cpp), lo poseemos nosotros
  Steinberg::Vst::IConnectionPoint  *connComp_   = nullptr;
  Steinberg::Vst::IConnectionPoint  *connCtrl_   = nullptr;
  Steinberg::IPlugView          *view_       = nullptr;   // fm3: la vista del controller
  void                          *plugFrame_  = nullptr;   // HostPlugFrame (lo poseemos nosotros)
  uint32_t                       guiW_ = 0, guiH_ = 0;    // tamano pedido por el plugin
  bool                           sizeDirty_ = false;
  Steinberg::FUnknown             *host_         = nullptr;   // IHostApplication (definido en el .cpp)
  Steinberg::TUID                  classId_      = {};

  std::string path_, name_, vendor_, version_;
  double   sampleRate_ = 48000.0;
  uint32_t blockMax_   = 1024;
  uint32_t chIn_ = 2, chOut_ = 2, nInBuses_ = 1, nOutBuses_ = 1;
  bool     active_ = false, running_ = false;

  std::vector<ParamInfo> params_;
  std::vector<uint32_t>  vstIds_;        // ParamID real por indice
  std::vector<double>    values_;        // sombra normalizada 0..1

  Vst3ParamChanges inChanges_, outChanges_;

  std::recursive_mutex mtx_;  // reentrante: setParamNormalized puedere-entrar en el mismo hilo
  std::vector<std::pair<uint32_t, double>> pending_;   // indice -> valor (host -> plugin)
  std::vector<ParamEvent> fromPlugin_;                 // plugin -> host

  // buffers internos de canal (el motor siempre da 2 in / 2 out)
  std::vector<float>  inMem_, outMem_;
  std::vector<float *> inPtr_, outPtr_;
};

}  // namespace chirimbolo
