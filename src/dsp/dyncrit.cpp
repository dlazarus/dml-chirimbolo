// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

#include "dsp/dyncrit.h"

#include <algorithm>
#include <cmath>

namespace chirimbolo {

double dynTailMean(const std::vector<float> &env, uint32_t iFrom, uint32_t iTo,
                   uint32_t nTail) {
  const uint32_t n = static_cast<uint32_t>(env.size());
  if (iTo > n) iTo = n;
  if (iFrom > iTo) iFrom = iTo;
  if (iTo > iFrom + nTail) iFrom = iTo - nTail;   // solo la cola del tramo
  double s = 0.0;
  uint32_t k = 0;
  for (uint32_t i = iFrom; i < iTo; ++i) { s += env[i]; ++k; }
  return k ? s / k : 0.0;
}

bool dynHasStep(double a, double b) {
  const double ref = std::max(std::fabs(a), std::fabs(b));
  return ref > 1e-6 && std::fabs(a - b) > 0.02 * ref;   // >= 2 % ~= 0.17 dB
}

bool dynInstant(double vStart, double vEnd, double vPrev) {
  // sin camino que recorrer en el tramo, pero el nivel si salto entre tramos
  return !dynHasStep(vStart, vEnd) && dynHasStep(vPrev, vEnd);
}

double dynDistCross(const std::vector<float> &env, uint32_t a, uint32_t b,
                    double vFrom, double vTo, double frac, double envRate) {
  const uint32_t n = static_cast<uint32_t>(env.size());
  if (b > n) b = n;
  const double d = std::fabs(vTo - vFrom);
  if (d <= 0.0) return -1.0;
  for (uint32_t i = a; i < b; ++i)
    if (std::fabs(env[i] - vFrom) >= frac * d)
      return (double(i) - double(a)) / envRate * 1000.0;
  return -1.0;
}

double dynBandCross(const std::vector<float> &env, uint32_t a, uint32_t b,
                    double vEnd, double pct, double envRate) {
  const uint32_t n = static_cast<uint32_t>(env.size());
  if (b > n) b = n;
  const double band = pct * std::max(std::fabs(vEnd), 1e-9);
  for (uint32_t i = a; i < b; ++i)
    if (std::fabs(env[i] - vEnd) <= band)
      return (double(i) - double(a)) / envRate * 1000.0;
  return -1.0;
}

}  // namespace chirimbolo
