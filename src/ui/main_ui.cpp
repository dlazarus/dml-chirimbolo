// SPDX-License-Identifier: GPL-3.0-or-later
// plugdoc — Copyright (C) 2026 Dani

// plugdoc — UI GTK3 (backend X11) : hito m3 + pulido
// Ventana: botones EQ/Dinámica/THD (grupo radio) + gráfico Cairo con rejilla
// configurable (zoom) + panel con la GUI x11 del plugin CLAP incrustada.
//
// Zoom en los modos de frecuencia (EQ y THD):
//   - ctrl + rueda del ratón: acerca/aleja centrado en el cursor
//   - click + arrastrar hacia abajo-derecha: zoom a la selección (rectángulo)
//   - click + arrastrar hacia arriba-izquierda: restablece los límites por defecto
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/Xlib.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <memory>

#include "host/clap_host.h"
#include "dsp/measurement.h"

using namespace plugdoc;

// ---------------------------------------------------------------------------
// estado global de la app
// ---------------------------------------------------------------------------
enum Mode { MODE_EQ = 0, MODE_DYN = 1, MODE_THD = 2 };

// Ventana de visualización de un gráfico de frecuencia
struct View {
  double f1 = 20.0, f2 = 20000.0;   // Hz (eje X log)
  double dbTop = 20.0, dbBot = -20.0;
};

static const View DEF_EQ  = {20.0, 20000.0,  20.0, -20.0};
static const View DEF_THD = {20.0, 20000.0,  10.0, -90.0};
static const double PHASE_TOP = 180.0, PHASE_BOT = -180.0;

struct AppState {
  ClapPlugin plugin;
  GtkWidget *win = nullptr;
  GtkWidget *graph = nullptr;      // GtkDrawingArea del gráfico
  GtkWidget *embedArea = nullptr;  // GtkDrawingArea donde el plugin se incrusta
  GtkWidget *embedScroll = nullptr;
  GtkWidget *modeBtn[3] = {};
  GtkWidget *lrBtn[2] = {};        // 0 = LR, 1 = M/S (grupo radio)
  GtkWidget *srcBtn[2] = {};       // 0 = impulso, 1 = barrido (grupo radio)
  GtkWidget *statusBar = nullptr;
  Mode mode = MODE_EQ;
  bool lr = true;                  // true=LR false=MS
  double sampleRate = 48000.0;
  bool guiEmbedded = false;
  uint32_t guiW = 0, guiH = 0;
  // motor (m4/m5)
  Engine *eng = nullptr;
  Curves cur;                      // último snapshot del motor
  std::unique_ptr<Curves> stored;  // curva store (comparación)
  bool srcSweep = false;           // EQ: impulso (false) / barrido (true)
  GtkWidget *runBtn = nullptr, *fftCombo = nullptr,
            *phaseBtn = nullptr;
  // fila de parámetros por modo (THD / Dinámica)
  GtkWidget *paramStack = nullptr;
  GtkWidget *thdFreq = nullptr, *thdLvl = nullptr, *thdNh = nullptr;
  GtkWidget *dynFreq = nullptr, *dynDb1 = nullptr, *dynT1 = nullptr,
            *dynDb2 = nullptr, *dynT2 = nullptr;
  GtkWidget *dynPreDb = nullptr, *dynPreT = nullptr;
  GtkWidget *eqLvl = nullptr;
  GtkWidget *qualCombo = nullptr;
  // vistas / zoom
  View eq{DEF_EQ}, thd{DEF_THD};
  bool dragging = false;
  double dX0 = 0, dY0 = 0, dX1 = 0, dY1 = 0;
};

static AppState S;

static View &curView() { return S.mode == MODE_THD ? S.thd : S.eq; }
static const View &curViewC() { return S.mode == MODE_THD ? S.thd : S.eq; }
static void resetView() {
  S.eq = DEF_EQ; S.thd = DEF_THD;
  S.eq.f2 = std::min(S.eq.f2, S.sampleRate / 2.0);
  S.thd.f2 = std::min(S.thd.f2, S.sampleRate / 2.0);
}
static void clampView(View &v) {
  const double nyq = S.sampleRate / 2.0;
  if (v.f1 < 1.0) v.f1 = 1.0;
  if (v.f2 > nyq) v.f2 = nyq;
  if (v.f2 / v.f1 < 1.02) v.f2 = v.f1 * 1.02;
  if (v.dbBot >= v.dbTop) v.dbBot = v.dbTop - 1.0;
}

// ---------------------------------------------------------------------------
// rejilla y ejes
// ---------------------------------------------------------------------------
// paso "bonito" para la rejilla de dB: solo valores ENTEROS (con pasos
// fraccionarios, p. ej. 2.5, las etiquetas rotuladas con %.0f salían
// inconsistentes: +10, +8, +5, +2, 0...)
static double niceStep(double target) {
  const double cands[] = {1, 2, 5, 10, 20, 25, 50, 100, 200, 500, 1000, 2000};
  double best = cands[0];
  for (double c : cands) if (c <= target * 1.6) best = c;
  return best;
}

// etiqueta con chip de fondo: no se lee encima de las líneas de rejilla
static void labelChip(cairo_t *cr, const char *txt, double x, double y) {
  cairo_text_extents_t te;
  cairo_text_extents(cr, txt, &te);
  cairo_set_source_rgba(cr, 0.96, 0.96, 0.94, 0.80);
  cairo_rectangle(cr, x - 2, y - te.y_bearing - 2, te.x_advance + 4, te.height + 4);
  cairo_fill(cr);
  cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
  cairo_move_to(cr, x, y);
  cairo_show_text(cr, txt);
}

static void fmtHz(char *buf, size_t n, double f) {
  if (f >= 10000)     snprintf(buf, n, "%gk", f / 1000.0);
  else if (f >= 1000) snprintf(buf, n, f >= 10000 ? "%.0fk" : "%.1fk", f / 1000.0);
  else                snprintf(buf, n, "%g", f);
}

