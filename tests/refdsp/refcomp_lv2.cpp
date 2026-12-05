// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// refcomp_lv2.cpp — envoltorio LV2 del compresor de referencia (m9/fm6).
//
// Mismo DSP (refcomp_dsp.h) que las otras tres envolturas. Lo que cambia de VST2/VST3 es el
// sistema de unidades y el modelo de puertos, y es justo lo que queremos ejercitar:
//  - LV2 no tiene "parametros": hay PUERTOS. Los knobs son puertos de clase ControlPort cuyo
//    valor es el NUMERO DESNUDO en las unidades del manifest (ms, dB, ratio) — ni normalizado
//    (VST2/VST3) ni con clap_id (CLAP): un tercer idioma.
//  - el host escribe en el puerto antes de cada bloque; aqui lo leemos a principio de bloque
//    (ritmo de control, que es lo que declara ControlPort).
//  - no hay "activate con sr": el sr llega en instantiate(); run() procesa N muestras.
//  - el manifest.ttl es OBLIGATORIO: sin el, lilv no ve el bundle (no hay factory que
//    enumerar, al reves que en CLAP/VST3).
#include "refcomp_dsp.h"

#include <lv2/core/lv2.h>

#include <cmath>
#include <cstring>

#define REF_URI "http://dml.labs/plugins/refcomp"

namespace {

// Orden de puertos: el del manifest.ttl (0-1 audio in, 2-3 audio out, 4-9 knobs).
enum {
  P_IN_L = 0, P_IN_R = 1, P_OUT_L = 2, P_OUT_R = 3,
  P_CTL0 = 4,                       // primer knob (refdsp::P_THRESH)
  N_PORTS = P_CTL0 + refdsp::P_COUNT,
  P_GAIN  = N_PORTS                      // lv2:index 10 (ControlPort de SALIDA)
};

struct Inst {
  refdsp::RefCompDsp dsp;
  float *in[2] = {nullptr, nullptr};    // el ABI pasa void* a los dos lados; la lectura de
  float *out[2] = {nullptr, nullptr};   //   los inputs se hace via const_cast en run()
  const float *ctl[refdsp::P_COUNT] = {};
  float       *gainOut = nullptr;        // puerto de control de SALIDA: ganancia aplicada en dB
};

LV2_Handle instantiate(const LV2_Descriptor *, double rate, const char *,
                       const LV2_Feature *const *) {
  Inst *i = new Inst();                 // vive hasta cleanup(); no se dlclose nunca
  i->dsp.setSampleRate(rate);
  return i;
}

void connect_port(LV2_Handle h, uint32_t port, void *data) {
  Inst *i = static_cast<Inst *>(h);
  if (port == P_IN_L) i->in[0] = static_cast<float *>(data);
  else if (port == P_IN_R) i->in[1] = static_cast<float *>(data);
  else if (port == P_OUT_L) i->out[0] = static_cast<float *>(data);
  else if (port == P_OUT_R) i->out[1] = static_cast<float *>(data);
  else if (port >= P_CTL0 && port < N_PORTS) i->ctl[port - P_CTL0] = static_cast<const float *>(data);
  else if (port == P_GAIN) i->gainOut = static_cast<float *>(data);
}

void activate(LV2_Handle h) { static_cast<Inst *>(h)->dsp.reset(); }

void run(LV2_Handle h, uint32_t samples) {
  Inst *i = static_cast<Inst *>(h);
  if (!i->in[0] || !i->in[1] || !i->out[0] || !i->out[1] || samples == 0) return;
  // Puertos de control: el valor del bloque es el que habia al empezar.
  for (int p = 0; p < refdsp::P_COUNT; ++p)
    if (i->ctl[p]) i->dsp.setParam(p, (double)*i->ctl[p]);

  const float *inp[2] = {i->in[0], i->in[1]};   // el host escribe aqui; nosotros solo leemos
  float       *outp[2] = {i->out[0], i->out[1]};
  i->dsp.process(inp, outp, samples, 2u, 2u);
  // Puerto de control de salida: el host lo lee despues de run(). Sirve de meter y, sobre
  // todo, ejercita algo que CLAP/VST3 no tienen: parametros que van del plugin AL host.
  if (i->gainOut) {
    const double g = i->dsp.gLin > 1e-9 ? i->dsp.gLin : 1e-9;
    *i->gainOut = (float)(20.0 * std::log10(g));
  }
}

void deactivate(LV2_Handle h) { static_cast<Inst *>(h)->dsp.reset(); }
void cleanup(LV2_Handle h) { delete static_cast<Inst *>(h); }
const void *extension_data(const char *) { return nullptr; }

const LV2_Descriptor desc = {
  REF_URI, instantiate, connect_port, activate, run, deactivate, cleanup, extension_data
};

}  // namespace

extern "C" {
LV2_SYMBOL_EXPORT const LV2_Descriptor *lv2_descriptor(uint32_t index) {
  return index == 0 ? &desc : nullptr;
}
}
