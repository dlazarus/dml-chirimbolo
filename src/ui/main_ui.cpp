// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// chirimbolo — UI GTK3 (backend X11)
//
// Dos ventanas:
//   - principal: controles + gráfico de análisis (siempre visible; arranca SIN
//     plugin cargado)
//   - plugin: la GUI del plugin medido, incrustada por X11 (solo si el plugin la
//     ofrece; se puede cerrar sin salir de la aplicación)
//
// Carga: botón «cargar plugin…» (navegador de archivos) o pasándolo por la línea
// de órdenes. Se puede cambiar de plugin en caliente.
//
// Zoom en los modos de frecuencia (EQ y THD):
//   - ctrl + rueda: arriba acerca, abajo aleja (centrado en el cursor)
//   - click + arrastrar abajo-derecha: zoom al rectángulo
//   - click + arrastrar arriba-izquierda: restablece los límites por defecto
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/Xlib.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <memory>

#include "host/plugin_backend.h"   // factory + interfaz común (CLAP/VST2/…)
#include "dsp/measurement.h"

using namespace chirimbolo;

// ---------------------------------------------------------------------------
// estado global de la app
// ---------------------------------------------------------------------------
enum Mode { MODE_EQ = 0, MODE_DYN = 1, MODE_THD = 2, MODE_TRANSFER = 3 };

struct View {
  double f1 = 20.0, f2 = 20000.0;   // Hz (eje X log)
  double dbTop = 20.0, dbBot = -20.0;
};

static const View DEF_EQ  = {20.0, 20000.0,  20.0, -20.0};
static const View DEF_THD = {20.0, 20000.0,  10.0, -90.0};
// Transferencia: f1/f2 = dB de ENTRADA (eje X), dbTop/dbBot = dB de SALIDA (eje Y)
// spans X=Y exactos: la rejilla sale en CUADRADOS perfectos (pedidio usuario 1-dic)
static const View DEF_TRANSFER = {-100.0, 0.0, 0.0, -100.0};
// Dinámica: f1/f2 = SEGUNDOS (eje X), dbTop/dbBot = AMPLITUD lineal (eje Y).
// Mientras no se hace zoom (dynAuto) el eje X se autoajusta a la duración de la
// señal; con zoom se fija hasta restablecer (arriba-izquierda).
static const View DEF_DYN = {0.0, 6.0, 1.0, -1.0};
static const double PHASE_TOP = 180.0, PHASE_BOT = -180.0;

struct AppState {
  std::unique_ptr<PluginBackend> be;   // backend elegido por extensión (.clap/.so/…)
  bool loaded = false;
  std::string path;                 // plugin cargado
  GtkWidget *win = nullptr;
  GtkWidget *graph = nullptr;
  // ventana del plugin
  GtkWidget *plugWin = nullptr;
  GtkWidget *embedArea = nullptr;
  GtkWidget *embedScroll = nullptr;
  bool guiEmbedded = false;
  uint32_t guiW = 0, guiH = 0;
  // controles
  GtkWidget *openBtn = nullptr, *ejectBtn = nullptr, *guiBtn = nullptr;
  GtkWidget *modeBtn[4] = {};
  GtkWidget *lrBtn[2] = {};        // 0 = LR, 1 = M/S (grupo radio)
  GtkWidget *srcBtn[2] = {};       // 0 = impulso, 1 = barrido (grupo radio)
  GtkWidget *statusBar = nullptr;
  GtkWidget *backendChip = nullptr;   // chip CLAP / VST2 / VST3 / LV2 del backend activo
  GtkWidget *srCombo = nullptr, *fftCombo = nullptr, *qualCombo = nullptr,
            *phaseBtn = nullptr, *runBtn = nullptr, *storeBtn = nullptr,
            *clearBtn = nullptr;
  Mode mode = MODE_EQ;
  bool lr = true;
  double sampleRate = 48000.0;
  // motor
  Engine *eng = nullptr;
  Curves cur;
  std::unique_ptr<Curves> stored;
  bool srcSweep = false;
  // fila de parámetros por modo
  GtkWidget *paramStack = nullptr;
  GtkWidget *thdFreq = nullptr, *thdLvl = nullptr, *thdNh = nullptr;
  GtkWidget *dynFreq = nullptr, *dynDb1 = nullptr, *dynT1 = nullptr,
            *dynDb2 = nullptr, *dynT2 = nullptr;
  GtkWidget *dynSil = nullptr, *dynPreDb = nullptr, *dynPreT = nullptr;
  GtkWidget *dynCrit = nullptr;   // combo criterio ataque/release (tau 63.2% / +-10%)
  GtkWidget *trFreq = nullptr, *trFrom = nullptr, *trTo = nullptr,
            *trStep = nullptr, *trMs = nullptr;
  GtkWidget *eqLvl = nullptr;
  // vistas / zoom
  View eq{DEF_EQ}, thd{DEF_THD}, tr{DEF_TRANSFER}, dyn{DEF_DYN};
  bool dynAuto = true;   // Dinámica: eje X autoajustado (sin zoom aún)
  bool dragging = false;
  double dX0 = 0, dY0 = 0, dX1 = 0, dY1 = 0;
  std::string lastDir;
};

static AppState S;

// Estado/CLI visual de la app (definiciones abajo). Delante del sitio de uso para que
// el código de la GUI embebida (X11) también pueda pintar sus fallos en la barra.
static void setStatus(const char *msg);
static void setStatusErr(const char *msg);
static void setBackendChip(const char *name, bool err = false);

// CSS nuestro: el chip del backend y los errores de carga en rojo. Se aplica una
// sola vez, al crear la ventana (m9/fm2: antes los fallos solo salían por consola).
static void applyCss() {
  static bool done = false;
  if (done) return;
  done = true;
  GtkCssProvider *p = gtk_css_provider_new();
  const char *css =
    "label.chip      { background-color: #2f6f9f; color: #ffffff; padding: 1px 9px;"
    "                  border-radius: 9px; font-weight: bold; }"
    "label.chip-warn { background-color: #b03a2e; color: #ffffff; padding: 1px 9px;"
    "                  border-radius: 9px; font-weight: bold; }"
    "label.status-err{ color: #b03a2e; font-weight: bold; }";
    gtk_css_provider_load_from_data(p, css, -1, nullptr);
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
      GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref(p);
}


// El gráfico de transferencia es SIEMPRE CUADRADO (relación 1:1 dB/dB visible
// de verdad, da igual la ventana o el monitor): se inscribe un cuadrado de
// lado min(ancho, alto) centrado en el área de dibujo. MISMA geometría para
// dibujar y para zoom (zoom.h) o los clics irían desfasados.
struct SqGeom { double x0, y0, s; };
static SqGeom transferGeom(int w, int h) {
  double s = std::min(w, h);
  return { (w - s) / 2.0, (h - s) / 2.0, s };
}

static View &curView() {
  if (S.mode == MODE_TRANSFER) return S.tr;
  if (S.mode == MODE_DYN) return S.dyn;
  return S.mode == MODE_THD ? S.thd : S.eq;
}
static const View &curViewC() {
  if (S.mode == MODE_TRANSFER) return S.tr;
  if (S.mode == MODE_DYN) return S.dyn;
  return S.mode == MODE_THD ? S.thd : S.eq;
}
static void resetView() {
  S.eq = DEF_EQ; S.thd = DEF_THD; S.tr = DEF_TRANSFER; S.dyn = DEF_DYN;
  S.dynAuto = true;
  S.eq.f2 = std::min(S.eq.f2, S.sampleRate / 2.0);
  S.thd.f2 = std::min(S.thd.f2, S.sampleRate / 2.0);
}
static void clampView(View &v) {
  if (S.mode == MODE_DYN) {   // ejes tiempo(s)/amplitud: sin topes de Hz ni dB
    if (v.f2 - v.f1 < 0.02) v.f2 = v.f1 + 0.02;
    if (v.dbTop - v.dbBot < 0.02) v.dbTop = v.dbBot + 0.02;
    return;
  }
  if (S.mode == MODE_TRANSFER) {   // ejes en dB, NO en Hz: sin límites de Nyquist
    if (v.f2 - v.f1 < 2.0) v.f2 = v.f1 + 2.0;
    if (v.dbBot >= v.dbTop) v.dbBot = v.dbTop - 1.0;
    // REJILLA CUADRADA: fuerzo spans idénticos en X e Y (ampliando el menor,
    // centrado) para que el paso igual en dB se vea como cuadros perfectos
    // también en píxeles, tras cualquier zoom rectangular
    double xs = v.f2 - v.f1, ys = v.dbTop - v.dbBot, s = std::max(xs, ys);
    if (ys < s) { double c = (v.dbTop + v.dbBot) / 2.0; v.dbTop = c + s / 2.0; v.dbBot = c - s / 2.0; }
    if (xs < s) { double c = (v.f1 + v.f2) / 2.0; v.f2 = c + s / 2.0; v.f1 = c - s / 2.0; }
    return;
  }
  const double nyq = S.sampleRate / 2.0;
  if (v.f1 < 1.0) v.f1 = 1.0;
  if (v.f2 > nyq) v.f2 = nyq;
  if (v.f2 / v.f1 < 1.02) v.f2 = v.f1 * 1.02;
  if (v.dbBot >= v.dbTop) v.dbBot = v.dbTop - 1.0;
}

// ---------------------------------------------------------------------------
// rejilla y ejes
// ---------------------------------------------------------------------------
// paso "bonito" para la rejilla de dB: solo ENTEROS (con pasos fraccionarios,
// p. ej. 2.5, las etiquetas rotuladas con %.0f salían inconsistentes)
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