// Rejilla de frecuencia (X log) + nivel (Y: dB o grados). Devuelve en xOf/yOf
// los mapeadores para dibujar las curvas encima con la MISMA escala.
struct Mapper {
  int w, h;
  double f1, f2, v1, v2;       // v = dB arriba (dbTop) o grados (PHASE_TOP)
  bool phase;
  double xOf(double f) const {
    return (std::log10(f) - std::log10(f1)) / (std::log10(f2) - std::log10(f1)) * (w - 1) + 0.5;
  }
  double yOf(double v) const {
    return (v1 - v) / (v1 - v2) * (h - 1) + 0.5;
  }
  double invF(double x) const {
    double t = (x - 0.5) / (w - 1);
    return std::pow(10.0, std::log10(f1) + t * (std::log10(f2) - std::log10(f1)));
  }
  double invV(double y) const {
    double t = (y - 0.5) / (h - 1);
    return v1 - t * (v1 - v2);
  }
};

static void drawGridFreq(cairo_t *cr, int w, int h, const View &v, bool phase, Mapper &m) {
  m.w = w; m.h = h; m.f1 = v.f1; m.f2 = v.f2; m.phase = phase;
  m.v1 = phase ? PHASE_TOP : v.dbTop;
  m.v2 = phase ? PHASE_BOT : v.dbBot;

  cairo_set_line_width(cr, 1.0);

  // --- verticales: cada década con subdivisiones 2..9 ---
  int d0 = (int)std::floor(std::log10(v.f1)), d1 = (int)std::ceil(std::log10(v.f2));
  for (int dec = d0; dec <= d1; ++dec) {
    for (int mm = 1; mm <= 9; ++mm) {
      double f = mm * std::pow(10.0, dec);
      if (f < v.f1 || f > v.f2) continue;
      double x = m.xOf(f);
      bool major = (mm == 1), mid = (mm == 2 || mm == 5);
      // si las líneas van muy juntas, tirar las menores
      double gap = std::fabs(m.xOf(f * 2) - x);
      if (!major && !mid && gap < 7) continue;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : (mid ? 0.55 : 0.28));
      cairo_move_to(cr, x, 0); cairo_line_to(cr, x, h); cairo_stroke(cr);
    }
  }

  // --- horizontales: paso "bonito" en dB, o cada 45° en fase ---
  double step, zero = 0.0;
  if (phase) { step = 45.0; zero = 0.0; }
  else       { step = niceStep((v.dbTop - v.dbBot) / 8.0); zero = 0.0; }
  double first = std::ceil((m.v2 - 1e-9) / step) * step;
  for (double val = first; val <= m.v1 + 1e-9; val += step) {
    bool isZero = std::fabs(val - zero) < 1e-9;
    cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, isZero ? 0.9 : 0.35);
    if (isZero) cairo_set_line_width(cr, 1.4);
    cairo_move_to(cr, 0, m.yOf(val)); cairo_line_to(cr, w, m.yOf(val)); cairo_stroke(cr);
    cairo_set_line_width(cr, 1.0);
  }

  // --- etiquetas ---
  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 11);
  char buf[32];
  auto label = [&](double x, double y, const char *txt) { labelChip(cr, txt, x, y); };
  // eje X: etiquetas en 1/2/5 de cada década
  double lastLblX = -1e9;
  for (int dec = d0; dec <= d1; ++dec) {
    const double mm3[3] = {1, 2, 5};
    for (double mm : mm3) {
      double f = mm * std::pow(10.0, dec);
      if (f < v.f1 || f > v.f2) continue;
      double x = m.xOf(f);
      if (x - lastLblX < 34) continue;
      lastLblX = x;
      fmtHz(buf, sizeof buf, f);
      // si la etiqueta cae fuera por la derecha, se alinea a la izquierda de su línea
      double tx = x + 3;
      cairo_text_extents_t te;
      cairo_text_extents(cr, buf, &te);
      if (tx + te.x_advance > w - 2) tx = x - te.x_advance - 3;
      if (tx < 1) tx = 1;
      label(tx, h - 5, buf);
    }
  }
  // eje Y: dB a la izquierda, grados a la derecha
  const bool left  = !phase;
  const bool right = phase;
  for (double val = first; val <= m.v1 + 1e-9; val += step) {
    double y = m.yOf(val);
    bool isZ = std::fabs(val) < 1e-9;
    if (left && y > 10 && y < h - 18) {          // no pisar el eje X
      if (isZ) snprintf(buf, sizeof buf, "0 dB");
      else     snprintf(buf, sizeof buf, "%+.0f dB", val);
      label(5, y - 3, buf);
    }
    if (right && y > 10 && y < h - 8) {
      if (isZ) snprintf(buf, sizeof buf, "0°");
      else     snprintf(buf, sizeof buf, "%+.0f°", val);
      cairo_text_extents_t te; cairo_text_extents(cr, buf, &te);
      label(w - te.x_advance - 6, y - 3, buf);
    }
  }
  // (la escala de grados ya se rotula a la derecha con el sufijo °)
}

