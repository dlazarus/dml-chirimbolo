// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

#include "measurement.h"
#include "dsp/dyncrit.h"
#include "dsp/fft.h"

#include <chrono>
#include <cmath>
#include <cstring>

namespace chirimbolo {

static double db2lin(double db) { return std::pow(10.0, db / 20.0); }

void Engine::start() {
  if (th_.joinable()) return;
  quit_ = false;
  th_ = std::thread([this] { run(); });
}

void Engine::stop() {
  quit_ = true;
  if (th_.joinable()) th_.join();
}

void Engine::setRunning(bool on) { running_ = on; }
void Engine::setMode(MeasMode m) { std::lock_guard<std::mutex> g(mtx_); mode_ = m; }
void Engine::setFftSize(uint32_t n) { std::lock_guard<std::mutex> g(mtx_); fftSize_ = n; }
void Engine::setImpulseDb(double db) { std::lock_guard<std::mutex> g(mtx_); impulseDb_ = db; }
void Engine::setSweepRange(double f1, double f2, bool log) {
  std::lock_guard<std::mutex> g(mtx_); sweepF1_ = f1; sweepF2_ = f2; sweepLog_ = log;
}
void Engine::setViewPhase(bool on) { std::lock_guard<std::mutex> g(mtx_); viewPhase_ = on; }
void Engine::setMs(bool ms) { std::lock_guard<std::mutex> g(mtx_); ms_ = ms; }
void Engine::setThd(double f, double db, int n) {
  std::lock_guard<std::mutex> g(mtx_);
  thdFreq_ = f; thdDb_ = db; harmonics_ = std::max(2, std::min(16, n));
}
void Engine::setDyn(double f, const double segDb[3], const double segDurS[3]) {
  std::lock_guard<std::mutex> g(mtx_);
  dynFreq_ = f;
  for (int i = 0; i < 3; ++i)
    dynSegDur_[i] = segDurS[i] > 0.001 ? std::max(0.05, segDurS[i]) : 0.0;
  for (int i = 0; i < 3; ++i) dynSegDb_[i] = segDb[i];
}
void Engine::setTransfer(double f, double from, double to, double step, double msPt) {
  std::lock_guard<std::mutex> g(mtx_);
  trFreq_ = std::max(5.0, std::min(20000.0, f));
  if (to < from) std::swap(to, from);
  trFrom_ = from; trTo_ = to;
  trStep_ = std::max(0.05, std::min(24.0, step));
  trMs_ = std::max(100.0, std::min(5000.0, msPt));
}
void Engine::setDynSilence(double durS) {
  std::lock_guard<std::mutex> g(mtx_);
  dynSil_ = durS > 0.001 ? std::max(0.05, std::min(30.0, durS)) : 0.0;
}
void Engine::setSweepSteps(int s) {
  std::lock_guard<std::mutex> g(mtx_);
  sweepSteps_ = std::max(8, std::min(960, s));
}
void Engine::setSweepPaceMs(int ms) {
  std::lock_guard<std::mutex> g(mtx_);
  sweepPaceMs_ = std::max(0, std::min(500, ms));
}
void Engine::requestSampleRate(double sr) {
  std::lock_guard<std::mutex> g(mtx_);
  reqSr_ = sr; srDirty_ = true;
}

Curves Engine::snapshot() {
  std::lock_guard<std::mutex> g(mtx_);
  return cur_;
}

void Engine::paceReset() {
  if (!maxRtRead_) {                       // el env se lee una vez, sin tocar el ctor
    maxRtRead_ = true;
    const char *e = getenv("CHIRIMBOLO_MAX_RT");
    if (e) maxRt_ = atof(e);
  }
  if (maxRt_ <= 0.0) return;
  srPass_ = reqSr_;
  paceT0_ = std::chrono::steady_clock::time_point{};
  paceAudio_ = 0.0;
}

// Espera lo que falta para no ir mas rapido de `maxRt_` veces el tiempo real.
void Engine::paceBlock(uint32_t frames) {
  if (maxRt_ <= 0.0) return;
  if (paceT0_.time_since_epoch().count() == 0) {
    paceT0_ = std::chrono::steady_clock::now();
    paceAudio_ = 0.0;
  }
  paceAudio_ += (double)frames / (srPass_ * maxRt_);
  double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - paceT0_).count();
  double ahead = paceAudio_ - elapsed;
  if (ahead > 0.002) std::this_thread::sleep_for(std::chrono::duration<double>(ahead));
}

void Engine::run() {
  while (!quit_) {
    if (!running_) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      continue;
    }
    {
      std::lock_guard<std::mutex> g(mtx_);
      if (srDirty_) {
        srDirty_ = false;
        plugin_.stop();
        plugin_.activateAt(reqSr_, 16, 2048);
        plugin_.start();
      }
    }
    MeasMode m;
    { std::lock_guard<std::mutex> g(mtx_); m = mode_; }
    switch (m) {
      case MeasMode::EqImpulse: runEqImpulse(); break;
      case MeasMode::EqSweep:   runEqSweep();   break;
      case MeasMode::Thd:       runThd();       break;
      case MeasMode::Dyn:       runDyn();       break;
      case MeasMode::Transfer:  runTransfer();  break;
      default: break;
    }
  }
}