struct Mapper {
  int w, h;
  double f1, f2, v1, v2;
  bool phase;
  double xOf(double f) const {
    return (std::log10(f) - std::log10(f1)) / (std::log10(f2) - std::log10(f1)) * (w - 1) + 0.5;
  }
  double yOf(double v) const { return (v1 - v) / (v1 - v2) * (h - 1) + 0.5; }
  double invF(double x) const {
    double t = (x - 0.5) / (w - 1);
    return std::pow(10.0, std::log10(f1) + t * (std::log10(f2) - std::log10(f1)));
  }
  double invV(double y) const { return v1 - (y - 0.5) / (h - 1) * (v1 - v2); }
};

static void drawGridFreq(cairo_t *cr, int w, int h, const View &v, bool phase, Mapper &m) {
  m.w = w; m.h = h; m.f1 = v.f1; m.f2 = v.f2; m.phase = phase;
  m.v1 = phase ? PHASE_TOP : v.dbTop;
  m.v2 = phase ? PHASE_BOT : v.dbBot;

  cairo_set_line_width(cr, 1.0);
  int d0 = (int)std::floor(std::log10(v.f1)), d1 = (int)std::ceil(std::log10(v.f2));
  for (int dec = d0; dec <= d1; ++dec) {
    for (int mm = 1; mm <= 9; ++mm) {
      double f = mm * std::pow(10.0, dec);
      if (f < v.f1 || f > v.f2) continue;
      double x = m.xOf(f);
      bool major = (mm == 1), mid = (mm == 2 || mm == 5);
      double gap = std::fabs(m.xOf(f * 2) - x);
      if (!major && !mid && gap < 7) continue;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : (mid ? 0.55 : 0.28));
      cairo_move_to(cr, x, 0); cairo_line_to(cr, x, h); cairo_stroke(cr);
    }
  }

  double step;
  if (phase) step = 45.0;
  else       step = niceStep((v.dbTop - v.dbBot) / 8.0);
  double first = std::ceil((m.v2 - 1e-9) / step) * step;
  for (double val = first; val <= m.v1 + 1e-9; val += step) {
    bool isZero = std::fabs(val) < 1e-9;
    cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, isZero ? 0.9 : 0.35);
    if (isZero) cairo_set_line_width(cr, 1.4);
    cairo_move_to(cr, 0, m.yOf(val)); cairo_line_to(cr, w, m.yOf(val)); cairo_stroke(cr);
    cairo_set_line_width(cr, 1.0);
  }

  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 11);
  char buf[32];
  auto label = [&](double x, double y, const char *txt) { labelChip(cr, txt, x, y); };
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
      double tx = x + 3;
      cairo_text_extents_t te;
      cairo_text_extents(cr, buf, &te);
      if (tx + te.x_advance > w - 2) tx = x - te.x_advance - 3;
      if (tx < 1) tx = 1;
      label(tx, h - 5, buf);
    }
  }
  const bool left = !phase, right = phase;
  for (double val = first; val <= m.v1 + 1e-9; val += step) {
    double y = m.yOf(val);
    bool isZ = std::fabs(val) < 1e-9;
    if (left && y > 10 && y < h - 18) {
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

  if (!S.loaded) {
    const char *msg = "Sin plugin cargado · pulsa «cargar plugin…»";
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 18);
    cairo_text_extents_t te; cairo_text_extents(cr, msg, &te);
    cairo_set_source_rgb(cr, 0.45, 0.30, 0.10);
    cairo_move_to(cr, (w - te.x_advance) / 2.0, h * 0.45);
    cairo_show_text(cr, msg);
    return FALSE;
  }

  if (S.mode == MODE_DYN) {
    // zoom lineal (tiempo s / amplitud): sin zoom el eje X se autoajusta a la
    // duración de la señal; con zoom la vista S.dyn queda fija hasta restablecer
    if (S.dynAuto) {
      double tMax = (S.cur.mode == MeasMode::Dyn && S.cur.n > 1) ? S.cur.x.back() + 0.2 : 6.0;
      S.dyn = {0.0, tMax, 1.0, -1.0};
    }
    const View &v = S.dyn;
    auto xOf = [&](double t) { return (t - v.f1) / (v.f2 - v.f1) * (w - 1) + 0.5; };
    auto yOf = [&](double a) { return (v.dbTop - a) / (v.dbTop - v.dbBot) * (h - 1) + 0.5; };
    // paso "bonito" con candidatos fraccionarios (pasos <1 s para zoom de ms)
    auto niceStepF = [](double target) {
      const double c[] = {0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.25, 0.5,
                          1, 2, 5, 10, 20, 25, 50, 100};
      double best = c[0];
      for (double s : c) if (s <= target * 1.6) best = s;
      return best;
    };
    cairo_set_line_width(cr, 1.0);
    double stepX = niceStepF((v.f2 - v.f1) / 10.0);
    for (double t = std::ceil(v.f1 / stepX) * stepX; t <= v.f2 + 1e-9; t += stepX) {
      bool major = std::fabs(t) < 1e-9;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.9 : 0.35);
      if (major) cairo_set_line_width(cr, 1.4);
      cairo_move_to(cr, xOf(t), 0); cairo_line_to(cr, xOf(t), h); cairo_stroke(cr);
      cairo_set_line_width(cr, 1.0);
    }
    double stepY = niceStepF((v.dbTop - v.dbBot) / 8.0);
    for (double a = std::ceil(v.dbBot / stepY) * stepY; a <= v.dbTop + 1e-9; a += stepY) {
      bool major = std::fabs(a) < 1e-9;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.9 : 0.35);
      if (major) cairo_set_line_width(cr, 1.4);
      cairo_move_to(cr, 0, yOf(a)); cairo_line_to(cr, w, yOf(a)); cairo_stroke(cr);
      cairo_set_line_width(cr, 1.0);
    }
    cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    char buf[32];
    double lastLblX = -1e9;
    for (double t = std::ceil(v.f1 / stepX) * stepX; t <= v.f2 + 1e-9; t += stepX) {
      double x = xOf(t);
      if (x - lastLblX < 40) continue;
      lastLblX = x;
      if (stepX >= 1.0) snprintf(buf, sizeof buf, "%.0f s", t);
      else              snprintf(buf, sizeof buf, "%.3f s", t);
      cairo_text_extents_t te; cairo_text_extents(cr, buf, &te);
      double tx = x + 3;
      if (tx + te.x_advance > w - 2) tx = w - 2 - te.x_advance;
      if (tx < 1) tx = 1;
      labelChip(cr, buf, tx, h - 5);
    }
    for (double a = std::ceil(v.dbBot / stepY) * stepY; a <= v.dbTop + 1e-9; a += stepY) {
      double y = yOf(a);
      if (y < 12 || y > h - 18) continue;
      if (std::fabs(a) < 1e-9) snprintf(buf, sizeof buf, "0.00");
      else if (stepY >= 0.5)   snprintf(buf, sizeof buf, "%+.1f", a);
      else                     snprintf(buf, sizeof buf, "%+.3f", a);
      labelChip(cr, buf, 5, y - 3);
    }

    const Curves &c = S.cur;
    if (c.mode == MeasMode::Dyn && c.n > 1) {
      auto plot = [&](const std::vector<float> &ys, double r, double g, double bl) {
        cairo_set_line_width(cr, 1.5);
        cairo_set_source_rgba(cr, r, g, bl, 0.95);
        cairo_set_dash(cr, nullptr, 0, 0);
        bool started = false;
        for (size_t i = 0; i < ys.size() && i < c.x.size(); ++i) {
          double x = xOf(c.x[i]), y = yOf(ys[i]);
          if (x < -40 || x > w + 40) { started = false; continue; }   // fuera del zoom: corta la línea
          if (!started) { cairo_move_to(cr, x, y); started = true; } else cairo_line_to(cr, x, y);
        }
        cairo_stroke(cr);
      };
      plot(c.a, 0.15, 0.55, 0.85);   // envolvente de ENTRADA: azul
      plot(c.b, 0.80, 0.25, 0.10);   // envolvente de SALIDA: rojo
      for (size_t i = 0; i < c.marks.size(); ++i) {
        double x = xOf(c.marks[i]);
        if (x < 0 || x > w) continue;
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

  // ---- TRANSFERENCIA: entrada (dB) vs salida (dB), ejes LINEALES ----
  if (S.mode == MODE_TRANSFER) {
    const View &v = S.tr;
    SqGeom g = transferGeom(w, h);
    auto xOf = [&](double db) { return g.x0 + (db - v.f1) / (v.f2 - v.f1) * (g.s - 1) + 0.5; };
    auto yOf = [&](double db) { return g.y0 + (v.dbTop - db) / (v.dbTop - v.dbBot) * (g.s - 1) + 0.5; };

    // todo (rejilla, diagonal, curvas) recortado al cuadrado
    cairo_save(cr);
    cairo_rectangle(cr, g.x0, g.y0, g.s, g.s);
    cairo_clip(cr);

    cairo_set_line_width(cr, 1.0);
    double stepX = niceStep((v.f2 - v.f1) / 10.0);
    double stepY = stepX;   // MISMO paso dB en ambos ejes + spans iguales = cuadros
    for (double val = std::ceil(v.f1 / stepX) * stepX; val <= v.f2 + 1e-9; val += stepX) {
      bool major = std::fabs(val) < 1e-9;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.9 : 0.35);
      if (major) cairo_set_line_width(cr, 1.4);
      cairo_move_to(cr, xOf(val), g.y0); cairo_line_to(cr, xOf(val), g.y0 + g.s); cairo_stroke(cr);
      cairo_set_line_width(cr, 1.0);
    }
    for (double val = std::ceil(v.dbBot / stepY) * stepY; val <= v.dbTop + 1e-9; val += stepY) {
      bool major = std::fabs(val) < 1e-9;
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.9 : 0.35);
      if (major) cairo_set_line_width(cr, 1.4);
      cairo_move_to(cr, g.x0, yOf(val)); cairo_line_to(cr, g.x0 + g.s, yOf(val)); cairo_stroke(cr);
      cairo_set_line_width(cr, 1.0);
    }

    // diagonal de unidad 1:1 (salida = entrada): la pendiente de la curva
    // respecto a esta diagonal es el ratio (pendiente 0.5 = 2:1)
    double ua = std::max(v.f1, v.dbBot), ub = std::min(v.f2, v.dbTop);
    if (ub > ua) {
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, 0.8);
      double dash[2] = {7, 5}; cairo_set_dash(cr, dash, 2, 0);
      cairo_move_to(cr, xOf(ua), yOf(ua)); cairo_line_to(cr, xOf(ub), yOf(ub)); cairo_stroke(cr);
      cairo_set_dash(cr, nullptr, 0, 0);
    }

    const Curves &c = S.cur;
    auto plotTr = [&](const std::vector<double> &xs, const std::vector<float> &ys,
                      double r, double g, double b, bool dashed) {
      if (ys.empty() || xs.size() != ys.size()) return;
      cairo_set_line_width(cr, 1.6);
      cairo_set_source_rgba(cr, r, g, b, 0.95);
      if (dashed) { double pat[2] = {6, 4}; cairo_set_dash(cr, pat, 2, 0); }
      else cairo_set_dash(cr, nullptr, 0, 0);
      bool started = false;
      for (size_t i = 0; i < xs.size(); ++i) {
        if (!std::isfinite(ys[i]) || !std::isfinite(xs[i])) { started = false; continue; }
        double x = xOf(xs[i]), y = yOf(ys[i]);
        if (!started) { cairo_move_to(cr, x, y); started = true; } else cairo_line_to(cr, x, y);
      }
      cairo_stroke(cr);
      cairo_set_dash(cr, nullptr, 0, 0);
    };
    if (S.stored && S.stored->n && S.stored->mode == MeasMode::Transfer) {
      plotTr(S.stored->x, S.stored->a, 0.5, 0.5, 0.5, true);
      plotTr(S.stored->x, S.stored->b, 0.7, 0.6, 0.4, true);
    }
    if (c.mode == MeasMode::Transfer && c.n > 1) {
      plotTr(c.x, c.a, 0.10, 0.35, 0.85, false);   // rampa QUE SUBE: azul (ataque)
      plotTr(c.x, c.b, 0.80, 0.25, 0.10, false);   // rampa que BAJA: rojo (release)
    } else {
      cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
      cairo_set_font_size(cr, 16);
      const char *msg = "Pulsa marcha para medir la curva de transferencia";
      cairo_text_extents_t te; cairo_text_extents(cr, msg, &te);
      cairo_set_source_rgb(cr, 0.45, 0.30, 0.10);
      cairo_move_to(cr, g.x0 + (g.s - te.x_advance) / 2.0, g.y0 + g.s * 0.42);
      cairo_show_text(cr, msg);
    }
    cairo_restore(cr);   // fin del recorte al cuadrado

    // marco del cuadrado (fuera queda solo fondo)
    cairo_set_source_rgba(cr, 0.45, 0.45, 0.45, 0.9);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, g.x0, g.y0, g.s, g.s);
    cairo_stroke(cr);

    // etiquetas de ejes (dentro del cuadrado, a partir del borde)
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    char buf[32];
    double lastLblX = -1e9;
    for (double val = std::ceil(v.f1 / stepX) * stepX; val <= v.f2 + 1e-9; val += stepX) {
      double x = xOf(val);
      if (x < g.x0 - 1 || x > g.x0 + g.s + 1) continue;
      if (x - lastLblX < 34) continue;
      lastLblX = x;
      snprintf(buf, sizeof buf, "%.0f", val);
      cairo_text_extents_t te; cairo_text_extents(cr, buf, &te);
      double tx = x + 3;
      if (tx + te.x_advance > g.x0 + g.s - 2) tx = g.x0 + g.s - 2 - te.x_advance;
      if (tx < g.x0 + 1) tx = g.x0 + 1;
      labelChip(cr, buf, tx, g.y0 + g.s - 5);
    }
    for (double val = std::ceil(v.dbBot / stepY) * stepY; val <= v.dbTop + 1e-9; val += stepY) {
      double y = yOf(val);
      if (y < g.y0 + 10 || y > g.y0 + g.s - 18) continue;
      // la banda superior la ocupan los chips de info/leyenda: si una etiqueta
      // cae ahí, se omite (si no, el "0" parece el principio de la info, 1-dic)
      if (y < g.y0 + 112) continue;
      snprintf(buf, sizeof buf, "%.0f", val);
      labelChip(cr, buf, g.x0 + 5, y - 3);
    }
    // chip 1:1 junto al extremo superior de la diagonal
    if (ub > ua) {
      labelChip(cr, "1:1", std::max(g.x0 + 4.0, xOf(ub) - 34), std::min(g.y0 + g.s - 8, yOf(ub) + 16));
    }
    if (!c.info.empty() && c.mode == MeasMode::Transfer) {
      cairo_set_font_size(cr, 12);
      // x0+40: dejamos libre la columna de etiquetas del eje Y (si no, el "0"
      // del eje se fusiona con la info, visto 1-dic)
      labelChip(cr, c.info.c_str(), g.x0 + 40, g.y0 + 44);
      if (c.progress < 1.0) {
        // progreso abajo-derecha: arriba choca con la info (larga) — visto 1-dic
        snprintf(buf, sizeof buf, "barriendo… %3.0f%%", 100.0 * c.progress);
        // base a -46: con -26 la caja del chip tocaba la parte superior de las
        // etiquetas del eje X (interferencia vista 1-dic)
        labelChip(cr, buf, g.x0 + g.s - 160, g.y0 + g.s - 46);
      }
    }
    // leyenda breve (bajo la info: si se pega al borde tapa las etiquetas,
    // error visto 1-dic)
    cairo_set_font_size(cr, 11);
    labelChip(cr, "x: nivel de ENTRADA dB - y: nivel de SALIDA dB", g.x0 + 40, g.y0 + 62);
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

    // marcas de armónicos: verticales CORTAS arriba (no cruzan el gráfico)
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
      cairo_set_font_size(cr, 12);
      labelChip(cr, c.info.c_str(), 24, 44);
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
    for (size_t i = 0; i < xs.size(); ++i) {
      if (!std::isfinite(ys[i]) || !std::isfinite(xs[i])) { started = false; continue; }
      double x = m.xOf(xs[i]);
      double y = m.yOf(ys[i]);
      if (y < -40) y = -40; if (y > h + 40) y = h + 40;
      if (x < -2000) x = -2000; if (x > w + 2000) x = w + 2000;
      if (!started) { cairo_move_to(cr, x, y); started = true; }
      else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
    cairo_set_dash(cr, nullptr, 0, 0);
  };

  if (S.stored && S.stored->n) {
    plot(S.stored->x, S.stored->viewPhase ? S.stored->pha : S.stored->a, 0.5, 0.5, 0.5, true);
    plot(S.stored->x, S.stored->viewPhase ? S.stored->phb : S.stored->b, 0.7, 0.6, 0.4, true);
  }
  bool ph = phase;
  plot(c.x, ph ? c.pha : c.a, 0.10, 0.35, 0.85, false);   // L o M: azul
  plot(c.x, ph ? c.phb : c.b, 0.10, 0.60, 0.25, false);   // R o S: verde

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