// ---------------------------------------------------------------------------
// dibujo del gráfico
// ---------------------------------------------------------------------------
static gboolean onGraphDraw(GtkWidget *area, cairo_t *cr, gpointer) {
  GtkAllocation al;
  gtk_widget_get_allocation(area, &al);
  int w = al.width, h = al.height;
  cairo_set_source_rgb(cr, 0.96, 0.96, 0.94);
  cairo_paint(cr);

  if (S.mode == MODE_DYN) {
    double tMax = (S.cur.mode == MeasMode::Dyn && S.cur.n > 1) ? S.cur.x.back() + 0.2 : 6.0;
    auto xOf = [&](double t) { return t / tMax * (w - 1) + 0.5; };
    auto yOf = [&](double a) { return (1.0 - a) / 2.0 * (h - 1) + 0.5; };
    cairo_set_line_width(cr, 1.0);
    double step = tMax > 12 ? 2.0 : (tMax > 6 ? 1.0 : 0.5);
    for (double t = 0; t <= tMax + 1e-9; t += step / 2) {
      bool major = std::fmod(t, step) < 1e-9;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : 0.30);
      cairo_move_to(cr, xOf(t), 0); cairo_line_to(cr, xOf(t), h); cairo_stroke(cr);
    }
    for (double a = -1.0; a <= 1.0 + 1e-9; a += 0.25) {
      bool major = std::fabs(a) < 1e-9 || std::fabs(std::fabs(a) - 1.0) < 1e-9 ||
                   std::fabs(a - 0.5) < 1e-9 || std::fabs(a + 0.5) < 1e-9;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : 0.30);
      cairo_move_to(cr, 0, yOf(a)); cairo_line_to(cr, w, yOf(a)); cairo_stroke(cr);
    }
    cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    char buf[32];
    double lstep = tMax > 12 ? 2.0 : 1.0;
    for (double t = 0; t <= tMax + 1e-9; t += lstep) {
      snprintf(buf, sizeof buf, "%.0f s", t);
      cairo_text_extents_t te; cairo_text_extents(cr, buf, &te);
      double tx = xOf(t) + 3;
      if (tx + te.x_advance > w - 2) tx = w - 2 - te.x_advance;   // no cortar la última
      labelChip(cr, buf, tx, h - 5);
    }
    for (double a = -1.0; a <= 1.0 + 1e-9; a += 0.5) {
      double y = yOf(a);
      if (y < 12 || y > h - 18) continue;      // no pisar el eje X ni el borde superior
      if (std::fabs(a) < 1e-9) snprintf(buf, sizeof buf, "0.00");
      else                     snprintf(buf, sizeof buf, "%+.2f", a);
      labelChip(cr, buf, 5, y - 3);
    }

    const Curves &c = S.cur;
    if (c.mode == MeasMode::Dyn && c.n > 1) {
      auto plot = [&](const std::vector<float> &ys, double r, double g, double bl) {
        cairo_set_line_width(cr, 1.5);
        cairo_set_source_rgba(cr, r, g, bl, 0.95);
        cairo_set_dash(cr, nullptr, 0, 0);
        for (size_t i = 0; i < ys.size(); ++i) {
          double x = xOf(c.x[i]), y = yOf(ys[i]);
          if (i == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
        }
        cairo_stroke(cr);
      };
      plot(c.a, 0.15, 0.55, 0.85);   // envolvente de ENTRADA: azul
      plot(c.b, 0.80, 0.25, 0.10);   // envolvente de SALIDA: rojo
      for (size_t i = 0; i < c.marks.size(); ++i) {
        double x = xOf(c.marks[i]);
        cairo_set_source_rgba(cr, 0.35, 0.35, 0.35, 0.8);
        double dash[2] = {4, 4}; cairo_set_dash(cr, dash, 2, 0);
        cairo_move_to(cr, x, 0); cairo_line_to(cr, x, h); cairo_stroke(cr);
        cairo_set_dash(cr, nullptr, 0, 0);
      }
    }
    if (!c.info.empty()) {
      cairo_set_font_size(cr, 12);
      labelChip(cr, c.info.c_str(), 24, 44);
    }
    return FALSE;
  }

  // ---- modos de frecuencia (EQ y THD) ----
  const View &v = curViewC();
  const bool phase = (S.mode == MODE_EQ && S.cur.viewPhase);
  Mapper m;
  drawGridFreq(cr, w, h, v, phase, m);

  const Curves &c = S.cur;
  bool freqMode = (S.mode == MODE_THD) ? (c.mode == MeasMode::Thd)
                                       : (c.mode == MeasMode::EqImpulse || c.mode == MeasMode::EqSweep);
  if (!freqMode || c.n == 0) {
    const char *msg = S.mode == MODE_THD ? "Pulsa marcha para medir THD" : "Pulsa marcha para medir";
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 16);
    cairo_text_extents_t te; cairo_text_extents(cr, msg, &te);
    cairo_set_source_rgb(cr, 0.45, 0.30, 0.10);
    cairo_move_to(cr, (w - te.x_advance) / 2.0, h * 0.42);
    cairo_show_text(cr, msg);
    return FALSE;
  }

  if (S.mode == MODE_THD) {
    // espectro en barras (estrechas), y en M/S la curva S por encima
    auto drawBars = [&](const std::vector<float> &ys, double r, double g, double b) {
      cairo_set_line_width(cr, 1.2);
      cairo_set_source_rgba(cr, r, g, b, 0.9);
      for (size_t i = 0; i < c.x.size(); ++i) {
        if (c.x[i] < v.f1 || c.x[i] > v.f2 || !std::isfinite(ys[i])) continue;
        double x = m.xOf(c.x[i]), y = m.yOf(ys[i]);
        if (y > h) y = h; if (y < 0) y = 0;
        cairo_move_to(cr, x, m.yOf(v.dbBot));
        cairo_line_to(cr, x, y);
      }
      cairo_stroke(cr);
    };
    drawBars(c.a, 0.10, 0.35, 0.85);
    if (!S.lr && c.b.size() == c.x.size()) drawBars(c.b, 0.10, 0.60, 0.25);

    // marcas de armónicos: VERTICALES CORTAS arriba del todo (no cruzan el gráfico)
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    for (size_t i = 0; i < c.marks.size(); ++i) {
      double f = c.marks[i];
      if (f < v.f1 || f > v.f2) continue;
      double x = m.xOf(f);
      cairo_set_source_rgba(cr, 0.80, 0.25, 0.10, 0.95);
      cairo_set_line_width(cr, 1.6);
      cairo_move_to(cr, x, 0); cairo_line_to(cr, x, 12); cairo_stroke(cr);
      if (i < c.markLabels.size()) {
        const char *lb = c.markLabels[i].c_str();
        cairo_text_extents_t te; cairo_text_extents(cr, lb, &te);
        double lx = x - te.x_advance / 2.0;
        if (lx < 1) lx = 1;
        if (lx + te.x_advance > w - 1) lx = w - 1 - te.x_advance;
        cairo_move_to(cr, lx, 24);
        cairo_show_text(cr, lb);
      }
    }
    if (!c.info.empty()) {
      cairo_set_source_rgb(cr, 0.2, 0.2, 0.2);
      cairo_set_font_size(cr, 12);
      cairo_move_to(cr, 24, 44);
      cairo_show_text(cr, c.info.c_str());
    }
    return FALSE;
  }

  // ---- EQ: curvas ----
  auto plot = [&](const std::vector<double> &xs, const std::vector<float> &ys,
                  double r, double g, double b, bool dashed) {
    if (ys.empty() || xs.size() != ys.size()) return;
    cairo_set_line_width(cr, 1.6);
    cairo_set_source_rgba(cr, r, g, b, 0.95);
    if (dashed) { double pat[2] = {6, 4}; cairo_set_dash(cr, pat, 2, 0); }
    else cairo_set_dash(cr, nullptr, 0, 0);
    bool started = false;
    double px = 0; const int STRIDE = 1;   // pintamos todos los puntos
    for (size_t i = 0; i < xs.size(); ++i) {
      if (!std::isfinite(ys[i]) || !std::isfinite(xs[i])) { started = false; continue; }
      double x = m.xOf(xs[i]);
      double y = m.yOf(ys[i]);
      if (y < -40) y = -40; if (y > h + 40) y = h + 40;   // recorta fuera de rango
      if (x < -2000) x = -2000; if (x > w + 2000) x = w + 2000;
      (void)px; (void)STRIDE;
      if (!started) { cairo_move_to(cr, x, y); started = true; }
      else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
    cairo_set_dash(cr, nullptr, 0, 0);
  };

  // curvas store (comparación) primero, tenues
  if (S.stored && S.stored->n) {
    plot(S.stored->x, S.stored->viewPhase ? S.stored->pha : S.stored->a, 0.5, 0.5, 0.5, true);
    plot(S.stored->x, S.stored->viewPhase ? S.stored->phb : S.stored->b, 0.7, 0.6, 0.4, true);
  }
  bool ph = phase;
  plot(c.x, ph ? c.pha : c.a, 0.10, 0.35, 0.85, false);   // L o M: azul
  plot(c.x, ph ? c.phb : c.b, 0.10, 0.60, 0.25, false);   // R o S: verde

  // leyenda + progreso
  cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 12);
  char buf[96];
  snprintf(buf, sizeof buf, "%s · %s · %s · %.5g–%.5g Hz · %+.0f/%+.0f dB",
           c.mode == MeasMode::EqSweep ? "barrido" : "impulso",
           S.lr ? "L/R" : "M/S", ph ? "grados" : "dB",
           v.f1, v.f2, v.dbTop, v.dbBot);
  cairo_move_to(cr, 24, 28);
  cairo_show_text(cr, buf);
  if (c.mode == MeasMode::EqSweep && c.progress < 1.0) {
    snprintf(buf, sizeof buf, "barriendo… %3.0f%%", 100.0 * c.progress);
    cairo_move_to(cr, w - 150, 28);
    cairo_show_text(cr, buf);
  }
  return FALSE;
}

