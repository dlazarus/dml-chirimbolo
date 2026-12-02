// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// Batería del estimador de ataque/release (criterios tau / band10).
// No necesita plugin: usa envolventes exponenciales SINTETICAS con tau conocida
// y comprueba que cada criterio lee lo que promete.
//   ./build/dyncrit-test      -> "TODO OK" o lista de fallos (rc != 0)
#include "dsp/dyncrit.h"

#include <cmath>
#include <cstdio>
#include <vector>

using chirimbolo::dynBandCross;
using chirimbolo::dynDistCross;
using chirimbolo::dynHasStep;
using chirimbolo::dynInstant;
using chirimbolo::dynTailMean;

static int fails = 0;

static void check(const char *what, double got, double want, double tol) {
  bool ok = std::isfinite(got) && std::fabs(got - want) <= tol;
  printf("  %-52s got=%8.1f  want=%8.1f +-%.1f  %s\n", what, got, want, tol,
         ok ? "OK" : "FALLO");
  if (!ok) ++fails;
}

// envolvente de un tramo que arranca en v0 y relaja a v1 con constante tau (ms),
// muestreada a envRate Hz, dur s. Incluye la cola del tramo previo (v0 asentado).
static std::vector<float> rampEnv(double v0, double v1, double tauMs, double durS,
                                  double envRate, uint32_t nPre) {
  std::vector<float> env;
  for (uint32_t i = 0; i < nPre; ++i) env.push_back((float)v0);
  uint32_t n = uint32_t(durS * envRate);
  for (uint32_t i = 0; i < n; ++i) {
    double t = double(i) / envRate * 1000.0;              // ms desde el borde
    env.push_back((float)(v1 + (v0 - v1) * std::exp(-t / tauMs)));
  }
  return env;
}

