// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// refcomp — COMPRESOR DE REFERENCIA para validar el estimador de ataque/release.
//
// CLAP mínimo, SIN GUI: lo justo para que el Chirimbolo lo cargue y lo mida.
// ARQUITECTURA (lo que hace que sea un patron, no un compresor cualquiera):
//   1) detector = peak-hold con ataque INSTANTANEO y caida de 5 ms. Sigue la cresta
//      de la senoidal SIN aportar constantes propias (5 ms << cualquier knob), o sea
//      el objetivo de ganancia queda PrACTICAMENTE CONSTANTE.
//   2) celda de ganancia = un polo con tau_A cuando la ganancia BAJA y tau_R cuando
//      SUBE (JAES 2012 ec. 15, pero aplicado a la ganancia, no al nivel).
// Con el objetivo constante, la envolvente de SALIDA es una exponencial exacta con
// tau = el knob => lo que lea el Chirimbolo debe coincidir (+-1 ms, la resolucion de
// la envolvente a 1 kHz).
//   Dos versiones intentadas y descartadas como patron: (a) suavizar la ganancia hacia
//   un objetivo calculado del valor INSTANTANEO — el objetivo oscila con la senoidal,
//   la ganancia promedia y el estacionario sale mal (-3.8 dB leidos en vez de -7.5);
//   (b) suavizar el NIVEL (detector ramificado) — la ganancia es una potencia del
//   nivel (proporcional al ratio), la trayectoria deja de ser exponencial y el tau
//   leido depende del ratio (28 ms leidos con knob 20 y ratio 4). Interesante, pero
//   no sirve de patron: el knob solo se recupera exacto con el diseno de arriba.
//
// Parametros:
//   0 umbral dB (-80..0,   def -10)
//   1 ratio     (1..20,    def 4)
//   2 ataque ms (0.2..500, def 20)
//   3 release ms(1..2000,  def 100)
//   4 dominio del suavizado (0 = ganancia LINEAL, 1 = dB)  -> ver nota abajo
//   5 makeup dB (-24..24,  def 0)
//
// Ojo con el dominio (param 4): suavizar la ganancia en LINEAL hace que la
// envolvente de salida sea una exponencial EXACTA en amplitud, que es lo que
// modela el criterio tau del Chirimbolo. Suavizar en dB (como hacen muchos
// plugins, y los detectores log-domain) da una recta en dB, o sea una
// trayectoria 10^(x/20) que NO es exponencial en lineal: la tau leida cambia
// con la profundidad del escalon. Comparar ambos modos enseña lo que se mide.
//
// Build:  ./tests/refcomp/build.sh   ->  tests/refcomp/build/refcomp.clap
// Medir:  CHIRIMBOLO_MEASURE=dyn ./build/chirimbolo-cli tests/refcomp/build/refcomp.clap \
//             --param 2=20 --param 3=100

#include <clap/entry.h>
#include <clap/id.h>
#include <clap/host.h>
#include <clap/plugin-features.h>
#include <clap/plugin.h>
#include <clap/audio-buffer.h>
#include <clap/events.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/params.h>
#include <clap/factory/plugin-factory.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

enum { P_THRESH = 0, P_RATIO, P_ATTACK, P_RELEASE, P_DOMAIN, P_MAKEUP, P_COUNT };

struct RefComp {
  const clap_host_t *host = nullptr;
  double p[P_COUNT] = {-10.0, 4.0, 20.0, 100.0, 0.0, 0.0};
  double sr = 48000.0;
  double hold = 0.0;     // peak-hold del detector (ataque instantaneo + caida 5 ms)
  double gLin = 1.0;     // ganancia suavizada (lineal) — dominio 0
  double gDb = 0.0;      // ganancia suavizada (dB)     — dominio 1
  bool running = false;

  static constexpr double HOLD_MS = 5.0;   // caida del peak-hold (muy corto: no mide nada)

  // ganancia pedida a partir del NIVEL YA SUAVIZADO (gr = 0 bajo el umbral)
  double gainFromLevel(double xG) const {
    double over = xG - p[P_THRESH];
    if (over < 0.0) over = 0.0;
    double gr = over * (1.0 - 1.0 / p[P_RATIO]);           // gain reduction en dB
    return std::pow(10.0, (-gr + p[P_MAKEUP]) / 20.0);
  }
  // coeficiente del polo de 1er orden: 1 - exp(-1/(tau*fs)) (JAES 2012 ec. 7)
  double pole(double tauMs) const {
    if (tauMs <= 0.0) return 1.0;                          // tau=0 -> salto instantaneo
    return 1.0 - std::exp(-1.0 / (tauMs * 1e-3 * sr));
  }
  double droop() const { return std::exp(-1.0 / (HOLD_MS * 1e-3 * sr)); }
};