static void drawZoomRubber(cairo_t *cr) {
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

static void drawZoomHint(cairo_t *cr, int w) {
  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 10);
  cairo_set_source_rgba(cr, 0.45, 0.45, 0.45, 0.9);
  // ojo: los glifos ↘/↖ salen como «tofu» con Sans+cairo en este sistema; mejor texto
  const char *hint = "ctrl+rueda = zoom · arrastrar abajo-dcha = acercar · arriba-izq = restablecer";
  cairo_text_extents_t te; cairo_text_extents(cr, hint, &te);
  cairo_move_to(cr, w - te.x_advance - 8, 16);
  cairo_show_text(cr, hint);
}

static gboolean onGraphDrawAll(GtkWidget *area, cairo_t *cr, gpointer d) {
  onGraphDraw(area, cr, d);
  GtkAllocation al; gtk_widget_get_allocation(area, &al);
  if (S.loaded) { drawZoomRubber(cr); drawZoomHint(cr, al.width); }
  return FALSE;
}

// ---------------------------------------------------------------------------
// eventos de zoom
// ---------------------------------------------------------------------------
static gboolean onGraphScroll(GtkWidget *area, GdkEventScroll *ev, gpointer) {
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[scroll] dir=%d delta_y=%+g state=0x%x ctrl=%d\n",
            (int)ev->direction, ev->delta_y, (unsigned)ev->state,
            (ev->state & GDK_CONTROL_MASK) ? 1 : 0);
  if (!S.loaded) return FALSE;
  if (!(ev->state & GDK_CONTROL_MASK)) return FALSE;   // solo ctrl+rueda
  GtkAllocation al; gtk_widget_get_allocation(area, &al);
  View &v = curView();

  // Rueda: NO se pide GDK_SMOOTH_SCROLL_MASK porque bajo Mutter/XWayland llega
  // como SMOOTH con delta_y = 0 (sin signo) → UP/DOWN discretos. Se aceptan
  // además los deltas suaves reales si el backend los da.
  double steps = 0;
  if (ev->direction == GDK_SCROLL_UP)          steps = 1;
  else if (ev->direction == GDK_SCROLL_DOWN)   steps = -1;
  else if (ev->direction == GDK_SCROLL_SMOOTH) steps = -ev->delta_y;
  else if (ev->direction == GDK_SCROLL_LEFT)   steps = 1;
  else if (ev->direction == GDK_SCROLL_RIGHT)  steps = -1;
  if (steps == 0.0) return FALSE;
  if (steps > 3) steps = 3; if (steps < -3) steps = -3;
  double k = std::pow(0.8, steps);   // >1 acerca, <1 aleja

  if (S.mode == MODE_TRANSFER) {   // ejes dB lineales sobre el CUADRADO inscrito
    SqGeom g = transferGeom(al.width, al.height);
    double cx = v.f1 + (ev->x - g.x0 - 0.5) / (g.s - 1) * (v.f2 - v.f1);
    double cy = v.dbTop - (ev->y - g.y0 - 0.5) / (g.s - 1) * (v.dbTop - v.dbBot);
    v.f1 = cx + (v.f1 - cx) * k; v.f2 = cx + (v.f2 - cx) * k;
    v.dbTop = cy + (v.dbTop - cy) * k; v.dbBot = cy + (v.dbBot - cy) * k;
    clampView(v);
    gtk_widget_queue_draw(S.graph);
    return TRUE;
  }
  if (S.mode == MODE_DYN) {   // tiempo/amplitud lineales sobre TODO el área
    double cx = v.f1 + (ev->x - 0.5) / (al.width - 1) * (v.f2 - v.f1);
    double cy = v.dbTop - (ev->y - 0.5) / (al.height - 1) * (v.dbTop - v.dbBot);
    v.f1 = cx + (v.f1 - cx) * k; v.f2 = cx + (v.f2 - cx) * k;
    v.dbTop = cy + (v.dbTop - cy) * k; v.dbBot = cy + (v.dbBot - cy) * k;
    clampView(v);
    S.dynAuto = false;   // deja de autoajustar el eje X a la duración
    gtk_widget_queue_draw(S.graph);
    return TRUE;
  }
  Mapper m; m.w = al.width; m.h = al.height;
  bool phase = (S.mode == MODE_EQ && S.cur.viewPhase);
  m.f1 = v.f1; m.f2 = v.f2; m.phase = phase;
  m.v1 = phase ? PHASE_TOP : v.dbTop;
  m.v2 = phase ? PHASE_BOT : v.dbBot;

  double fc = m.invF(ev->x), vc = m.invV(ev->y);
  double lf = std::log10(v.f1), l2 = std::log10(v.f2), lcf = std::log10(fc);
  v.f1 = std::pow(10.0, lcf + (lf - lcf) * k);
  v.f2 = std::pow(10.0, lcf + (l2 - lcf) * k);
  if (!phase) {                       // en la vista de grados solo se zoomea X
    v.dbTop = vc + (v.dbTop - vc) * k;
    v.dbBot = vc + (v.dbBot - vc) * k;
  }
  clampView(v);
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[zoom] dir=%d delta_y=%g steps=%+g -> f=[%.1f,%.1f] db=[%+.1f,%+.1f]\n",
            (int)ev->direction, ev->delta_y, steps, v.f1, v.f2, v.dbTop, v.dbBot);
  gtk_widget_queue_draw(S.graph);
  return TRUE;
}

