// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — backend LV2 (m9/fm6).
//
// Bundle = carpeta `*.lv2` con manifest.ttl + el .so. El discovery NO es una factory
// (no hay nada que enumerar dentro del binario): es el manifest, y lo interpreta lilv.
// Por eso este backend es el unico que depende de una libreria externa (-llilv-0); si
// lilv no esta, el backend se apaga en CMake (CHIRIMBOLO_HAVE_LV2=0) como el VST3 sin SDK.
//
// Diferencias con CLAP/VST2/VST3 que caen aqui si o si:
//  - Los knobs son PUERTOS de clase ControlPort, y el numero que viaja es el DESNUDO en
//    las unidades del manifest (ms, dB, ratio), no normalizado 0..1. Los min/max/def
//    salen del propio manifest.
//  - run() procesa siempre desde la CABECERA de los buffers conectados; no hay forma de
//    decirle "sigue donde quedaste". Conexión estable + copiar los bloques (como VST2).
//  - El sample rate se fija en instantiate(): cambiar el sr exige reinstanciar.
//  - Hay puertos de control de SALIDA (medidores); no los exponemos como params.
//  - lilv dlclose() las librerias cuando el mundo muere: el mundo se FUGA a proposito
//    (ver la nota de keepLibraryLoaded en plugin_backend.h).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "host/plugin_backend.h"

// lilv no tiene tipos opacos que se puedan declarar por adelantado (son typedefs a
// structs *Impl internas), asi que este header arrastra lilv. Solo se incluye desde
// backend_factory.cpp detras de CHIRIMBOLO_HAVE_LV2.
#include <lilv/lilv.h>
#include <lv2/ui/ui.h>

namespace chirimbolo {

class Lv2Plugin : public PluginBackend {
public:
  Lv2Plugin() = default;
  ~Lv2Plugin() override { unload(); }
  Lv2Plugin(const Lv2Plugin &) = delete;
  Lv2Plugin &operator=(const Lv2Plugin &) = delete;

  bool load(const std::string &path, std::string &err) override;
  void unload() override;
  bool isLoaded() const override { return pl_ != nullptr; }

  const char *backendName() const override { return "LV2"; }
  std::string pluginName() const override { return name_; }
  std::string pluginId() const override { return uri_; }
  std::string vendor() const override { return vendor_; }

  bool activateAt(double sampleRate, uint32_t minFrames, uint32_t maxFrames) override;
  bool start() override;
  void stop() override;
  void reset() override;
  void deactivate() override;
  bool isActive() const override { return active_; }
  double sampleRate() const override { return sampleRate_; }
  uint32_t audioInputs() const override { return (uint32_t)audioIn_.size(); }
  uint32_t audioOutputs() const override { return (uint32_t)audioOut_.size(); }
  uint32_t channelsIn() const override { return audioInputs(); }
  uint32_t channelsOut() const override { return audioOutputs(); }
  uint32_t latency() const override { return latency_; }

  void process(float *const *inCh, float *const *outCh, uint32_t frames) override;

  const std::vector<ParamInfo> &params() const override { return params_; }
  // LV2 identifica sus puertos de control POR INDICE; el simbolo (p.ej. "attack") es el
  // nombre nativo y se devuelve como texto en nativeParamId().
  std::string nativeParamId(uint32_t index) const override;
  double getParam(uint32_t id) override;
  void   queueParam(uint32_t id, double value) override;
  std::string paramText(uint32_t id, double v) override;
  std::vector<ParamEvent> drainPluginEvents() override;

