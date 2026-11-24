// SPDX-License-Identifier: GPL-3.0-or-later
// plugdoc — Copyright (C) 2026 Dani

// plugdoc — host CLAP mínimo (carga, params, proceso, GUI x11)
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

namespace plugdoc {

struct ParamInfo {
  uint32_t    id     = 0;
  std::string name;
  std::string unit;
  double      min    = 0;
  double      max    = 1;
  double      def    = 0;
  bool        discrete = false;
  bool        automatable = true;
};

struct ParamEvent {           // evento param_value (en ambas direcciones)
  uint32_t id;
  double   value;
};

// Host+plugin CLAP: una instancia por plugin cargado.
class ClapPlugin {
public:
  ClapPlugin() = default;
  ~ClapPlugin() { unload(); }
  ClapPlugin(const ClapPlugin &) = delete;
  ClapPlugin &operator=(const ClapPlugin &) = delete;

  // Carga el .clap, crea la primera plugin del factory y hace plugin->init().
  bool load(const std::string &path, std::string &err);
  void unload();

  bool isLoaded() const { return plugin_ != nullptr; }

  // --- metadatos ---
  std::string pluginName() const;
  std::string pluginId() const;
  std::string vendor() const;

  // --- activación / proceso ---
  // deactivate + set_sample_rate + set_block_size + activate (+start si tab)
  bool activateAt(double sampleRate, uint32_t minFrames, uint32_t maxFrames);
  bool start();
  void stop();
  void reset();               // reset de DSP (filtros/estado)
  void deactivate();
  bool isActive() const { return active_; }
  double sampleRate() const { return sampleRate_; }

  uint32_t audioInputs() const  { return inPorts_; }
  uint32_t audioOutputs() const { return outPorts_; }
  uint32_t channelsIn() const   { return inCh_; }
  uint32_t channelsOut() const  { return outCh_; }
  uint32_t latency() const;

  // Procesa un bloque. in/out son punteros a canales (el host usa inCh_/outCh_;
  // el llamador debe dar al menos esos punteros). Aplica antes los param values
  // encolados. frames debe estar en [minFrames,maxFrames] de activateAt.
  void process(float *const *inCh, float *const *outCh, uint32_t frames);

  // --- parámetros ---
  const std::vector<ParamInfo> &params() const { return params_; }
  double getParam(uint32_t id);
  void   queueParam(uint32_t id, double value);   // aplicado en próximo process
  std::string paramText(uint32_t id, double v);   // value_to_text del plugin
  // Drena eventos que el plugin emitió (arrastre de knobs en su GUI, etc.)
  std::vector<ParamEvent> drainPluginEvents();

  // --- estado (save/load en memoria) ---
  bool saveState(std::string &out);
  bool loadState(const std::string &in);

  // --- GUI (x11 embebida) ---
  bool guiSupportsX11(bool floating = false) const;
  bool guiCreate(bool floating = false);
  bool guiAttachX11(uint64_t parentWindowXid);
  bool guiGetSize(uint32_t &w, uint32_t &h) const;
  bool guiShow();
  bool guiHide();
  void guiDestroy();
  bool guiCreated() const { return guiCreated_; }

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

}  // namespace plugdoc
