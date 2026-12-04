// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — verificación CLI del host (m2) + medidas headless
//   chirimbolo-cli <plugin> [--sr 48000] [--param indice=valor]
// El backend se elige por extensión: .clap → CLAP, .vst3 (directorio) → VST3,
// .so/.vst → VST2. --param va SIEMPRE por INDICE de la tabla que imprime el CLI;
// esa tabla muestra además el id NATIVO del plugin (clap_id / ParamID VST3) para
// que sepas qué knob estás tocando de verdad (m9/fm2).
#include "../host/plugin_backend.h"
#include "../host/clap_host.h"
#include "../dsp/measurement.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace chirimbolo;

int main(int argc, char **argv) {
  const char *path = nullptr;
  double sr = 48000.0;
  std::vector<std::pair<uint32_t, double>> pset;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--sr") && i + 1 < argc) sr = atof(argv[++i]);
    else if (!strcmp(argv[i], "--param") && i + 1 < argc) {
      uint32_t id = 0; double v = 0;
      if (sscanf(argv[++i], "%u=%lf", &id, &v) == 2) pset.push_back({id, v});
    } else path = argv[i];
  }
  if (!path) { fprintf(stderr, "uso: chirimbolo-cli <plugin.clap> [--sr 48000]\n"); return 2; }

  std::string err;
  auto backend = makeBackend(path, err);
  if (!backend) { fprintf(stderr, "ERROR backend: %s\n", err.c_str()); return 1; }
  PluginBackend &p = *backend;
  if (!p.load(path, err)) { fprintf(stderr, "ERROR carga: %s\n", err.c_str()); return 1; }

  printf("== chirimbolo-cli: host %s ==\n", p.backendName());
  printf("plugin   : %s\n", p.pluginName().c_str());
  printf("id       : %s\n", p.pluginId().c_str());
  printf("vendor   : %s\n", p.vendor().c_str());
  printf("puertos  : %u in / %u out\n", p.audioInputs(), p.audioOutputs());
  printf("gui x11  : %s\n", p.guiSupportsX11(false) ? "sí (embebible)" : "no");

  if (!p.activateAt(sr, 16, 2048)) { fprintf(stderr, "ERROR activateAt(%g)\n", sr); return 1; }
  printf("sr=%.0f lat=%u\n", p.sampleRate(), p.latency());

  // Tabla de parámetros: [--param INDICE=...] habla por índice; la columna «id»
  // es el identificador nativo del formato (CLAP: clap_id; VST3: ParamID en hex).
  printf("\nParámetros (%zu) — --param va por INDICE:\n", p.params().size());
  printf("  #  id nativo      nombre                   min        max      default  lectura\n");
  size_t idx = 0;
  for (auto &pi : p.params()) {
    std::string nid = p.nativeParamId(p.paramsIdIsNative() ? (uint32_t)idx : pi.id);
    if (nid.empty()) nid = "(idx)";
    printf("  %2zu %-14s  %-22s %8.3f .. %8.3f %8.3f  %s %s\n",
           idx, nid.c_str(), pi.name.c_str(), pi.min, pi.max, pi.def,
           pi.discrete ? "step" : "    ", p.paramText(pi.id, pi.def).c_str());
    ++idx;
  }

  // sanity: senoidal 1 kHz por los dos canales
  for (auto &[id, v] : pset) p.queueParam(id, v);
  p.start();
  const uint32_t N = 512;
  std::vector<float> inL(N), inR(N), outL(N), outR(N);
  float *inC[2] = {inL.data(), inR.data()};
  float *outC[2] = {outL.data(), outR.data()};
  double ph = 0;
  for (uint32_t i = 0; i < N; ++i) {
    inL[i] = inR[i] = (float)(0.3 * std::sin(ph));
    ph += 2 * M_PI * 1000.0 / sr;
  }
  // warm-up para que los filtros se estabilicen (el primer bloque aplica params)
  for (int w = 0; w < 8; ++w) p.process(inC, outC, N);
  for (auto &[id, v] : pset) {
    double got = p.getParam(id);
    std::string nid = p.nativeParamId(id);
    printf("param [%u]%s pedido=%.3f leido=%.3f (%s)\n", id,
           nid.empty() ? "" : (" id=" + nid).c_str(), v, got, p.paramText(id, got).c_str());
  }
  p.process(inC, outC, N);

  auto rmsPeak = [](const std::vector<float> &v, double &rms, double &pk) {
    double s = 0, m = 0;
    for (float f : v) { s += (double)f * f; if (std::fabs(f) > m) m = std::fabs(f); }
    rms = std::sqrt(s / v.size()); pk = m;
  };
  double ri, pi_, ro, po;
  rmsPeak(inL, ri, pi_); rmsPeak(outL, ro, po);
  printf("\nsanity 1kHz 0.3: rms in=%.4f out=%.4f peak in=%.4f out=%.4f (%+.1f dB)\n",
         ri, ro, pi_, po, 20 * std::log10(ro / (ri > 0 ? ri : 1)));
  bool finite = true;
  for (float f : outL) if (!std::isfinite(f)) finite = false;
  printf("salida finita: %s\n", finite ? "sí" : "NO");

  // ------- medidas de motor (verificación headless m6/m7) -------
  std::string meas = getenv("CHIRIMBOLO_MEASURE") ? getenv("CHIRIMBOLO_MEASURE") : "";
  if (!meas.empty()) {
    p.stop(); p.deactivate(); p.activateAt(sr, 16, 2048); p.start();
    Engine e(p);
    e.start();
    if (meas == "thd") {
      double f = getenv("CHIRIMBOLO_THD_F") ? atof(getenv("CHIRIMBOLO_THD_F")) : 1000.0;
      double db = getenv("CHIRIMBOLO_THD_DB") ? atof(getenv("CHIRIMBOLO_THD_DB")) : 0.0;
      int nh = getenv("CHIRIMBOLO_THD_NH") ? atoi(getenv("CHIRIMBOLO_THD_NH")) : 6;
      if (getenv("CHIRIMBOLO_MS")) e.setMs(true);
      e.setMode(MeasMode::Thd);
      e.setThd(f, db, nh);
      e.setRunning(true);
      uint64_t s0 = 0; Curves c;
      for (int i = 0; i < 100; ++i) { c = e.snapshot(); if (c.serial && c.mode == MeasMode::Thd) break; std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
      printf("\n[THD] %s\n", c.info.c_str());
      for (size_t i = 0; i < c.marks.size(); ++i)
        printf("  marca %s @ %.0f Hz\n", c.markLabels[i].c_str(), c.marks[i]);
    } else if (meas == "eq" || meas == "sweep") {
      double hf = getenv("CHIRIMBOLO_HF") ? atof(getenv("CHIRIMBOLO_HF")) : 0.0;
      if (hf != 0.0) p.queueParam(1, hf);  // HF shelf 10 kHz
      bool sw = (meas == "sweep");
      if (getenv("CHIRIMBOLO_MS")) e.setMs(true);
      if (const char *v = getenv("CHIRIMBOLO_IMP_DB")) e.setImpulseDb(atof(v));
      int steps = getenv("CHIRIMBOLO_SWEEP_STEPS") ? atoi(getenv("CHIRIMBOLO_SWEEP_STEPS")) : 160;
      e.setSweepSteps(steps);
      e.setSweepPaceMs(0);            // headless: sin pausa, lo más rápido
      e.setMode(sw ? MeasMode::EqSweep : MeasMode::EqImpulse);
      e.setRunning(true);
      Curves c;
      // el barrido necesita completar la pasada (o al menos llenar puntos)
      int want = sw ? 400 : 100;
      for (int i = 0; i < want; ++i) {
        c = e.snapshot();
        if (c.serial && c.mode == (sw ? MeasMode::EqSweep : MeasMode::EqImpulse) &&
            (!sw || c.progress >= 1.0)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      e.setRunning(false);
      int finite = 0;
      for (float v : c.a) if (std::isfinite(v)) ++finite;
      printf("\n[EQ %s] %u/%u puntos validos (progress=%.2f)\n",
             sw ? "barrido" : "impulso", finite, c.n, c.progress);
      if (sw) {
        // tabla por frecuencia + desviación frente a la respuesta en impulso
        for (double f : {20.0, 50.0, 100.0, 500.0, 1000.0, 5000.0, 10000.0, 15000.0, 20000.0}) {
          size_t best = 0; double bd = 1e30;
          for (size_t k = 0; k < c.x.size(); ++k)
            if (std::isfinite(c.a[k]) && std::fabs(c.x[k] - f) < bd) { bd = std::fabs(c.x[k] - f); best = k; }
          if (best < c.a.size() && std::isfinite(c.a[best]))
            printf("  %6.0f Hz (medido %7.1f): %+.2f dB  fase %+.1f°\n", f, c.x[best], c.a[best], c.pha[best]);
        }
      } else {
        for (double f : {50.0, 100.0, 1000.0, 5000.0, 10000.0, 15000.0, 20000.0}) {
          uint32_t k = (uint32_t)(f * (c.n - 1) * 2 / sr);
          if (k < c.a.size()) printf("  %6.0f Hz: %+.2f dB  fase %+.1f°\n", f, c.a[k], c.pha[k]);
        }
      }
    } else if (meas == "transfer") {
      double f = getenv("CHIRIMBOLO_TR_F") ? atof(getenv("CHIRIMBOLO_TR_F")) : 1000.0;
      double from = getenv("CHIRIMBOLO_TR_FROM") ? atof(getenv("CHIRIMBOLO_TR_FROM")) : -60.0;
      double to = getenv("CHIRIMBOLO_TR_TO") ? atof(getenv("CHIRIMBOLO_TR_TO")) : 0.0;
      double step = getenv("CHIRIMBOLO_TR_STEP") ? atof(getenv("CHIRIMBOLO_TR_STEP")) : 6.0;
      double ms = getenv("CHIRIMBOLO_TR_MS") ? atof(getenv("CHIRIMBOLO_TR_MS")) : 200.0;
      if (getenv("CHIRIMBOLO_MS")) e.setMs(true);
      e.setMode(MeasMode::Transfer);
      e.setTransfer(f, from, to, step, ms);
      e.setRunning(true);
      Curves c;
      for (int i = 0; i < 600; ++i) {
        c = e.snapshot();
        if (c.serial && c.mode == MeasMode::Transfer && c.progress >= 1.0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      e.setRunning(false);
      printf("\n[TRANSFER] %s\n", c.info.c_str());
      printf("  in_dB   out_up   out_dn   (gain_up)\n");
      for (size_t i = 0; i < c.x.size(); ++i) {
        double g = std::isfinite(c.a[i]) ? c.a[i] - c.x[i] : NAN;
        printf("  %+7.1f  %8.2f  %8.2f   %+6.2f\n", c.x[i],
               std::isfinite(c.a[i]) ? c.a[i] : -999.0,
               std::isfinite(c.b[i]) ? c.b[i] : -999.0, g);
      }
    } else if (meas == "dyn") {
      // def. igual que la UI: silencio 1 s + debil(-20) 1 s + fuerte(0) 1 s + debil(-20) 4 s
      double db[3] = {-20.0, 0.0, -20.0}, du[3] = {1.0, 1.0, 4.0};
      double sil = getenv("CHIRIMBOLO_SIL_S") ? atof(getenv("CHIRIMBOLO_SIL_S")) : 1.0;
      if (const char *p = getenv("CHIRIMBOLO_PRE_DB")) { db[0] = atof(p); }
      if (getenv("CHIRIMBOLO_NO_PRE")) du[0] = 0.0;
      if (getenv("CHIRIMBOLO_MS")) e.setMs(true);
      // criterio del estimador: tau (defecto, 63.2% del camino) o band10 (+-10% del valor final)
      const char *crit = getenv("CHIRIMBOLO_DYN_CRIT");
      e.setDynCriterion(crit && std::string(crit) == "band10" ? DynCrit::Band10 : DynCrit::Tau63);
      e.setMode(MeasMode::Dyn);
      e.setDynSilence(sil);
      e.setDyn(1000.0, db, du);
      e.setRunning(true);
      Curves c;
      for (int i = 0; i < 100; ++i) { c = e.snapshot(); if (c.serial && c.mode == MeasMode::Dyn) break; std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
      printf("\n[DYN] %s\n", c.info.c_str());
      // muestras de envolvente a tiempos clave (silencio 0-1, debil 1-2, fuerte 2-3, debil 3-7)
      for (double t : {0.5, 1.5, 1.9, 2.1, 2.9, 3.5, 5.0, 6.9}) {
        size_t i = (size_t)(t * 1000);
        if (i < c.a.size())
          printf("  t=%.2fs envIn=%.4f envOut=%.4f (%+.1f dB)\n", t, c.a[i], c.b[i],
                 20 * std::log10(c.b[i] > 1e-9 ? c.b[i] : 1e-9));
      }
    }
    e.setRunning(false);
    e.stop();
  }

  p.stop();
  p.deactivate();
  printf("\nRESULTADO: OK\n");
  return 0;
}
