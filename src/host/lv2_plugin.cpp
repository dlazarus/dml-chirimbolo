// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// Backend LV2 sobre lilv (m9/fm6). Ver la cabecera para el mapa de diferencias con
// CLAP/VST2/VST3. Todo lo aqui esta cotejado con /usr/include/lilv-0/lilv/lilv.h y
// /usr/include/lv2/core/lv2.h (lv2 1.18.10, lilv 0.28.0), no de memoria.
#include "host/lv2_plugin.h"
#include "host/plugin_backend.h"

#include <lilv/lilv.h>
#include <lv2/core/lv2.h>
#include <lv2/ui/ui.h>

#include <X11/Xlib.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace chirimbolo {
namespace {

std::string nodStr(const LilvNode *n) {
  const char *s = n ? lilv_node_as_string(n) : nullptr;
  return s ? std::string(s) : std::string();
}

// lilv 0.28: las colecciones de plugins se recorren con iterador (no hay get_by_index)
const LilvPlugin *firstPlugin(LilvWorld *w, const std::string &wantBundle) {
  const LilvPlugins *ps = lilv_world_get_all_plugins(w);
  if (!ps) return nullptr;
  const LilvPlugin *first = nullptr;
  const std::string want = wantBundle.empty() ? std::string()
                       : (wantBundle.back() == '/' ? wantBundle : wantBundle + "/");
  for (LilvIter *it = lilv_plugins_begin(ps); !lilv_plugins_is_end(ps, it);
       it = lilv_plugins_next(ps, it)) {
    const LilvPlugin *p = lilv_plugins_get(ps, it);
    if (!first) first = p;
    std::string b = nodStr(lilv_plugin_get_bundle_uri(p));
    if (!b.empty() && b.back() != '/') b += '/';
    if (!want.empty() && b == want) return p;      // el del bundle que pedimos
  }
  return first;
}

}  // namespace

// ---------------------------------------------------------------------------
// carga
// ---------------------------------------------------------------------------
bool Lv2Plugin::load(const std::string &path, std::string &err) {
  // Aceptamos la carpeta del bundle, con o sin '/', o su manifest.ttl.
  std::string p = path;
  if (p.size() > 13 && p.compare(p.size() - 13, 13, "/manifest.ttl") == 0)
    p = p.substr(0, p.size() - 13);
  while (p.size() > 1 && p.back() == '/') p.pop_back();

  char abs[PATH_MAX];
  if (!realpath(p.c_str(), abs)) { err = "LV2: no existe el bundle: " + p; return false; }
  struct stat st{};
  if (stat(abs, &st) != 0 || !S_ISDIR(st.st_mode)) {
    err = "LV2: hay que dar la CARPETA del bundle (*.lv2), no el .so: " + std::string(abs);
    return false;
  }
  path_ = abs;
  uri_  = "file://" + path_ + "/";        // el '/' final es OBLIGATORIO para lilv

  world_ = lilv_world_new();
  LilvNode *b = lilv_new_uri(world_, uri_.c_str());
  lilv_world_load_bundle(world_, b);
  lilv_node_free(b);

  pl_ = firstPlugin(world_, uri_);
  if (!pl_) {
    err = "lilv no encontro ningun plugin en " + uri_ +
          " — sin manifest.ttl no hay discovery (en LV2 el manifest ES la factory)";
    lilv_world_free(world_);            // aqui aun no hay instancia: se puede descargar
    world_ = nullptr;
    return false;
  }

  cAudio_ = lilv_new_uri(world_, LV2_CORE__AudioPort);
  cCtrl_  = lilv_new_uri(world_, LV2_CORE__ControlPort);
  cIn_    = lilv_new_uri(world_, LV2_CORE__InputPort);
  cOut_   = lilv_new_uri(world_, LV2_CORE__OutputPort);

  nPorts_ = lilv_plugin_get_num_ports(pl_);
  mn_.assign(nPorts_, NAN); mx_.assign(nPorts_, NAN); df_.assign(nPorts_, NAN);
  // Un solo golpe para todos los puertos: los rangos los declara el manifest.
  lilv_plugin_get_port_ranges_float(pl_, mn_.data(), mx_.data(), df_.data());

  sym_.assign(nPorts_, std::string());
  audioIn_.clear(); audioOut_.clear(); ctlIn_.clear(); ctlOut_.clear();
  for (uint32_t i = 0; i < nPorts_; ++i) {
    const LilvPort *pp = lilv_plugin_get_port_by_index(pl_, i);
    const bool audio = lilv_port_is_a(pl_, pp, cAudio_);
    const bool ctrl  = lilv_port_is_a(pl_, pp, cCtrl_);
    const bool in    = lilv_port_is_a(pl_, pp, cIn_);
    if (audio) (in ? audioIn_ : audioOut_).push_back(i);
    else if (ctrl) (in ? ctlIn_ : ctlOut_).push_back(i);
    sym_[i] = nodStr(lilv_port_get_symbol(pl_, pp));
  }

  const LilvNode *nm = lilv_plugin_get_name(pl_);
  name_ = nodStr(nm);
  if (name_.empty()) name_ = uri_;
  vendor_ = nodStr(lilv_plugin_get_author_name(pl_));

  latency_ = 0;
  if (lilv_plugin_has_latency(pl_)) {
    LilvNode *prop = lilv_new_uri(world_, LV2_CORE__latency);
    LilvNodes *vals = lilv_plugin_get_value(pl_, prop);
    if (vals && lilv_nodes_size(vals) > 0)
      latency_ = (uint32_t)std::max(0, (int)lilv_node_as_int(lilv_nodes_get(vals, 0)));
    lilv_nodes_free(vals);
    lilv_node_free(prop);
  }

  ctl_.assign(ctlIn_.size(), 0.f);
  meter_.assign(ctlOut_.size(), 0.f);
  portPtr_.assign(nPorts_, nullptr);
  refreshParams();

  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[lv2] %s uri=%s puertos=%u (audio %u/%u, ctl %u/%u) params=%zu lat=%u\n",
            name_.c_str(), uri_.c_str(), nPorts_, (unsigned)audioIn_.size(),
            (unsigned)audioOut_.size(), (unsigned)ctlIn_.size(), (unsigned)ctlOut_.size(),
            params_.size(), latency_);
  return true;
}

