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

// ¿El cambio fue INSTANTANEO (plugin SIN memoria: tanh, gain estático)? La envolvente
// ya esta en el valor asentado en el mismo borde (vStart ~= vEnd) pero el NIVEL del
// tramo si cambio respecto al tramo previo (vPrev). Eso es ataque/release = 0 ms
// (mas rapido que la resolucion de la envolvente), no "n/d".
bool dynInstant(double vStart, double vEnd, double vPrev);

// Criterio TAU (constante de tiempo clásica, 1-1/e = 63,2 %): ms desde el índice
// 'a' (borde del tramo) hasta que la envolvente ha RECORRIDO 'frac' del camino
// vFrom -> vTo.
// *** vFrom = envolvente JUSTO DESPUES del borde (env[a]), NO la del tramo previo.
// Un compresor salta INSTANTANEAMENTE al nivel nuevo de entrada (la amplitud de la
// senoidal cambia en el borde) y despues la celda de ganancia relaja: p. ej. en el
// ataque la envolvente arranca en la cresta NO comprimida del tramo fuerte y cae al
// valor asentado. Si vFrom fuera el régimen del tramo anterior, el camino calculado
// seria falso y el cruce no existiria nunca (n/d). Error pagado 02-dic, cazado con
// el plugin de referencia tests/refcomp.
// Normalizado a la DISTANCIA => ataque y release usan el mismo liston. -1 si no llega.
double dynDistCross(const std::vector<float> &env, uint32_t a, uint32_t b,
                    double vFrom, double vTo, double frac, double envRate);

// Criterio HISTÓRICO (Band10): ms desde 'a' hasta entrar en una banda de +-pct
// ALREDEDOR DEL VALOR FINAL vEnd. NO es "el (1-pct) del camino": para una
// exponencial con constante tau da
//      t = tau * ln( |vStart - vEnd| / (pct * |vEnd|) )
// o sea **depende de la profundidad del salto** (no es escala-invariante, a
// diferencia de tau): con un salto de cresta 1.0 -> 0.1 da tau*ln 90 = 4,5 tau;
// con la envolvente real de un compresor 4:1 (-10 dB de umbral) da ~1,8 tau.
// Se conserva sólo para poder comparar con las lecturas antiguas.
double dynBandCross(const std::vector<float> &env, uint32_t a, uint32_t b,
                    double vEnd, double pct, double envRate);

}  // namespace chirimbolo