int main() {
  const double ER = 1000.0;          // envolvente a 1 kHz (igual que el motor)
  const uint32_t NPRE = 8;           // cola del tramo previo

  // --- 1) ataque: 0.1 -> 1.0 con tau = 20 ms (-20 dB -> 0 dB, señal por defecto)
  {
    std::vector<float> env = rampEnv(0.1, 1.0, 20.0, 0.200, ER, NPRE);
    double vPre = dynTailMean(env, 0, NPRE, 8);
    double vEnd = dynTailMean(env, 0, uint32_t(env.size()), 8);
    check("tau(63.2%) ataque tau=20ms", dynDistCross(env, NPRE, uint32_t(env.size()), vPre, vEnd, 0.632, ER), 20.0, 1.5);
    check("band10 ataque tau=20ms (= tau*ln 9 = 2,2 tau)", dynBandCross(env, NPRE, uint32_t(env.size()), vEnd, 0.10, ER), 44.0, 2.0);
  }

  // --- 2) release: 1.0 -> 0.1 con tau = 100 ms. Aqui es donde Band10 miente.
  {
    std::vector<float> env = rampEnv(1.0, 0.1, 100.0, 0.800, ER, NPRE);
    double vPre = dynTailMean(env, 0, NPRE, 8);
    double vEnd = dynTailMean(env, 0, uint32_t(env.size()), 8);
    check("tau(63.2%) release tau=100ms", dynDistCross(env, NPRE, uint32_t(env.size()), vPre, vEnd, 0.632, ER), 100.0, 2.0);
    check("band10 release tau=100ms (= tau*ln 90 = 4,5 tau)", dynBandCross(env, NPRE, uint32_t(env.size()), vEnd, 0.10, ER), 450.0, 4.0);
  }

  // --- 2b) REALIDAD DE COMPRESOR: en el borde la amplitud de la senoidal SALTA al
  //         nivel nuevo y la celda de ganancia relaja desde ahi. El punto de partida
  //         de la exponencial es la envolvente JUSTO TRAS el borde (vStart), NO la del
  //         tramo previo (vPre). Estos dos checks son el error pagado del 02-dic.
  {
    // ataque: previo -20 dB (env 0.1); al entrar el 0 dB la envolvente arranca en la
    // cresta NO comprimida 1.0 y cae al asentado 0.42 con tau = 20 ms
    std::vector<float> env;
    for (int i = 0; i < 8; ++i) env.push_back(0.1f);
    for (int i = 0; i < 200; ++i) {
      double t = i;                       // ms (envRate = 1 kHz)
      env.push_back((float)(0.42 + (1.0 - 0.42) * std::exp(-t / 20.0)));
    }
    double vPre = dynTailMean(env, 0, 8, 8), vStart = env[8];
    double vEnd = dynTailMean(env, 0, uint32_t(env.size()), 8);
    check("tau ataque de compresor (tau=20 ms)",
          dynDistCross(env, 8, uint32_t(env.size()), vStart, vEnd, 0.632, ER), 20.0, 1.5);
    // CON EL BUG (vPre en vez de vStart): |env - vPre| >= frac*d se cumple ya en el
    // primer sample (env arranca MUY por encima de vPre) -> leeria 0 ms, un falso
    // plausible y NO un n/d. Por eso el punto de partida debe ser la envolvente del
    // propio borde, no la del tramo anterior.
    check("usar vPre en vez de vStart -> 0 ms (el bug que cazamos)",
          dynDistCross(env, 8, uint32_t(env.size()), vPre, vEnd, 0.632, ER), 0.0, 0.0);

    // release: al bajar a -20 dB la envolvente cae a 0.042 (gain aun comprimido) y
    // sube al asentado 0.1 con tau = 100 ms
    std::vector<float> e2;
    for (int i = 0; i < 8; ++i) e2.push_back(0.42f);
    for (int i = 0; i < 800; ++i) {
      double t = i;
      e2.push_back((float)(0.1 + (0.042 - 0.1) * std::exp(-t / 100.0)));
    }
    double vStart2 = e2[8], vEnd2 = dynTailMean(e2, 0, uint32_t(e2.size()), 8);
    check("tau release de compresor (tau=100 ms)",
          dynDistCross(e2, 8, uint32_t(e2.size()), vStart2, vEnd2, 0.632, ER), 100.0, 2.0);
    // Band10 NO es escala-invariante: da tau*ln(|vStart-vEnd| / (0.10*|vEnd|)); aqui
    // ln(0.058/0.010) = 1,76 tau (no 4,5 tau: eso era para un salto 1.0 -> 0.1).
    check("band10 release de compresor = tau*ln 5,8 = 1,76 tau",
          dynBandCross(e2, 8, uint32_t(e2.size()), vEnd2, 0.10, ER), 176.0, 3.0);
  }

  // --- 3) sin memoria (tanh / gain estático): salto instantaneo en el borde
  {
    std::vector<float> env;
    for (int i = 0; i < 400; ++i) env.push_back(i < 8 ? 0.1f : 1.0f);
    double vEnd = dynTailMean(env, 0, uint32_t(env.size()), 8);
    // sin memoria no hay camino que recorrer (vStart == vEnd) -> distCross da -1 y es
    // dynInstant quien lo convierte en 0 ms en el motor (ver runDyn)
    check("tau(63.2%) plugin sin memoria -> -1 (sin camino)",
          dynDistCross(env, 8, uint32_t(env.size()), env[8], vEnd, 0.632, ER), -1.0, 0.0);
    // sin memoria: vStart ya esta asentado (no hay camino) pero el nivel del tramo si
    // cambio -> dynInstant => se reporta 0 ms, no n/d
    check("dynInstant(sin memoria) = si", dynInstant(env[8], vEnd, 0.1), 1.0, 0.0);
    check("dynInstant(compresor con tau) = no", dynInstant(1.0, 0.42, 0.1), 0.0, 0.0);
  }

  // --- 4) escalón inexistente (bypass / tramo bajo umbral) -> n/d, no 0 ms
  {
    check("dynHasStep(0.5, 0.5) = no", dynHasStep(0.5, 0.5), 0.0, 0.0);
    check("dynHasStep(1.0, 1.005) = no (0.5 % < 2 %)", dynHasStep(1.0, 1.005), 0.0, 0.0);
    check("dynHasStep(1.0, 0.9) = si", dynHasStep(1.0, 0.9), 1.0, 0.0);
    check("dynHasStep(0, 0) = no", dynHasStep(0.0, 0.0), 0.0, 0.0);
    std::vector<float> env(200, 0.5f);
    check("cruce con v0==v1 -> -1 (n/d)", dynDistCross(env, 0, 200, 0.5, 0.5, 0.632, ER), -1.0, 0.0);
  }

  // --- 5) robustez: un sample loco al final no debe mover el régimen asentado
  {
    std::vector<float> env;
    for (int i = 0; i < 200; ++i) env.push_back(0.25f);
    env[199] = 0.9f;                       // spike en el ultimo sample
    check("tailMean ignora el spike final", dynTailMean(env, 0, 200, 8), (0.25 * 7 + 0.9) / 8, 1e-3);
  }

  printf("%s\n", fails ? "HAY FALLOS" : "TODO OK");
  return fails ? 1 : 0;
}
