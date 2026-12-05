// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// refcomp_dsp.h — el DSP de referencia, SIN ningun formato de plugin (m9/fm4).
//
// Para que sirve: es el UNICO cuerpo de audio que comparten los cuatro envoltorios
// (CLAP, VST3, VST2, LV2). Si los cuatro miden lo mismo, lo que se prueba es el HOST;
// si difieren, el bicho esta en el envoltorio (o en el backend). Por eso el DSP vive
// aqui y no dentro de refcomp.cpp.
//
// QUE TIENE QUE HACER este compresor (lo que lo hace patron, no un compresor cualquiera):
//   1) detector = peak-hold con ataque INSTANTANEO y caida de 5 ms. Sigue la cresta de
//      la senoidal SIN aportar constantes propias (5 ms << cualquier knob), o sea el
//      objetivo de ganancia queda PRACTICAMENTE CONSTANTE.
//   2) celda de ganancia = un polo con tau_A cuando la ganancia BAJA y tau_R cuando
//      SUBE (JAES 2012 ec. 15, aplicado a la ganancia, no al nivel).
// Con el objetivo constante, la envolvente de SALIDA es una exponencial exacta con
// tau = el knob => lo que lea el Chirimbolo debe coincidir (+-1 ms, la resolucion de la
// envolvente a 1 kHz).
//   Dos versiones intentadas y descartadas como patron: (a) suavizar la ganancia hacia
//   un objetivo calculado del valor INSTANTANEO — el objetivo oscila con la senoidal, la
//   ganancia promedia y el estacionario sale mal (-3.8 dB leidos en vez de -7.5); (b)
//   suavizar el NIVEL (detector ramificado) — la ganancia es una potencia del nivel, la
//   trayectoria deja de ser exponencial y el tau leido depende del ratio (28 ms leidos
//   con knob 20 y ratio 4). Interesante, pero no sirve de patron.
//
// Ojo con el dominio (param 4): suavizar la ganancia en LINEAL hace que la envolvente de
// salida sea una exponencial EXACTA en amplitud, que es lo que modela el criterio tau del
// Chirimbolo. Suavizar en dB da una recta en dB, o sea una trayectoria 10^(x/20) que NO
// es exponencial en lineal: la tau leida cambia con la profundidad del escalon.
//
// Los knobs se exponen SIEMPRE en unidades naturales (dB, ms, ratio). Los envoltorios que
// hablan en normalizado 0..1 (VST2, VST3) usan plainToNorm()/normToPlain() de aqui, para
// que la tabla de knobs este en un solo sitio y los 4 formatos presenten lo mismo.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace refdsp {

enum {
  P_THRESH = 0,   // umbral dB        (-80..0,     def -10)
  P_RATIO  = 1,   // ratio            (1..20,      def 4)
  P_ATTACK = 2,   // ataque ms        (0.2..500,   def 20)
  P_RELEASE= 3,   // release ms       (1..2000,    def 100)
  P_DOMAIN = 4,   // 0 = ganancia en LINEAL, 1 = en dB   (def 0)
  P_MAKEUP = 5,   // makeup dB        (-24..24,    def 0)
  P_COUNT  = 6
};

inline const char *paramName(int i) {
  static const char *n[P_COUNT] = {"umbral", "ratio", "ataque ms", "release ms",
                                   "dominio (0=lineal,1=dB)", "makeup dB"};
  return (i >= 0 && i < P_COUNT) ? n[i] : "";
}
inline const char *paramUnit(int i) {
  switch (i) {
    case P_THRESH: case P_MAKEUP: return "dB";
    case P_ATTACK: case P_RELEASE: return "ms";
    default: return "";
  }
}
inline double paramMin(int i) { static const double v[P_COUNT] = {-80, 1, 0.2, 1, 0, -24};
                               return (i >= 0 && i < P_COUNT) ? v[i] : 0.0; }
inline double paramMax(int i) { static const double v[P_COUNT] = {0, 20, 500, 2000, 1, 24};
                               return (i >= 0 && i < P_COUNT) ? v[i] : 1.0; }
inline double paramDef(int i) { static const double v[P_COUNT] = {-10, 4, 20, 100, 0, 0};
                               return (i >= 0 && i < P_COUNT) ? v[i] : 0.0; }