static gboolean onGraphButton(GtkWidget *area, GdkEventButton *ev, gpointer) {
  if (getenv("CHIRIMBOLO_DEBUG"))
    fprintf(stderr, "[button] type=%d button=%d x=%.0f y=%.0f state=0x%x\n",
            (int)ev->type, (int)ev->button, ev->x, ev->y, (unsigned)ev->state);
  if (!S.loaded) return FALSE;
  if (ev->type == GDK_BUTTON_PRESS && ev->button == 1) {
    S.dragging = true; S.dX0 = S.dX1 = ev->x; S.dY0 = S.dY1 = ev->y;
    gtk_widget_queue_draw(area);
    return TRUE;
  }
  if (ev->type == GDK_BUTTON_RELEASE && ev->button == 1 && S.dragging) {
    S.dragging = false;
    View &v = curView();
    double dx = ev->x - S.dX0, dy = ev->y - S.dY0;
    if (dx < -12 && dy < -12) {           // arriba-izquierda = restablecer
      if (S.mode == MODE_TRANSFER) v = DEF_TRANSFER;
    else if (S.mode == MODE_DYN) { v = DEF_DYN; S.dynAuto = true; }
    else if (S.mode == MODE_THD) v = DEF_THD; else v = DEF_EQ;
      v.f2 = std::min(v.f2, S.sampleRate / 2.0);
    } else if (dx > 12 && dy > 12 && S.mode == MODE_DYN) {
      // zoom a la selección: tiempo/amplitud lineales sobre TODO el área
      GtkAllocation al; gtk_widget_get_allocation(area, &al);
      double t0 = v.f1 + (std::min(S.dX0, S.dX1) - 0.5) / (al.width - 1) * (v.f2 - v.f1);
      double t1 = v.f1 + (std::max(S.dX0, S.dX1) - 0.5) / (al.width - 1) * (v.f2 - v.f1);
      double aTop = v.dbTop - (std::min(S.dY0, S.dY1) - 0.5) / (al.height - 1) * (v.dbTop - v.dbBot);
      double aBot = v.dbTop - (std::max(S.dY0, S.dY1) - 0.5) / (al.height - 1) * (v.dbTop - v.dbBot);
      if (t1 - t0 > 0.005 && aTop - aBot > 0.005) {
        v.f1 = t0; v.f2 = t1; v.dbTop = aTop; v.dbBot = aBot;
        S.dynAuto = false;
      }
    } else if (dx > 12 && dy > 12 && S.mode == MODE_TRANSFER) {
      // zoom a la selección: ejes dB lineales sobre el CUADRADO inscrito
      GtkAllocation al; gtk_widget_get_allocation(area, &al);
      SqGeom g = transferGeom(al.width, al.height);
      auto invX = [&](double px) { return v.f1 + (px - g.x0 - 0.5) / (g.s - 1) * (v.f2 - v.f1); };
      auto invY = [&](double py) { return v.dbTop - (py - g.y0 - 0.5) / (g.s - 1) * (v.dbTop - v.dbBot); };
      // la selección se limita al cuadrado (fuera no hay datos)
      double px0 = std::max(std::min(S.dX0, S.dX1), g.x0), px1 = std::min(std::max(S.dX0, S.dX1), g.x0 + g.s);
      double py0 = std::max(std::min(S.dY0, S.dY1), g.y0), py1 = std::min(std::max(S.dY0, S.dY1), g.y0 + g.s);
      if (px1 - px0 > 8 && py1 - py0 > 8) {
        v.f1 = invX(px0); v.f2 = invX(px1);
        v.dbTop = invY(py0); v.dbBot = invY(py1);
      }
    } else if (dx > 12 && dy > 12) {      // abajo-derecha = zoom a la selección
      Mapper m; GtkAllocation al; gtk_widget_get_allocation(area, &al);
      m.w = al.width; m.h = al.height;
      bool phase = (S.mode == MODE_EQ && S.cur.viewPhase);
      m.f1 = v.f1; m.f2 = v.f2; m.phase = phase;
      m.v1 = phase ? PHASE_TOP : v.dbTop; m.v2 = phase ? PHASE_BOT : v.dbBot;
      v.f1 = m.invF(std::min(S.dX0, S.dX1));
      v.f2 = m.invF(std::max(S.dX0, S.dX1));
      if (!phase) {
        v.dbTop = m.invV(std::min(S.dY0, S.dY1));
        v.dbBot = m.invV(std::max(S.dY0, S.dY1));
      }
    }
    clampView(v);
    if (getenv("CHIRIMBOLO_DEBUG"))
      fprintf(stderr, "[zoom-rect] dx=%+.0f dy=%+.0f -> f=[%.1f,%.1f] db=[%+.1f,%+.1f]\n",
              dx, dy, v.f1, v.f2, v.dbTop, v.dbBot);
    gtk_widget_queue_draw(area);
    return TRUE;
  }
  return FALSE;
}