void Lv2Plugin::refreshParams() {
  params_.clear();
  for (size_t k = 0; k < ctlIn_.size(); ++k) {
    const uint32_t i = ctlIn_[k];
    const LilvPort *pp = lilv_plugin_get_port_by_index(pl_, i);
    ParamInfo pi;
    pi.id = (uint32_t)k;
    const std::string nm = nodStr(lilv_port_get_name(pl_, pp));
    pi.name = !nm.empty() ? nm
              : (!sym_[i].empty() ? sym_[i] : ("puerto " + std::to_string(i)));
    // LV2 no trae texto de unidad; las unidades vienen como properties (pg:unit), que
    // por ahora no interpretamos: el numero ya esta en la unidad natural del manifest.
    pi.unit.clear();
    pi.min = std::isfinite(mn_[i]) ? (double)mn_[i] : 0.0;
    pi.max = std::isfinite(mx_[i]) ? (double)mx_[i] : 1.0;
    if (pi.max <= pi.min) pi.max = pi.min + 1.0;
    pi.def = std::isfinite(df_[i]) ? (double)df_[i] : pi.min;
    if (pi.def < pi.min || pi.def > pi.max) pi.def = pi.min;
    pi.discrete = false;
    pi.automatable = true;
    params_.push_back(pi);
    if (k < ctl_.size()) ctl_[k] = (float)pi.def;
  }
}

const char *Lv2Plugin::portSymbol(uint32_t portIndex) const {
  return portIndex < sym_.size() ? sym_[portIndex].c_str() : "";
}

std::string Lv2Plugin::nativeParamId(uint32_t index) const {
  if (index >= ctlIn_.size()) return {};
  const std::string &s = sym_[ctlIn_[index]];
  return s.empty() ? std::to_string(index) : s;
}