// units <-> normalizado 0..1 (lineal). VST2 y VST3 hablan en normalizado; CLAP y LV2 en
// unidades naturales. Se comparte aqui para que "knob 20 ms" signifique lo mismo en los 4.
inline double normToPlain(int i, double n) {
  if (n < 0.0) n = 0.0;
  if (n > 1.0) n = 1.0;
  return paramMin(i) + n * (paramMax(i) - paramMin(i));
}
inline double plainToNorm(int i, double v) {
  const double lo = paramMin(i), hi = paramMax(i);
  if (hi <= lo) return 0.0;
  double n = (v - lo) / (hi - lo);
  return n < 0.0 ? 0.0 : (n > 1.0 ? 1.0 : n);
}

struct RefCompDsp {
  static constexpr double HOLD_MS = 5.0;   // caida del peak-hold (muy corto: no mide nada)

  double p[P_COUNT];
  double sr   = 48000.0;
  double hold = 0.0;    // peak-hold del detector
  double gLin = 1.0;    // ganancia suavizada (lineal) — dominio 0
  double gDb  = 0.0;    // ganancia suavizada (dB)     — dominio 1

  RefCompDsp() { for (int i = 0; i < P_COUNT; i++) p[i] = paramDef(i); }

  void setSampleRate(double s) { sr = s > 0 ? s : 48000.0; reset(); }
  void reset() { hold = 0.0; gLin = 1.0; gDb = 0.0; }

  // knob en UNIDADES NATURALES (dB, ms, ratio)
  void setParam(int i, double plain) {
    if (i < 0 || i >= P_COUNT) return;
    p[i] = std::max(paramMin(i), std::min(paramMax(i), plain));
  }
  double getParam(int i) const { return (i >= 0 && i < P_COUNT) ? p[i] : 0.0; }
  // knob NORMALIZADO (VST2/VST3)
  void setParamNorm(int i, double n)  { setParam(i, normToPlain(i, n)); }
  double getParamNorm(int i) const    { return plainToNorm(i, getParam(i)); }

  // ganancia pedida a partir del NIVEL YA SUAVIZADO (gr = 0 bajo el umbral)
  double gainFromLevel(double xG) const {
    double over = xG - p[P_THRESH];
    if (over < 0.0) over = 0.0;
    double gr = over * (1.0 - 1.0 / p[P_RATIO]);            // gain reduction en dB
    return std::pow(10.0, (-gr + p[P_MAKEUP]) / 20.0);
  }
  // coeficiente del polo de 1er orden: 1 - exp(-1/(tau*fs)) (JAES 2012 ec. 7)
  double pole(double tauMs) const {
    if (tauMs <= 0.0) return 1.0;                          // tau=0 -> salto instantaneo
    return 1.0 - std::exp(-1.0 / (tauMs * 1e-3 * sr));
  }
  double droop() const { return std::exp(-1.0 / (HOLD_MS * 1e-3 * sr)); }

  // Un bloque. in/out son punteros a canales; nch/nco = canales de entrada/salida.
  void process(const float *const *in, float *const *out, uint32_t frames,
               uint32_t nch, uint32_t nco) {
    for (uint32_t f = 0; f < frames; ++f) {
      double peak = 0.0;
      for (uint32_t c = 0; c < nch; ++c) {
        double s = std::fabs(in[c][f]);
        if (s > peak) peak = s;
      }
      // 1) peak-hold instantaneo con caida de 5 ms -> objetivo de ganancia constante
      hold = std::max(peak, hold * droop());
      const double xG = hold > 1e-9 ? 20.0 * std::log10(hold) : -200.0;
      const double gT = gainFromLevel(xG);                 // objetivo (lineal)
      const double gTd = 20.0 * std::log10(gT > 1e-12 ? gT : 1e-12);

      // 2) celda de ganancia: un polo, tau_A si la ganancia BAJA, tau_R si SUBE.
      // OJO: la local se llama g, NO gLin — una local llamada igual que el miembro
      // ocultaba el estado y dejaba el polo arrancando desde basura (medido: daba
      // ataque~2 ms / release~5 ms y -33 dB en Transferencia en vez de 21/103 y -7,3).
      double g;
      if (p[P_DOMAIN] < 0.5) {
        const double k = pole(gT < gLin ? p[P_ATTACK] : p[P_RELEASE]);
        gLin += (gT - gLin) * k;                           // polo en amplitud (lineal)
        g = gLin;
      } else {
        const double k = pole(gTd < gDb ? p[P_ATTACK] : p[P_RELEASE]);
        gDb += (gTd - gDb) * k;                            // polo en dB -> recta en dB
        g = std::pow(10.0, gDb / 20.0);
      }
      for (uint32_t c = 0; c < nco; ++c)
        out[c][f] = (float)((c < nch ? in[c][f] : 0.0) * g);
    }
  }
};

}  // namespace refdsp