static gboolean onGraphMotion(GtkWidget *area, GdkEventMotion *ev, gpointer) {
  static double lastDbg = 0;
  if (getenv("CHIRIMBOLO_DEBUG") && ev->time - lastDbg > 300) {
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
// ventana del plugin (separada de la de análisis)
// ---------------------------------------------------------------------------
static gboolean onEmbedDraw(GtkWidget *area, cairo_t *cr, gpointer) {
  GtkAllocation al;
  gtk_widget_get_allocation(area, &al);
  cairo_set_source_rgb(cr, 0.85, 0.85, 0.83);
  cairo_paint(cr);
  if (!S.guiEmbedded) {
    cairo_set_source_rgb(cr, 0.4, 0.4, 0.4);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 12);
    cairo_move_to(cr, 12, 24);
    cairo_show_text(cr, S.loaded ? "este plugin no ofrece GUI" : "sin plugin cargado");
  }
  return FALSE;
}

// Ajusta la ventana del plugin para que la GUI quepa JUSTA (sin barras de
// scroll): comparamos el alto ancho realmente asignado al scrolled con el que
// pide el plugin y corregimos por defecto (así da igual el alto de la barra de
// título del WM). Además la colocamos a la derecha, tapando lo mínimo.
static gboolean fitPluginWindow(gpointer) {
  if (!S.plugWin || !S.embedScroll || !S.guiW || !S.guiH) return G_SOURCE_REMOVE;
  GtkAllocation a, wa;
  gtk_widget_get_allocation(S.embedScroll, &a);
  gtk_widget_get_allocation(S.plugWin, &wa);
  // corrección CON SIGNO: si no, la ventana se queda más ancha/alta que la GUI
  // del plugin y queda una franja gris al lado (error visto 25-nov)
  int dw = (int)S.guiW - a.width, dh = (int)S.guiH - a.height;
  if (std::abs(dw) > 1 || std::abs(dh) > 1) {
    int nw = std::max(140, (int)(wa.width + dw));
    int nh = std::max(140, (int)(wa.height + dh));
    gtk_window_resize(GTK_WINDOW(S.plugWin), nw, nh);
  }
  // que la ventana NO pueda quedarse por debajo del tamano de la GUI del plugin: el hijo X
  // foraneo no participa en el scroll de GTK, asi que encogerla RECORTA la GUI sin poder
  // usar las barras de desplazamiento (error visto 05-dic con un VST3 de 688x344).
  GdkGeometry gh{};
  gh.min_width  = (gint)S.guiW;
  gh.min_height = (gint)S.guiH;
  gtk_window_set_geometry_hints(GTK_WINDOW(S.plugWin), nullptr, &gh, GDK_HINT_MIN_SIZE);
  // colocarla a la derecha (tapando lo mínimo del gráfico)
  GdkWindow *root = gdk_get_default_root_window();
  int sw = root ? gdk_window_get_width(root) : 1920;
  int x = sw - (int)S.guiW - 48;
  if (x < 0) x = 0;
  gtk_window_move(GTK_WINDOW(S.plugWin), x, 56);
  return G_SOURCE_REMOVE;
}

static void embedPluginGui() {
  if (S.guiEmbedded || !S.loaded || !S.embedArea) return;
  if (!S.be->guiSupportsX11(false)) {
    setStatus("El plugin no ofrece GUI x11 embebible");
    return;
  }
  if (!S.be->guiCreate(false)) {
    char e[256]; snprintf(e, sizeof e, "%s: gui.create(x11) falló", S.be->backendName());
    setStatusErr(e);
    return;
  }
  GdkWindow *gw = gtk_widget_get_window(S.embedArea);
  if (!gw) { setStatusErr("panel de incrustación sin GdkWindow"); return; }
  Window xid = gdk_x11_window_get_xid(gw);
  if (!S.be->guiAttachX11((uint64_t)xid)) {
    char e[256]; snprintf(e, sizeof e, "%s: set_parent(x11) falló", S.be->backendName());
    setStatusErr(e);
    S.be->guiDestroy();
    return;
  }
  if (S.be->guiGetSize(S.guiW, S.guiH)) {
    gtk_widget_set_size_request(S.embedArea, (int)S.guiW, (int)S.guiH);
    // el tamaño de la ventana lo corrige fitPluginWindow (descuenta decorations)
  } else {
    S.guiW = 300; S.guiH = 400;
    gtk_widget_set_size_request(S.embedArea, 300, 400);
  }
  if (S.be->guiShow()) {
    S.guiEmbedded = true;
    GtkAdjustment *ha = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(S.embedScroll));
    GtkAdjustment *va = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(S.embedScroll));
    if (ha) gtk_adjustment_set_value(ha, 0);
    if (va) gtk_adjustment_set_value(va, 0);
    char msg[512];
    snprintf(msg, sizeof msg, "%s [%s] — GUI incrustada %ux%u",
             S.be->pluginName().c_str(), S.be->backendName(), S.guiW, S.guiH);
    setStatus(msg);
    if (S.plugWin) {
      char t[256]; snprintf(t, sizeof t, "Chirimbolo · %s", S.be->pluginName().c_str());
      gtk_window_set_title(GTK_WINDOW(S.plugWin), t);
      fitPluginWindow(nullptr);          // primer ajuste
      g_timeout_add(250, fitPluginWindow, nullptr);  // y uno tras repartir tamaño
    }
  } else {
    char e[256]; snprintf(e, sizeof e, "%s: gui.show() falló", S.be->backendName());
    setStatusErr(e);
  }
}

// esperamos a que el área del plugin tenga ventana mapeada antes de incrustar
static int embedTries = 0;
static gboolean doEmbedIdle(gpointer) {
  if (!S.loaded || !S.embedArea) return G_SOURCE_REMOVE;
  if (S.guiEmbedded) return G_SOURCE_REMOVE;
  if (gtk_widget_get_realized(S.embedArea) && gtk_widget_get_mapped(S.embedArea)) {
    embedPluginGui();
    embedTries = 0;
    return G_SOURCE_REMOVE;
  }
  if (++embedTries > 40) { embedTries = 0; return G_SOURCE_REMOVE; }
  return G_SOURCE_CONTINUE;
}

static gboolean onPlugWinDelete(GtkWidget *w, GdkEvent *, gpointer) {
  // cerrar la ventana del plugin NO cierra la app: solo la oculta
  gtk_widget_hide(w);
  return TRUE;
}

static void createPluginWindow() {
  if (S.plugWin) return;
  S.plugWin = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(S.plugWin), "Chirimbolo · plugin");
  gtk_window_set_resizable(GTK_WINDOW(S.plugWin), TRUE);
  gtk_window_set_default_size(GTK_WINDOW(S.plugWin), 320, 640);
  g_signal_connect(S.plugWin, "delete-event", G_CALLBACK(onPlugWinDelete), nullptr);

  S.embedScroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(S.embedScroll),
                                 GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(S.embedScroll), 120);
  gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(S.embedScroll), 120);
  // que la ventana natural sea del tamaño de la GUI del plugin (si no, el
  // scrolled se estira y queda una franja gris al lado del panel del plugin)
  if (GTK_IS_SCROLLED_WINDOW(S.embedScroll)) {
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(S.embedScroll), TRUE);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(S.embedScroll), TRUE);
  }
  S.embedArea = gtk_drawing_area_new();
  gtk_widget_set_size_request(S.embedArea, 204, 400);
  g_signal_connect(S.embedArea, "draw", G_CALLBACK(onEmbedDraw), nullptr);
  gtk_container_add(GTK_CONTAINER(S.embedScroll), S.embedArea);
  gtk_container_add(GTK_CONTAINER(S.plugWin), S.embedScroll);
}

static void showPluginWindow() {
  createPluginWindow();
  gtk_widget_show_all(S.plugWin);
  // present: sin esto, al recargar un plugin la ventana queda DETRÁS de la
  // principal maximizada (error visto 25-nov)
  gtk_window_present(GTK_WINDOW(S.plugWin));
  // incrustar cuando el área esté mapeada
  embedTries = 0;
  g_idle_add(doEmbedIdle, nullptr);
}

// ---------------------------------------------------------------------------
// carga / descarga del plugin
// ---------------------------------------------------------------------------
static void syncControlSensitivity();
static void applyEngineMode();
static void applyQualFromCombo();
static void pushThd(); static void pushDyn(); static void pushEq(); static void pushTransfer();

// Chip del backend en el cabecero: dice QUÉ formato se está usando. Vacío = sin plugin;
// «sin backend» en rojo cuando la ruta no tenía formato reconocido.
static void setBackendChip(const char *name, bool err) {
  if (!S.backendChip) return;
  GtkStyleContext *c = gtk_widget_get_style_context(S.backendChip);
  gtk_style_context_remove_class(c, "chip");
  gtk_style_context_remove_class(c, "chip-warn");
  if (!name || !*name) {
    gtk_label_set_text(GTK_LABEL(S.backendChip), "");
    gtk_widget_set_size_request(S.backendChip, 0, -1);
    return;
  }
  gtk_style_context_add_class(c, err ? "chip-warn" : "chip");
  gtk_label_set_text(GTK_LABEL(S.backendChip), name);
  gtk_widget_set_size_request(S.backendChip, err ? 150 : 58, -1);  // fijo: no baila el cabecero
}

static void setStatus(const char *msg) {
  if (!S.statusBar) return;
  gtk_style_context_remove_class(gtk_widget_get_style_context(S.statusBar), "status-err");
  gtk_label_set_text(GTK_LABEL(S.statusBar), msg);
}

// Error de carga: mismo mensaje que setStatus, pero en rojo y repetido por consola.
static void setStatusErr(const char *msg) {
  fprintf(stderr, "chirimbolo: %s\n", msg);
  if (!S.statusBar) return;
  gtk_style_context_add_class(gtk_widget_get_style_context(S.statusBar), "status-err");
  gtk_label_set_text(GTK_LABEL(S.statusBar), msg);
}

