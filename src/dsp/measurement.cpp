// SPDX-License-Identifier: GPL-3.0-or-later
// plugdoc — Copyright (C) 2026 Dani

#include "measurement.h"
#include "dsp/fft.h"

#include <chrono>
#include <cmath>
#include <cstring>

namespace plugdoc {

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
void Engine::setSweepSteps(int s) {
  std::lock_guard<std::mutex> g(mtx_);
  sweepSteps_ = std::max(30, std::min(480, s));
}
void Engine::requestSampleRate(double sr) {
  std::lock_guard<std::mutex> g(mtx_);
  reqSr_ = sr; srDirty_ = true;
}

Curves Engine::snapshot() {
  std::lock_guard<std::mutex> g(mtx_);
  return cur_;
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
// EQ por barrido por pasos: en cada frecuencia, 10 ciclos de senoidal; se
// mide la amplitud del fundamental con ventana Hann sobre los últimos
// samples (ganancia coherente de Hann = 0.5 → amplitud = 2|X[k]|/sum(w)).
// ---------------------------------------------------------------------------
void Engine::runEqSweep() {
  auto stillMine = [&](MeasMode m) { std::lock_guard<std::mutex> g(mtx_); return mode_ == m; };
  const uint32_t win = 4096;
  const uint32_t block = 256;
  auto hann = makeHann(win);
  double wsum = 0; for (float w : hann) wsum += w;
  RealFft fftW(win);
  std::vector<float> capL(win), capR(win);

  while (running_ && !quit_) {
    double f1, f2; bool log; double amp; bool ms; double sr; int steps;
    {
      std::lock_guard<std::mutex> g(mtx_);
      f1 = sweepF1_; f2 = sweepF2_; log = sweepLog_;
      amp = db2lin(impulseDb_); ms = ms_; sr = plugin_.sampleRate();
      steps = sweepSteps_;
    }
    f1 = std::max(f1, 10.0);
    f2 = std::min(f2, sr / 2.0 * 0.98);

    std::vector<double> xs; std::vector<float> as, bs;
    for (int i = 0; i < steps && running_ && !quit_; ++i) {
      {
        std::lock_guard<std::mutex> g(mtx_);
        if (mode_ != MeasMode::EqSweep) return;  // la UI cambió de modo: salir ya
      }
      double f = log ? f1 * std::pow(f2 / f1, double(i) / (steps - 1))
                     : f1 + (f2 - f1) * double(i) / (steps - 1);
      uint32_t periods = 10;
      uint32_t frames = std::max<uint32_t>(block,
          uint32_t(std::ceil(periods * sr / f / block) * block));
      frames = std::min<uint32_t>(frames, 65536u);
      // entrada: senoidal en L y R con fase continua desde 0
      std::vector<float> bL(frames), bR(frames);
      std::vector<float> oL(block), oR(block);
      // (bL/bR se rellenan bloque a bloque en la posición 0: punteros fijos OK)
      float *inC[2] = {bL.data(), bR.data()};
      float *oC[2]  = {oL.data(), oR.data()};

      double ph = 0;
      double dph = 2 * M_PI * f / sr;
      for (uint32_t off = 0; off < frames; off += block) {
        for (uint32_t j = 0; j < block; ++j) {
          bL[j] = bR[j] = (float)(amp * std::sin(ph));
          ph += dph;
        }
        plugin_.drainPluginEvents();
        plugin_.process(inC, oC, block);
        // descartar todo menos los últimos win samples
        if (off + block > frames - win) {
          uint32_t base = off;  // este bloque ocupa [off, off+block)
          uint32_t from = (frames - win > base) ? frames - win - base : 0;
          uint32_t dst = (frames - win > base) ? 0 : base - (frames - win);
          uint32_t cnt = block - from;
          if (dst + cnt > win) cnt = win - dst;
          memcpy(capL.data() + dst, oL.data() + from, cnt * sizeof(float));
          memcpy(capR.data() + dst, oR.data() + from, cnt * sizeof(float));
        }
      }
      // ventana + FFT por canal, combinando M/S si toca
      std::vector<float> wM(win), wS(win);
      bool stereo = plugin_.channelsOut() > 1;
      for (uint32_t j = 0; j < win; ++j) {
        float l = capL[j] * hann[j], r = capR[j] * hann[j];
        if (ms && stereo)      { wM[j] = 0.5f * (l + r); wS[j] = 0.5f * (l - r); }
        else if (ms)           { wM[j] = l;              wS[j] = 0.f; }
        else                   { wM[j] = l;              wS[j] = stereo ? r : l; }
      }
      auto peakNear = [&](const std::complex<float> *X, double f0) {
        uint32_t k0 = uint32_t(std::lround(f0 * win / sr));
        uint32_t lo = k0 > 3 ? k0 - 3 : 0, hi = std::min<uint32_t>(fftW.bins() - 1, k0 + 3);
        double best = 0;
        for (uint32_t k = lo; k <= hi; ++k) best = std::max(best, (double)std::abs(X[k]));
        return 2.0 * best / wsum;   // amplitud coherente (Hann coh. gain 0.5)
      };
      double aM = peakNear(fftW.forward(wM.data()), f);
      double aS = peakNear(fftW.forward(wS.data()), f);

      xs.push_back(f);
      as.push_back((float)(20.0 * std::log10(aM > 1e-9 ? aM / amp : 1e-12)));
      bs.push_back((float)(20.0 * std::log10(aS > 1e-9 ? aS / amp : 1e-12)));

      std::lock_guard<std::mutex> g(mtx_);
      cur_.mode = MeasMode::EqSweep;
      cur_.n = (uint32_t)xs.size();
      cur_.x = xs; cur_.a = as; cur_.b = bs;
      cur_.pha.clear(); cur_.phb.clear();
      cur_.viewPhase = false;
      cur_.progress = double(i + 1) / steps;
      cur_.serial = ++serial_;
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
// Dinámica: 3 segmentos de senoidal (pre opcional + fuerte + débil).
// Envolvente pico de ENTRADA (referencia) y de SALIDA (M si M/S, si no L),
// muestreada a 1 kHz. Lecturas de ataque/release estimadas sobre la envolvente.
// ---------------------------------------------------------------------------
void Engine::runDyn() {
  auto stillMine = [&](MeasMode m) { std::lock_guard<std::mutex> g(mtx_); return mode_ == m; };
  const uint32_t block = 256;
  const uint32_t envRate = 1000;
  std::vector<float> buf(block), oL(block), oR(block);
  float *oC[2] = {oL.data(), oR.data()};
  float *inC[2] = {buf.data(), buf.data()};  // L=R (mid)

  while (running_ && !quit_) {
      if (!stillMine(MeasMode::Dyn)) break;
    double f0, db[3], du[3]; bool ms;
    {
      std::lock_guard<std::mutex> g(mtx_);
      f0 = dynFreq_; ms = ms_;
      for (int i = 0; i < 3; ++i) { db[i] = dynSegDb_[i]; du[i] = dynSegDur_[i]; }
    }
    double sr = plugin_.sampleRate();
    bool stereoOut = plugin_.channelsOut() > 1;
    // segmentos activos: (dur>0)
    double segDbA[3], segDurA[3]; int nseg = 0;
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
    double segStart[4]; segStart[0] = 0;
    for (int i = 0; i < nseg; ++i) segStart[i + 1] = segStart[i] + segDurA[i];

    for (uint32_t off = 0; off < total; off += block) {
      double tSec = double(off) / sr;
      int si = 0; while (si < nseg - 1 && tSec >= segStart[si + 1]) ++si;
      double amp = db2lin(segDbA[si]);
      for (uint32_t j = 0; j < block && off + j < total; ++j) {
        buf[j] = (float)(amp * std::sin(ph));
        ph += dph;
        if (ph > 2 * M_PI) ph -= 2 * M_PI;
      }
      plugin_.drainPluginEvents();
      plugin_.process(inC, oC, block);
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

    // estimación ataque/release sobre la envolvente de salida (±10 % del valor
    // de régimen del tramo correspondiente)
    double atkMs = -1, relMs = -1;
    {
      double tForte = segStart[nseg - (nseg >= 2 ? 2 : 1)];  // inicio del penúltimo (fuerte) si hay >=2
      if (nseg >= 2) {
        // fuerte = penúltimo segmento, débil = último
        double t0 = segStart[nseg - 2], t1 = segStart[nseg - 1], tEnd = totalS;
        double endStrong = envOut[std::min<uint32_t>((uint32_t)(t1 * envRate) - 1, nEnv - 1)];
        double endWeak   = envOut[std::min<uint32_t>(eIdx - 1, nEnv - 1)];  // último relleno
        if (getenv("PLUGDOC_DEBUG")) fprintf(stderr, "[dyn] nseg=%d nEnv=%u eIdx=%u t0=%.2f t1=%.2f endS=%.4f endW=%.4f\n", nseg, nEnv, eIdx, t0, t1, endStrong, endWeak);
        for (uint32_t i = (uint32_t)(t0 * envRate); i < (uint32_t)(t1 * envRate) && i < nEnv; ++i)
          if (std::fabs(envOut[i] - endStrong) <= 0.1 * std::max(endStrong, 1e-9)) {
            atkMs = std::max(0.0, (double(i) / envRate - t0) * 1000.0);  // ojo: double, no enteros
            break;
          }
        for (uint32_t i = (uint32_t)(t1 * envRate); i < eIdx && i < nEnv; ++i)
          if (std::fabs(envOut[i] - endWeak) <= 0.1 * std::max(endWeak, 1e-9)) {
            relMs = std::max(0.0, (double(i) / envRate - t1) * 1000.0);
            break;
          }
      }
    }

    char atkTxt[32], relTxt[32];
    if (atkMs < 0) snprintf(atkTxt, sizeof atkTxt, "n/d");
    else           snprintf(atkTxt, sizeof atkTxt, "%.0f ms", atkMs);
    if (relMs < 0) snprintf(relTxt, sizeof relTxt, "n/d");
    else           snprintf(relTxt, sizeof relTxt, "%.0f ms", relMs);
    char info[224];
    snprintf(info, sizeof info, "f=%.0f Hz · ataque~%s · release~%s",
             f0, atkTxt, relTxt);
    char segTxt[128]; segTxt[0] = 0;
    {
      char tmp[48];
      for (int i = 0; i < nseg; ++i) {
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

}  // namespace plugdoc
