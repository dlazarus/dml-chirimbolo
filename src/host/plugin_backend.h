// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — interfaz común de plugin medible (m9)
// El motor de medición (src/dsp/measurement.*) y la UI solo ven ESTA interfaz;
// los backends reales (CLAP, VST2, luego VST3/LV2) la implementan. Así el motor
// no cambia cuando añada formatos.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace chirimbolo {

struct ParamInfo {
  uint32_t    id     = 0;
  std::string name;
  std::string unit;
  double      min    = 0;
  double      max    = 1;
  double      def    = 0;
  bool        discrete = false;
  bool        automatable = true;
};

struct ParamEvent {           // evento de parámetro en ambas direcciones
  uint32_t id;
  double   value;             // normalizado 0..1
};

class PluginBackend {
public:
  virtual ~PluginBackend() = default;

  // --- carga / descarga ---
  virtual bool load(const std::string &path, std::string &err) = 0;
  virtual void unload() = 0;
  virtual bool isLoaded() const = 0;

  // --- metadatos ---
  virtual const char *backendName() const = 0;   // "CLAP", "VST2", …
  virtual std::string pluginName() const = 0;
  virtual std::string pluginId() const = 0;
  virtual std::string vendor() const = 0;

  // --- activación / proceso ---
  virtual bool activateAt(double sampleRate, uint32_t minFrames, uint32_t maxFrames) = 0;
  virtual bool start() = 0;
  virtual void stop() = 0;
  virtual void reset() = 0;
  virtual void deactivate() = 0;
  virtual bool isActive() const = 0;
  virtual double sampleRate() const = 0;
  virtual uint32_t audioInputs() const = 0;
  virtual uint32_t audioOutputs() const = 0;
  virtual uint32_t channelsIn() const = 0;
  virtual uint32_t channelsOut() const = 0;
  virtual uint32_t latency() const = 0;

  // Procesa un bloque. in/out son punteros a canales; frames <= lo dado en
  // activateAt. Debe aplicar antes los parámetros encolados con queueParam.
  virtual void process(float *const *inCh, float *const *outCh, uint32_t frames) = 0;

  // --- parámetros (id = índice; value NORMALIZADO 0..1) ---
  virtual const std::vector<ParamInfo> &params() const = 0;
  // Id NATIVO del formato para ese índice (VST3 ParamID, CLAP clap_id, …) en texto legible.
  // Vacío cuando el id nativo coincide con el índice (VST2) o el formato no expone ninguno.
  // Sirve para imprimir el mapeo índice ↔ id real (m9/fm2): la interfaz siempre habla por índice.
  virtual std::string nativeParamId(uint32_t index) const { (void)index; return {}; }
  // true si los ParamInfo.id que devuelve este backend SON ya el id nativo del formato
  // (CLAP: clap_id). false si el id que ve el host es un índice (VST3, VST2, LV2).
  virtual bool paramsIdIsNative() const { return false; }
  virtual double getParam(uint32_t id) = 0;
  virtual void   queueParam(uint32_t id, double value) = 0;
  virtual std::string paramText(uint32_t id, double v) = 0;
  // Eventos emitidos por el plugin (arrastre de knobs en su GUI)
  virtual std::vector<ParamEvent> drainPluginEvents() = 0;

  // --- estado en memoria (opcional) ---
  virtual bool saveState(std::string &out) { (void)out; return false; }
  virtual bool loadState(const std::string &in) { (void)in; return false; }

  // --- GUI embebida en X11 (opcional) ---
  virtual bool guiSupportsX11(bool floating = false) const = 0;
  virtual bool guiCreate(bool floating = false) = 0;
  virtual bool guiAttachX11(uint64_t parentWindowXid) = 0;
  virtual bool guiGetSize(uint32_t &w, uint32_t &h) const = 0;
  virtual bool guiShow() = 0;
  virtual bool guiHide() = 0;
  virtual void guiDestroy() = 0;
  virtual bool guiCreated() const = 0;
  // algunos formatos necesitan que el host llame a su "idle" con frecuencia
  virtual void guiIdle() {}
};

// Factory por extensión de archivo. Devuelve nullptr + err si no hay backend.
std::unique_ptr<PluginBackend> makeBackend(const std::string &path, std::string &err);

// Descarga de la librería del plugin al expulsarlo: los backends llaman a ESTO en vez de
// dlclose(). Motivo (hallazgo 05-dic-2026, core en la GUI al «expulsar» TDR Nova VST3):
// los plugins con hebras propias siguen corriendo un rato tras setActive(false) y, si se
// les desmapea el código debajo, petan con SIGSEGV en una dirección ya ida. Los host
// reales (REAPER, Bitwig, yabridge) no descargan nunca el .so de un plugin: guardamos el
// handle y dejamos que el mapa muera con el proceso. Cuesta ~MBs por plugin distinto.
void keepLibraryLoaded(void *lib);

}  // namespace chirimbolo