// ---------------------------------------------------------------- audio
clap_process_status process(const clap_plugin_t *pl, const clap_process_t *pr) {
  RefComp *m = static_cast<RefComp *>(pl->plugin_data);
  // 0) digerir los eventos de parametro que el host haya encolado (sin esto los knobs
  //    del host nunca llegan: get_value mostraria el default)
  if (pr->in_events) {
    const uint32_t n = pr->in_events->size(pr->in_events);
    for (uint32_t i = 0; i < n; ++i) {
      const clap_event_header_t *h = pr->in_events->get(pr->in_events, i);
      if (h && h->type == CLAP_EVENT_PARAM_VALUE) {
        const clap_event_param_value_t *pv = (const clap_event_param_value_t *)h;
        if (pv->param_id < P_COUNT) m->p[pv->param_id] = pv->value;
      }
    }
  }
  const uint32_t nch = pr->audio_inputs[0].channel_count < 2 ? 1u : 2u;
  const uint32_t nco = pr->audio_outputs[0].channel_count < 2 ? 1u : 2u;
  for (uint32_t f = 0; f < pr->frames_count; ++f) {
    double peak = 0.0;
    for (uint32_t c = 0; c < nch; ++c) {
      double s = std::fabs(pr->audio_inputs[0].data32[c][f]);
      if (s > peak) peak = s;
    }
    // 1) peak-hold instantaneo con caida de 5 ms -> objetivo de ganancia constante
    m->hold = std::max(peak, m->hold * m->droop());
    const double xG = m->hold > 1e-9 ? 20.0 * std::log10(m->hold) : -200.0;
    const double gT = m->gainFromLevel(xG);           // objetivo (lineal)
    const double gTd = 20.0 * std::log10(gT > 1e-12 ? gT : 1e-12);

    // 2) celda de ganancia: un polo, tau_A si la ganancia BAJA, tau_R si SUBE
    double gLin;
    if (m->p[P_DOMAIN] < 0.5) {
      const double k = m->pole(gT < m->gLin ? m->p[P_ATTACK] : m->p[P_RELEASE]);
      m->gLin += (gT - m->gLin) * k;                   // polo en amplitud (lineal)
      gLin = m->gLin;
    } else {
      const double k = m->pole(gTd < m->gDb ? m->p[P_ATTACK] : m->p[P_RELEASE]);
      m->gDb += (gTd - m->gDb) * k;                    // polo en dB -> recta en dB
      gLin = std::pow(10.0, m->gDb / 20.0);
    }
    for (uint32_t c = 0; c < nco; ++c) {
      double s = c < nch ? pr->audio_inputs[0].data32[c][f] : 0.0;
      pr->audio_outputs[0].data32[c][f] = (float)(s * gLin);
    }
  }
  return CLAP_PROCESS_CONTINUE;
}

bool activate(const clap_plugin_t *pl, double sr, uint32_t, uint32_t) {
  RefComp *m = static_cast<RefComp *>(pl->plugin_data);
  m->sr = sr > 0 ? sr : 48000.0;
  m->hold = 0.0; m->gLin = 1.0; m->gDb = 0.0;
  return true;
}
void deactivate(const clap_plugin_t *) {}
bool startProc(const clap_plugin_t *pl) { ((RefComp *)pl->plugin_data)->running = true; return true; }
void stopProc(const clap_plugin_t *pl) { ((RefComp *)pl->plugin_data)->running = false; }
void reset(const clap_plugin_t *pl) {
  RefComp *m = static_cast<RefComp *>(pl->plugin_data);
  m->hold = 0.0; m->gLin = 1.0; m->gDb = 0.0;
}

// ---------------------------------------------------------------- audio-ports
uint32_t apCount(const clap_plugin_t *, bool) { return 1; }
bool apGet(const clap_plugin_t *, uint32_t index, bool, clap_audio_port_info_t *info) {
  if (index != 0 || !info) return false;
  memset(info, 0, sizeof *info);
  info->id = 0;
  snprintf(info->name, sizeof info->name, "Stereo");
  info->flags = CLAP_AUDIO_PORT_IS_MAIN;
  info->channel_count = 2;
  info->in_place_pair = CLAP_INVALID_ID;
  return true;
}
const clap_plugin_audio_ports_t AUDIO_PORTS = {apCount, apGet};

