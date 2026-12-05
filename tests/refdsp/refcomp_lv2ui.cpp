// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// refcomp_lv2ui.cpp — UI X11 del compresor de referencia (m9/fm7).
//
// La UI de un LV2 es un .so APARTE del plugin (recomendacion de ui.meta.ttl), declarado en el
// manifest con ui:binary y enlazado al plugin con `ui:ui <uri-de-la-ui>`. La descubrio lilv
// (lilv_plugin_get_uis); el host dlopena este .so y llama a lv2ui_descriptor(0).
//
// Convenciones de ui:X11UI (verificadas 06-dic en /usr/lib/lv2/ui.lv2/ui.meta.ttl):
//  - el feature ui:parent trae el Window (XID) del PADRE en `data`, EN SI (no puntero a el);
//  - el LV2UI_Widget que devolvemos por `widget` tampoco es puntero: es el Window ID de
//    nuestra ventana (hija del padre);
//  - el tamano se anuncia con el feature LV2_UI__resize que ofrece el host (ui_resize(handle,w,h));
//  - el host nos llama a LV2UI_Idle_Interface::idle >=30 Hz: ahi bombemos los eventos X11;
//  - knob -> plugin: write_function(controller, INDICE_DEL_PORT, sizeof(float), 0, &float),
//    con el float DESNUDO en las unidades del manifest (ms/dB/ratio) — no 0..1;
//  - plugin -> UI: port_event con format 0 y un float; nos llega el valor conectado.
//
// Truco para la sonda (tests/lv2_gui_probe.cpp): cada port_event deja en la ventana la
// propiedad CARD32 «DML_PORT_VALUE» = {indice de puerto, valor*1000}. Asi el probe puede
// comprobar desde fuera que el host de verdad envio el cambio de knob a la UI.
#include <lv2/ui/ui.h>

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <cstring>

namespace {

constexpr int ED_W = 460, ED_H = 196;
constexpr int BAR_X = 170, BAR_W = 160, ROW0 = 40, ROW_H = 24;
constexpr int N_PORTS = 6;              // puertos de control: indices 4..9 del manifest
constexpr int PORT_BASE = 4;

// rangos del manifest.ttl del sujeto (mismo DSP que refcomp.clap/.vst3/.vst.so)
const double PMIN[N_PORTS] = { -80.0, 1.0, 0.2, 1.0, 0.0, -24.0 };
const double PMAX[N_PORTS] = {   0.0, 20.0, 500.0, 2000.0, 1.0, 24.0 };
const float  PDEF[N_PORTS] = { -10.f, 4.f, 20.f, 100.f, 0.f, 0.f };
const char *PNAMES[N_PORTS] = { "Threshold", "Ratio", "Attack", "Release", "Domain", "Makeup" };

struct Ui {
  Display *dpy = nullptr;
  Window win = 0;
  GC gc = 0;
  XFontStruct *font = nullptr;
  LV2UI_Controller ctrl = nullptr;
  LV2UI_Write_Function write = nullptr;
  float val[N_PORTS];
  bool dragging = false;
  int dragIdx = -1;

  void text(const char *s, int x, int y, unsigned long color) {
    if (!dpy || !font) return;
    XSetFont(dpy, gc, font->fid);
    XSetForeground(dpy, gc, color);
    XDrawString(dpy, win, gc, x, y, s, (int)std::strlen(s));
  }

  void draw() {
    if (!dpy) return;
    XSetForeground(dpy, gc, 0x141428);
    XFillRectangle(dpy, win, gc, 0, 0, ED_W, ED_H);
    text("DML refcomp - LV2 UI (X11, ui:parent)", 12, 22, 0xe8e8f0);
    for (int i = 0; i < N_PORTS; ++i) {
      int y = ROW0 + i * ROW_H;
      double norm = (val[i] - PMIN[i]) / (PMAX[i] - PMIN[i]);
      if (norm < 0) norm = 0; if (norm > 1) norm = 1;
      text(PNAMES[i], 12, y + 14, 0xc8c8d8);
      XSetForeground(dpy, gc, 0x2a2a40);
      XFillRectangle(dpy, win, gc, BAR_X, y + 2, BAR_W, 14);
      XSetForeground(dpy, gc, i == dragIdx ? 0x7fc3ff : 0x3f8f6f);   // verde: es un LV2
      XFillRectangle(dpy, win, gc, BAR_X, y + 2, (int)(norm * BAR_W + 0.5), 14);
      char buf[48];
      std::snprintf(buf, sizeof buf, "%.2f", (double)val[i]);
      text(buf, BAR_X + BAR_W + 12, y + 14, 0xe8e8f0);
    }
    text("arrastra una barra: write_function manda el float DESNUDO al puerto", 12, ED_H - 8, 0x8888a0);
    XFlush(dpy);
  }

  void apply(int idx, int x) {
    double norm = ((double)(x - BAR_X)) / BAR_W;
    if (norm < 0) norm = 0; if (norm > 1) norm = 1;
    float plain = (float)(PMIN[idx] + norm * (PMAX[idx] - PMIN[idx]));
    val[idx] = plain;
    if (write) write(ctrl, (uint32_t)(PORT_BASE + idx), sizeof(float), 0, &plain);
    draw();
  }