// ---------------------------------------------------------------------------
// EQ por impulso: H(f) = FFT(salida) / A_imp   (espectro del impulso: plano,
// módulo A). Sin ventana: la respuesta al impulso se transforma tal cual.
// ---------------------------------------------------------------------------
void Engine::runEqImpulse() {
  auto stillMine = [&](MeasMode m) { std::lock_guard<std::mutex> g(mtx_); return mode_ == m; };
  paceReset();
  const uint32_t block = 256;
  uint32_t n = 0;
  std::vector<float> inL, inR, capL, capR;
  RealFft *fftL = nullptr, *fftR = nullptr;
  uint32_t lastN = 0;

  while (running_ && !quit_) {
      if (!stillMine(MeasMode::EqImpulse)) break;
    uint32_t nCfg; double amp; bool ms; double sr;
    {
      std::lock_guard<std::mutex> g(mtx_);
      nCfg = fftSize_; amp = db2lin(impulseDb_); ms = ms_; sr = 0; (void)sr;
    }
    if (nCfg != lastN) {
      delete fftL; delete fftR;
      fftL = new RealFft(nCfg); fftR = new RealFft(nCfg);
      inL.assign(nCfg, 0.f); inR.assign(nCfg, 0.f);
      capL.assign(nCfg, 0.f); capR.assign(nCfg, 0.f);
      n = nCfg; lastN = nCfg;
    }
    plugin_.drainPluginEvents();

    std::fill(inL.begin(), inL.end(), 0.f);
    std::fill(inR.begin(), inR.end(), 0.f);
    inL[0] = inR[0] = (float)amp;   // impulso en L y R (MS: se mide M/S abajo)

    // (error pagado: no reasignar buffers dentro del bucle — realloc deja
    //  outC colgando → segfault dentro del plugin)
    std::vector<float> outBL(block), outBR(block);
    float *inC[2]  = {inL.data(), inR.data()};
    float *outC[2] = {outBL.data(), outBR.data()};
    for (uint32_t off = 0; off < n; off += block) {
      std::fill(outBL.begin(), outBL.end(), 0.f);
      std::fill(outBR.begin(), outBR.end(), 0.f);
      plugin_.process(inC, outC, block);
      paceBlock(block);
      memcpy(capL.data() + off, outBL.data(), block * sizeof(float));
      memcpy(capR.data() + off, outBR.data(), block * sizeof(float));
      // el impulso solo va en el primer bloque; el resto de la entrada es 0
      inL[0] = 0.f; inR[0] = 0.f;
    }

    const std::complex<float> *XL = fftL->forward(capL.data());
    const std::complex<float> *XR = fftR->forward(capR.data());
    uint32_t bins = fftL->bins();

    std::lock_guard<std::mutex> g(mtx_);
    cur_.mode = MeasMode::EqImpulse;
    cur_.n = bins;
    cur_.x.resize(bins);
    cur_.a.resize(bins); cur_.b.resize(bins);
    cur_.pha.resize(bins); cur_.phb.resize(bins);
    cur_.viewPhase = viewPhase_;
    for (uint32_t k = 0; k < bins; ++k) {
      cur_.x[k] = double(k) * plugin_.sampleRate() / n;
      bool stereo = plugin_.channelsOut() > 1;
      std::complex<double> M, S;
      if (ms_ && stereo) {
        M = 0.5 * (std::complex<double>(XL[k]) + std::complex<double>(XR[k]));
        S = 0.5 * (std::complex<double>(XL[k]) - std::complex<double>(XR[k]));
      } else if (ms_) {
        M = XL[k]; S = 0.0;
      } else {
        M = XL[k]; S = stereo ? XR[k] : XL[k];
      }
      double am = std::abs(M) / amp, as = std::abs(S) / amp;
      cur_.a[k] = (float)(20.0 * std::log10(am > 1e-12 ? am : 1e-12));
      cur_.b[k] = (float)(20.0 * std::log10(as > 1e-12 ? as : 1e-12));
      cur_.pha[k] = (float)(180.0 / M_PI * std::arg(M));
      cur_.phb[k] = (float)(180.0 / M_PI * std::arg(S));
    }
    cur_.progress = 1.0;
    cur_.serial = ++serial_;
  }
  delete fftL; delete fftR;
}