// rectángulo de selección de zoom, encima de todo
static void drawZoomRubber(cairo_t *cr, int w, int h) {
  if (!S.dragging) return;
  double x0 = std::min(S.dX0, S.dX1), x1 = std::max(S.dX0, S.dX1);
  double y0 = std::min(S.dY0, S.dY1), y1 = std::max(S.dY0, S.dY1);
  cairo_set_source_rgba(cr, 0.8, 0.25, 0.1, 0.10);
  cairo_rectangle(cr, x0, y0, x1 - x0, y1 - y0);
  cairo_fill(cr);
  cairo_set_source_rgba(cr, 0.8, 0.25, 0.1, 0.9);
  cairo_set_line_width(cr, 1.0);
  double dash[2] = {4, 3}; cairo_set_dash(cr, dash, 2, 0);
  cairo_rectangle(cr, x0, y0, x1 - x0, y1 - y0);
  cairo_stroke(cr);
  cairo_set_dash(cr, nullptr, 0, 0);
}

// pista de zoom, arriba a la derecha (no pisa el eje X ni sus etiquetas)
static void drawZoomHint(cairo_t *cr, int w, int h) {
  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 10);
  cairo_set_source_rgba(cr, 0.45, 0.45, 0.45, 0.9);
  // ojo: los glifos ↘/↖ salen como «tofu» con Sans+cairo en este sistema; mejor texto
  const char *hint = "ctrl+rueda = zoom · arrastrar abajo-dcha = acercar · arriba-izq = restablecer";
  cairo_text_extents_t te; cairo_text_extents(cr, hint, &te);
  cairo_move_to(cr, w - te.x_advance - 8, 16);
  cairo_show_text(cr, hint);
  (void)h;
}

static gboolean onGraphDrawAll(GtkWidget *area, cairo_t *cr, gpointer d) {
  onGraphDraw(area, cr, d);
  GtkAllocation al; gtk_widget_get_allocation(area, &al);
  if (S.mode != MODE_DYN) { drawZoomRubber(cr, al.width, al.height); drawZoomHint(cr, al.width, al.height); }
  return FALSE;
}

// ---------------------------------------------------------------------------
// eventos de zoom
// ---------------------------------------------------------------------------
static gboolean onGraphScroll(GtkWidget *area, GdkEventScroll *ev, gpointer) {
  if (getenv("PLUGDOC_DEBUG"))
    fprintf(stderr, "[scroll] dir=%d delta_y=%+g state=0x%x ctrl=%d\n",
            (int)ev->direction, ev->delta_y, (unsigned)ev->state,
            (ev->state & GDK_CONTROL_MASK) ? 1 : 0);
  if (S.mode == MODE_DYN) return FALSE;
  if (!(ev->state & GDK_CONTROL_MASK)) return FALSE;   // solo ctrl+rueda
  GtkAllocation al; gtk_widget_get_allocation(area, &al);
  View &v = curView();
  Mapper m; m.w = al.width; m.h = al.height;
  bool phase = (S.mode == MODE_EQ && S.cur.viewPhase);
  m.f1 = v.f1; m.f2 = v.f2;
  m.phase = phase;
  m.v1 = phase ? PHASE_TOP : v.dbTop;
  m.v2 = phase ? PHASE_BOT : v.dbBot;

  // Rueda: con GDK_SMOOTH_SCROLL_MASK la rueda del ratón llega como
  // GDK_SCROLL_SMOOTH (direction != UP/DOWN) → hay que mirar delta_y.
  // delta_y < 0 = rueda hacia arriba = ACERCAR. Sin esto, siempre alejaba.
  double steps = 0;
  if (ev->direction == GDK_SCROLL_UP)        steps = 1;
  else if (ev->direction == GDK_SCROLL_DOWN) steps = -1;
  else if (ev->direction == GDK_SCROLL_SMOOTH) steps = -ev->delta_y;
  else if (ev->direction == GDK_SCROLL_LEFT) steps = 1;
  else if (ev->direction == GDK_SCROLL_RIGHT) steps = -1;
  if (steps == 0.0) return FALSE;
  if (steps > 3) steps = 3; if (steps < -3) steps = -3;
  double k = std::pow(0.8, steps);   // >1 acerca, <1 aleja
  // centro del zoom en el cursor (log en X)
  double fc = m.invF(ev->x), vc = m.invV(ev->y);
  double lf = std::log10(v.f1), l2 = std::log10(v.f2), lcf = std::log10(fc);
  v.f1 = std::pow(10.0, lcf + (lf - lcf) * k);
  v.f2 = std::pow(10.0, lcf + (l2 - lcf) * k);
  if (phase) {   // en fase solo se_zoomea X
    ;
  } else {
    v.dbTop = vc + (v.dbTop - vc) * k;
    v.dbBot = vc + (v.dbBot - vc) * k;
  }
  clampView(v);
  if (getenv("PLUGDOC_DEBUG"))
    fprintf(stderr, "[zoom] dir=%d delta_y=%g steps=%+g -> f=[%.1f,%.1f] db=[%+.1f,%+.1f]\n",
            (int)ev->direction, ev->delta_y, steps, v.f1, v.f2, v.dbTop, v.dbBot);
  gtk_widget_queue_draw(S.graph);
  return TRUE;
}