  // deja constancia del port_event para que la sonda lo lea desde fuera
  void notePortEvent(uint32_t port, float v) {
    if (!dpy) return;
    Atom a = XInternAtom(dpy, "DML_PORT_VALUE", False);
    long data[2] = { (long)port, (long)(v * 1000.0f) };
    XChangeProperty(dpy, win, a, XA_CARDINAL, 32, PropModeReplace,
                    (const unsigned char *)data, 2);
    XFlush(dpy);
  }
};

int uiIdle(LV2UI_Handle handle) {
  Ui *u = static_cast<Ui *>(handle);
  if (!u->dpy || !u->win) return 0;
  XEvent ev;
  while (XCheckWindowEvent(u->dpy, u->win,
                           ExposureMask | ButtonPressMask | ButtonReleaseMask |
                           PointerMotionMask, &ev)) {
    switch (ev.type) {
      case Expose:
        u->draw();
        break;
      case ButtonPress:
        if (ev.xbutton.button == 1) {
          int i = (ev.xbutton.y - ROW0) / ROW_H;
          if (i >= 0 && i < N_PORTS && ev.xbutton.x >= 8 && ev.xbutton.x <= BAR_X + BAR_W + 10) {
            u->dragging = true; u->dragIdx = i;
            u->apply(i, ev.xbutton.x);
          }
        }
        break;
      case MotionNotify:
        if (u->dragging) u->apply(u->dragIdx, ev.xmotion.x);
        break;
      case ButtonRelease:
        if (u->dragging && ev.xbutton.button == 1) { u->dragging = false; u->dragIdx = -1; }
        break;
      default: break;
    }
  }
  return 0;                                    // 0 = la UI sigue viva (nunca cerramos sola)
}

const LV2UI_Idle_Interface g_idle = { &uiIdle };

LV2UI_Handle uiInstantiate(const LV2UI_Descriptor *, const char *, const char *bundle_path,
                           LV2UI_Write_Function write_function, LV2UI_Controller controller,
                           LV2UI_Widget *widget, const LV2_Feature *const *features) {
  Ui *u = new Ui();
  u->write = write_function;
  u->ctrl = controller;
  for (int i = 0; i < N_PORTS; ++i) u->val[i] = PDEF[i];

  Window parent = 0;
  LV2UI_Resize *resize = nullptr;
  for (const LV2_Feature *const *f = features; f && *f; ++f) {
    if (!std::strcmp((*f)->URI, LV2_UI__parent)) parent = (Window)(uintptr_t)(*f)->data;
    else if (!std::strcmp((*f)->URI, LV2_UI__resize)) resize = static_cast<LV2UI_Resize *>((*f)->data);
  }
  (void)bundle_path;
  if (!parent) { delete u; return nullptr; }

  u->dpy = XOpenDisplay(nullptr);
  if (!u->dpy) { delete u; return nullptr; }
  XSetWindowAttributes a{};
  a.background_pixel = 0x141428;
  a.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask |
                 PointerMotionMask | StructureNotifyMask;
  u->win = XCreateWindow(u->dpy, parent, 0, 0, ED_W, ED_H, 0, CopyFromParent,
                         InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &a);
  XStoreName(u->dpy, u->win, "DML refcomp LV2 UI");
  u->gc = XCreateGC(u->dpy, u->win, 0, nullptr);
  u->font = XLoadQueryFont(u->dpy, "fixed");
  u->draw();                                   // pintamos ANTES de que el host mapee (sin flash)
  // X11UI: el widget NO es un puntero, es el Window ID en si (ui.meta.ttl)
  if (widget) *widget = (LV2UI_Widget)(uintptr_t)u->win;
  if (resize && resize->ui_resize) resize->ui_resize(resize->handle, ED_W, ED_H);
  return u;
}

void uiCleanup(LV2UI_Handle handle) {
  Ui *u = static_cast<Ui *>(handle);
  if (u->dpy) {
    if (u->win) XDestroyWindow(u->dpy, u->win);
    XCloseDisplay(u->dpy);
  }
  delete u;
}

void uiPortEvent(LV2UI_Handle handle, uint32_t port_index, uint32_t buffer_size,
                 uint32_t format, const void *buffer) {
  Ui *u = static_cast<Ui *>(handle);
  if (format != 0 || !buffer || buffer_size < sizeof(float)) return;   // solo floatProtocol
  if (port_index < PORT_BASE || port_index >= PORT_BASE + N_PORTS) return;
  u->val[port_index - PORT_BASE] = *static_cast<const float *>(buffer);
  u->notePortEvent(port_index, u->val[port_index - PORT_BASE]);
  u->draw();
}

const void *uiExtensionData(const char *uri) {
  if (uri && !std::strcmp(uri, LV2_UI__idleInterface)) return &g_idle;
  return nullptr;
}

const LV2UI_Descriptor g_desc = {
  "http://dml.labs/plugins/refcomp#ui",   // la URI que declara el manifest (ui:ui)
  &uiInstantiate, &uiCleanup, &uiPortEvent, &uiExtensionData,
};

}  // namespace

extern "C" {
LV2_SYMBOL_EXPORT
const LV2UI_Descriptor *lv2ui_descriptor(uint32_t index) {
  return index == 0 ? &g_desc : nullptr;
}
}
