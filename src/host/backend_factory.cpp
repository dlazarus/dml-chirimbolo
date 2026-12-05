// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// Factory de backends por extensión de archivo (m9).
#include "host/plugin_backend.h"
#include "host/clap_host.h"
#include "host/vst2_plugin.h"
#if CHIRIMBOLO_HAVE_VST3
#include "host/vst3_plugin.h"
#endif
#if CHIRIMBOLO_HAVE_LV2
#include "host/lv2_plugin.h"
#endif

#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

namespace chirimbolo {

// Ver la declaracion en plugin_backend.h: NUNCA dlclose, solo guardamos el handle.
void keepLibraryLoaded(void *lib) {
  static std::vector<void *> keep;
  if (lib) keep.push_back(lib);
}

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
#if CHIRIMBOLO_HAVE_VST3
    return std::make_unique<Vst3Plugin>();   // .vst3 es un DIRECTORIO (se resuelve el .so interno)
#else
    err = "backend VST3 no compilado: faltan third_party/vst3-include (ejecuta ./build.sh)";
    return nullptr;
#endif
  }
  // LV2: el sujeto es la CARPETA del bundle (manifest.ttl + .so), no un fichero
  if (endsWith(low, ".lv2") || low.find(".lv2/") != std::string::npos) {
#if CHIRIMBOLO_HAVE_LV2
    return std::make_unique<Lv2Plugin>();
#else
    err = "backend LV2 no compilado: falta lilv (sudo pacman -S lilv) y volver a configurar CMake";
    return nullptr;
#endif
  }

  // VST2 nativo de Linux: .so (típicamente *.vst.so) y, si alguien lo intenta, .dll
  if (endsWith(low, ".so") || endsWith(low, ".vst") || endsWith(low, ".dll"))
    return std::make_unique<Vst2Plugin>();

  err = "no hay backend para esta ruta (.clap, .vst3, .so/.vst = VST2)";
  return nullptr;
}

}  // namespace chirimbolo
