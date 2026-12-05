// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// lv2_smoke.cpp — SONDA lilv del sujeto LV2 (m9/fm6).
//
// Antes de escribir el backend (src/host/lv2_plugin.cpp) conviene un bicho menos en el
// camino: esta sonda carga el bundle por su URI file:// y ejercita lo que LV2 hace de otra
// manera que CLAP/VST3 —
//   * el discovery es el MANIFEST (no hay factory que enumerar): si lilv no lo ve, casi
//     siempre es el manifest o la URI del bundle, que tiene que terminar en '/'
//   * los knobs son PUERTOS con rango en el propio manifest y viajan en UNIDADES DESNUDAS
//   * hay puertos de control de SALIDA (el meter de ganancia): en CLAP/VST3 no hay eso
//   * el sr llega en instantiate(); no hay "activate con sr"
//   * connect_port de TODOS los puertos antes de run (lilv no los conecta por ti)
//
// No forma parte de tests/format_parity.sh: es el andamio de fm6.
#include <lilv/lilv.h>
#include <lv2/core/lv2.h>

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, const char *what) {
  printf("  %s %s\n", ok ? "[ok]   " : "[FALLO]", what);
  if (!ok) failures++;
}

double dbRms(const float *b, size_t n) {
  double s = 0.0;
  for (size_t i = 0; i < n; i++) s += (double)b[i] * (double)b[i];
  double r = std::sqrt(s / (n ? (double)n : 1.0));
  return r > 1e-12 ? 20.0 * std::log10(r) : -200.0;
}

}  // namespace

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "build/refcomp.lv2";
  char abs[PATH_MAX];
  if (!realpath(path, abs)) { fprintf(stderr, "no existe el bundle: %s\n", path); return 2; }
  const std::string uri = std::string("file://") + abs + "/";   // el '/' final es obligatorio

  LilvWorld *w = lilv_world_new();
  LilvNode *buri = lilv_new_uri(w, uri.c_str());
  lilv_world_load_bundle(w, buri);
  lilv_node_free(buri);

  const LilvPlugins *ps = lilv_world_get_all_plugins(w);
  const uint32_t nfound = ps ? lilv_plugins_size(ps) : 0;
  printf("== lv2-smoke: %s\n  lilv encontro %u plugin(s)\n", uri.c_str(), nfound);
  if (!nfound) {
    printf("  [FALLO] lilv no vio el bundle (manifest.ttl ausente o URI sin '/' final)\n");
    lilv_world_free(w);
    return 1;
  }
  // lilv 0.28: la coleccion de plugins se recorre con un iterador (no hay get_by_index).
  const LilvPlugin *pl = nullptr;
  for (LilvIter *it = lilv_plugins_begin(ps); !lilv_plugins_is_end(ps, it);
       it = lilv_plugins_next(ps, it)) {
    const LilvPlugin *p = lilv_plugins_get(ps, it);
    printf("  hallado: %s\n", lilv_node_as_string(lilv_plugin_get_uri(p)));
    if (!pl) pl = p;
  }
  if (!pl) { printf("  [FALLO] coleccion vacia pese a lilv_plugins_size>0\n"); lilv_world_free(w); return 1; }
  const LilvNode *pname = lilv_plugin_get_name(pl);
  printf("  uri  : %s\n  nombre: %s\n", lilv_node_as_string(lilv_plugin_get_uri(pl)),
         pname ? lilv_node_as_string(pname) : "(sin doap:name)");

  LilvNode *cAudio = lilv_new_uri(w, LV2_CORE__AudioPort);
  LilvNode *cCtrl  = lilv_new_uri(w, LV2_CORE__ControlPort);
  LilvNode *cIn    = lilv_new_uri(w, LV2_CORE__InputPort);

  const uint32_t np = lilv_plugin_get_num_ports(pl);
  std::vector<float> mn(np, 0.f), mx(np, 0.f), df(np, 0.f);
  lilv_plugin_get_port_ranges_float(pl, mn.data(), mx.data(), df.data());
  printf("  puertos: %u\n", np);
  for (uint32_t i = 0; i < np; i++) {
    const LilvPort *p = lilv_plugin_get_port_by_index(pl, i);
    const bool a = lilv_port_is_a(pl, p, cAudio), c = lilv_port_is_a(pl, p, cCtrl);
    const bool in = lilv_port_is_a(pl, p, cIn);
    printf("   %2u %-10s %-10s min=%8.2f max=%8.2f def=%8.2f\n", i,
           lilv_node_as_string(lilv_port_get_symbol(pl, p)),
           a ? (in ? "audio-in" : "audio-out")
                                          : (c ? (in ? "ctl-in" : "ctl-out") : "?"),
           mn[i], mx[i], df[i]);
  }
  check(np == 11, "11 puertos: 4 audio + 6 knobs + 1 medidor");
  check(np > 6 && mn[6] == 0.2f && mx[6] == 500.0f && df[6] == 20.0f,
        "el manifest trae el rango del knob de ataque en UNIDADES (0.2..500, def 20)");

  LilvInstance *inst = lilv_plugin_instantiate(pl, 48000.0, nullptr);
  check(inst != nullptr, "instantiate() a 48000 Hz");
  if (!inst) { lilv_world_free(w); return 1; }

  const uint32_t BLK = 256, TOTAL = 48000;
  std::vector<float> bufL(TOTAL, 0.f), bufR(TOTAL, 0.f), outL(TOTAL, 0.f), outR(TOTAL, 0.f);
  std::vector<float> ctl(6, 0.f);
  float gain = 0.f;
  std::vector<float *> ptr(np, nullptr);
  for (uint32_t i = 0; i < np; i++) {
    const LilvPort *p = lilv_plugin_get_port_by_index(pl, i);
    const bool a = lilv_port_is_a(pl, p, cAudio), in = lilv_port_is_a(pl, p, cIn);
    if (a) ptr[i] = in ? (i == 0 ? bufL.data() : bufR.data())
                       : (i == 2 ? outL.data() : outR.data());
    else if (i >= 4 && i < 10) ptr[i] = &ctl[i - 4];
    else if (i == 10) ptr[i] = &gain;
    if (ptr[i]) lilv_instance_connect_port(inst, i, ptr[i]);
    if (i >= 4 && i < 10) ctl[i - 4] = df[i];        // defaults del manifest
  }

  // 0,4 s de silencio + 0,6 s de senoide 1 kHz a 0 dBFS (la misma forma de onda que usa la
  // bateria de paridad; aqui solo interesa el estado estacionario del compresor)
  // LV2 procesa SIEMPRE desde la cabecera de los buffers conectados: para un stream largo
  // hay que reconectar los puertos de audio a la ventana de cada bloque (los de control son
  // escalares y se quedan conectados). Esto es justo lo que tendra que hacer el backend.
  auto runOnce = [&](void) {
    std::fill(outL.begin(), outL.end(), 0.f);
    std::fill(outR.begin(), outR.end(), 0.f);
    lilv_instance_activate(inst);
    for (uint32_t off = 0; off < TOTAL; off += BLK) {
      lilv_instance_connect_port(inst, 0, bufL.data() + off);
      lilv_instance_connect_port(inst, 1, bufR.data() + off);
      lilv_instance_connect_port(inst, 2, outL.data() + off);
      lilv_instance_connect_port(inst, 3, outR.data() + off);
      // 48000 no es multiplo de 256: el ultimo bloque es mas corto (pasar BLK escribiria
      // fuera del buffer — y ahi mismo corrompia el heap: SIGSEGV en run del plugin)
      lilv_instance_run(inst, BLK < TOTAL - off ? BLK : TOTAL - off);
    }
    lilv_instance_deactivate(inst);
  };
  for (uint32_t i = 0; i < TOTAL; i++) {
    const double t = (double)i / 48000.0;
    const float v = t < 0.4 ? 0.f : (float)std::sin(2.0 * 3.14159265358979 * 1000.0 * t);
    bufL[i] = v; bufR[i] = v;
  }

  runOnce();
  const size_t tail = 4800;                       // ultimos 100 ms: estado estacionario
  const double withComp = dbRms(outL.data() + (TOTAL - tail), tail);
  bool finite = true;
  for (size_t i = TOTAL - tail; i < TOTAL; i++) if (!std::isfinite(outL[i])) finite = false;
  check(finite, "salida finita (no NaN/Inf: los punteros de los puertos estaban bien)");
  printf("  RMS final con ratio 4 : %6.2f dB   medidor de ganancia: %6.2f dB\n",
         withComp, (double)gain);
  check(std::fabs(withComp + 10.5) < 0.4,
        "RMS -10,5 dB (senoide 0 dBFS con GR de 7,5 dB: umbral -10, ratio 4)");
  check(std::fabs((double)gain + 7.5) < 0.4, "el puerto de control de SALIDA escribe la GR");

  ctl[1] = 1.0f;                                   // ratio 1 = sin compresion
  runOnce();
  const double noComp = dbRms(outL.data() + (TOTAL - tail), tail);
  printf("  RMS final con ratio 1 : %6.2f dB\n", noComp);
  check(std::fabs(noComp + 3.0) < 0.3, "RMS -3,0 dB con ratio 1 (la senoide pasa intacta)");
  check(withComp < noComp - 3.0, "el knob del ratio se nota: baja 7,5 dB la salida");

  lilv_instance_free(inst);
  lilv_node_free(cAudio); lilv_node_free(cCtrl); lilv_node_free(cIn);
  lilv_world_free(w);

  printf("== %s\n", failures ? "LV2 SONDA CON FALLOS" : "LV2 SONDA OK");
  return failures ? 1 : 0;
}