static void unloadPlugin() {
  if (S.eng) { S.eng->stop(); delete S.eng; S.eng = nullptr; }
  if (S.be) { S.be->unload(); S.be.reset(); }
  S.loaded = false;
  S.guiEmbedded = false;
  S.guiW = S.guiH = 0;              // la GUI del plugin ya no existe: nada que reencajar
  S.stored.reset();
  S.cur = Curves();
  if (S.plugWin) {
    gtk_widget_hide(S.plugWin);
    char t[256]; snprintf(t, sizeof t, "Chirimbolo · plugin");
    gtk_window_set_title(GTK_WINDOW(S.plugWin), t);
  }
  if (S.embedArea) {
    // devolvemos el área de incrustación a su tamaño base: si no, el plugin anterior
    // deja su tamano pedido y la ventana del plugin nace enorme con el siguiente
    gtk_widget_set_size_request(S.embedArea, 204, 400);
    gtk_widget_queue_draw(S.embedArea);
  }
  setBackendChip(nullptr);
  syncControlSensitivity();
  gtk_widget_queue_draw(S.graph);
}

// Carga (o recarga) un plugin. Devuelve false con el motivo en setStatus.
static bool loadPlugin(const std::string &path) {
  if (S.eng) { S.eng->stop(); delete S.eng; S.eng = nullptr; }
  if (S.be) S.be->unload();
  S.be.reset();
  S.stored.reset();
  S.cur = Curves();
  S.guiEmbedded = false;

  std::string err;
  S.be = makeBackend(path, err);
  if (!S.be) {
    char msg[600];
    snprintf(msg, sizeof msg, "No hay backend para %s: %s", path.c_str(), err.c_str());
    setStatusErr(msg); setBackendChip("sin backend", true);
    S.loaded = false; syncControlSensitivity();
    gtk_widget_queue_draw(S.graph);
    return false;
  }
  if (!S.be->load(path, err)) {
    char msg[600];
    snprintf(msg, sizeof msg, "No se pudo cargar (%s) %s: %s",
             S.be->backendName(), path.c_str(), err.c_str());
    setStatusErr(msg);
    setBackendChip(S.be->backendName(), true);
    S.loaded = false;
    S.eng = nullptr;
    syncControlSensitivity();
    gtk_widget_queue_draw(S.graph);
    return false;
  }
  if (!S.be->activateAt(S.sampleRate, 16, 2048)) {
    char msg[600];
    snprintf(msg, sizeof msg, "activate() falló en %s (¿muestreo %g Hz o formato no soportado?)",
             S.be->backendName(), S.sampleRate);
    setStatusErr(msg);
    setBackendChip(S.be->backendName(), true);
    S.be->unload(); S.be.reset();
    S.loaded = false;
    syncControlSensitivity();
    gtk_widget_queue_draw(S.graph);
    return false;
  }
  S.be->start();
  S.loaded = true;
  S.path = path;

  // motor nuevo, apuntando al backend nuevo
  S.eng = new Engine(*S.be);
  S.eng->start();
  applyEngineMode();
  pushThd(); pushDyn(); pushEq(); pushTransfer();
  if (S.fftCombo) {
    gchar *t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(S.fftCombo));
    if (t) { S.eng->setFftSize((uint32_t)atoi(t)); g_free(t); }
  }
  applyQualFromCombo();
  S.eng->setMs(!S.lr);
  S.eng->setViewPhase(S.phaseBtn && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S.phaseBtn)));
  syncControlSensitivity();

  // marcha: se mantiene el estado del botón
  if (S.runBtn) {
    bool on = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S.runBtn));
    S.eng->setRunning(on);
  }

  char msg[600];
  snprintf(msg, sizeof msg, "%s [%s] · %u in / %u out · lat %u · %zu params · sin medir",
           S.be->pluginName().c_str(), S.be->backendName(),
           S.be->audioInputs(), S.be->audioOutputs(), S.be->latency(),
           S.be->params().size());
  setStatus(msg);
  setBackendChip(S.be->backendName());

  // GUI en su propia ventana
  if (S.be->guiSupportsX11(false)) showPluginWindow();
  else if (S.plugWin) {
    snprintf(msg, sizeof msg, "%s — sin GUI embebible", S.be->pluginName().c_str());
    setStatus(msg);
  }
  gtk_widget_queue_draw(S.graph);
  return true;
}

// «mostrar GUI»: recupera la ventana del plugin tras cerrarla (cerrarla solo la
// oculta; la medición sigue viva). Si por lo que fuera no estaba incrustada, la
// incrusta ahora.
static void showPluginGuiBtn(GtkButton *, gpointer) {
  if (!S.loaded) return;
  if (!S.be->guiSupportsX11(false)) { setStatus("este plugin no ofrece GUI embebible"); return; }
  showPluginWindow();
  gtk_window_present(GTK_WINDOW(S.plugWin));
  if (!S.guiEmbedded) { embedTries = 0; g_idle_add(doEmbedIdle, nullptr); }
  fitPluginWindow(nullptr);              // reencaja y recoloca a la derecha
  g_timeout_add(250, fitPluginWindow, nullptr);
}

static void ejectPlugin(GtkButton *, gpointer) {
  unloadPlugin();
  setStatus("Sin plugin cargado · pulsa «cargar plugin…»");
}

// Botón extra del navegador: elegir el bundle .vst3 como CARPETA (m9/fm2).
enum { RESP_FOLDER_MODE = 100 };

// Navegador de CARPETAS. GTK3 no admite mezclar archivos y carpetas en un mismo
// chooser: ACTION_OPEN solo deja archivos y ACTION_SELECT_FOLDER solo carpetas.
// Como un bundle .vst3 es una carpeta, el diálogo tiene dos modos y este es el
// segundo. Devuelve la carpeta elegida (vacía si se cancela).
static std::string pickFolder(const std::string &startDir, const char *title) {
  GtkWidget *d = gtk_file_chooser_dialog_new(
      title, GTK_WINDOW(S.win), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
      "_Cancelar", GTK_RESPONSE_CANCEL, "_Cargar", GTK_RESPONSE_ACCEPT, nullptr);
  gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
  if (!startDir.empty()) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), startDir.c_str());
  std::string out;
  if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
    char *n = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
    if (n) { out = n; g_free(n); }
  }
  gtk_widget_destroy(d);
  return out;
}

static bool endsWithCI(const std::string &s, const char *suf) {
  size_t n = strlen(suf);
  if (s.size() < n) return false;
  std::string a = s.substr(s.size() - n);
  for (char &c : a) c = (char)tolower((unsigned char)c);
  return a == suf;
}

static void openPluginDialog(GtkButton *, gpointer) {
  GtkWidget *dlg = gtk_file_chooser_dialog_new(
      "Cargar plugin a medir  ·  archivo .clap/.so  (¿es un .vst3 o un .lv2? pulsa «Carpeta VST3/LV2…»)",
      GTK_WINDOW(S.win), GTK_FILE_CHOOSER_ACTION_OPEN,
      "_Cancelar", GTK_RESPONSE_CANCEL, "Carpeta _VST3/LV2…", RESP_FOLDER_MODE,
      "_Cargar", GTK_RESPONSE_ACCEPT, nullptr);
  gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
  // DOS MODOS (fm2): «Cargar» = ARCHIVO (.clap, .so de VST2, o el .so interno de un
  // bundle si navegas dentro); «Carpeta VST3/LV2…» = el bundle .vst3 ENTERO, que es una
  // carpeta: el backend resuelve solo su Contents/x86_64-linux/<x>.so
  // (resolveBinary en vst3_plugin.cpp; el factory detecta la terminación .vst3).

  // OJO: no hay filtro para «*.vst3» — un bundle .vst3 es una CARPETA y los patrones de
  // GtkFileFilter solo casan con archivos. Para un VST3 se usa el botón «Carpeta VST3/LV2…».
  struct { const char *name, *pat; } flt[] = {
    {"CLAP (*.clap)", "*.clap"},
    {"VST2 / shared (*.so)", "*.so"}, {"Todos los archivos", "*"},
  };
  for (auto &f : flt) {
    GtkFileFilter *gf = gtk_file_filter_new();
    gtk_file_filter_set_name(gf, f.name);
    gtk_file_filter_add_pattern(gf, f.pat);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), gf);
  }

  // carpeta inicial: la última usada; si no, ~/.clap → /opt/REAPER/Plugins/FX → home
  std::string dir = S.lastDir;
  if (dir.empty()) {
    char *c1 = g_build_filename(g_get_home_dir(), ".clap", nullptr);
    if (g_file_test(c1, G_FILE_TEST_IS_DIR)) dir = c1;
    else if (g_file_test("/opt/REAPER/Plugins/FX", G_FILE_TEST_IS_DIR)) dir = "/opt/REAPER/Plugins/FX";
    else dir = g_get_home_dir();
    g_free(c1);
  }
  if (S.loaded && !S.path.empty() && S.path.find_last_of('/') != std::string::npos)
    dir = S.path.substr(0, S.path.find_last_of('/'));
  gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), dir.c_str());

  // punto de partida del modo carpeta: ~/.vst3 si existe; si no, por dónde vamos
  std::string vst3dir;
  char *hv = g_build_filename(g_get_home_dir(), ".vst3", nullptr);
  if (g_file_test(hv, G_FILE_TEST_IS_DIR)) vst3dir = hv;
  g_free(hv);
  char *cur = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(dlg));
  if (vst3dir.empty()) {
    char *hl = g_build_filename(g_get_home_dir(), ".lv2", nullptr);
    if (g_file_test(hl, G_FILE_TEST_IS_DIR)) vst3dir = hl;
    g_free(hl);
  }
  if (vst3dir.empty() && g_file_test("/usr/lib/lv2", G_FILE_TEST_IS_DIR)) vst3dir = "/usr/lib/lv2";
  if (vst3dir.empty() && cur) vst3dir = cur;

  int resp = gtk_dialog_run(GTK_DIALOG(dlg));
  std::string chosen;
  bool asFolder = false;
  if (resp == RESP_FOLDER_MODE) {
    if (cur) S.lastDir = cur;              // recordamos por dónde navegaba el usuario
    gtk_widget_destroy(dlg); dlg = nullptr;
    chosen = pickFolder(vst3dir, "Elige la CARPETA del bundle (VST3 «TDR Nova.vst3» o LV2 «calf.lv2»)");
    asFolder = true;
  } else if (resp == GTK_RESPONSE_ACCEPT) {
    char *name = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
    if (name) { chosen = name; g_free(name); }
  }
  if (dlg) gtk_widget_destroy(dlg);
  if (cur) g_free(cur);
  if (chosen.empty()) return;

  size_t s = chosen.find_last_of('/');
  if (s != std::string::npos) S.lastDir = chosen.substr(0, s);

  if (!asFolder) { loadPlugin(chosen); return; }

  // Los formatos que son CARPETA: VST3 (.vst3) y LV2 (.lv2, el bundle con su manifest.ttl)
  if (endsWithCI(chosen, ".vst3") || endsWithCI(chosen, ".lv2")) { loadPlugin(chosen); return; }

  // modo carpeta pero la carpeta no era un bundle: error CLARO en la barra (fm2)
  char msg[700];
  snprintf(msg, sizeof msg,
           "«%s» no es un bundle de plugin. En «Carpeta VST3/LV2…» se elige la carpeta Nombre.vst3 "
           "(VST3) o nombre.lv2 (LV2); para un .clap o un .so usa el botón «Cargar».", chosen.c_str());
  setStatusErr(msg);
  setBackendChip("sin backend", true);
  S.loaded = false;
  syncControlSensitivity();
  gtk_widget_queue_draw(S.graph);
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
    case MODE_TRANSFER: m = MeasMode::Transfer; break;
    default:       m = MeasMode::Thd; break;
  }
  S.eng->setMode(m);
  if (S.paramStack) {
    const char *which = S.mode == MODE_THD ? "thd" : (S.mode == MODE_DYN ? "dyn"
                      : (S.mode == MODE_TRANSFER ? "tr" : "eq"));
    gtk_stack_set_visible_child_name(GTK_STACK(S.paramStack), which);
  }
}

