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
      default:
        // m6 (THD) y m7 (Dinámica): aún no implementado; no quemar CPU
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        break;
    }
  }
}

// ---------------------------------------------------------------------------
// EQ por impulso: H(f) = FFT(salida) / A_imp   (espectro del impulso: plano,
// módulo A). Sin ventana: la respuesta al impulso se transforma tal cual.
// ---------------------------------------------------------------------------
void Engine::runEqImpulse() {
  const uint32_t block = 256;
  uint32_t n = 0;
  std::vector<float> inL, inR, outL, outR, capL, capR;
  RealFft *fftL = nullptr, *fftR = nullptr;
  uint32_t lastN = 0;

  while (running_ && !quit_) {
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

    float *inC[2]  = {inL.data(), inR.data()};
    float *outC[2] = {outL.data(), outR.data()};
    for (uint32_t off = 0; off < n; off += block) {
      outL.assign(block, 0.f); outR.assign(block, 0.f);
      plugin_.process(inC, outC, block);
      memcpy(capL.data() + off, outL.data(), block * sizeof(float));
      memcpy(capR.data() + off, outR.data(), block * sizeof(float));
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
      std::complex<double> M, S;
      if (ms_) {
        M = 0.5 * (std::complex<double>(XL[k]) + std::complex<double>(XR[k]));
        S = 0.5 * (std::complex<double>(XL[k]) - std::complex<double>(XR[k]));
      } else {
        M = XL[k]; S = XR[k];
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
  const uint32_t win = 4096;
  const uint32_t block = 256;
  auto hann = makeHann(win);
  double wsum = 0; for (float w : hann) wsum += w;
  RealFft fftW(win);
  std::vector<float> capL(win), capR(win);

  while (running_ && !quit_) {
    double f1, f2; bool log; double amp; bool ms; double sr;
    {
      std::lock_guard<std::mutex> g(mtx_);
      f1 = sweepF1_; f2 = sweepF2_; log = sweepLog_;
      amp = db2lin(impulseDb_); ms = ms_; sr = plugin_.sampleRate();
    }
    f1 = std::max(f1, 10.0);
    f2 = std::min(f2, sr / 2.0 * 0.98);
    const int steps = 120;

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
      for (uint32_t j = 0; j < win; ++j) {
        float l = capL[j] * hann[j], r = capR[j] * hann[j];
        if (ms) { wM[j] = 0.5f * (l + r); wS[j] = 0.5f * (l - r); }
        else    { wM[j] = l; wS[j] = r; }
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

}  // namespace plugdoc
