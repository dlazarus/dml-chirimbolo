// plugdoc — UI GTK3 (backend X11) : hito m3
// Ventana: pestañas EQ/Dinámica/THD + gráfico Cairo con rejilla + panel con
// la GUI x11 del plugin CLAP incrustada.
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

struct AppState {
  ClapPlugin plugin;
  GtkWidget *win = nullptr;
  GtkWidget *graph = nullptr;      // GtkDrawingArea del gráfico
  GtkWidget *embedArea = nullptr;  // GtkDrawingArea donde el plugin se incrusta
  GtkWidget *embedScroll = nullptr;
  GtkWidget *modeBtn[3] = {};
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
  GtkWidget *runBtn = nullptr, *fftCombo = nullptr, *srcBtn = nullptr,
            *phaseBtn = nullptr;
};

static AppState S;

// ---------------------------------------------------------------------------
// rejilla del gráfico (dibujada aunque el motor aún no exista)
// ---------------------------------------------------------------------------
static void drawGridEq(cairo_t *cr, int w, int h, double nyq) {
  // X: log freq de 10 Hz a nyquist; Y: dB de +24 a -72
  const double f0 = 10.0, f1 = nyq;
  const double dbTop = 24.0, dbBot = -72.0;
  auto xOf = [&](double f) { return (std::log10(f) - std::log10(f0)) / (std::log10(f1) - std::log10(f0)) * (w - 1) + 0.5; };
  auto yOf = [&](double db) { return (dbTop - db) / (dbTop - dbBot) * (h - 1) + 0.5; };

  cairo_set_line_width(cr, 1.0);
  // verticales: 10,20,50,100,... (cada década y subdivisiones 2-9 tenues)
  for (int dec = 1; dec <= 5; ++dec) {
    for (int m = 1; m <= 9; ++m) {
      double f = m * std::pow(10.0, dec);
      if (f < f0 || f > f1) continue;
      bool major = (m == 1);
      cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : 0.30);
      cairo_move_to(cr, xOf(f), 0);
      cairo_line_to(cr, xOf(f), h);
      cairo_stroke(cr);
    }
  }
  // horizontales: cada 6 dB
  for (double db = dbBot; db <= dbTop; db += 6) {
    bool major = std::fmod(db, 12) == 0;
    cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : 0.30);
    cairo_move_to(cr, 0, yOf(db));
    cairo_line_to(cr, w, yOf(db));
    cairo_stroke(cr);
  }
  // etiquetas
  cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 11);
  const double lblF[] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000};
  char buf[32];
  for (double f : lblF) {
    if (f < f0 || f > f1) continue;
    snprintf(buf, sizeof buf, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000.0 : f);
    cairo_move_to(cr, xOf(f) + 3, h - 4);
    cairo_show_text(cr, buf);
  }
  for (double db = dbBot; db <= dbTop; db += 12) {
    snprintf(buf, sizeof buf, "%.0f dB", db);
    cairo_move_to(cr, 4, yOf(db) - 3);
    cairo_show_text(cr, buf);
  }
}

static void drawGridDyn(cairo_t *cr, int w, int h) {
  // X: tiempo lineal 0..6 s; Y: amplitud -1..+1
  const double tMax = 6.0;
  auto xOf = [&](double t) { return t / tMax * (w - 1) + 0.5; };
  auto yOf = [&](double a) { return (1.0 - a) / 2.0 * (h - 1) + 0.5; };
  cairo_set_line_width(cr, 1.0);
  for (double t = 0; t <= tMax + 1e-9; t += 0.5) {
    bool major = std::fmod(t, 1.0) < 1e-9;
    cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : 0.30);
    cairo_move_to(cr, xOf(t), 0);
    cairo_line_to(cr, xOf(t), h);
    cairo_stroke(cr);
  }
  for (double a = -1.0; a <= 1.0 + 1e-9; a += 0.25) {
    bool major = std::fabs(a) < 1e-9 || std::fabs(std::fabs(a) - 1.0) < 1e-9 || std::fabs(a - 0.5) < 1e-9 || std::fabs(a + 0.5) < 1e-9;
    cairo_set_source_rgba(cr, 0.55, 0.55, 0.55, major ? 0.85 : 0.30);
    cairo_move_to(cr, 0, yOf(a));
    cairo_line_to(cr, w, yOf(a));
    cairo_stroke(cr);
  }
  cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 11);
  char buf[32];
  for (double t = 0; t <= tMax + 1e-9; t += 1.0) {
    snprintf(buf, sizeof buf, "%.0f s", t);
    cairo_move_to(cr, xOf(t) + 3, h - 4);
    cairo_show_text(cr, buf);
  }
  for (double a = -1.0; a <= 1.0 + 1e-9; a += 0.5) {
    snprintf(buf, sizeof buf, "%+.2f", a);
    cairo_move_to(cr, 4, yOf(a) - 3);
    cairo_show_text(cr, buf);
  }
}

