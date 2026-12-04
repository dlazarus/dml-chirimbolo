// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — motor de medición en hilo (offline, más rápido que real)
// EQ por impulso (H(f)=FFT(out)/FFT(impulso)) y EQ por barrido por puntos
// coherentes (f exacta en bin de la ventana → módulo y fase sin ventana).
// THD y Dinámica: m6/m7.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <chrono>
#include <cstdlib>
#include <vector>

#include "host/plugin_backend.h"

namespace chirimbolo {

enum class MeasMode { EqImpulse, EqSweep, Thd, Dyn, Transfer };

// Criterio para estimar ataque/release sobre la envolvente de salida (Dyn):
//   Tau63  — constante de tiempo clasica: 63,2 % del CAMINO recorrido entre el
//            regimen previo y el asentado. Ataque y release con el mismo liston.
//   Band10 — metodo historico: banda de +-10 % alrededor del VALOR FINAL (t90 en
//            la rampa que sube, ~t99 en la que baja; se conserva por compat).
enum class DynCrit { Tau63, Band10 };

struct Curves {
  MeasMode mode = MeasMode::EqImpulse;
  uint32_t n = 0;
  std::vector<double> x;     // Hz (EQ), segundos (Dyn) o dB de entrada (Transfer)
  std::vector<float> a, b;   // canal L/M y R/S (env. entrada/salida en Dyn;
                             //  rampa↑/rampa↓ en dB de salida en Transfer)
  std::vector<float> pha, phb;  // fase en grados (EQ impulso)
  bool viewPhase = false;
  double progress = 1.0;     // progreso de barrido 0..1
  std::string info;          // lecturas (THD=..%, THD+N=..) — modo THD
  std::vector<double> marks; // frecuencias de armónicos (THD)
  std::vector<std::string> markLabels; // "H2", "H3 alias"...
  uint64_t serial = 0;       // cambia con cada snapshot
};

class Engine {
public:
  explicit Engine(PluginBackend &p) : plugin_(p) {}
  ~Engine() { stop(); }

  void start();
  void stop();

  // API desde la UI (hilo principal); todo thread-safe
  void setRunning(bool on);
  bool running() const { return running_.load(); }
  void setMode(MeasMode m);
  void setFftSize(uint32_t n);
  void setImpulseDb(double db);
  void setSweepRange(double f1, double f2, bool log);
  void setViewPhase(bool on);
  void setMs(bool ms);
  void setThd(double freqHz, double levelDb, int harmonics);
  // Silencio inicial (s; 0 = off) + 3 segmentos (pre/debil opcional: dur[0]<=0 lo
  // desactiva; fuerte=dur[1]; debil=dur[2])
  void setDyn(double freqHz, const double segDb[3], const double segDurS[3]);
  void setDynSilence(double durS);
  void setDynCriterion(DynCrit c) { std::lock_guard<std::mutex> g(mtx_); dynCrit_ = c; }
  // Curva de transferencia (dinámica): rampa de nivel de senoidal, x=dB entrada,
  // a=rampa ascendente (dB salida), b=rampa descendente (histéresis/release)
  void setTransfer(double freqHz, double dbFrom, double dbTo, double stepDb, double msPerPoint);
  void setSweepSteps(int steps);
  void setSweepPaceMs(int ms);      // descanso por punto: hace el barrido visible
  void requestSampleRate(double sr);   // re-activación en el hilo del motor

  Curves snapshot();

private:
  void run();
  // Ritmo de proceso: por defecto vamos MAS RAPIDO que real (lo suyo para medir), pero
  // hay plugins con hebras internas que se caen a 10x y puentes tipo yabridge asumen
  // ritmo real. CHIRIMBOLO_MAX_RT=1 limita a tiempo real (0.5 = media velocidad;
  // 0 = sin limite, defecto). Ver docs/PLAN.md (m9/fm1, crash flaky de TDR Nova).
  void paceReset();
  void paceBlock(uint32_t frames);
  void runEqImpulse();
  void runEqSweep();
  void runThd();
  void runDyn();
  void runTransfer();

  PluginBackend &plugin_;
  std::thread th_;
  std::atomic<bool> quit_{false};
  std::atomic<bool> running_{false};

  std::mutex mtx_;
  MeasMode mode_ = MeasMode::EqImpulse;
  uint32_t fftSize_ = 16384;
  double impulseDb_ = 0.0;
  double sweepF1_ = 20.0, sweepF2_ = 20000.0;
  bool sweepLog_ = true;
  bool viewPhase_ = false;
  bool ms_ = false;
  double thdFreq_ = 1000.0, thdDb_ = 0.0;
  int harmonics_ = 6;
  double dynFreq_ = 1000.0, dynSegDb_[3] = {-20.0, 0.0, -20.0}, dynSegDur_[3] = {1.0, 1.0, 4.0};
  double dynSil_ = 1.0;   // silencio inicial (s; 0 = off)
  DynCrit dynCrit_ = DynCrit::Tau63;   // criterio del estimador ataque/release
  double maxRt_ = 0.0;                            // CHIRIMBOLO_MAX_RT (0 = sin limite)
  bool   maxRtRead_ = false;
  std::chrono::steady_clock::time_point paceT0_{};
  double paceAudio_ = 0.0;
  double srPass_ = 48000.0;                       // sr del pase en curso
  double trFreq_ = 1000.0, trFrom_ = -100.0, trTo_ = 0.0, trStep_ = 1.0, trMs_ = 1000.0;
  int sweepSteps_ = 120;
  int sweepPaceMs_ = 40;
  bool srDirty_ = false;
  double reqSr_ = 48000.0;

  Curves cur_;
  uint64_t serial_ = 0;
};

}  // namespace chirimbolo