// ---------------------------------------------------------------------------
// activacion / proceso
// ---------------------------------------------------------------------------
bool Lv2Plugin::instantiateAt(double sr, std::string &err) {
  if (inst_) { lilv_instance_deactivate(inst_); lilv_instance_free(inst_); inst_ = nullptr; }
  active_ = false;
  inst_ = lilv_plugin_instantiate(pl_, sr, nullptr);   // lilv aporta URID/map/options
  if (!inst_) {
    err = "LV2: instantiate() fallo a " + std::to_string((int)sr) +
          " Hz (¿requiredFeature que este host no ofrece?)";
    return false;
  }
  sampleRate_ = sr;
  connectAllPorts();
  return true;
}

bool Lv2Plugin::activateAt(double sr, uint32_t minF, uint32_t maxF) {
  if (!pl_) return false;
  std::string err;
  // El sr se fija en instantiate(): cambiarlo obliga a reinstanciar.
  if (!inst_ || std::fabs(sr - sampleRate_) > 1.0)
    if (!instantiateAt(sr, err)) { fprintf(stderr, "[lv2] %s\n", err.c_str()); return false; }

  minFrames_ = minF;
  maxFrames_ = std::max(minF, maxF);
  const uint32_t nIn = std::max<uint32_t>(1, audioInputs());
  const uint32_t nOut = std::max<uint32_t>(1, audioOutputs());
  inMem_.assign((size_t)nIn * maxFrames_, 0.f);
  outMem_.assign((size_t)nOut * maxFrames_, 0.f);
  connectAllPorts();
  if (!active_) { lilv_instance_activate(inst_); active_ = true; }
  return true;
}

// Conecta TODOS los puertos que tenemos localizados: los de control a sus floats (el
// plugin lee/knobs y, si es de salida, escribe su medidor), y los de audio a nuestros
// buffers estables. run() trabaja siempre desde la cabecera de lo conectado.
void Lv2Plugin::connectAllPorts() {
  if (!inst_) return;
  std::fill(portPtr_.begin(), portPtr_.end(), nullptr);
  const uint32_t maxF = maxFrames_;
  for (size_t k = 0; k < audioIn_.size(); ++k)
    if (!inMem_.empty() && maxF) { portPtr_[audioIn_[k]] = inMem_.data() + k * maxF; }
  for (size_t k = 0; k < audioOut_.size(); ++k)
    if (!outMem_.empty() && maxF) { portPtr_[audioOut_[k]] = outMem_.data() + k * maxF; }
  for (size_t k = 0; k < ctlIn_.size(); ++k)  portPtr_[ctlIn_[k]]  = &ctl_[k];
  for (size_t k = 0; k < ctlOut_.size(); ++k) portPtr_[ctlOut_[k]] = &meter_[k];
  for (uint32_t i = 0; i < nPorts_; ++i)
    if (portPtr_[i]) lilv_instance_connect_port(inst_, i, portPtr_[i]);
  // Los puertos que no son audio ni control (atom, midi, event...) se QUEDAN SIN
  // conectar: conectarles basura es peor (el plugin esperaria una estructura).
  // Un plugin que los necesite para sonar no medira aqui — lo dira la prueba.
}

bool Lv2Plugin::start() { return inst_ != nullptr; }
void Lv2Plugin::stop() {}

// "reset" en el sentido del motor: estado interno del plugin, NO los knobs. Ojo con esto,
// que lo pagamos en la paridad: si aqui se vuelven los valores por defecto a los puertos,
// el knob que el host acaba de encolar se borra y la medida sale con los defaults (el
// dyn40 de la paridad leia 21/103 en vez de 41/203). El activate() de LV2 tampoco debe
// pisar los puertos que el host ya conecto con sus valores.
void Lv2Plugin::reset() {
  if (inst_ && active_) { lilv_instance_deactivate(inst_); lilv_instance_activate(inst_); }
}

void Lv2Plugin::deactivate() {
  if (inst_ && active_) lilv_instance_deactivate(inst_);
  active_ = false;
}