static gboolean onGraphButton(GtkWidget *area, GdkEventButton *ev, gpointer) {
  if (getenv("PLUGDOC_DEBUG"))
    fprintf(stderr, "[button] type=%d button=%d x=%.0f y=%.0f state=0x%x\n",
            (int)ev->type, (int)ev->button, ev->x, ev->y, (unsigned)ev->state);
  if (S.mode == MODE_DYN) return FALSE;
  if (ev->type == GDK_BUTTON_PRESS && ev->button == 1) {
    S.dragging = true; S.dX0 = S.dX1 = ev->x; S.dY0 = S.dY1 = ev->y;
    gtk_widget_queue_draw(area);
    return TRUE;
  }
  if (ev->type == GDK_BUTTON_RELEASE && ev->button == 1 && S.dragging) {
    S.dragging = false;
    View &v = curView();
    double dx = ev->x - S.dX0, dy = ev->y - S.dY0;
    if (dx < -12 && dy < -12) {           // ↖ = restablecer
      if (S.mode == MODE_THD) v = DEF_THD; else v = DEF_EQ;
      v.f2 = std::min(v.f2, S.sampleRate / 2.0);
    } else if (dx > 12 && dy > 12) {      // ↘ = zoom a la selección
      Mapper m; GtkAllocation al; gtk_widget_get_allocation(area, &al);
      m.w = al.width; m.h = al.height;
      bool phase = (S.mode == MODE_EQ && S.cur.viewPhase);
      m.f1 = v.f1; m.f2 = v.f2; m.phase = phase;
      m.v1 = phase ? PHASE_TOP : v.dbTop; m.v2 = phase ? PHASE_BOT : v.dbBot;
      double fa = m.invF(std::min(S.dX0, S.dX1)), fb = m.invF(std::max(S.dX0, S.dX1));
      v.f1 = fa; v.f2 = fb;
      if (!phase) {
        double vTop = m.invV(std::min(S.dY0, S.dY1)), vBot = m.invV(std::max(S.dY0, S.dY1));
        v.dbTop = vTop; v.dbBot = vBot;
      }
    }
    clampView(v);
    if (getenv("PLUGDOC_DEBUG"))
      fprintf(stderr, "[zoom-rect] dx=%+.0f dy=%+.0f -> f=[%.1f,%.1f] db=[%+.1f,%+.1f]\n",
              dx, dy, v.f1, v.f2, v.dbTop, v.dbBot);
    gtk_widget_queue_draw(area);
    return TRUE;
  }
  return FALSE;
}

static gboolean onGraphMotion(GtkWidget *area, GdkEventMotion *ev, gpointer) {
  static double lastDbg = 0;
  if (getenv("PLUGDOC_DEBUG") && ev->time - lastDbg > 300) {
    lastDbg = ev->time;
    fprintf(stderr, "[motion] x=%.0f y=%.0f state=0x%x dragging=%d\n",
            ev->x, ev->y, (unsigned)ev->state, S.dragging ? 1 : 0);
  }
  if (!S.dragging) return FALSE;
  S.dX1 = ev->x; S.dY1 = ev->y;
  gtk_widget_queue_draw(area);
  return TRUE;
}

// ---------------------------------------------------------------------------
// incrustación de la GUI del plugin
// ---------------------------------------------------------------------------
static void embedPluginGui() {
  if (S.guiEmbedded || !S.plugin.isLoaded()) return;
  if (!S.plugin.guiSupportsX11(false)) {
    gtk_label_set_text(GTK_LABEL(S.statusBar), "El plugin no ofrece GUI x11 embebible");
    return;
  }
  if (!S.plugin.guiCreate(false)) {
    gtk_label_set_text(GTK_LABEL(S.statusBar), "gui.create(x11) falló");
    return;
  }
  GdkWindow *gw = gtk_widget_get_window(S.embedArea);
  if (!gw) { gtk_label_set_text(GTK_LABEL(S.statusBar), "panel sin GdkWindow"); return; }
  Window xid = gdk_x11_window_get_xid(gw);
  if (!S.plugin.guiAttachX11((uint64_t)xid)) {
    gtk_label_set_text(GTK_LABEL(S.statusBar), "set_parent(x11) falló");
    S.plugin.guiDestroy();
    return;
  }
  if (S.plugin.guiGetSize(S.guiW, S.guiH)) {
    gtk_widget_set_size_request(S.embedArea, (int)S.guiW, (int)S.guiH);
  } else {
    S.guiW = 300; S.guiH = 400;
    gtk_widget_set_size_request(S.embedArea, 300, 400);
  }
  if (S.plugin.guiShow()) {
    S.guiEmbedded = true;
    GtkAdjustment *ha = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(S.embedScroll));
    GtkAdjustment *va = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(S.embedScroll));
    if (ha) gtk_adjustment_set_value(ha, 0);
    if (va) gtk_adjustment_set_value(va, 0);
    char msg[256];
    snprintf(msg, sizeof msg, "%s — GUI incrustada %ux%u", S.plugin.pluginName().c_str(), S.guiW, S.guiH);
    gtk_label_set_text(GTK_LABEL(S.statusBar), msg);
  } else {
    gtk_label_set_text(GTK_LABEL(S.statusBar), "gui.show() falló");
  }
}