// ---------------------------------------------------------------------------
// EQ por barrido por puntos COHERENTES (como Plugin Doctor):
//   - ventana fija N = 16384; la frecuencia de cada punto se AJUSTA al bin
//     exacto más cercano (f = k·sr/N), así que la senoidal cae entera en la
//     ventana: sin ventana ni fugas, módulo Y FASE exactos en ese bin.
//   - H(f) = X_out[k] / X_in[k], con X_in[k] = -j·amp·N/2 (senoidal exacta),
//     de ahí mag = 2|X_out|/(N·amp) y fase = arg(X_out) + 90°.
//   - 2 ventanas de régimen (warm-up) + 1 capturada por punto.
//   - La curva NO se borra entre pasadas: el vector va pre-dimensionado y se
//     pinta punto a punto encima de la curva anterior (cero parpadeo).
// ---------------------------------------------------------------------------
void Engine::runEqSweep() {
  auto stillMine = [&](MeasMode m) { std::lock_guard<std::mutex> g(mtx_); return mode_ == m; };
  const uint32_t N = 16384;
  paceReset();
  const uint32_t block = 256;
  const uint32_t warmWindows = 2;      // régimen del DSP antes de capturar
  RealFft fft(N);
  std::vector<float> inL(block), inR(block), capL(N), capR(N), workL(N), workR(N);
  std::vector<float> oL(block), oR(block);
  float *inC[2] = {inL.data(), inR.data()};
  float *oC[2]  = {oL.data(), oR.data()};

  std::vector<double> xs; std::vector<float> as, bs, pas, pbs;
  int lastSteps = -1; double lastSr = 0;

  while (running_ && !quit_) {
    if (!stillMine(MeasMode::EqSweep)) break;
    double f1, f2, amp, sr; bool log, ms; int steps, pace;
    {
      std::lock_guard<std::mutex> g(mtx_);
      f1 = sweepF1_; f2 = sweepF2_; log = sweepLog_;
      amp = db2lin(impulseDb_); ms = ms_;
      steps = sweepSteps_; pace = sweepPaceMs_;
      sr = plugin_.sampleRate();
    }
    f1 = std::max(f1, sr / N);                 // un bin como mínimo
    f2 = std::min(f2, sr / 2.0 * 0.99);
    if (f2 <= f1) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }

    bool stereo = plugin_.channelsOut() > 1;
    // pre-dimensionar la curva (NaN = punto aún sin medir) — solo al cambiar
    // de configuración, para no borrar lo ya dibujado
    if (steps != lastSteps || sr != lastSr) {
      lastSteps = steps; lastSr = sr;
      xs.assign(steps, std::nan("")); as.assign(steps, std::nan(""));
      bs.assign(steps, std::nan("")); pas.assign(steps, std::nan(""));
      pbs.assign(steps, std::nan(""));
      std::lock_guard<std::mutex> g(mtx_);
      cur_.mode = MeasMode::EqSweep; cur_.n = (uint32_t)steps;
      cur_.x = xs; cur_.a = as; cur_.b = bs; cur_.pha = pas; cur_.phb = pbs;
      cur_.viewPhase = viewPhase_;
      cur_.progress = 0.0;
      cur_.info = "barrido coherente: punto a punto";
      cur_.marks.clear(); cur_.markLabels.clear();
      cur_.serial = ++serial_;
    }

    for (int i = 0; i < steps && running_ && !quit_; ++i) {
      {
        std::lock_guard<std::mutex> g(mtx_);
        if (mode_ != MeasMode::EqSweep) return;   // la UI cambió de modo
        if (srDirty_) break;                      // cambia sr: reinicia el barrido
      }
      double f = log ? f1 * std::pow(f2 / f1, double(i) / (steps > 1 ? steps - 1 : 1))
                     : f1 + (f2 - f1) * double(i) / (steps > 1 ? steps - 1 : 1);
      uint32_t k = (uint32_t)std::lround(f * N / sr);
      if (k < 1) k = 1;
      if (k > N / 2 - 1) k = N / 2 - 1;
      double fe = double(k) * sr / N;             // frecuencia exacta del bin
      double dph = 2 * M_PI * fe / sr;

      // 2 ventanas de régimen (se descartan) + 1 capturada. La senoidal es
      // exacta en bin, luego cualquier ventana de N es coherente.
      double ph = 0;
      for (uint32_t w = 0; w < warmWindows + 1; ++w) {
        for (uint32_t off = 0; off < N; off += block) {
          if (!running_ || quit_) break;
          for (uint32_t j = 0; j < block; ++j) {
            float s = (float)(amp * std::sin(ph));
            inL[j] = inR[j] = s;
            ph += dph;
            if (ph > 2 * M_PI) ph -= 2 * M_PI;
          }
          plugin_.drainPluginEvents();
          std::fill(oL.begin(), oL.end(), 0.f);
          std::fill(oR.begin(), oR.end(), 0.f);
          plugin_.process(inC, oC, block);
          paceBlock(block);
          if (w == warmWindows) {
            memcpy(capL.data() + off, oL.data(), block * sizeof(float));
            memcpy(capR.data() + off, oR.data(), block * sizeof(float));
          }
        }
      }
      if (!running_ || quit_) break;

      // M (o L) en capL; S (o R) en workR — buffers de tamaño fijo, sin realloc
      std::complex<double> XM, XS;
      for (uint32_t j = 0; j < N; ++j) {
        float l = capL[j], r = capR[j];
        if (ms && stereo)      { workL[j] = 0.5f * (l + r); workR[j] = 0.5f * (l - r); }
        else if (ms)           { workL[j] = l;              workR[j] = 0.f; }
        else                   { workL[j] = l;              workR[j] = stereo ? r : l; }
      }
      const std::complex<float> *ZM = fft.forward(workL.data());
      XM = std::complex<double>(ZM[k]);
      const std::complex<float> *ZS = fft.forward(workR.data());
      XS = std::complex<double>(ZS[k]);

      // H = Xout / Xin con Xin = -j·amp·N/2 → 1/(-j) = j, luego
      // H ∝ j·Xout = (-Im Xout) + j(Re Xout):  mag = 2|Xout|/(N·amp)
      auto toDbPh = [&](std::complex<double> X, double &db, double &phdeg) {
        double g = 2.0 * std::abs(X) / (N * (amp > 1e-12 ? amp : 1e-12));
        db = 20.0 * std::log10(g > 1e-12 ? g : 1e-12);
        std::complex<double> H(-X.imag(), X.real());
        phdeg = 180.0 / M_PI * std::arg(H);
      };
      double dbM, phM, dbS, phS;
      toDbPh(XM, dbM, phM); toDbPh(XS, dbS, phS);

      xs[i] = fe; as[i] = (float)dbM; bs[i] = (float)dbS;
      pas[i] = (float)phM; pbs[i] = (float)phS;

      std::lock_guard<std::mutex> g(mtx_);
      cur_.mode = MeasMode::EqSweep;
      cur_.n = (uint32_t)steps;
      cur_.x = xs; cur_.a = as; cur_.b = bs;
      cur_.pha = pas; cur_.phb = pbs;
      cur_.viewPhase = viewPhase_;
      cur_.progress = double(i + 1) / steps;
      cur_.marks.clear(); cur_.markLabels.clear();
      cur_.serial = ++serial_;

      if (pace > 0) {
        // pace troceado para responder rápido a stop/cambio de modo
        for (int s = 0; s < pace / 10 && running_ && !quit_; ++s)
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::this_thread::sleep_for(std::chrono::milliseconds(pace % 10));
      }
    }
  }
}