  // --- GUI LV2 (fm7): lv2ui_descriptor + ui:X11UI -----------------------------
  // La UI es un .so APARTE dentro del bundle (ui:binary en el manifest): la detecta lilv
  // (lilv_plugin_get_uis + lilv_ui_is_supported) y la dlopeamos nosotros. Convenciones de
  // ui.meta.ttl (verificadas 06-dic en /usr/lib/lv2/ui.lv2):
  //  - el feature ui:parent lleva el X11 Window DEL PADRE COMO `data` en si (no puntero a el);
  //  - el LV2UI_Widget que devuelve la UI tampoco es puntero: es el Window ID del hijo;
  //  - el tamano se anuncia con el feature LV2_UI__resize (el host da callback) o lo leemos
  //    del propio widget con XGetWindowAttributes;
  //  - el host bombea UI con LV2UI_Idle_Interface (>=30 Hz: lo hace tickPoll via guiIdle);
  //  - knob UI->plugin: write_function con FLOAT DESNUDO (unidades del manifest); plugin->UI:
  //    port_event(format 0) cuando el valor conectado cambia.
  bool guiSupportsX11(bool floating = false) const override;
  bool guiCreate(bool floating = false) override;
  bool guiAttachX11(uint64_t parentWindowXid) override;
  bool guiGetSize(uint32_t &w, uint32_t &h) const override;
  bool guiShow() override;
  bool guiHide() override;
  void guiDestroy() override;
  bool guiCreated() const override { return uiInst_ != nullptr; }
  void guiIdle() override;

private:
  bool instantiateAt(double sr, std::string &err);
  void connectAllPorts();
  void refreshParams();
  const char *portSymbol(uint32_t portIndex) const;

  // callbacks del UI (estaticos: el controller/handle somos nosotros)
  static void uiWriteTramp(void *controller, uint32_t port_index,
                           uint32_t buffer_size, uint32_t port_protocol, const void *buffer);
  static int  uiResizeTramp(void *handle, int w, int h);
  static unsigned uiSupportedFunc(const char *container_type, const char *ui_type);

  LilvWorld        *world_ = nullptr;
  const LilvPlugin *pl_    = nullptr;
  LilvInstance     *inst_  = nullptr;

  // nodos de clase de puerto (viven mientras el mundo)
  LilvNode *cAudio_ = nullptr, *cCtrl_ = nullptr, *cIn_ = nullptr, *cOut_ = nullptr;

  std::string path_, uri_, name_, vendor_;
  uint32_t     nPorts_ = 0;
  std::vector<uint32_t> audioIn_, audioOut_, ctlIn_, ctlOut_;
  std::vector<float>    mn_, mx_, df_;         // rangos del manifest, por indice de puerto
  std::vector<std::string> sym_;               // lv2:symbol de cada puerto

  // knobs: un float por puerto de control de entrada; el plugin los lee directamente
  std::vector<float> ctl_;
  std::vector<float> meter_;                   // puertos de control de SALIDA (medidores)

  std::vector<ParamInfo> params_;

  // buffers estables de audio (LV2 procesa desde la cabecera de lo conectado)
  std::vector<float>   inMem_, outMem_;
  std::vector<float *> portPtr_;

  double    sampleRate_ = 48000.0;
  uint32_t  maxFrames_ = 0, minFrames_ = 0;
  uint32_t  latency_ = 0;
  bool      active_ = false;

  // --- GUI (fm7) ---
  void                    *uiLib_ = nullptr;   // .so del UI: NUNCA dlclose (keepLibraryLoaded)
  const LV2UI_Descriptor  *uiDesc_ = nullptr;
  void                    *uiInst_ = nullptr;
  const LV2UI_Idle_Interface *uiIdle_ = nullptr;
  uint64_t                 uiWidget_ = 0;      // Window (XID) del hijo que devuelve la UI
  uint64_t                 uiParent_ = 0;
  uint32_t                 uiReqW_ = 0, uiReqH_ = 0;  // lo que pidio la UI (LV2UI_Resize)
  std::vector<float>       uiLastSent_;        // ultimo valor enviado al UI por puerto ctl
  std::vector<ParamEvent>  fromPlugin_;        // knobs que movio la UI (write_function)
  std::string              uiUri_;
};

}  // namespace chirimbolo