static void pushThd() {
  if (!S.eng || !S.thdFreq) return;
  S.eng->setThd(gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.thdFreq)),
                gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.thdLvl)),
                (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.thdNh)));
}
static void pushDyn() {
  if (!S.eng || !S.dynFreq) return;
  if (S.dynCrit) {
    int i = gtk_combo_box_get_active(GTK_COMBO_BOX(S.dynCrit));
    S.eng->setDynCriterion(i == 1 ? chirimbolo::DynCrit::Band10 : chirimbolo::DynCrit::Tau63);
  }
  S.eng->setDynSilence(gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.dynSil)));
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
static void pushTransfer() {
  if (!S.eng || !S.trFreq) return;
  double from = gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.trFrom));
  double to   = gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.trTo));
  S.eng->setTransfer(gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.trFreq)),
                     from, to,
                     gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.trStep)),
                     gtk_spin_button_get_value(GTK_SPIN_BUTTON(S.trMs)));
  // si cambia el rango barrido, la vista se adapta (solo entonces: si el
  // usuario ha hecho zoom, no se lo pisamos en cada cambio de spin)
  static double lastFrom = 1e30, lastTo = 1e30;
  if (from != lastFrom || to != lastTo) {
    lastFrom = from; lastTo = to;
    if (to < from) std::swap(from, to);
    S.tr = {from, to, to, from};   // spans iguales X=Y → rejilla en cuadros
  }
}
static void onSpinChanged(GtkEditable *, gpointer) {
  pushThd(); pushDyn(); pushEq(); pushTransfer();
  if (S.graph) gtk_widget_queue_draw(S.graph);
}
static void onComboChanged(GtkComboBox *, gpointer) {
  pushThd(); pushDyn(); pushEq(); pushTransfer();
  if (S.graph) gtk_widget_queue_draw(S.graph);
}

static void applyQualFromCombo() {
  if (!S.eng || !S.qualCombo) return;
  int i = gtk_combo_box_get_active(GTK_COMBO_BOX(S.qualCombo));
  if (i < 0) i = 1;
  if (i == 0)      { S.eng->setSweepSteps(64);  S.eng->setSweepPaceMs(10); }
  else if (i == 1) { S.eng->setSweepSteps(160); S.eng->setSweepPaceMs(35); }
  else             { S.eng->setSweepSteps(360); S.eng->setSweepPaceMs(60); }
}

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
    "(la curva guardada se pinta de gris discontinuo)"), FALSE, FALSE, 6);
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
  // criterio del estimador ataque/release (ver docs/METODOLOGIA.md «Criterios»)
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("criterio:"), FALSE, FALSE, 2);
  S.dynCrit = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.dynCrit), "tau 63.2%");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.dynCrit), "+-10% (t90)");
  gtk_combo_box_set_active(GTK_COMBO_BOX(S.dynCrit), 0);
  g_signal_connect(S.dynCrit, "changed", G_CALLBACK(onComboChanged), nullptr);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynCrit, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("frecuencia Hz:"), FALSE, FALSE, 2);
  S.dynFreq = makeSpin(20, 20000, 10, 1000);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynFreq, FALSE, FALSE, 2);
  // def. señal: silencio 1 s + debil 1 s + fuerte 1 s + debil 4 s (pedido usuario 1-dic)
  // OJO: la fila es muy larga (8 campos + el combo de criterio). Con etiquetas largas se
  // salia del maximizado a 1920 px y el ultimo «dur s» quedaba cortado (verificado en GUI
  // 02-dic) -> etiquetas cortas y spins algo mas estrechos que el makeSpin estandar.
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("silencio s:"), FALSE, FALSE, 2);
  S.dynSil = makeSpin(0, 30, 0.5, 1.0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynSil, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("debil 1 dB:"), FALSE, FALSE, 2);
  S.dynPreDb = makeSpin(-100, 6, 1, -20);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynPreDb, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("dur s (0=off):"), FALSE, FALSE, 2);
  S.dynPreT = makeSpin(0, 10, 0.1, 1.0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynPreT, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("fuerte dB:"), FALSE, FALSE, 2);
  S.dynDb1 = makeSpin(-60, 6, 1, 0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynDb1, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("dur s:"), FALSE, FALSE, 2);
  S.dynT1 = makeSpin(0.1, 10, 0.1, 1.0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynT1, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("debil dB:"), FALSE, FALSE, 2);
  S.dynDb2 = makeSpin(-80, 6, 1, -20);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynDb2, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(dynBox), gtk_label_new("dur s:"), FALSE, FALSE, 2);
  S.dynT2 = makeSpin(0.1, 20, 0.5, 4.0);
  gtk_box_pack_start(GTK_BOX(dynBox), S.dynT2, FALSE, FALSE, 2);
  gtk_stack_add_named(GTK_STACK(S.paramStack), dynBox, "dyn");

  GtkWidget *trBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(trBox), gtk_label_new("frecuencia Hz:"), FALSE, FALSE, 2);
  S.trFreq = makeSpin(20, 20000, 10, 1000);
  gtk_box_pack_start(GTK_BOX(trBox), S.trFreq, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(trBox), gtk_label_new("desde dB:"), FALSE, FALSE, 2);
  S.trFrom = makeSpin(-160, 12, 1, -100);
  gtk_box_pack_start(GTK_BOX(trBox), S.trFrom, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(trBox), gtk_label_new("hasta dB:"), FALSE, FALSE, 2);
  S.trTo = makeSpin(-160, 24, 1, 0);
  gtk_box_pack_start(GTK_BOX(trBox), S.trTo, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(trBox), gtk_label_new("paso dB:"), FALSE, FALSE, 2);
  S.trStep = makeSpin(0.1, 12, 0.5, 1.0);
  gtk_box_pack_start(GTK_BOX(trBox), S.trStep, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(trBox), gtk_label_new("ms/punto:"), FALSE, FALSE, 2);
  S.trMs = makeSpin(100, 5000, 100, 1000);
  gtk_box_pack_start(GTK_BOX(trBox), S.trMs, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(trBox), gtk_label_new(
    "(asienta 60% y mide 40% en cada punto: ms/punto > ataque · ↑azul / ↓rojo = histéresis)"),
    FALSE, FALSE, 6);
  gtk_stack_add_named(GTK_STACK(S.paramStack), trBox, "tr");

  gtk_box_pack_start(GTK_BOX(box), S.paramStack, FALSE, FALSE, 2);
}

// Botón de grupo exclusivo SIN indicador: la opción activa queda siempre marcada
static GtkWidget *makeRadioBtn(const char *label, GtkWidget *groupMember,
                               GCallback cb, gpointer data) {
  GtkWidget *b = gtk_radio_button_new_with_label_from_widget(
      groupMember ? GTK_RADIO_BUTTON(groupMember) : nullptr, label);
  gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(b), FALSE);
  g_signal_connect(b, "toggled", cb, data);
  return b;
}