static gboolean onEmbedDraw(GtkWidget *area, cairo_t *cr, gpointer) {
  GtkAllocation al;
  gtk_widget_get_allocation(area, &al);
  cairo_set_source_rgb(cr, 0.85, 0.85, 0.83);
  cairo_paint(cr);
  if (!S.guiEmbedded) {
    cairo_set_source_rgb(cr, 0.4, 0.4, 0.4);
    cairo_move_to(cr, 12, 24);
    cairo_show_text(cr, "panel del plugin");
  }
  return FALSE;
}

static gboolean doEmbedIdle(gpointer) {
  embedPluginGui();
  return G_SOURCE_REMOVE;
}

// ---------------------------------------------------------------------------
// barra superior
// ---------------------------------------------------------------------------
static void applyEngineMode() {
  if (!S.eng) return;
  MeasMode m;
  switch (S.mode) {
    case MODE_EQ:  m = S.srcSweep ? MeasMode::EqSweep : MeasMode::EqImpulse; break;
    case MODE_DYN: m = MeasMode::Dyn; break;
    default:       m = MeasMode::Thd; break;
  }
  S.eng->setMode(m);
  if (S.paramStack)
    gtk_stack_set_visible_child_name(GTK_STACK(S.paramStack),
      S.mode == MODE_THD ? "thd" : (S.mode == MODE_DYN ? "dyn" : "eq"));
}

static void pushThd() {
  if (!S.eng || !S.thdFreq) return;
  S.eng->setThd(gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.thdFreq)),
                gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.thdLvl)),
                (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.thdNh)));
}
static void pushDyn() {
  if (!S.eng || !S.dynFreq) return;
  double db[3] = {gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynPreDb)),
                  gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynDb1)),
                  gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynDb2))};
  double du[3] = {gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynPreT)),
                  gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynT1)),
                  gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynT2))};
  S.eng->setDyn(gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynFreq)), db, du);
}
static void pushEq() {
  if (!S.eng || !S.eqLvl) return;
  S.eng->setImpulseDb(gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.eqLvl)));
}
static void onSpinChanged(GtkEditable *, gpointer) { pushThd(); pushDyn(); pushEq(); }

static GtkWidget *makeSpin(double lo, double hi, double stepv, double val) {
  GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, stepv);
  gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
  gtk_widget_set_size_request(s, 70, -1);
  g_signal_connect(s, "value-changed", G_CALLBACK(onSpinChanged), nullptr);
  return s;
}

static void buildParamRow(GtkWidget *box) {
  S.paramStack = gtk_stack_new();
  GtkWidget *eqBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(eqBox), gtk_label_new("nivel de prueba dB:"), FALSE, FALSE, 2);
  S.eqLvl = makeSpin(-60, 6, 1, 0);
  gtk_box_pack_start(GTK_BOX(eqBox), S.eqLvl, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(eqBox), gtk_label_new(
    "(la curva de referencia guardada se pinta de gris discontinuo)"), FALSE, FALSE, 6);
  gtk_stack_add_named(GTK_STACK(S.paramStack), eqBox, "eq");

  GtkWidget *thdBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(thdBox), gtk_label_new("frecuencia Hz:"), FALSE, FALSE, 2);
  S.thdFreq = makeSpin(20, 20000, 10, 1000);
  gtk_box_pack_start(GTK_BOX(thdBox), S.thdFreq, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(thdBox), gtk_label_new("nivel dB:"), FALSE, FALSE, 2);
  S.thdLvl = makeSpin(-60, 6, 1, 0);
  gtk_box_pack_start(GTK_BOX(thdBox), S.thdLvl, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(thdBox), gtk_label_new("armónicos hasta:"), FALSE, FALSE, 2);
  S.thdNh = makeSpin(2, 8, 1, 6);
  gtk_box_pack_start(GTK_BOX(thdBox), S.thdNh, FALSE, FALSE, 2);
  gtk_stack_add_named(GTK_STACK(S.paramStack), thdBox, "thd");

  GtkWidget *dynBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("frecuencia Hz:"), FALSE, FALSE, 2);
  S.dynFreq = makeSpin(20, 20000, 10, 1000);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynFreq, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("pre dB:"), FALSE, FALSE, 2);
  S.dynPreDb = makeSpin(-100, 6, 1, -60);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynPreDb, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("pre s (0=off):"), FALSE, FALSE, 2);
  S.dynPreT = makeSpin(0, 10, 0.1, 0.0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynPreT, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("tramo fuerte dB:"), FALSE, FALSE, 2);
  S.dynDb1 = makeSpin(-60, 6, 1, 0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynDb1, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("dur s:"), FALSE, FALSE, 2);
  S.dynT1 = makeSpin(0.1, 10, 0.1, 1.0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynT1, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("tramo débil dB:"), FALSE, FALSE, 2);
  S.dynDb2 = makeSpin(-80, 6, 1, -20);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynDb2, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("dur s:"), FALSE, FALSE, 2);
  S.dynT2 = makeSpin(0.1, 20, 0.5, 4.0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynT2, FALSE, FALSE, 2);
  gtk_stack_add_named(GTK_STACK(S.paramStack), dynBox, "dyn");

  gtk_box_pack_start(GTK_BOX(box), S.paramStack, FALSE, FALSE, 2);
}

// Botón de grupo exclusivo SIN indicador: al ser radio, la pestaña activa
// queda siempre marcada y una segunda pulsación no la desmarca.
static GtkWidget *makeRadioBtn(const char *label, GtkWidget *groupMember,
                               GCallback cb, gpointer data) {
  GtkWidget *b = gtk_radio_button_new_with_label_from_widget(
      groupMember ? GTK_RADIO_BUTTON(groupMember) : nullptr, label);
  gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(b), FALSE);  // pinta como botón, sin círculo
  g_signal_connect(b, "toggled", cb, data);
  return b;
}

// los controles de EQ solo aplican en EQ; los de FFT/barrido idem
static void syncControlSensitivity() {
  bool eq = (S.mode == MODE_EQ);
  for (int i = 0; i < 2; ++i)
    if (S.srcBtn[i]) gtk_widget_set_sensitive(S.srcBtn[i], eq);
  if (S.phaseBtn)  gtk_widget_set_sensitive(S.phaseBtn, eq);
  if (S.fftCombo)  gtk_widget_set_sensitive(S.fftCombo, eq);
  if (S.qualCombo) gtk_widget_set_sensitive(S.qualCombo, eq);
}

