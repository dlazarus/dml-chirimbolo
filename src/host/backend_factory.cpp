// SPDX-License-Identifier: GPL-3.0-or-later
// Plugómetro — Copyright (C) 2026 Dani

// Factory de backends por extensión de archivo (m9).
#include "host/plugin_backend.h"
#include "host/clap_host.h"
#include "host/vst2_plugin.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace plugometro {

static bool endsWith(const std::string &s, const char *suf) {
  size_t n = std::strlen(suf);
  return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

std::unique_ptr<PluginBackend> makeBackend(const std::string &path, std::string &err) {
  std::string low = path;
  std::transform(low.begin(), low.end(), low.begin(),
                 [](unsigned char c) { return (char)std::tolower(c); });

  if (endsWith(low, ".clap")) return std::make_unique<ClapPlugin>();

  if (endsWith(low, ".vst3") || low.find(".vst3/") != std::string::npos ||
      low.find(".vst3\\") != std::string::npos) {
    err = "backend VST3 todavía no implementado (m9)";
    return nullptr;
  }
  if (endsWith(low, ".lv2")) { err = "backend LV2 todavía no implementado"; return nullptr; }

  // VST2 nativo de Linux: .so (típicamente *.vst.so) y, si alguien lo intenta, .dll
  if (endsWith(low, ".so") || endsWith(low, ".vst") || endsWith(low, ".dll"))
    return std::make_unique<Vst2Plugin>();

  err = "no hay backend para esta ruta (.clap, .so/.vst = VST2, .vst3 pendiente)";
  return nullptr;
}

}  // namespace plugometro
