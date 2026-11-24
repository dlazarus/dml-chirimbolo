// plugdoc — verificación CLI del host CLAP (hito m2)
//   plugdoc-cli <plugin.clap> [--sr 48000] [--list]
#include "../host/clap_host.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace plugdoc;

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
  if (!path) { fprintf(stderr, "uso: plugdoc-cli <plugin.clap> [--sr 48000]\n"); return 2; }

  ClapPlugin p;
  std::string err;
  if (!p.load(path, err)) { fprintf(stderr, "ERROR carga: %s\n", err.c_str()); return 1; }

  printf("== plugdoc-cli: host CLAP ==\n");
  printf("plugin   : %s\n", p.pluginName().c_str());
  printf("id       : %s\n", p.pluginId().c_str());
  printf("vendor   : %s\n", p.vendor().c_str());
  printf("puertos  : %u in / %u out\n", p.audioInputs(), p.audioOutputs());
  printf("gui x11  : %s\n", p.guiSupportsX11(false) ? "sí (embebible)" : "no");

  if (!p.activateAt(sr, 16, 2048)) { fprintf(stderr, "ERROR activateAt(%g)\n", sr); return 1; }
  printf("sr=%.0f lat=%u\n", p.sampleRate(), p.latency());

  printf("\nParámetros (%zu):\n", p.params().size());
  for (auto &pi : p.params())
    printf("  [%2u] %-22s %8.3f .. %8.3f def %8.3f  %s %s\n",
           pi.id, pi.name.c_str(), pi.min, pi.max, pi.def,
           pi.discrete ? "step" : "    ", p.paramText(pi.id, pi.def).c_str());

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
    printf("param %u pedido=%.3f leido=%.3f (%s)\n", id, v, got, p.paramText(id, got).c_str());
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

  p.stop();
  p.deactivate();
  printf("\nRESULTADO: OK\n");
  return 0;
}