static void onModeToggled(GtkToggleButton *b, gpointer data) {
  if (!S.graph) return;                          // evitar disparos durante la construcción
  if (!gtk_toggle_button_get_active(b)) return;  // un radio nunca se desactiva solo
  S.mode = (Mode)(gintptr)data;
  applyEngineMode();
  syncControlSensitivity();
  gtk_widget_queue_draw(S.graph);
}

static void onLrToggled(GtkToggleButton *b, gpointer) {
  if (!S.graph) return;
  bool ms = GTK_WIDGET(b) == S.lrBtn[1] && gtk_toggle_button_get_active(b);
  if (!ms && GTK_WIDGET(b) == S.lrBtn[1]) return;   // se desactivó M/S sin activar LR
  S.lr = !ms;
  if (S.eng) S.eng->setMs(ms);
  gtk_widget_queue_draw(S.graph);
}

static void onSrcToggled(GtkToggleButton *b, gpointer) {
  if (!S.graph) return;
  if (!gtk_toggle_button_get_active(b)) return;
  S.srcSweep = (GTK_WIDGET(b) == S.srcBtn[1]);
  applyEngineMode();
  gtk_widget_queue_draw(S.graph);
}

static void onSrChanged(GtkComboBox *c, gpointer) {
  if (!S.statusBar) return;
  gchar *t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(c));
  if (t) {
    S.sampleRate = atof(t);
    if (S.eq.f2 > S.sampleRate / 2.0) S.eq.f2 = S.sampleRate / 2.0;
    if (S.thd.f2 > S.sampleRate / 2.0) S.thd.f2 = S.sampleRate / 2.0;
    if (S.eng) S.eng->requestSampleRate(S.sampleRate);
    char msg[128]; snprintf(msg, sizeof msg, "sample rate: %s Hz", t);
    gtk_label_set_text(GTK_LABEL(S.statusBar), msg);
    gtk_widget_queue_draw(S.graph);
    g_free(t);
  }
}

static void onRunToggled(GtkToggleButton *b, gpointer) {
  if (!S.eng) return;
  bool on = gtk_toggle_button_get_active(b);
  S.eng->setRunning(on);
  gtk_button_set_label(GTK_BUTTON(b), on ? "⏸ alto" : "▶ marcha");
}

static void onFftChanged(GtkComboBox *c, gpointer) {
  if (!S.eng) return;
  gchar *t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(c));
  if (t) { S.eng->setFftSize((uint32_t)atoi(t)); g_free(t); }
}

static void onQualChanged(GtkComboBox *c, gpointer) {
  if (!S.eng) return;
  int i = gtk_combo_box_get_active(GTK_COMBO_BOX(c));
  // rápido: pocos puntos y pinta rápido; fino: más puntos y paso más pausado
  if (i == 0)      { S.eng->setSweepSteps(64);  S.eng->setSweepPaceMs(10); }
  else if (i == 1) { S.eng->setSweepSteps(160); S.eng->setSweepPaceMs(35); }
  else             { S.eng->setSweepSteps(360); S.eng->setSweepPaceMs(60); }
}

static void onPhaseToggled(GtkToggleButton *b, gpointer) {
  if (S.eng) S.eng->setViewPhase(gtk_toggle_button_get_active(b));
}

static void onStoreClicked(GtkButton *, gpointer) {
  if (!S.eng) return;
  S.stored = std::make_unique<Curves>(S.eng->snapshot());
  gtk_widget_queue_draw(S.graph);
}

static void onClearClicked(GtkButton *, gpointer) {
  S.stored.reset();
  gtk_widget_queue_draw(S.graph);
}

static gboolean tickPoll(gpointer) {
  if (S.eng) {
    Curves c = S.eng->snapshot();
    if (c.serial != S.cur.serial) {
      S.cur = std::move(c);
      gtk_widget_queue_draw(S.graph);
    }
  }
  return G_SOURCE_CONTINUE;
}

static void onWinRealize(GtkWidget *, gpointer) {
  g_idle_add(doEmbedIdle, nullptr);
}

