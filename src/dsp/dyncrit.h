// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// Criterios para estimar ATAQUE/RELEASE a partir de una envolvente (modo Dyn).
// Funciones puras, sin dependencias del plugin: se prueban solas con
//   tests/dyncrit_test.cpp  (envolvente exponencial sintética, tau conocida).
// Documentación de los criterios y de los métodos aparcados: docs/METODOLOGIA.md.
#pragma once
#include <cstdint>
#include <vector>

namespace chirimbolo {

// Valor de REGIMEN (asentado) = media de los ultimos nTail puntos de envolvente
// del tramo [iFrom, iTo). Mucho mas robusto que el ultimo sample suelto.
double dynTailMean(const std::vector<float> &env, uint32_t iFrom, uint32_t iTo,
                   uint32_t nTail);

// ¿Hay escalón medible entre los regímenes a y b? Si no (bypass, tramo bajo
// umbral, compresión superficial) hay que devolver n/d, no un 0 ms falso.
// Criterio: cambio > 2 % relativo (~0.17 dB) sobre el mayor de los dos.
bool dynHasStep(double a, double b);

// Criterio TAU (constante de tiempo clásica, 1-1/e = 63,2 %): ms desde el índice
// 'a' (borde del tramo) hasta que la envolvente ha RECORRIDO 'frac' del camino
// vFrom -> vTo. vFrom = régimen justo antes del cambio, vTo = régimen asentado.
// Normalizado a la DISTANCIA => ataque (0.1->1.0) y release (1.0->0.1) usan el
// mismo listón. Devuelve -1 si nunca llega.
double dynDistCross(const std::vector<float> &env, uint32_t a, uint32_t b,
                    double vFrom, double vTo, double frac, double envRate);

// Criterio HISTÓRICO (Band10): ms desde 'a' hasta entrar en una banda de +-pct
// ALREDEDOR DEL VALOR FINAL vEnd. Ojo: no es "el (1-pct) del camino". Para una
// exponencial con constante tau:  t = tau * ln( |vFrom-vEnd| / (pct*|vEnd|) ).
// Con la señal por defecto (-20 dB <-> 0 dB, es decir 0.1 <-> 1.0) da:
//   ataque  (0.1 -> 1.0):  tau*ln 9  ~= 2,2 tau   (los "t90" de siempre)
//   release (1.0 -> 0.1):  tau*ln 90 ~= 4,5 tau   <- por eso Band10 lo infla
// Se conserva sólo para poder comparar con las lecturas antiguas.
double dynBandCross(const std::vector<float> &env, uint32_t a, uint32_t b,
                    double vEnd, double pct, double envRate);

}  // namespace chirimbolo