void Lv2Plugin::process(float *const *inCh, float *const *outCh, uint32_t frames) {
  if (!inst_ || frames == 0) return;
  if (frames > maxFrames_) frames = maxFrames_;   // cota: se escribe desde la cabecera
  const uint32_t nIn = audioInputs(), nOut = audioOutputs();
  for (uint32_t c = 0; c < nIn; ++c) {
    float *d = inMem_.data() + (size_t)c * maxFrames_;
    if (c < 2 && inCh && inCh[c]) std::copy(inCh[c], inCh[c] + frames, d);
    else                          std::fill(d, d + frames, 0.f);   // canal extra: silencio
  }
  lilv_instance_run(inst_, frames);
  for (uint32_t c = 0; c < nOut; ++c) {
    const float *s = outMem_.data() + (size_t)c * maxFrames_;
    if (c < 2 && outCh && outCh[c]) std::copy(s, s + frames, outCh[c]);
  }
}

// ---------------------------------------------------------------------------
// parametros — LV2 habla en UNIDADES DESNUDAS (las del manifest), no normalizado
// ---------------------------------------------------------------------------
double Lv2Plugin::getParam(uint32_t id) {
  return id < ctl_.size() ? (double)ctl_[id] : 0.0;
}

void Lv2Plugin::queueParam(uint32_t id, double value) {
  if (id >= ctl_.size() || id >= params_.size()) return;
  const ParamInfo &pi = params_[id];
  if (value < pi.min) value = pi.min;
  if (value > pi.max) value = pi.max;
  ctl_[id] = (float)value;      // el puerto conectado es ESTE float: no hay copia por bloque
}

// El UI nos avisa con write_function: float DESNUDO (unidades del manifest) al puerto
// `port_index` DEL PLUGIN. Lo verificamos contra los rangos del manifest y lo dejamos en el
// float conectado (ctl_[k]) — el mismo camino que queueParam. Ademas lo publicamos como
// evento del plugin (drainPluginEvents), como hacen los otros backends.
void Lv2Plugin::uiWriteTramp(void *controller, uint32_t port_index,
                             uint32_t buffer_size, uint32_t port_protocol, const void *buffer) {
  auto *self = static_cast<Lv2Plugin *>(controller);
  if (!self || !buffer || buffer_size < sizeof(float) || port_protocol != 0) return;
  float v = *static_cast<const float *>(buffer);
  for (size_t k = 0; k < self->ctlIn_.size(); ++k) {
    if (self->ctlIn_[k] != port_index) continue;
    float lo = self->mn_[port_index], hi = self->mx_[port_index];
    if (std::isfinite(lo) && v < lo) v = lo;
    if (std::isfinite(hi) && v > hi) v = hi;
    self->ctl_[k] = v;
    if (k < self->params_.size()) self->fromPlugin_.push_back({(uint32_t)k, (double)v});
    return;
  }
}

int Lv2Plugin::uiResizeTramp(void *handle, int w, int h) {
  auto *self = static_cast<Lv2Plugin *>(handle);
  if (!self || w <= 0 || h <= 0) return 1;
  self->uiReqW_ = (uint32_t)w; self->uiReqH_ = (uint32_t)h;
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[lv2] ui_resize %dx%d\n", w, h);
  return 0;
}

unsigned Lv2Plugin::uiSupportedFunc(const char * /*container*/, const char *ui_type) {
  // solo admitimos X11UI; 2 = incrustacion nativa (calidad que devuelve lilv_ui_is_supported)
  return (ui_type && !std::strcmp(ui_type, LV2_UI__X11UI)) ? 2u : 0u;
}

std::vector<ParamEvent> Lv2Plugin::drainPluginEvents() {
  std::vector<ParamEvent> out; out.swap(fromPlugin_); return out;
}

// ---------------------------------------------------------------------------
// GUI (fm7)
// ---------------------------------------------------------------------------
bool Lv2Plugin::guiSupportsX11(bool) const {
  if (!pl_ || !world_) return false;
  LilvUIs *uis = lilv_plugin_get_uis(pl_);
  LilvNode *container = lilv_new_uri(world_, LV2_UI__X11UI);
  bool ok = false;
  // lilv 0.28: las colecciones se recorren con iterador (la misma trampa de fm6 con
  // lilv_plugins_*: no hay get_by_index, lilv_uis_get pide LilvIter*, no un indice)
  for (LilvIter *it = lilv_uis_begin(uis); !ok && !lilv_uis_is_end(uis, it);
       it = lilv_uis_next(uis, it))
    ok = lilv_ui_is_supported(lilv_uis_get(uis, it), &uiSupportedFunc, container, nullptr) != 0;
  lilv_node_free(container);
  lilv_uis_free(uis);
  return ok;
}

