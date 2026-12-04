// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

#include "clap_host.h"

#include <cstring>
#include <cmath>

#include <clap/events.h>
#include <clap/stream.h>
#include <clap/factory/plugin-factory.h>

namespace chirimbolo {

// ---------------- host ----------------

const void *CLAP_ABI ClapPlugin::hostGetExtension(const clap_host_t *h, const char *) {
  (void)h;
  return nullptr;  // por ahora no ofrecemos extensiones de host
}
void CLAP_ABI ClapPlugin::hostRequestRestart(const clap_host_t *h) {
  (void)h;  // TODO: re-activación desde la UI
}
void CLAP_ABI ClapPlugin::hostRequestProcess(const clap_host_t *h) {
  (void)h;  // nuestro motor nunca duerme
}
void CLAP_ABI ClapPlugin::hostRequestCallback(const clap_host_t *h) {
  (void)h;  // TODO: colar en el bucle GTK
}

// ---------------- colas de eventos ----------------

uint32_t CLAP_ABI ClapPlugin::inSize(const clap_input_events_t *q) {
  return (uint32_t)((ClapPlugin *)q->ctx)->evScratch_.size();
}
const clap_event_header_t *CLAP_ABI ClapPlugin::inGet(const clap_input_events_t *q, uint32_t i) {
  ClapPlugin *self = (ClapPlugin *)q->ctx;
  if (i >= self->evScratch_.size()) return nullptr;
  return &self->evScratch_[i].header;
}
bool CLAP_ABI ClapPlugin::outPush(const clap_output_events_t *q, const clap_event_header_t *h) {
  ClapPlugin *self = (ClapPlugin *)q->ctx;
  if (h->type == CLAP_EVENT_PARAM_VALUE || h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ||
      h->type == CLAP_EVENT_PARAM_GESTURE_END) {
    if (h->type == CLAP_EVENT_PARAM_VALUE) {
      auto *v = (const clap_event_param_value_t *)h;
      std::lock_guard<std::mutex> g(self->mtx_);
      self->fromPlugin_.push_back({v->param_id, v->value});
    }
  }
  return true;
}

// ---------------- carga ----------------

bool ClapPlugin::load(const std::string &path, std::string &err) {
  unload();
  lib_ = dlopen(path.c_str(), RTLD_NOW);
  if (!lib_) { const char *e = dlerror();   // UNA sola llamada: la siguiente ya da null
    err = std::string("dlopen: ") + (e ? e : "?"); return false; }

  entry_ = (const clap_plugin_entry_t *)dlsym(lib_, "clap_entry");
  if (!entry_) { err = "símbolo clap_entry no encontrado"; unload(); return false; }
  if (!entry_->init(path.c_str())) { err = "entry->init falló"; unload(); return false; }

  auto factory = (const clap_plugin_factory_t *)entry_->get_factory(CLAP_PLUGIN_FACTORY_ID);
  if (!factory) { err = "sin factory clap.plugin-factory"; unload(); return false; }
  if (factory->get_plugin_count(factory) < 1) { err = "factory sin plugins"; unload(); return false; }

  const clap_plugin_descriptor_t *desc = factory->get_plugin_descriptor(factory, 0);
  if (!desc) { err = "sin descriptor"; unload(); return false; }
  pluginId_ = desc->id;
  name_   = desc->name ? desc->name : "";
  vendor_ = desc->vendor ? desc->vendor : "";

  host_ = clap_host_t{};
  host_.clap_version = CLAP_VERSION;
  host_.host_data = this;
  host_.name = "chirimbolo";
  host_.vendor = "Apolo";
  host_.url = "";
  host_.version = "0.1";
  host_.get_extension = hostGetExtension;
  host_.request_restart = hostRequestRestart;
  host_.request_process = hostRequestProcess;
  host_.request_callback = hostRequestCallback;

  plugin_ = factory->create_plugin(factory, &host_, desc->id);
  if (!plugin_) { err = "create_plugin falló"; unload(); return false; }
  if (!plugin_->init(plugin_)) { err = "plugin->init falló"; unload(); return false; }

  ports_    = (const clap_plugin_audio_ports_t *)plugin_->get_extension(plugin_, CLAP_EXT_AUDIO_PORTS);
  paramsX_  = (const clap_plugin_params_t *)plugin_->get_extension(plugin_, CLAP_EXT_PARAMS);
  stateX_   = (const clap_plugin_state_t *)plugin_->get_extension(plugin_, CLAP_EXT_STATE);
  guiX_     = (const clap_plugin_gui_t *)plugin_->get_extension(plugin_, CLAP_EXT_GUI);
  latencyX_ = (const clap_plugin_latency_t *)plugin_->get_extension(plugin_, CLAP_EXT_LATENCY);

  if (ports_) {
    inPorts_  = ports_->count(plugin_, true);
    outPorts_ = ports_->count(plugin_, false);
  } else {
    inPorts_ = outPorts_ = 1;  // asunción razonable si no anuncia puertos
  }
  // (error pagado 24-nov: channel_count ≠ nº de puertos; el 1073 tiene 1
  //  puerto con 2 canales — si pasamos 1 el plugin procesa solo L y R=0)
  auto fetchCh = [&](bool input, uint32_t cnt) -> uint32_t {
    if (!ports_ || cnt == 0) return 2;
    clap_audio_port_info pi{};
    for (uint32_t i = 0; i < cnt; ++i)
      if (ports_->get(plugin_, i, input, &pi) && (pi.flags & CLAP_AUDIO_PORT_IS_MAIN))
        return pi.channel_count ? pi.channel_count : 1;
    if (ports_->get(plugin_, 0, input, &pi) && pi.channel_count) return pi.channel_count;
    return 2;
  };
  inCh_  = fetchCh(true, inPorts_);
  outCh_ = fetchCh(false, outPorts_);
  if (inCh_ > 8) inCh_ = 8;
  if (outCh_ > 8) outCh_ = 8;
  refreshParams();
  path_ = path;
  return true;
}

void ClapPlugin::unload() {
  guiDestroy();
  deactivate();
  if (plugin_) plugin_->destroy(plugin_);
  if (entry_) entry_->deinit();
  if (lib_) keepLibraryLoaded(lib_);   // SIN dlclose: ver plugin_backend.h
  plugin_ = nullptr;
  entry_ = nullptr;
  ports_ = nullptr; paramsX_ = nullptr; stateX_ = nullptr; guiX_ = nullptr; latencyX_ = nullptr;
  lib_ = nullptr;
  params_.clear();
  pluginId_.clear();
  name_.clear();
  vendor_.clear();
  path_.clear();
  active_ = processing_ = false;
}

std::string ClapPlugin::pluginName() const { return name_; }
std::string ClapPlugin::pluginId() const { return pluginId_; }
std::string ClapPlugin::vendor() const { return vendor_; }

// ---------------- activación / proceso ----------------

bool ClapPlugin::activateAt(double sr, uint32_t minF, uint32_t maxF) {
  if (!plugin_) return false;
  if (active_) { plugin_->stop_processing(plugin_); plugin_->deactivate(plugin_); active_ = processing_ = false; }
  // (clap 1.2: sample rate y tamaños de bloque van en activate; ya no existen
  //  set_sample_rate/set_block_size — cambiar de sr = re-activar)
  if (!plugin_->activate(plugin_, sr, minF, maxF)) return false;
  sampleRate_ = sr; minFrames_ = minF; maxFrames_ = maxF;
  active_ = true;
  refreshParams();
  return true;
}

bool ClapPlugin::start() {
  if (!active_ || processing_ || !plugin_) return false;
  processing_ = plugin_->start_processing(plugin_);
  return processing_;
}
void ClapPlugin::stop() {
  if (processing_ && plugin_) { plugin_->stop_processing(plugin_); processing_ = false; }
}
void ClapPlugin::reset() { if (active_ && plugin_->reset) plugin_->reset(plugin_); }
void ClapPlugin::deactivate() { stop(); if (active_ && plugin_) { plugin_->deactivate(plugin_); active_ = false; } }

uint32_t ClapPlugin::latency() const {
  return (latencyX_ && plugin_) ? (uint32_t)latencyX_->get(plugin_) : 0;
}

void ClapPlugin::process(float *const *inCh, float *const *outCh, uint32_t frames) {
  if (!plugin_ || !active_) return;

  // congelar eventos pendientes para el proceso
  std::vector<ParamEvent> pend;
  {
    std::lock_guard<std::mutex> g(mtx_);
    pend.swap(pending_);
  }
  evScratch_.clear();
  for (auto &pe : pend) {
    clap_event_param_value_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.type = CLAP_EVENT_PARAM_VALUE;
    ev.header.time = 0;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.flags = 0;
    ev.param_id = pe.id;
    ev.cookie = nullptr;
    ev.note_id = -1; ev.port_index = -1; ev.channel = -1; ev.key = -1;
    ev.value = pe.value;
    evScratch_.push_back(ev);
  }

  clap_input_events_t inQ{this, inSize, inGet};
  clap_output_events_t outEvents{};
  outEvents.ctx = this;
  outEvents.try_push = outPush;

  clap_process_t pr{};
  pr.steady_time = 0;
  pr.frames_count = frames;
  pr.audio_inputs = nullptr;
  pr.audio_outputs = nullptr;
  clap_audio_buffer_t inB{}, outB{};
  if (inCh && inPorts_ > 0) {
    inB.channel_count = inCh_;
    inB.data32 = (float **)inCh;
    inB.data64 = nullptr;
    pr.audio_inputs = &inB;
    pr.audio_inputs_count = 1;
  }
  if (outCh && outPorts_ > 0) {
    outB.channel_count = outCh_;
    outB.data32 = (float **)outCh;
    outB.data64 = nullptr;
    pr.audio_outputs = &outB;
    pr.audio_outputs_count = 1;
  }
  pr.in_events = &inQ;
  pr.out_events = &outEvents;
  plugin_->process(plugin_, &pr);
  evScratch_.clear();
}

// ---------------- parámetros ----------------

void ClapPlugin::refreshParams() {
  params_.clear();
  if (!paramsX_ || !plugin_) return;
  uint32_t n = paramsX_->count(plugin_);
  params_.reserve(n);
  for (uint32_t i = 0; i < n; ++i) {
    clap_param_info_t pi{};
    if (!paramsX_->get_info(plugin_, i, &pi)) continue;
    ParamInfo p;
    p.id = pi.id;
    p.name = pi.name;
    if (pi.module[0]) p.name = std::string(pi.module) + "/" + pi.name;
    p.min = pi.min_value;
    p.max = pi.max_value;
    p.def = pi.default_value;
    p.discrete = (pi.flags & CLAP_PARAM_IS_STEPPED) != 0;
    p.automatable = (pi.flags & CLAP_PARAM_IS_READONLY) == 0;
    params_.push_back(std::move(p));
  }
}

// El id que guarda refreshParams() es el clap_id nativo del plugin.
std::string ClapPlugin::nativeParamId(uint32_t index) const {
  if (index >= params_.size()) return {};
  return std::to_string(params_[index].id);
}

double ClapPlugin::getParam(uint32_t id) {
  double v = 0;
  if (paramsX_ && plugin_ && paramsX_->get_value(plugin_, id, &v)) return v;
  return 0;
}

void ClapPlugin::queueParam(uint32_t id, double value) {
  std::lock_guard<std::mutex> g(mtx_);
  pending_.push_back({id, value});
}

std::string ClapPlugin::paramText(uint32_t id, double v) {
  char buf[128] = {0};
  if (paramsX_ && plugin_ && paramsX_->value_to_text(plugin_, id, v, buf, sizeof(buf)))
    return buf;
  char alt[64]; snprintf(alt, sizeof alt, "%.3f", v);
  return alt;
}

std::vector<ParamEvent> ClapPlugin::drainPluginEvents() {
  std::lock_guard<std::mutex> g(mtx_);
  std::vector<ParamEvent> out;
  out.swap(fromPlugin_);
  return out;
}

// ---------------- estado ----------------

namespace {
int64_t CLAP_ABI memWrite(const clap_ostream_t *st, const void *b, uint64_t n) {
  ((std::string *)st->ctx)->append((const char *)b, (size_t)n);
  return (int64_t)n;
}
struct Reader { const std::string *s; size_t off = 0; };
int64_t CLAP_ABI memRead2(const clap_istream_t *st, void *b, uint64_t n) {
  Reader *r = (Reader *)st->ctx;
  size_t avail = r->s->size() - r->off;
  size_t k = n < avail ? n : avail;
  memcpy(b, r->s->data() + r->off, k);
  r->off += k;
  return (int64_t)k;
}
}  // namespace

bool ClapPlugin::saveState(std::string &out) {
  if (!stateX_ || !plugin_) return false;
  out.clear();
  clap_ostream_t ost{&out, memWrite};
  return stateX_->save(plugin_, &ost);
}
bool ClapPlugin::loadState(const std::string &in) {
  if (!stateX_ || !plugin_) return false;
  Reader r{&in, 0};
  clap_istream_t ist{&r, memRead2};
  return stateX_->load(plugin_, &ist);
}

// ---------------- GUI ----------------

bool ClapPlugin::guiSupportsX11(bool floating) const {
  return guiX_ && plugin_ && guiX_->is_api_supported(plugin_, CLAP_WINDOW_API_X11, floating);
}
bool ClapPlugin::guiCreate(bool floating) {
  if (!guiX_ || guiCreated_ || !plugin_) return false;
  // API preferida del plugin, si no, x11
  const char *api = CLAP_WINDOW_API_X11;
  bool fl = floating;
  if (guiX_->get_preferred_api(plugin_, &api, &fl)) {
    if (strcmp(api, CLAP_WINDOW_API_X11) != 0) return false;  // solo sabemos x11
  }
  guiCreated_ = guiX_->create(plugin_, CLAP_WINDOW_API_X11, fl);
  return guiCreated_;
}
bool ClapPlugin::guiAttachX11(uint64_t xid) {
  if (!guiX_ || !guiCreated_) return false;
  clap_window_t w{};
  w.api = CLAP_WINDOW_API_X11;
  w.x11 = (clap_xwnd)xid;
  return guiX_->set_parent(plugin_, &w);
}
bool ClapPlugin::guiGetSize(uint32_t &w, uint32_t &h) const {
  if (!guiX_ || !guiCreated_) return false;
  uint32_t ww = 0, hh = 0;
  if (!guiX_->get_size(plugin_, &ww, &hh) || !ww || !hh) return false;
  w = ww; h = hh;
  return true;
}
bool ClapPlugin::guiShow() { return guiX_ && guiCreated_ && guiX_->show(plugin_); }
bool ClapPlugin::guiHide() { return guiX_ && guiCreated_ && guiX_->hide(plugin_); }
void ClapPlugin::guiDestroy() { if (guiX_ && guiCreated_ && plugin_) { guiX_->destroy(plugin_); guiCreated_ = false; } }

}  // namespace chirimbolo