// ---------------------------------------------------------------------------
// THD: senoidal coherente (periodos enteros en la ventana; sin ventana →
// bins exactos). Definiciones PD: THD = (Σ A_h, h=2..N)/A_1 (suma lineal);
// THD+N = RSS de todo lo demás / A_1. Con M/S: M=(L+R)/2, S=(L-R)/2; S mide
// distorsión desbalanceada (idealmente -∞ dB con plugins simétricos).
// Los armónicos > Nyquist se buscan en su posición plegada y se marcan ⚠.
// ---------------------------------------------------------------------------
void Engine::runThd() {
  auto stillMine = [&](MeasMode m) { std::lock_guard<std::mutex> g(mtx_); return mode_ == m; };
  const uint32_t W = 16384;
  RealFft fftW(W);
  std::vector<float> buf(W), capL(W), capR(W), wM(W), wS(W);
  paceReset();
  const uint32_t block = 256;
  std::vector<float> oL(block), oR(block);
  float *oC[2] = {oL.data(), oR.data()};
  float *inC[2] = {buf.data(), buf.data()};  // L=R=senoidal (mid)

  while (running_ && !quit_) {
      if (!stillMine(MeasMode::Thd)) break;
    double f0cfg, amp, sr; int nh; bool ms;
    {
      std::lock_guard<std::mutex> g(mtx_);
      f0cfg = thdFreq_; amp = db2lin(thdDb_); nh = harmonics_; ms = ms_;
    }
    sr = plugin_.sampleRate();
    double f0 = std::min(f0cfg, sr / 2.0 / (nh + 1) * 0.98);
    f0 = std::max(5.0, f0);
    uint32_t k0 = std::max<uint32_t>(1, uint32_t(std::lround(f0 * W / sr)));
    double fExact = double(k0) * sr / W;
    double dph = 2 * M_PI * fExact / sr;

    for (int pass = 0; pass < 3; ++pass) {   // 2 warmup + 1 captura
      double ph = 0;
      for (uint32_t off = 0; off < W; off += block) {
        for (uint32_t j = 0; j < block; ++j) { buf[j] = (float)(amp * std::sin(ph)); ph += dph; }
        plugin_.drainPluginEvents();
        plugin_.process(inC, oC, block);
        paceBlock(block);
        if (pass == 2) {
          memcpy(capL.data() + off, oL.data(), block * sizeof(float));
          memcpy(capR.data() + off, oR.data(), block * sizeof(float));
        }
      }
    }
    bool stereo = plugin_.channelsOut() > 1;
    for (uint32_t j = 0; j < W; ++j) {
      float l = capL[j], r = capR[j];
      if (ms && stereo) { wM[j] = 0.5f * (l + r); wS[j] = 0.5f * (l - r); }
      else if (ms)      { wM[j] = l;              wS[j] = 0.f; }
      else              { wM[j] = l;              wS[j] = stereo ? r : l; }
    }

    const std::complex<float> *X = fftW.forward(wM.data());
    auto binMag = [&](const std::complex<float> *Z, uint64_t k) -> double {
      if (k >= fftW.bins()) return 0.0;
      return 2.0 * std::abs(Z[k]) / W;
    };
    double a1 = binMag(X, k0);
    double thdSum = 0.0, sumSq = 0.0;
    std::vector<double> marks; std::vector<std::string> labels;
    for (int h = 2; h <= nh; ++h) {
      uint64_t kh = uint64_t(k0) * h;
      double ah = 0; bool aliased = false;
      if (kh < fftW.bins()) {
        ah = binMag(X, kh);
      } else {
        double fh = double(kh) * sr / W;
        double fold = std::fabs(fh - sr);
        while (fold > sr / 2.0) fold = std::fabs(fold - sr);
        ah = binMag(X, uint64_t(std::lround(fold * W / sr)));
        aliased = true;
      }
      thdSum += ah;
      char lb[32]; snprintf(lb, sizeof lb, "H%d%s", h, aliased ? "!" : "");
      marks.push_back(double(kh) * sr / W);
      labels.push_back(lb);
    }
    for (uint32_t k = 0; k < fftW.bins(); ++k) {
      if (k == k0) continue;
      double m = 2.0 * std::abs(X[k]) / W;
      sumSq += m * m;
    }
    double thd  = a1 > 1e-12 ? thdSum / a1 : 0.0;
    double thdn = a1 > 1e-12 ? std::sqrt(sumSq) / a1 : 0.0;

    // espectros: a = M (o L), b = S (o R); máximos por grupo de 8 bins
    uint32_t bins = fftW.bins();
    std::vector<double> xs; std::vector<float> ys, ys2;
    for (uint32_t k = 0; k < bins; k += 8) {
      double mx = 0;
      for (uint32_t j = k; j < std::min<uint32_t>(k + 8, bins); ++j)
        mx = std::max(mx, (double)std::abs(X[j]));
      xs.push_back(double(k) * sr / W);
      ys.push_back((float)(20.0 * std::log10(2.0 * mx / W + 1e-12)));
    }
    const std::complex<float> *X2 = fftW.forward(wS.data());
    double sThdn = 0.0;
    {
      double a1s = binMag(X2, k0), sq = 0.0;
      for (uint32_t k = 0; k < bins; ++k) {
        if (k == k0) continue;
        double m = 2.0 * std::abs(X2[k]) / W;
        sq += m * m;
      }
      sThdn = a1s > 1e-12 ? std::sqrt(sq) / a1s : 0.0;
      for (uint32_t k = 0; k < bins; k += 8) {
        double mx = 0;
        for (uint32_t j = k; j < std::min<uint32_t>(k + 8, bins); ++j)
          mx = std::max(mx, (double)std::abs(X2[j]));
        ys2.push_back((float)(20.0 * std::log10(2.0 * mx / W + 1e-12)));
      }
    }

    char suffix[64]; suffix[0] = 0;
    if (ms) snprintf(suffix, sizeof suffix, " · THD+N(S)=%.3f%%", sThdn * 100.0);
    char info[256];
    snprintf(info, sizeof info,
             "f=%.0f Hz · nivel %+.1f dB · THD=%.3f%% (%.1f dB) · THD+N=%.3f%% (%.1f dB) · H2=%.1f dB · H3=%.1f dB%s",
             fExact, 20 * std::log10(amp), thd * 100.0, 20 * std::log10(thd > 1e-9 ? thd : 1e-9),
             thdn * 100.0, 20 * std::log10(thdn > 1e-9 ? thdn : 1e-9),
             20 * std::log10(binMag(X, 2 * k0) + 1e-12), 20 * std::log10(binMag(X, 3 * k0) + 1e-12),
             suffix);

    std::lock_guard<std::mutex> g(mtx_);
    cur_.mode = MeasMode::Thd;
    cur_.n = (uint32_t)xs.size();
    cur_.x = std::move(xs); cur_.a = std::move(ys); cur_.b = std::move(ys2);
    cur_.pha.clear(); cur_.phb.clear();
    cur_.viewPhase = false;
    cur_.info = info;
    cur_.marks = std::move(marks);
    cur_.markLabels = std::move(labels);
    cur_.progress = 1.0;
    cur_.serial = ++serial_;
  }
}