static gboolean onGraphDraw(GtkWidget *area, cairo_t *cr, gpointer) {
  GtkAllocation al;
  gtk_widget_get_allocation(area, &al);
  int w = al.width, h = al.height;
  cairo_set_source_rgb(cr, 0.96, 0.96, 0.94);
  cairo_paint(cr);

  if (S.mode == MODE_DYN) {
    drawGridDyn(cr, w, h);
    cairo_set_source_rgb(cr, 0.45, 0.30, 0.10);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 16);
    cairo_move_to(cr, 24, 30);
    cairo_show_text(cr, "Dinámica: pendiente (hito m7)");
    return FALSE;
  }

  drawGridEq(cr, w, h, S.sampleRate / 2.0);

  const Curves &c = S.cur;
  if (c.n == 0 || (c.mode != MeasMode::EqImpulse && c.mode != MeasMode::EqSweep)) {
    cairo_set_source_rgb(cr, 0.45, 0.30, 0.10);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 16);
    cairo_move_to(cr, 24, 30);
    cairo_show_text(cr, "Pulsa ▶ marcha para medir");
    return FALSE;
  }

  const double f0 = 10.0, f1 = S.sampleRate / 2.0;
  const double dbTop = 24.0, dbBot = -72.0;
  auto xOf = [&](double f) { return (std::log10(f) - std::log10(f0)) / (std::log10(f1) - std::log10(f0)) * (w - 1); };
  auto yOf = [&](double v) {
    if (c.viewPhase) return (180.0 - v) / 360.0 * (h - 1) + 0.5;
    return (dbTop - v) / (dbTop - dbBot) * (h - 1) + 0.5;
  };

  auto plot = [&](const std::vector<double> &xs, const std::vector<float> &ys, double r, double g, double b, bool dashed) {
    if (ys.empty()) return;
    cairo_set_line_width(cr, 1.6);
    cairo_set_source_rgba(cr, r, g, b, 0.95);
    if (dashed) { double pat[2] = {6, 4}; cairo_set_dash(cr, pat, 2, 0); }
    else cairo_set_dash(cr, nullptr, 0, 0);
    bool started = false;
    for (size_t i = 0; i < xs.size(); ++i) {
      if (!std::isfinite(ys[i])) continue;
      double x = xOf(xs[i]);
      if (x < 0) continue;
      double y = yOf(ys[i]);
      if (!started) { cairo_move_to(cr, x, y); started = true; }
      else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
  };

  // curvas store (comparación) primero, tenues
  if (S.stored && S.stored->n) {
    plot(S.stored->x, S.stored->viewPhase ? S.stored->pha : S.stored->a, 0.5, 0.5, 0.5, true);
    plot(S.stored->x, S.stored->viewPhase ? S.stored->phb : S.stored->b, 0.7, 0.6, 0.4, true);
  }
  bool ph = c.viewPhase;
  plot(c.x, ph ? c.pha : c.a, 0.10, 0.35, 0.85, false);   // L o M: azul
  plot(c.x, ph ? c.phb : c.b, 0.10, 0.60, 0.25, false);   // R o S: verde

  // leyenda + progreso
  cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
  cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, 12);
  char buf[64];
  snprintf(buf, sizeof buf, "%s · %s · %s",
           c.mode == MeasMode::EqSweep ? "barrido" : "impulso",
           S.lr ? "L/R" : "M/S", ph ? "fase" : "dB");
  cairo_move_to(cr, 24, 28);
  cairo_show_text(cr, buf);
  if (c.mode == MeasMode::EqSweep && c.progress < 1.0) {
    snprintf(buf, sizeof buf, "barriendo… %3.0f%%", 100.0 * c.progress);
    cairo_move_to(cr, w - 140, 28);
    cairo_show_text(cr, buf);
  }
  return FALSE;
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
    // asegurar scroll arriba-izquierda para ver el panel desde (0,0)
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

// tras el realize del panel, incrustar (diferido para que GTK tenga mapeado)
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
}

