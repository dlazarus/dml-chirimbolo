// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// lv2_gui_probe.cpp — sonda de la UI LV2 X11 (m9/fm7), SIN nada en pantalla.
//
// Mismo patrón educado que vst2_gui_probe: ventana padre SIN mapear (nada visible) y
// botones por XSendEvent (sin XTEST). Aquí lo que se prueba es el camino UI LV2:
//  1. discovery por manifest: lilv_plugin_get_uis ve la clase ui:X11UI (ui:binary aparte).
//  2. guiCreate dlopena refcomp_ui.so y lv2ui_descriptor(0).
//  3. instantiate con el feature ui:parent (el XID VIAJA EN `data`, no como puntero): la UI
//     crea su ventana hija y nos devuelve el Window ID COMO widget.
//  4. la UI anuncia su tamaño con LV2_UI__resize -> guiGetSize lo ve.
//  5. arrastre en la barra Attack -> write_function manda el float DESNUDO al puerto del
//     plugin (attack = 0.2..500 ms; al 50 % ~250.1 ms) y nace un evento de plugin.
//  6. camino inverso: queueParam(host) -> guiIdle -> port_event -> la UI deja la propiedad
//     X «DML_PORT_VALUE» = {puerto, valor*1000}, que leemos desde fuera.
//  7. guiDestroy -> cleanup -> sin ventanas hijas.
//
// Sin DISPLAY: rc=0 con aviso (la sonda no puede correr; no es fallo).
#include "host/plugin_backend.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <unistd.h>

using namespace chirimbolo;

static int fails = 0;
#define CHECK(cond, ...)                                                        \
  do {                                                                          \
    if (!(cond)) { ++fails; std::printf("FALLO: "); std::printf(__VA_ARGS__);   \
                   std::printf("\n"); }                                         \
    else { std::printf("  ok: "); std::printf(__VA_ARGS__); std::printf("\n"); }\
  } while (0)

static void pump(PluginBackend *be, int times = 3) {
  for (int i = 0; i < times; ++i) { be->guiIdle(); usleep(20 * 1000); }
}

static void sendBtn(Display *d, Window w, int type, int x, int y, int button, int state) {
  XEvent ev{};
  ev.xbutton.type = type; ev.xbutton.send_event = True; ev.xbutton.display = d;
  ev.xbutton.window = w; ev.xbutton.root = XDefaultRootWindow(d); ev.xbutton.subwindow = w;
  ev.xbutton.time = CurrentTime;
  ev.xbutton.x = x; ev.xbutton.y = y; ev.xbutton.x_root = x; ev.xbutton.y_root = y;
  ev.xbutton.state = state; ev.xbutton.button = button; ev.xbutton.same_screen = True;
  XSendEvent(d, w, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, &ev);
  XFlush(d);
}

static unsigned childCount(Display *d, Window w, Window *first = nullptr) {
  Window rRoot, rParent, *kids = nullptr;
  unsigned n = 0;
  if (XQueryTree(d, w, &rRoot, &rParent, &kids, &n) && kids) {
    if (first && n) *first = kids[0];
    XFree(kids);
  }
  return n;
}

// lee la propiedad CARD32 DML_PORT_VALUE = {puerto, valor*1000} que la UI escribe en su
// ventana en cada port_event (el truco del sujeto para poder verificar desde fuera)
static bool readPortProp(Display *d, Window w, long &port, long &milli) {
  Atom a = XInternAtom(d, "DML_PORT_VALUE", False);
  Atom type{}; int fmt = 0; unsigned long n = 0, after = 0; unsigned char *data = nullptr;
  bool ok = XGetWindowProperty(d, w, a, 0, 2, False, XA_CARDINAL, &type, &fmt,
                               &n, &after, &data) == Success &&
            type == XA_CARDINAL && fmt == 32 && n >= 2 && data;
  if (ok) { long *v = (long *)data; port = v[0]; milli = v[1]; }
  if (data) XFree(data);
  return ok;
}

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "tests/refdsp/build/refcomp.lv2";

  Display *d = XOpenDisplay(nullptr);
  if (!d) { std::printf("SIN DISPLAY X11: sonda fm7 saltada (no es un fallo)\n"); return 0; }

  Window parent = XCreateSimpleWindow(d, XDefaultRootWindow(d), -1000, -1000, 640, 480, 0, 0, 0x202020);
  XFlush(d);   // el UI abre SU conexion X: sin flush no veria el padre (BadWindow, pagado en fm5)

  std::string err;
  auto be = makeBackend(path, err);
  CHECK(be != nullptr, "backend LV2 para %s (%s)", path, err.c_str());
  if (!be) return 1;
  CHECK(be->load(path, err), "carga del bundle (%s)", err.c_str());
  CHECK(be->guiSupportsX11(), "el manifest declara una UI ui:X11UI (lilv la ve)");
  CHECK(be->guiCreate(), "guiCreate: dlopen del .so del UI + lv2ui_descriptor(0)");
  CHECK(be->guiAttachX11((uint64_t)parent), "instantiate con ui:parent = nuestro XID");
  pump(be.get(), 8);

  Window uw = 0;
  unsigned nk = childCount(d, parent, &uw);
  CHECK(nk == 1, "la UI creo UNA ventana hija del XID (nk=%u)", nk);

  int cw = 0, ch = 0;
  if (uw) { XWindowAttributes wa{}; if (XGetWindowAttributes(d, uw, &wa)) { cw = wa.width; ch = wa.height; } }
  CHECK(cw == 460 && ch == 196, "la ventana de la UI mide 460x196 (%dx%d)", cw, ch);

  uint32_t gw = 0, gh = 0;
  be->guiGetSize(gw, gh);
  CHECK(gw == 460 && gh == 196, "LV2_UI__resize anuncio 460x196 al host (%ux%u)", gw, gh);

  // --- UI -> plugin: arrastre en la fila 2 (Attack, puerto 6; 0.2..500 ms) al 50 % ---
  sendBtn(d, uw, ButtonPress, 250, 100, 1, Button1Mask);
  pump(be.get());
  double attack = be->getParam(2);                 // LV2: getParam da el valor DESNUDO (ms)
  CHECK(std::fabs(attack - 250.1) < 2.0, "arrastre -> puerto attack ~= 250.1 ms (leido %.2f)", attack);
  auto evs = be->drainPluginEvents();
  CHECK(evs.size() >= 1 && evs.back().id == 2 && std::fabs(evs.back().value - 250.1) < 2.0,
        "write_function publico el knob como evento del plugin (n=%zu)", evs.size());
  sendBtn(d, uw, ButtonRelease, 250, 100, 1, 0);
  pump(be.get());

  // --- plugin -> UI: queueParam del host debe llegar como port_event ---
  be->queueParam(3, 77.0);                         // Release (puerto 7) a 77 ms desnudos
  pump(be.get());
  long port = -1, milli = -1;
  bool haveProp = uw ? readPortProp(d, uw, port, milli) : false;   // uw=0 -> ni preguntar (BadWindow)
  CHECK(haveProp && port == 7 && std::labs(milli - 77000) < 100,
        "port_event(7, 77.0 ms) llego a la UI (propiedad {%ld,%ld})", port, milli);

  be->guiDestroy();
  XSync(d, False);
  nk = childCount(d, parent);
  CHECK(nk == 0, "cleanup del UI: sin ventanas hijas (nk=%u)", nk);

  be->unload();
  XDestroyWindow(d, parent);
  XCloseDisplay(d);

  if (!fails) { std::printf("== LV2 UI SONDA OK ==\n"); return 0; }
  std::printf("%d FALLOS\n", fails);
  return 1;
}
