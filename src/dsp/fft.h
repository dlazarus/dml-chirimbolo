// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — envoltorio FFTW3f (real -> compleja)
#pragma once
#include <fftw3.h>
#include <cmath>
#include <complex>
#include <cstring>
#include <vector>
#include <cstdint>

namespace chirimbolo {

class RealFft {
public:
  explicit RealFft(uint32_t n) : n_(n), out_(n / 2 + 1) {
    in_.resize(n);
    plan_ = fftwf_plan_dft_r2c_1d((int)n, in_.data(),
                                  reinterpret_cast<fftwf_complex *>(out_.data()),
                                  FFTW_ESTIMATE);
  }
  ~RealFft() { if (plan_) fftwf_destroy_plan(plan_); }
  RealFft(const RealFft &) = delete;
  RealFft &operator=(const RealFft &) = delete;

  // Transformada de n samples (sin ventana: el llamador la aplica).
  // Devuelve n/2+1 bins complejos.
  const std::complex<float> *forward(const float *samples) {
    memcpy(in_.data(), samples, n_ * sizeof(float));
    fftwf_execute(plan_);
    return out_.data();
  }
  uint32_t bins() const { return n_ / 2 + 1; }

private:
  uint32_t n_;
  std::vector<float> in_;
  std::vector<std::complex<float>> out_;
  fftwf_plan plan_ = nullptr;
};

// ventana Hann precalculada (amplitud coherente = 0.5)
inline std::vector<float> makeHann(uint32_t n) {
  std::vector<float> w(n);
  for (uint32_t i = 0; i < n; ++i)
    w[i] = 0.5f * (1.0f - std::cos(2.0f * float(M_PI) * i / (n - 1)));
  return w;
}

}  // namespace chirimbolo