// ---------------------------------------------------------------------------
// Dinámica: silencio inicial (s; 0=off) + 3 segmentos de senoidal (pre/debil
// opcional + fuerte + débil). Def.: silencio 1 s + debil 1 s + fuerte 1 s +
// debil 4 s. Envolvente pico de ENTRADA (referencia) y de SALIDA (M si M/S,
// si no L), muestreada a 1 kHz. Ataque/release estimados sobre la envolvente
// de salida de los dos ultimos tramos (fuerte->debil).
// ---------------------------------------------------------------------------
void Engine::runDyn() {
  auto stillMine = [&](MeasMode m) { std::lock_guard<std::mutex> g(mtx_); return mode_ == m; };
  paceReset();
  const uint32_t block = 256;
  const uint32_t envRate = 1000;
  std::vector<float> buf(block), oL(block), oR(block);
  float *oC[2] = {oL.data(), oR.data()};
  float *inC[2] = {buf.data(), buf.data()};  // L=R (mid)

  while (running_ && !quit_) {
      if (!stillMine(MeasMode::Dyn)) break;
    double f0, db[3], du[3], sil; bool ms; DynCrit crit;
    {
      std::lock_guard<std::mutex> g(mtx_);
      f0 = dynFreq_; ms = ms_; sil = dynSil_; crit = dynCrit_;
      for (int i = 0; i < 3; ++i) { db[i] = dynSegDb_[i]; du[i] = dynSegDur_[i]; }
    }
    double sr = plugin_.sampleRate();
    bool stereoOut = plugin_.channelsOut() > 1;
    // segmentos activos: silencio (-999 dB → senoidal de amplitud ~0, la envolvente
    // de entrada marca el suelo) + tramos con dur>0
    double segDbA[4], segDurA[4]; int nseg = 0;
    if (sil > 0.001) { segDbA[nseg] = -999.0; segDurA[nseg++] = sil; }
    for (int i = 0; i < 3; ++i) if (du[i] > 0.001) { segDbA[nseg] = db[i]; segDurA[nseg++] = du[i]; }
    if (nseg == 0) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
    double totalS = 0; for (int i = 0; i < nseg; ++i) totalS += segDurA[i];
    uint32_t total = uint32_t(totalS * sr);
    uint32_t nEnv = uint32_t(totalS * envRate);
    std::vector<float> envIn(nEnv), envOut(nEnv);

    plugin_.reset();
    double ph = 0, dph = 2 * M_PI * f0 / sr;
    uint32_t framesPerEnv = total / (nEnv ? nEnv : 1);
    uint32_t eIdx = 0, envN = 0;
    float pkIn = 0, pkOut = 0;
    double segStart[5]; segStart[0] = 0;
    for (int i = 0; i < nseg; ++i) segStart[i + 1] = segStart[i] + segDurA[i];

    // Cambio de tramo a NIVEL DE SAMPLE, no de bloque. Con block=256 el salto podia
    // llegar hasta 5,3 ms despues del borde declarado, y la ventana de pico de 1 ms
    // que abarcaba el borde guardaba la cresta ANTERIOR: vStart del estimador salia
    // contaminado (leia release 3 ms en vez de 100 ms con el compresor de referencia).
    // Con el corte exacto el borde cae en inicio de ventana de envolvente
    // (framesPerEnv divide a total) y vStart es limpio.
    uint32_t segFr[5];
    for (int i = 0; i <= nseg; ++i) segFr[i] = uint32_t(segStart[i] * sr);
    int si = 0;
    double amp = db2lin(segDbA[0]);
    for (uint32_t off = 0; off < total; off += block) {
      for (uint32_t j = 0; j < block && off + j < total; ++j) {
        if (si < nseg - 1 && off + j >= segFr[si + 1]) { ++si; amp = db2lin(segDbA[si]); }
        buf[j] = (float)(amp * std::sin(ph));
        ph += dph;
        if (ph > 2 * M_PI) ph -= 2 * M_PI;
      }
      plugin_.drainPluginEvents();
      plugin_.process(inC, oC, block);
      paceBlock(block);
      for (uint32_t j = 0; j < block && off + j < total; ++j) {
        float outS = (ms && stereoOut) ? 0.5f * (oL[j] + oR[j]) : oL[j];
        pkIn  = std::max(pkIn,  std::fabs(buf[j]));
        pkOut = std::max(pkOut, std::fabs(outS));
        if (++envN >= framesPerEnv) {
          envN = 0;
          if (eIdx < nEnv) { envIn[eIdx] = pkIn; envOut[eIdx] = pkOut; ++eIdx; }
          pkIn = 0; pkOut = 0;
        }
      }
    }
    std::vector<double> xs(nEnv);
    for (uint32_t i = 0; i < nEnv; ++i) xs[i] = double(i) / envRate;

    // Estimación ataque/release sobre la envolvente de salida de los DOS ultimos
    // tramos (fuerte -> debil). Criterios puros en src/dsp/dyncrit.{h,cpp} (testeados
    // en tests/dyncrit_test.cpp). Dos criterios (selector en la UI / CHIRIMBOLO_DYN_CRIT):
    //   Tau63 (defecto) — constante de tiempo clasica (1-1/e): tiempo en recorrer el
    //          63,2 % del CAMINO |v1 - v0|, donde v0 = regimen JUSTO ANTES del cambio
    //          de tramo y v1 = regimen asentado al final del tramo. Normalizado a la
    //          distancia => ataque (0.1->1.0) y release (1.0->0.1) con el mismo liston.
    //   Band10 — metodo historico: banda +-10 % ALREDEDOR DEL VALOR FINAL. Ojo: eso no
    //          es "el 90 % del camino" para el release (exige ~99 %), de ahi que Band10
    //          de lecturas mas largas que Tau63 (≈ 2,2x en una exponencial pura).
    // Comun a los dos: v1 = MEDIA de la cola del tramo (no un unico sample ruidoso) y
    // si el escalon es infimo (bypass / tramo bajo umbral) => n/d, nunca un 0 ms falso.
    double atkMs = -1, relMs = -1;
    {
      if (nseg >= 2) {
        const uint32_t TAIL_N = 8;   // 8 puntos de envolvente = 8 ms a 1 kHz
        double t0 = segStart[nseg - 2], t1 = segStart[nseg - 1];
        uint32_t i0 = std::min<uint32_t>(uint32_t(t0 * envRate), nEnv);  // fuerte: primer punto
        uint32_t i1 = std::min<uint32_t>(uint32_t(t1 * envRate), nEnv);  // debil final: primer punto
        uint32_t iPrev = nseg >= 3 ? std::min<uint32_t>(uint32_t(segStart[nseg - 3] * envRate), nEnv) : 0;
        double vPre    = dynTailMean(envOut, iPrev, i0, TAIL_N);  // regimen del tramo previo
        // vStart = envolvente JUSTO DESPUES del borde: el salto de amplitud de la senoidal
        // es instantaneo y la celda de ganancia relaja desde ahi (ver dyncrit.h).
        double vStartA = i0 < nEnv ? envOut[i0] : 0.0;            // inicio del tramo fuerte
        double vStartR = i1 < eIdx ? envOut[i1] : 0.0;            // inicio del debil final
        double vStrong = dynTailMean(envOut, i0, i1, TAIL_N);     // asentado en el fuerte
        double vWeak   = dynTailMean(envOut, i1, eIdx, TAIL_N);   // asentado en el debil final
        // CONTROL DE QUE HAYA DINAMICA DE VERDAD: la ganancia (envOut/envIn, se anula
        // el makeup gain y el nivel de la senoidal) debe ser DISTINTA en los dos tramos.
        // Si no, el plugin no comprime (ratio 1, bypass, todo bajo umbral) y lo honesto
        // es n/d, no un 0 ms que parece un ataque rapidismo.
        double inStrong = dynTailMean(envIn, i0, i1, TAIL_N);
        double inWeak   = dynTailMean(envIn, i1, eIdx, TAIL_N);
        double gA = inStrong > 1e-9 ? vStrong / inStrong : 0.0;
        double gB = inWeak   > 1e-9 ? vWeak   / inWeak   : 0.0;
        const bool comp = dynHasStep(gA, gB);
        bool sA = comp && dynHasStep(vStartA, vStrong), sR = comp && dynHasStep(vStartR, vWeak);
        bool iA = comp && dynInstant(vStartA, vStrong, vPre), iR = comp && dynInstant(vStartR, vWeak, vStrong);
        if (crit == DynCrit::Tau63) {
          if (sA) atkMs = dynDistCross(envOut, i0, i1, vStartA, vStrong, 0.632, envRate);
          else if (iA) atkMs = 0.0;                    // sin memoria: mas rapido que 1 ms
          if (sR) relMs = dynDistCross(envOut, i1, eIdx, vStartR, vWeak, 0.632, envRate);
          else if (iR) relMs = 0.0;
        } else {
          if (sA) atkMs = dynBandCross(envOut, i0, i1, vStrong, 0.10, envRate);
          else if (iA) atkMs = 0.0;
          if (sR) relMs = dynBandCross(envOut, i1, eIdx, vWeak, 0.10, envRate);
          else if (iR) relMs = 0.0;
        }
        if (getenv("CHIRIMBOLO_DEBUG"))
          fprintf(stderr, "[dyn] crit=%s nseg=%d nEnv=%u eIdx=%u t0=%.2f t1=%.2f "
                          "vPre=%.4f vStartA=%.4f vStrong=%.4f vStartR=%.4f vWeak=%.4f "
                          "gA=%.4f gB=%.4f comp=%d pasoA=%d pasoR=%d instA=%d instR=%d "
                          "atk=%.1f rel=%.1f\n",
                  crit == DynCrit::Tau63 ? "tau" : "band10", nseg, nEnv, eIdx, t0, t1,
                  vPre, vStartA, vStrong, vStartR, vWeak, gA, gB, (int)comp,
                  (int)sA, (int)sR, (int)iA, (int)iR, atkMs, relMs);
      }
    }

    char atkTxt[32], relTxt[32];
    if (atkMs < 0) snprintf(atkTxt, sizeof atkTxt, "n/d");
    else           snprintf(atkTxt, sizeof atkTxt, "%.0f ms", atkMs);
    if (relMs < 0) snprintf(relTxt, sizeof relTxt, "n/d");
    else           snprintf(relTxt, sizeof relTxt, "%.0f ms", relMs);
    char info[224];
    snprintf(info, sizeof info, "f=%.0f Hz · criterio=%s · ataque~%s · release~%s",
             f0, crit == DynCrit::Tau63 ? "tau 63.2%" : "+-10% (t90)", atkTxt, relTxt);
    char segTxt[128]; segTxt[0] = 0;
    {
      char tmp[48];
      for (int i = 0; i < nseg; ++i) {
        if (segDbA[i] < -500.0)
          snprintf(tmp, sizeof tmp, "%ssilencio %.1fs", i ? " -> " : "", segDurA[i]);
        else
          snprintf(tmp, sizeof tmp, "%s%+.0f dB %.1fs", i ? " -> " : "", segDbA[i], segDurA[i]);
        strncat(segTxt, tmp, sizeof segTxt - strlen(segTxt) - 1);
      }
    }

    std::lock_guard<std::mutex> g(mtx_);
    cur_.mode = MeasMode::Dyn;
    cur_.n = nEnv;
    cur_.x = std::move(xs);
    cur_.a = std::move(envIn);   // envolvente de ENTRADA (referencia)
    cur_.b = std::move(envOut);  // envolvente de SALIDA (L o M)
    cur_.pha.clear(); cur_.phb.clear();
    cur_.viewPhase = false;
    char full[320];
    snprintf(full, sizeof full, "%s · %s", segTxt, info);
    cur_.info = full;
    std::vector<double> marks(segStart + 1, segStart + nseg);
    cur_.marks = std::move(marks);
    cur_.markLabels = {"cambio"};
    cur_.progress = 1.0;
    cur_.serial = ++serial_;
  }
}