bool Lv2Plugin::guiCreate(bool) {
  if (!pl_ || !world_) return false;
  if (uiDesc_) return true;                    // ya creado
  LilvUIs *uis = lilv_plugin_get_uis(pl_);
  LilvNode *container = lilv_new_uri(world_, LV2_UI__X11UI);
  std::string bpath;
  for (LilvIter *it = lilv_uis_begin(uis); !lilv_uis_is_end(uis, it); it = lilv_uis_next(uis, it)) {
    const LilvUI *ui = lilv_uis_get(uis, it);
    if (!lilv_ui_is_supported(ui, &uiSupportedFunc, container, nullptr)) continue;
    // OJO: copiar URI y binario ANTES de lilv_uis_free — la coleccion es DUEÑA de los
    // LilvUI y los libera (segfault en lilv_node_as_string pagado 06-dic con gdb).
    uiUri_ = nodStr(lilv_ui_get_uri(ui));
    const char *buri = lilv_node_as_uri(lilv_ui_get_binary_uri(ui));
    bpath = buri ? buri : "";
    if (bpath.rfind("file://", 0) == 0) bpath = bpath.substr(7);  // sin URL-decode: bundles sin espacios
    break;
  }
  lilv_node_free(container);
  lilv_uis_free(uis);
  if (bpath.empty()) return false;

  uiLib_ = dlopen(bpath.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!uiLib_) {
    if (getenv("CHIRIMBOLO_DEBUG")) fprintf(stderr, "[lv2] ui dlopen %s: %s\n", bpath.c_str(), dlerror());
    return false;
  }
  keepLibraryLoaded(uiLib_);                   // como el .so del plugin: nunca se descarga
  auto fn = (LV2UI_DescriptorFunction)dlsym(uiLib_, "lv2ui_descriptor");
  if (!fn) return false;
  uiDesc_ = fn(0);
  if (!uiDesc_ || !uiDesc_->instantiate) { uiDesc_ = nullptr; return false; }
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[lv2] UI %s <- %s\n", uiUri_.c_str(), bpath.c_str());
  return true;
}

bool Lv2Plugin::guiAttachX11(uint64_t xid) {
  if (!uiDesc_ || uiInst_) return false;
  uiParent_ = xid;
  // ui:parent: para ui:X11UI la data del feature es el Window EN SI (ui.meta.ttl: "for a
  // ui:X11UI, the parent should be a Window"; el LV2UI_Widget no es puntero sino el ID).
  LV2_Feature parentF{LV2_UI__parent, (void *)(uintptr_t)xid};
  LV2UI_Resize resize{};
  resize.handle = this;
  resize.ui_resize = &uiResizeTramp;
  LV2_Feature resizeF{LV2_UI__resize, &resize};
  const LV2_Feature *feats[3] = {&parentF, &resizeF, nullptr};

  LV2UI_Widget widget = nullptr;
  std::string bundle = path_ + "/";
  uiInst_ = uiDesc_->instantiate(uiDesc_, uri_.c_str(), bundle.c_str(),
                                 &uiWriteTramp, this, &widget, feats);
  if (!uiInst_) {
    if (getenv("CHIRIMBOLO_DEBUG")) fprintf(stderr, "[lv2] ui instantiate fallo\n");
    return false;
  }
  uiWidget_ = (uint64_t)(uintptr_t)widget;     // X11: el widget ES el Window
  if (uiDesc_->extension_data)
    uiIdle_ = static_cast<const LV2UI_Idle_Interface *>(uiDesc_->extension_data(LV2_UI__idleInterface));
  if (uiWidget_) {
    Display *d = XOpenDisplay(nullptr);
    if (d) { XMapWindow(d, (Window)uiWidget_); XSync(d, False); XCloseDisplay(d); }
  }
  uiLastSent_.assign(ctlIn_.size(), NAN);      // NAN != cualquier float: la 1a pasada lo envia todo
  return true;
}