static void buildTopBar(GtkWidget *box) {
  // --- modos (grupo exclusivo) ---
  S.modeBtn[MODE_EQ]  = makeRadioBtn("EQ", nullptr, G_CALLBACK(onModeToggled), (gpointer)(gintptr)MODE_EQ);
  S.modeBtn[MODE_DYN] = makeRadioBtn("Dinámica", S.modeBtn[MODE_EQ], G_CALLBACK(onModeToggled), (gpointer)(gintptr)MODE_DYN);
  S.modeBtn[MODE_THD] = makeRadioBtn("THD", S.modeBtn[MODE_EQ], G_CALLBACK(onModeToggled), (gpointer)(gintptr)MODE_THD);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S.modeBtn[MODE_EQ]), TRUE);
  for (int i = 0; i < 3; ++i)
    gtk_box_pack_start(GTK_BOX(box), S.modeBtn[i], FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);

  // --- LR / M/S (grupo exclusivo) ---
  S.lrBtn[0] = makeRadioBtn("LR", nullptr, G_CALLBACK(onLrToggled), nullptr);
  S.lrBtn[1] = makeRadioBtn("M/S", S.lrBtn[0], G_CALLBACK(onLrToggled), nullptr);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S.lrBtn[0]), TRUE);
  gtk_box_pack_start(GTK_BOX(box), S.lrBtn[0], FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(box), S.lrBtn[1], FALSE, FALSE, 2);

  // --- sample rate ---
  gtk_box_pack_start(GTK_BOX(box), gtk_label_new("muestreo:"), FALSE, FALSE, 4);
  GtkWidget *srCombo = gtk_combo_box_text_new();
  const char *srs[] = {"44100", "48000", "88200", "96000", "192000"};
  for (auto s : srs) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(srCombo), s);
  gtk_combo_box_set_active(GTK_COMBO_BOX(srCombo), 1);
  g_signal_connect(srCombo, "changed", G_CALLBACK(onSrChanged), srCombo);
  gtk_box_pack_start(GTK_BOX(box), srCombo, FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);

  // --- EQ: impulso / barrido (grupo exclusivo) + fase + FFT ---
  S.srcBtn[0] = makeRadioBtn("impulso", nullptr, G_CALLBACK(onSrcToggled), nullptr);
  S.srcBtn[1] = makeRadioBtn("barrido", S.srcBtn[0], G_CALLBACK(onSrcToggled), nullptr);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S.srcBtn[0]), TRUE);
  gtk_box_pack_start(GTK_BOX(box), S.srcBtn[0], FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(box), S.srcBtn[1], FALSE, FALSE, 2);
  S.phaseBtn = gtk_toggle_button_new_with_label("grados");
  g_signal_connect(S.phaseBtn, "toggled", G_CALLBACK(onPhaseToggled), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.phaseBtn, FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_label_new("barrido:"), FALSE, FALSE, 4);
  S.qualCombo = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.qualCombo), "rapido");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.qualCombo), "normal");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.qualCombo), "fino");
  gtk_combo_box_set_active(GTK_COMBO_BOX(S.qualCombo), 1);
  g_signal_connect(S.qualCombo, "changed", G_CALLBACK(onQualChanged), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.qualCombo, FALSE, FALSE, 2);

  S.fftCombo = gtk_combo_box_text_new();
  const char *ffts[] = {"8192", "16384", "32768", "65536"};
  for (auto f : ffts) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.fftCombo), f);
  gtk_combo_box_set_active(GTK_COMBO_BOX(S.fftCombo), 1);
  g_signal_connect(S.fftCombo, "changed", G_CALLBACK(onFftChanged), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.fftCombo, FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);
  S.runBtn = gtk_toggle_button_new_with_label("▶ marcha");
  g_signal_connect(S.runBtn, "toggled", G_CALLBACK(onRunToggled), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.runBtn, FALSE, FALSE, 2);
  GtkWidget *storeBtn = gtk_button_new_with_label("store");
  g_signal_connect(storeBtn, "clicked", G_CALLBACK(onStoreClicked), nullptr);
  gtk_box_pack_start(GTK_BOX(box), storeBtn, FALSE, FALSE, 2);
  GtkWidget *clearBtn = gtk_button_new_with_label("clear");
  g_signal_connect(clearBtn, "clicked", G_CALLBACK(onClearClicked), nullptr);
  gtk_box_pack_start(GTK_BOX(box), clearBtn, FALSE, FALSE, 2);
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
  gdk_set_allowed_backends("x11");  // ANTES de gtk_init: XWayland, imprescindible para incrustar GUIs x11
  gtk_init(&argc, &argv);

  resetView();
  const char *path = argc > 1 ? argv[1] : "/home/dani/.clap/neve1073.clap";
  std::string err;
  if (!S.plugin.load(path, err)) {
    fprintf(stderr, "ERROR: no se pudo cargar %s: %s\n", path, err.c_str());
    return 1;
  }
  if (!S.plugin.activateAt(S.sampleRate, 16, 2048)) {
    fprintf(stderr, "ERROR: activateAt\n");
    return 1;
  }
  S.plugin.start();
  S.eng = new Engine(S.plugin);
  S.eng->start();
  S.eng->setMode(MeasMode::EqImpulse);

  S.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(S.win), "plugdoc");
  gtk_window_set_default_size(GTK_WINDOW(S.win), 1280, 860);
  gtk_window_maximize(GTK_WINDOW(S.win));
  g_signal_connect(S.win, "destroy", G_CALLBACK(gtk_main_quit), nullptr);

  GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_container_add(GTK_CONTAINER(S.win), vbox);

  GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_pack_start(GTK_BOX(vbox), top, FALSE, FALSE, 0);
  buildTopBar(top);

  GtkWidget *prow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_pack_start(GTK_BOX(vbox), prow, FALSE, FALSE, 0);
  buildParamRow(prow);
  pushThd();
  pushDyn();
  pushEq();
  syncControlSensitivity();

  GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(vbox), hbox, TRUE, TRUE, 0);

  S.graph = gtk_drawing_area_new();
  gtk_widget_set_hexpand(S.graph, TRUE);
  gtk_widget_set_vexpand(S.graph, TRUE);
  // OJO: NO pedir GDK_SMOOTH_SCROLL_MASK. Bajo Mutter/XWayland la rueda llega
  // como GDK_SCROLL_SMOOTH con delta_y = 0 (sin información de signo) y el zoom
  // no enterarse. Sin esa máscara GDK entrega UP/DOWN discretos (botones 4/5).
  gtk_widget_add_events(S.graph, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                                 GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK);
  g_signal_connect(S.graph, "draw", G_CALLBACK(onGraphDrawAll), nullptr);
  g_signal_connect(S.graph, "scroll-event", G_CALLBACK(onGraphScroll), nullptr);
  g_signal_connect(S.graph, "button-press-event", G_CALLBACK(onGraphButton), nullptr);
  g_signal_connect(S.graph, "button-release-event", G_CALLBACK(onGraphButton), nullptr);
  g_signal_connect(S.graph, "motion-notify-event", G_CALLBACK(onGraphMotion), nullptr);
  gtk_box_pack_start(GTK_BOX(hbox), S.graph, TRUE, TRUE, 2);

  S.embedScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(S.embedScroll),
                                 GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  // reservar tamaño real al panel: si no, la caja con hexpand del gráfico se
  // lo come y el scrolled queda en una tira de ~40 px (error visto 24-nov)
  gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(S.embedScroll), 224);
  gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(S.embedScroll), 400);
  gtk_widget_set_size_request(S.embedScroll, 230, 700);
  S.embedArea = gtk_drawing_area_new();
  gtk_widget_set_size_request(S.embedArea, 204, 819);
  g_signal_connect(S.embedArea, "draw", G_CALLBACK(onEmbedDraw), nullptr);
  gtk_container_add(GTK_CONTAINER(S.embedScroll), S.embedArea);
  gtk_box_pack_start(GTK_BOX(hbox), S.embedScroll, FALSE, FALSE, 2);

  S.statusBar = gtk_label_new(S.plugin.pluginName().c_str());
  gtk_label_set_xalign(GTK_LABEL(S.statusBar), 0.0);
  gtk_box_pack_start(GTK_BOX(vbox), S.statusBar, FALSE, FALSE, 2);

  g_signal_connect(S.win, "realize", G_CALLBACK(onWinRealize), nullptr);

  g_timeout_add(33, tickPoll, nullptr);
  gtk_widget_show_all(S.win);
  gtk_main();

  if (S.eng) { S.eng->stop(); delete S.eng; S.eng = nullptr; }
  S.plugin.stop();
  S.plugin.deactivate();
  S.plugin.unload();
  return 0;
}
