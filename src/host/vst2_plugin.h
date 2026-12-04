// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — backend VST2 (ABI 2.4 nativa de Linux: .so con VSTPluginMain)
// Implementa PluginBackend. La GUI se pide con effEditOpen(parent = XID x11),
// que es la convención VST2 en Linux; los plugins de Cockos usan SWELL y pueden
// no acatar el reparenteo (se intenta además "secuestrar" su ventana superior).
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include <dlfcn.h>

#include "host/plugin_backend.h"
#include "host/vst2_abi.h"

namespace chirimbolo {

class Vst2Plugin : public PluginBackend {
public:
  Vst2Plugin() = default;
  ~Vst2Plugin() override { unload(); }
  Vst2Plugin(const Vst2Plugin &) = delete;
  Vst2Plugin &operator=(const Vst2Plugin &) = delete;

  bool load(const std::string &path, std::string &err) override;
  void unload() override;
  bool isLoaded() const override { return eff_ != nullptr; }

  const char *backendName() const override { return "VST2"; }
  std::string pluginName() const override { return name_; }
  std::string pluginId() const override;
  std::string vendor() const override { return vendor_; }

  bool activateAt(double sampleRate, uint32_t minFrames, uint32_t maxFrames) override;
  bool start() override;
  void stop() override;
  void reset() override;
  void deactivate() override;
  bool isActive() const override { return active_; }
  double sampleRate() const override { return sampleRate_; }
  uint32_t audioInputs() const override { return eff_ ? (uint32_t)eff_->numInputs : 0; }
  uint32_t audioOutputs() const override { return eff_ ? (uint32_t)eff_->numOutputs : 0; }
  uint32_t channelsIn() const override { return audioInputs(); }
  uint32_t channelsOut() const override { return audioOutputs(); }
  uint32_t latency() const override;

  void process(float *const *inCh, float *const *outCh, uint32_t frames) override;

  const std::vector<ParamInfo> &params() const override { return params_; }
  // VST2 identifica sus parámetros POR ÍNDICE: el id de la interfaz ya es el nativo.
  bool paramsIdIsNative() const override { return true; }
  double getParam(uint32_t id) override;
  void   queueParam(uint32_t id, double value) override;
  std::string paramText(uint32_t id, double v) override;
  std::vector<ParamEvent> drainPluginEvents() override;

  bool saveState(std::string &out) override;
  bool loadState(const std::string &in) override;

  bool guiSupportsX11(bool floating = false) const override;
  bool guiCreate(bool floating = false) override;
  bool guiAttachX11(uint64_t parentWindowXid) override;
  bool guiGetSize(uint32_t &w, uint32_t &h) const override;
  bool guiShow() override;
  bool guiHide() override;
  void guiDestroy() override;
  bool guiCreated() const override { return guiOpen_; }
  void guiIdle() override;

  // tamaño que el plugin ha pedido con audioMasterSizeWindow (0 = sin pedir)
  bool requestedSize(uint32_t &w, uint32_t &h) const;

private:
  // trampolín estático: chirimbolo hospeda UN plugin a la vez
  static Vst2Plugin *self_;
  static vst_iptr masterTramp(AEffect *e, vst_i32 op, vst_i32 index,
                              vst_iptr value, void *ptr, float opt);
  vst_iptr master(vst_i32 op, vst_i32 index, vst_iptr value, void *ptr, float opt);
  vst_iptr disp(vst_i32 op, vst_i32 index, vst_iptr value, void *ptr, float opt = 0.f);
  void refreshParams();
  void flushParams();

  using main_fn = AEffect *(*)(audio_master_cb);

  void       *lib_ = nullptr;
  AEffect    *eff_ = nullptr;
  std::string path_, name_, vendor_;
  uint32_t    uniqueId_ = 0, vstVer_ = 0;
  bool        active_ = false, running_ = false, guiOpen_ = false;
  double      sampleRate_ = 48000.0;
  uint32_t    blockSize_ = 256, minFrames_ = 16, maxFrames_ = 4096;
  std::vector<ParamInfo> params_;

  // buffers de canales del host (VST2 usa float** con punteros internos del
  // plugin: hay que pasarle punteros estables → copiamos en in_ y sacamos de out_)
  std::vector<float>  inMem_, outMem_;
  std::vector<float*> inPtr_, outPtr_;

  std::mutex mtx_;
  std::vector<ParamEvent> pending_;      // host → plugin
  std::vector<ParamEvent> fromPlugin_;   // plugin → host
  bool     paramBatchActive_ = false;
  TimeInfo time_{};
  char     dirBuf_[1024] = {0};
  uint32_t reqW_ = 0, reqH_ = 0;
  bool     sizeDirty_ = false;

  // GUI
  VstRect *rect_ = nullptr;
  uint32_t  guiW_ = 0, guiH_ = 0;
  uint64_t  parentXid_ = 0;
  bool      reparented_ = false;
  uint64_t  editorWin_ = 0;   // Window X11 del editor (si lo secuestramos)
};

}  // namespace chirimbolo