bool Lv2Plugin::guiGetSize(uint32_t &w, uint32_t &h) const {
  if (uiReqW_ && uiReqH_) { w = uiReqW_; h = uiReqH_; return true; }
  if (uiWidget_) {                             // si la UI no pidio, miramos su ventana
    Display *d = XOpenDisplay(nullptr);
    if (d) {
      XWindowAttributes wa{};
      bool ok = XGetWindowAttributes(d, (Window)uiWidget_, &wa) != 0 && wa.width > 0 && wa.height > 0;
      if (ok) { w = (uint32_t)wa.width; h = (uint32_t)wa.height; }
      XCloseDisplay(d);
      if (ok) return true;
    }
  }
  return false;
}

bool Lv2Plugin::guiShow() {
  if (!uiWidget_) return false;
  Display *d = XOpenDisplay(nullptr);
  if (!d) return false;
  XMapWindow(d, (Window)uiWidget_); XSync(d, False); XCloseDisplay(d);
  return true;
}

bool Lv2Plugin::guiHide() {
  if (!uiWidget_) return false;
  Display *d = XOpenDisplay(nullptr);
  if (!d) return false;
  XUnmapWindow(d, (Window)uiWidget_); XSync(d, False); XCloseDisplay(d);
  return true;
}

void Lv2Plugin::guiDestroy() {
  if (uiInst_ && uiDesc_ && uiDesc_->cleanup) uiDesc_->cleanup(uiInst_);
  uiInst_ = nullptr;
  uiWidget_ = 0; uiIdle_ = nullptr;
  uiReqW_ = uiReqH_ = 0; uiParent_ = 0;
  // el .so del UI NO se dlclose: keepLibraryLoaded ya lo guardo en guiCreate
}

void Lv2Plugin::guiIdle() {
  if (!uiInst_) return;
  if (uiIdle_ && uiIdle_->idle) uiIdle_->idle(uiInst_);   // la UI bombea sus eventos X aqui
  if (!uiDesc_ || !uiDesc_->port_event) return;
  for (size_t k = 0; k < ctlIn_.size(); ++k) {            // plugin -> UI: floats que cambian
    const float v = ctl_[k];
    if (uiLastSent_[k] != v) {
      uiLastSent_[k] = v;
      uiDesc_->port_event(uiInst_, ctlIn_[k], sizeof(float), 0, &v);
    }
  }
}

std::string Lv2Plugin::paramText(uint32_t id, double v) {
  if (id >= params_.size()) return std::to_string(v);
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.3f%s", v,
                params_[id].unit.empty() ? "" : (" " + params_[id].unit).c_str());
  return buf;
}

// ---------------------------------------------------------------------------
void Lv2Plugin::unload() {
  // la UI PRIMERO: su cleanup puede tocar puertos (write_function); despues ya no
  guiDestroy();
  if (inst_) {
    if (active_) lilv_instance_deactivate(inst_);
    lilv_instance_free(inst_);
    inst_ = nullptr;
  }
  active_ = false;
  // El MUNDO NO se libera: lilv_world_free() cierra (dlclose) las librerias que abrio al
  // instanciar, y es exactamente el crash que ya pagamos en fm2 con el dlclose propio
  // (plugin con hebras -> SIGSEGV al expulsarlo). Se fuga el mundo y el mapa vive hasta
  // que muera el proceso, igual que hacen keepLibraryLoaded() y los host reales.
  if (world_) keepLibraryLoaded((void *)world_);   // la misma via que los backends .so
  world_ = nullptr;
  pl_ = nullptr;
  cAudio_ = cCtrl_ = cIn_ = cOut_ = nullptr;
  nPorts_ = 0;
  audioIn_.clear(); audioOut_.clear(); ctlIn_.clear(); ctlOut_.clear();
  mn_.clear(); mx_.clear(); df_.clear(); sym_.clear();
  ctl_.clear(); meter_.clear(); params_.clear();
  inMem_.clear(); outMem_.clear(); portPtr_.clear();
  fromPlugin_.clear(); uiLastSent_.clear(); uiUri_.clear();
  uiDesc_ = nullptr;   // el .so del UI queda mapeado a proposito (keepLibraryLoaded)
  path_.clear(); uri_.clear(); name_.clear(); vendor_.clear();
  maxFrames_ = minFrames_ = latency_ = 0;
}

}  // namespace chirimbolo