static void syncControlSensitivity() {
  bool have = S.loaded;
  bool eq = have && S.mode == MODE_EQ;
  if (S.ejectBtn) gtk_widget_set_sensitive(S.ejectBtn, have);
  if (S.guiBtn)   gtk_widget_set_sensitive(S.guiBtn, have);
  for (int i = 0; i < 4; ++i) if (S.modeBtn[i]) gtk_widget_set_sensitive(S.modeBtn[i], have);
  for (int i = 0; i < 2; ++i) {
    if (S.lrBtn[i])  gtk_widget_set_sensitive(S.lrBtn[i], have);
    if (S.srcBtn[i]) gtk_widget_set_sensitive(S.srcBtn[i], eq);
  }
  if (S.srCombo)   gtk_widget_set_sensitive(S.srCombo, have);
  if (S.fftCombo)  gtk_widget_set_sensitive(S.fftCombo, eq);
  if (S.qualCombo) gtk_widget_set_sensitive(S.qualCombo, eq);
  if (S.phaseBtn)  gtk_widget_set_sensitive(S.phaseBtn, eq);
  if (S.runBtn)    gtk_widget_set_sensitive(S.runBtn, have);
  if (S.storeBtn)  gtk_widget_set_sensitive(S.storeBtn, have);
  if (S.paramStack) {
    // los spins de cada página solo tienen sentido con plugin
    gtk_widget_set_sensitive(S.paramStack, have);
  }
}

static void onModeToggled(GtkToggleButton *b, gpointer data) {
  if (!S.graph) return;
  if (!gtk_toggle_button_get_active(b)) return;
  S.mode = (Mode)(gintptr)data;
  applyEngineMode();
  syncControlSensitivity();
  gtk_widget_queue_draw(S.graph);
}

static void onLrToggled(GtkToggleButton *b, gpointer) {
  if (!S.graph) return;
  bool ms = GTK_WIDGET(b) == S.lrBtn[1] && gtk_toggle_button_get_active(b);
  if (!ms && GTK_WIDGET(b) == S.lrBtn[1]) return;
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
  if (!t) return;
  S.sampleRate = atof(t);
  if (S.eq.f2 > S.sampleRate / 2.0) S.eq.f2 = S.sampleRate / 2.0;
  if (S.thd.f2 > S.sampleRate / 2.0) S.thd.f2 = S.sampleRate / 2.0;
  if (S.eng) S.eng->requestSampleRate(S.sampleRate);
  char msg[128]; snprintf(msg, sizeof msg, "muestreo: %s Hz", t);
  setStatus(msg);
  gtk_widget_queue_draw(S.graph);
  g_free(t);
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
  (void)c;
  applyQualFromCombo();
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
  // El plugin puede PEDIR otro tamano de su GUI (VST3: IPlugFrame::resizeView; en CLAP
  // cuando el usuario cambia de tamano de interfaz). El backend solo apunta el numero
  // (guiGetSize lo devuelve), asi que lo recogemos aqui por polling y reencajamos la
  // ventana — nunca llamamos a GTK desde la hebra del plugin.
  if (S.loaded && S.be && S.be->guiCreated()) {
    // VST2: un host DECENTE llama a effEditIdle periodicamente (el editor bombea ahi sus
    // eventos X11 y se redibuja; el plugin tambien puede pedirlo via audioMasterIdle/msIdle).
    // En CLAP/VST3/LV2 guiIdle() es no-op. Nunca llamamos a GTK desde la hebra del plugin.
    S.be->guiIdle();
    uint32_t w = 0, h = 0;
    if (S.be->guiGetSize(w, h) && (w != S.guiW || h != S.guiH)) {
      S.guiW = w; S.guiH = h;
      gtk_widget_set_size_request(S.embedArea, (int)w, (int)h);
      fitPluginWindow(nullptr);
      char m[128]; snprintf(m, sizeof m, "el plugin ha redimensionado su GUI: %ux%u", w, h);
      setStatus(m);
    }
  }
  return G_SOURCE_CONTINUE;
}

static void buildTopBar(GtkWidget *box) {
  // --- cargar / expulsar plugin ---
  S.openBtn = gtk_button_new_with_label("cargar plugin…");
  g_signal_connect(S.openBtn, "clicked", G_CALLBACK(openPluginDialog), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.openBtn, FALSE, FALSE, 2);
  S.ejectBtn = gtk_button_new_with_label("expulsar");
  g_signal_connect(S.ejectBtn, "clicked", G_CALLBACK(ejectPlugin), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.ejectBtn, FALSE, FALSE, 2);
  S.guiBtn = gtk_button_new_with_label("mostrar GUI");
  g_signal_connect(S.guiBtn, "clicked", G_CALLBACK(showPluginGuiBtn), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.guiBtn, FALSE, FALSE, 2);

  // chip del formato: CLAP / VST2 / VST3 (o «sin backend» en rojo si la ruta no cuela)
  S.backendChip = gtk_label_new("");
  gtk_widget_set_size_request(S.backendChip, 0, -1);
  gtk_box_pack_start(GTK_BOX(box), S.backendChip, FALSE, FALSE, 4);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);

  // --- modos (grupo exclusivo) ---
  S.modeBtn[MODE_EQ]  = makeRadioBtn("EQ", nullptr, G_CALLBACK(onModeToggled), (gpointer)(gintptr)MODE_EQ);
  S.modeBtn[MODE_DYN] = makeRadioBtn("Dinámica", S.modeBtn[MODE_EQ], G_CALLBACK(onModeToggled), (gpointer)(gintptr)MODE_DYN);
  S.modeBtn[MODE_TRANSFER] = makeRadioBtn("Transferencia", S.modeBtn[MODE_EQ], G_CALLBACK(onModeToggled), (gpointer)(gintptr)MODE_TRANSFER);
  S.modeBtn[MODE_THD] = makeRadioBtn("THD", S.modeBtn[MODE_EQ], G_CALLBACK(onModeToggled), (gpointer)(gintptr)MODE_THD);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S.modeBtn[MODE_EQ]), TRUE);
  for (int i = 0; i < 4; ++i)
    gtk_box_pack_start(GTK_BOX(box), S.modeBtn[i], FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);

  // --- LR / M/S ---
  S.lrBtn[0] = makeRadioBtn("LR", nullptr, G_CALLBACK(onLrToggled), nullptr);
  S.lrBtn[1] = makeRadioBtn("M/S", S.lrBtn[0], G_CALLBACK(onLrToggled), nullptr);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S.lrBtn[0]), TRUE);
  gtk_box_pack_start(GTK_BOX(box), S.lrBtn[0], FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(box), S.lrBtn[1], FALSE, FALSE, 2);

  // --- sample rate ---
  gtk_box_pack_start(GTK_BOX(box), gtk_label_new("muestreo:"), FALSE, FALSE, 4);
  S.srCombo = gtk_combo_box_text_new();
  const char *srs[] = {"44100", "48000", "88200", "96000", "192000"};
  for (auto s : srs) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.srCombo), s);
  gtk_combo_box_set_active(GTK_COMBO_BOX(S.srCombo), 1);
  g_signal_connect(S.srCombo, "changed", G_CALLBACK(onSrChanged), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.srCombo, FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);

  // --- EQ: impulso / barrido + grados + calidad + FFT ---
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
  S.storeBtn = gtk_button_new_with_label("store");
  g_signal_connect(S.storeBtn, "clicked", G_CALLBACK(onStoreClicked), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.storeBtn, FALSE, FALSE, 2);
  S.clearBtn = gtk_button_new_with_label("clear");
  g_signal_connect(S.clearBtn, "clicked", G_CALLBACK(onClearClicked), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.clearBtn, FALSE, FALSE, 2);
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
  gdk_set_allowed_backends("x11");  // ANTES de gtk_init: XWayland, imprescindible para incrustar GUIs x11
  gtk_init(&argc, &argv);
  applyCss();          // chip del backend + errores de carga en rojo

  resetView();
  const char *path = argc > 1 ? argv[1] : nullptr;

  S.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(S.win), "Chirimbolo");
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

  S.graph = gtk_drawing_area_new();
  gtk_widget_set_hexpand(S.graph, TRUE);
  gtk_widget_set_vexpand(S.graph, TRUE);
  // OJO: NO pedir GDK_SMOOTH_SCROLL_MASK (bajo Mutter/XWayland la rueda llegaría
  // como SMOOTH con delta_y = 0). Con solo GDK_SCROLL_MASK llegan UP/DOWN.
  gtk_widget_add_events(S.graph, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                                 GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK);
  g_signal_connect(S.graph, "draw", G_CALLBACK(onGraphDrawAll), nullptr);
  g_signal_connect(S.graph, "scroll-event", G_CALLBACK(onGraphScroll), nullptr);
  g_signal_connect(S.graph, "button-press-event", G_CALLBACK(onGraphButton), nullptr);
  g_signal_connect(S.graph, "button-release-event", G_CALLBACK(onGraphButton), nullptr);
  g_signal_connect(S.graph, "motion-notify-event", G_CALLBACK(onGraphMotion), nullptr);
  gtk_box_pack_start(GTK_BOX(vbox), S.graph, TRUE, TRUE, 2);

  S.statusBar = gtk_label_new("Sin plugin cargado · pulsa «cargar plugin…»");
  gtk_label_set_xalign(GTK_LABEL(S.statusBar), 0.0);
  gtk_box_pack_start(GTK_BOX(vbox), S.statusBar, FALSE, FALSE, 2);

  syncControlSensitivity();
  g_timeout_add(33, tickPoll, nullptr);
  gtk_widget_show_all(S.win);

  // plugin por línea de órdenes (opcional): se carga con la UI ya montada
  if (path && *path) loadPlugin(path);

  gtk_main();

  if (S.eng) { S.eng->stop(); delete S.eng; S.eng = nullptr; }
  if (S.be) { S.be->stop(); S.be->deactivate(); S.be->unload(); S.be.reset(); }
  return 0;
}