// ---------------------------------------------------------------------------
// Curva de transferencia ("compresion curve" / dinámica estática):
// senoidal de frecuencia fija cuyo NIVEL se barre en pasos de X dB, como hace
// Plugin Doctor (Ramp) y las medidas "compression curve" de Audio Precision.
// Para cada nivel: 60 % del tiempo por punto de ASENTAMIENTO (más largo que
// el ataque: error pagado clásico si se mide antes de asentar) y 40 % de
// medición de la amplitud PEAK de salida. La rampa sube (curva a, azul) y
// baja (curva b, rojo): la separación entre ambas revela histéresis/release
// (clavo en puertas con histéresis).
// ---------------------------------------------------------------------------
void Engine::runTransfer() {
  auto stillMine = [&](MeasMode m) { std::lock_guard<std::mutex> g(mtx_); return mode_ == m; };
  paceReset();
  const uint32_t block = 256;
  std::vector<float> buf(block), oL(block), oR(block);
  float *oC[2] = {oL.data(), oR.data()};
  float *inC[2] = {buf.data(), buf.data()};  // L=R (mid)

  // Curva PERSISTENTE (criterio del barrido EQ): se pre-dimensiona SOLO al
  // cambiar la configuración y cada pasada pisa sus puntos sobre los anteriores
  // — la curva nunca se borra entera (error pagado: borrar en cada rampa dejaba
  // la pantalla vacía un rato; lo pidió el usuario 1-dic).
  std::vector<double> xs;
  std::vector<float> up, dn;
  int nPts = 0;
  double lastF = -1, lastFrom = 1e30, lastTo = 1e30, lastStep = -1, lastMs = -1, lastSr = -1;
  bool lastMsCh = false;

  while (running_ && !quit_) {
    if (!stillMine(MeasMode::Transfer)) break;
    double f0, from, to, step, msPt; bool ms;
    {
      std::lock_guard<std::mutex> g(mtx_);
      f0 = trFreq_; from = trFrom_; to = trTo_; step = trStep_; msPt = trMs_; ms = ms_;
    }
    double sr = plugin_.sampleRate();
    bool stereoOut = plugin_.channelsOut() > 1;
    double f = std::min(f0, sr / 2.0 * 0.9);
    f = std::max(5.0, f);
    double dph = 2 * M_PI * f / sr;

    nPts = int(std::floor((to - from) / step + 1e-9)) + 1;
    nPts = std::max(2, std::min(1200, nPts));

    // tiempos por punto: 60 % asentamiento + 40 % medición (en bloques)
    uint32_t settleB = uint32_t(sr * msPt * 0.0006 / block); if (!settleB) settleB = 1;
    uint32_t measB   = uint32_t(sr * msPt * 0.0004 / block); if (!measB) measB = 1;

    bool cfgChanged = (f != lastF || from != lastFrom || to != lastTo ||
                       step != lastStep || msPt != lastMs || sr != lastSr || ms != lastMsCh);
    if (cfgChanged) {
      lastF = f; lastFrom = from; lastTo = to; lastStep = step; lastMs = msPt;
      lastSr = sr; lastMsCh = ms;
      xs.assign(nPts, 0.0);
      for (int i = 0; i < nPts; ++i) xs[i] = from + i * step;
      up.assign(nPts, NAN); dn.assign(nPts, NAN);   // NaN = punto aún sin medir
      std::lock_guard<std::mutex> g(mtx_);
      cur_.mode = MeasMode::Transfer;
      cur_.n = (uint32_t)nPts;
      cur_.x = xs; cur_.a = up; cur_.b = dn;
      cur_.pha.clear(); cur_.phb.clear();
      cur_.viewPhase = false;
      cur_.marks.clear(); cur_.markLabels.clear();
      cur_.progress = 0.0;
      cur_.info = "";
      cur_.serial = ++serial_;
    }

    plugin_.reset();
    double ph = 0;
    bool restartSr = false;

    auto measurePoint = [&](double dbIn, double &outDb) {
      double amp = db2lin(dbIn);
      auto fillAndProcess = [&](bool track, double &pk) {
        for (uint32_t j = 0; j < block; ++j) {
          buf[j] = (float)(amp * std::sin(ph));
          ph += dph; if (ph > 2 * M_PI) ph -= 2 * M_PI;
        }
        plugin_.drainPluginEvents();
        plugin_.process(inC, oC, block);
        paceBlock(block);
        if (track) {
          for (uint32_t j = 0; j < block; ++j) {
            float s = (ms && stereoOut) ? 0.5f * (oL[j] + oR[j]) : oL[j];
            double a = std::fabs(s);
            if (a > pk) pk = a;
          }
        }
      };
      for (uint32_t b = 0; b < settleB; ++b) { fillAndProcess(false, outDb); if (quit_) return; }
      double pk = 0;
      for (uint32_t b = 0; b < measB; ++b) { fillAndProcess(true, pk); if (quit_) return; }
      outDb = 20.0 * std::log10(pk > 1e-9 ? pk : 1e-9);
    };

    auto publish = [&](double prog) {
      char info[256];
      snprintf(info, sizeof info,
               "senoidal %.0f Hz - rampa de %+.0f a %+.0f dB - paso %.2f dB - %.0f ms/pto - sube=azul, baja=rojo: la separación = histéresis/release",
               f, from, to, step, msPt);
      std::lock_guard<std::mutex> g(mtx_);
      cur_.mode = MeasMode::Transfer;
      cur_.n = (uint32_t)nPts;
      cur_.x = xs; cur_.a = up; cur_.b = dn;
      cur_.viewPhase = false;
      cur_.info = info;
      cur_.progress = prog;
      cur_.serial = ++serial_;
    };

    for (int pass = 0; pass < 2 && running_ && !quit_; ++pass) {
      for (int k = 0; k < nPts && running_ && !quit_; ++k) {
        {
          std::lock_guard<std::mutex> g(mtx_);
          if (mode_ != MeasMode::Transfer) return;
          if (srDirty_) { restartSr = true; break; }
        }
        int i = pass == 0 ? k : nPts - 1 - k;   // sube, luego baja
        double outDb = -180.0;
        measurePoint(xs[i], outDb);
        if (quit_) return;
        if (pass == 0) up[i] = (float)outDb; else dn[i] = (float)outDb;
        publish((pass + double(k + 1) / nPts) / 2.0);
      }
      if (restartSr) break;
    }
    if (restartSr) continue;   // sr cambió: reactiva el bucle principal y reinicia la rampa

    publish(1.0);
    // rampa completa: mantener la curva en pantalla y no repetir
    // instantáneamente — un respiro corto antes de la siguiente pasada
    for (int s = 0; s < 50 && running_ && !quit_; ++s)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

}  // namespace chirimbolo