static void onModeToggled(GtkToggleButton *b, gpointer data) {
  if (!S.graph) return;  // evitar disparos durante la construcción
  if (!gtk_toggle_button_get_active(b)) return;
  S.mode = (Mode)(gintptr)data;
  applyEngineMode();
  gtk_widget_queue_draw(S.graph);
}

static GtkWidget *makeModeButton(const char *label, Mode m) {
  GtkWidget *b = gtk_toggle_button_new_with_label(label);
  gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(b), FALSE); // estilo radio visual
  g_signal_connect(b, "toggled", G_CALLBACK(onModeToggled), (gpointer)(gintptr)m);
  return b;
}

static void onLrToggled(GtkToggleButton *b, gpointer) {
  if (!S.statusBar) return;  // evitar disparos durante la construcción
  S.lr = gtk_toggle_button_get_active(b);
  gtk_button_set_label(GTK_BUTTON(b), S.lr ? "LR" : "M/S");
  if (S.eng) S.eng->setMs(!S.lr);
  gtk_widget_queue_draw(S.graph);
}

static void onSrChanged(GtkComboBox *c, gpointer) {
  if (!S.statusBar) return;  // evitar disparos durante la construcción
  gchar *t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(c));
  if (t) {
    S.sampleRate = atof(t);
    if (S.eng) S.eng->requestSampleRate(S.sampleRate);  // re-activa el hilo del motor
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

static void onSrcToggled(GtkToggleButton *b, gpointer) {
  S.srcSweep = gtk_toggle_button_get_active(b);
  gtk_button_set_label(GTK_BUTTON(b), S.srcSweep ? "barrido" : "impulso");
  applyEngineMode();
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
  S.modeBtn[MODE_EQ]  = makeModeButton("EQ", MODE_EQ);
  S.modeBtn[MODE_DYN] = makeModeButton("Dinámica", MODE_DYN);
  S.modeBtn[MODE_THD] = makeModeButton("THD", MODE_THD);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S.modeBtn[MODE_EQ]), TRUE);
  gtk_box_pack_start(GTK_BOX(box), S.modeBtn[MODE_EQ], FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(box), S.modeBtn[MODE_DYN], FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(box), S.modeBtn[MODE_THD], FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);

  // LR / MS
  GtkWidget *lrBtn = gtk_toggle_button_new_with_label("LR");
  g_signal_connect(lrBtn, "toggled", G_CALLBACK(onLrToggled), lrBtn);
  gtk_box_pack_start(GTK_BOX(box), lrBtn, FALSE, FALSE, 2);

  // sample rate
  gtk_box_pack_start(GTK_BOX(box), gtk_label_new("muestreo:"), FALSE, FALSE, 4);
  GtkWidget *srCombo = gtk_combo_box_text_new();
  const char *srs[] = {"44100", "48000", "88200", "96000", "192000"};
  for (auto s : srs) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(srCombo), s);
  gtk_combo_box_set_active(GTK_COMBO_BOX(srCombo), 1);
  g_signal_connect(srCombo, "changed", G_CALLBACK(onSrChanged), srCombo);
  gtk_box_pack_start(GTK_BOX(box), srCombo, FALSE, FALSE, 2);

  gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 6);

  // EQ: fuente impulso/barrido + fase + tamaño FFT
  S.srcBtn = gtk_toggle_button_new_with_label("impulso");
  g_signal_connect(S.srcBtn, "toggled", G_CALLBACK(onSrcToggled), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.srcBtn, FALSE, FALSE, 2);
  S.phaseBtn = gtk_toggle_button_new_with_label("fase");
  g_signal_connect(S.phaseBtn, "toggled", G_CALLBACK(onPhaseToggled), nullptr);
  gtk_box_pack_start(GTK_BOX(box), S.phaseBtn, FALSE, FALSE, 2);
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

  GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_box_pack_start(GTK_BOX(vbox), hbox, TRUE, TRUE, 0);

  S.graph = gtk_drawing_area_new();
  gtk_widget_set_hexpand(S.graph, TRUE);
  gtk_widget_set_vexpand(S.graph, TRUE);
  g_signal_connect(S.graph, "draw", G_CALLBACK(onGraphDraw), nullptr);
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

  // incrustar cuando el panel tenga su ventana (tras primer mapa)
  g_signal_connect(S.win, "realize", G_CALLBACK(onWinRealize), nullptr);

  g_timeout_add(50, tickPoll, nullptr);
  gtk_widget_show_all(S.win);
  gtk_main();

  if (S.eng) { S.eng->stop(); delete S.eng; S.eng = nullptr; }
  S.plugin.stop();
  S.plugin.deactivate();
  S.plugin.unload();
  return 0;
}