// ---------------------------------------------------------------- params
const char *pNames[P_COUNT] = {"umbral", "ratio", "ataque ms", "release ms",
                                "dominio (0=lineal,1=dB)", "makeup dB"};
double pMin[P_COUNT] = {-80, 1, 0.2, 1, 0, -24};
double pMax[P_COUNT] = {0, 20, 500, 2000, 1, 24};
double pDef[P_COUNT] = {-10, 4, 20, 100, 0, 0};

uint32_t prCount(const clap_plugin_t *) { return P_COUNT; }
bool prGetInfo(const clap_plugin_t *, uint32_t i, clap_param_info_t *out) {
  if (i >= P_COUNT || !out) return false;
  memset(out, 0, sizeof *out);
  out->id = i;
  out->flags = CLAP_PARAM_IS_AUTOMATABLE;
  out->cookie = reinterpret_cast<void *>(static_cast<uintptr_t>(i));
  snprintf(out->name, sizeof out->name, "%s", pNames[i]);
  out->min_value = pMin[i];
  out->max_value = pMax[i];
  out->default_value = pDef[i];
  return true;
}
bool prGet(const clap_plugin_t *pl, clap_id id, double *v) {
  if (id >= P_COUNT || !v) return false;
  *v = ((RefComp *)pl->plugin_data)->p[id];
  return true;
}
bool prText(const clap_plugin_t *, clap_id id, double v, char *buf, uint32_t cap) {
  if (id >= P_COUNT) return false;
  snprintf(buf, cap, "%.2f", v);
  return true;
}
bool prFromText(const clap_plugin_t *, clap_id id, const char *t, double *v) {
  if (id >= P_COUNT || !t || !v) return false;
  *v = atof(t);
  return true;
}
// clap.params en CLAP 1.2: count, get_info, get_value, value_to_text,
// text_to_value, flush(in,out). (No hay get_mod_distance en esta version.)
void prFlush(const clap_plugin_t *, const clap_input_events_t *, const clap_output_events_t *) {}
const clap_plugin_params_t PARAMS = {prCount, prGetInfo, prGet, prText, prFromText, prFlush};

// ---------------------------------------------------------------- plugin
const char *FEATURES[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
                          CLAP_PLUGIN_FEATURE_COMPRESSOR,
                          CLAP_PLUGIN_FEATURE_STEREO, nullptr};
const clap_plugin_descriptor_t DESC = {
    CLAP_VERSION, "com.dml.refcomp", "DML refcomp", "DML", "", "", "", "0.1",
    "Compresor de referencia (1 polo, tau exacta) para validar el estimador",
    FEATURES,
};

bool init(const clap_plugin_t *) { return true; }
void destroy(const clap_plugin_t *pl) { delete static_cast<RefComp *>(pl->plugin_data); }
const void *getExt(const clap_plugin_t *, const char *id) {
  if (!strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &AUDIO_PORTS;
  if (!strcmp(id, CLAP_EXT_PARAMS)) return &PARAMS;
  return nullptr;
}
const clap_plugin_t PLUGIN = {
    &DESC, nullptr, init, destroy, activate, deactivate, startProc, stopProc,
    reset, process, getExt, nullptr,
};

// ---------------------------------------------------------------- factory/entry
uint32_t fCount(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *fDesc(const clap_plugin_factory_t *, uint32_t i) {
  return i == 0 ? &DESC : nullptr;
}
const clap_plugin_t *fCreate(const clap_plugin_factory_t *, const clap_host_t *host,
                             const char *id) {
  if (strcmp(id, DESC.id) != 0) return nullptr;
  RefComp *m = new RefComp();
  m->host = host;
  for (int i = 0; i < P_COUNT; ++i) m->p[i] = pDef[i];
  clap_plugin_t *pl = new clap_plugin_t(PLUGIN);
  pl->plugin_data = m;
  return pl;
}
const clap_plugin_factory_t FACTORY = {fCount, fDesc, fCreate};

bool eInit(const char *) { return true; }
void eDeinit() {}
const void *eFactory(const char *id) {
  return !strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &FACTORY : nullptr;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION, eInit, eDeinit, eFactory,
};
