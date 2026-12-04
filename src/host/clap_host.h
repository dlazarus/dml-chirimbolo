// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — host CLAP mínimo (carga, params, proceso, GUI x11)
// Basado en clap 1.2.x. Sin dependencias de UI: utilizable desde CLI y GTK.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include <dlfcn.h>

#include <clap/host.h>
#include <clap/plugin.h>
#include <clap/entry.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/params.h>
#include <clap/ext/gui.h>
#include <clap/ext/state.h>
#include <clap/ext/latency.h>

#include "host/plugin_backend.h"

namespace chirimbolo {

// Host+plugin CLAP: una instancia por plugin cargado.
// Implementa PluginBackend (valores de parámetro NORMALIZADOS 0..1, como CLAP).
class ClapPlugin : public PluginBackend {
public:
  ClapPlugin() = default;
  ~ClapPlugin() override { unload(); }
  ClapPlugin(const ClapPlugin &) = delete;
  ClapPlugin &operator=(const ClapPlugin &) = delete;

  // Carga el .clap, crea la primera plugin del factory y hace plugin->init().
  bool load(const std::string &path, std::string &err) override;
  void unload() override;

  bool isLoaded() const override { return plugin_ != nullptr; }

  // --- metadatos ---
  const char *backendName() const override { return "CLAP"; }
  std::string pluginName() const override;
  std::string pluginId() const override;
  std::string vendor() const override;

  // --- activación / proceso ---
  // deactivate + activate(sample_rate, block) (+start si tab)
  bool activateAt(double sampleRate, uint32_t minFrames, uint32_t maxFrames) override;
  bool start() override;
  void stop() override;
  void reset() override;               // reset de DSP (filtros/estado)
  void deactivate() override;
  bool isActive() const override { return active_; }
  double sampleRate() const override { return sampleRate_; }

  uint32_t audioInputs() const override  { return inPorts_; }
  uint32_t audioOutputs() const override { return outPorts_; }
  uint32_t channelsIn() const override   { return inCh_; }
  uint32_t channelsOut() const override  { return outCh_; }
  uint32_t latency() const override;

  // Procesa un bloque. in/out son punteros a canales (el host usa inCh_/outCh_;
  // el llamador debe dar al menos esos punteros). Aplica antes los param values
  // encolados. frames debe estar en [minFrames,maxFrames] de activateAt.
  void process(float *const *inCh, float *const *outCh, uint32_t frames) override;

  // --- parámetros ---
  const std::vector<ParamInfo> &params() const override { return params_; }
  // CLAP: el ParamInfo.id que se expone YA es el clap_id nativo (no siempre coincide con
  // la posición en la lista), así que nativeParamId() devuelve ese mismo id.
  bool paramsIdIsNative() const override { return true; }
  std::string nativeParamId(uint32_t index) const override;
  double getParam(uint32_t id) override;
  void   queueParam(uint32_t id, double value) override;  // aplicado en próximo process
  std::string paramText(uint32_t id, double v) override;  // value_to_text del plugin
  // Drena eventos que el plugin emitió (arrastre de knobs en su GUI, etc.)
  std::vector<ParamEvent> drainPluginEvents() override;

  // --- estado (save/load en memoria) ---
  bool saveState(std::string &out) override;
  bool loadState(const std::string &in) override;

  // --- GUI (x11 embebida) ---
  bool guiSupportsX11(bool floating = false) const override;
  bool guiCreate(bool floating = false) override;
  bool guiAttachX11(uint64_t parentWindowXid) override;
  bool guiGetSize(uint32_t &w, uint32_t &h) const override;
  bool guiShow() override;
  bool guiHide() override;
  void guiDestroy() override;
  bool guiCreated() const override { return guiCreated_; }

  const clap_plugin_t *raw() const { return plugin_; }

private:
  // callbacks del host
  static const void *CLAP_ABI hostGetExtension(const clap_host_t *h, const char *id);
  static void CLAP_ABI hostRequestRestart(const clap_host_t *h);
  static void CLAP_ABI hostRequestProcess(const clap_host_t *h);
  static void CLAP_ABI hostRequestCallback(const clap_host_t *h);

  // colas de eventos
  static uint32_t CLAP_ABI inSize(const clap_input_events_t *q);
  static const clap_event_header_t *CLAP_ABI inGet(const clap_input_events_t *q, uint32_t i);
  static bool CLAP_ABI outPush(const clap_output_events_t *q, const clap_event_header_t *h);

  void refreshParams();

  void *lib_ = nullptr;
  const clap_plugin_entry_t   *entry_   = nullptr;
  const clap_plugin_t         *plugin_  = nullptr;
  const clap_plugin_audio_ports_t *ports_ = nullptr;
  const clap_plugin_params_t  *paramsX_ = nullptr;
  const clap_plugin_state_t   *stateX_  = nullptr;
  const clap_plugin_gui_t     *guiX_    = nullptr;
  const clap_plugin_latency_t *latencyX_ = nullptr;
  clap_host_t                  host_{};
  std::string                  path_;
  std::string                  pluginId_, name_, vendor_;

  uint32_t inPorts_ = 0, outPorts_ = 0;
  uint32_t inCh_ = 2, outCh_ = 2;  // canales del puerto PRINCIPAL
  bool     active_ = false, processing_ = false, guiCreated_ = false;
  double   sampleRate_ = 48000.0;
  uint32_t minFrames_ = 16, maxFrames_ = 4096;

  std::vector<ParamInfo> params_;

  std::mutex mtx_;
  std::vector<ParamEvent> pending_;          // host → plugin
  std::vector<clap_event_param_value_t> evScratch_; // estable durante process()
  std::vector<ParamEvent> fromPlugin_;       // plugin → host
};

}  // namespace chirimbolo
