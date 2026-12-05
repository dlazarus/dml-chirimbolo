// SPDX-License-Identifier: GPL-3.0-or-later
// Chirimbolo — Copyright (C) 2026 Dani

// vst2_gui_probe.cpp — sonda del EDITOR VST2 por X11 (m9/fm5), SIN nada en pantalla.
//
// Qué prueba (aceptación de fm5: «la GUI se reparentea» + sizeWindow + automate):
//  1. El sujeto (refcomp.vst.so, fHasEditor) crea su ventana como HIJA del XID que le da
//     el host — lo comprobamos con XQueryTree sobre NUESTRA ventana padre.
//  2. El editor llega a llamar a audioMasterSizeWindow con su tamaño (lo ve el host en
//     requestedSize) — el mismo canal que en la GUI real reencaja la ventana (tickPoll).
//  3. Un botón sintetizado sobre una barra cambia el knob del plugin y el host recibe el
//     audioMasterAutomate CON EL VALOR EN `opt` (regresión del bug que había: leíamos
//     `value`, que por el SDK 2.4 siempre es 0).
//  4. effEditClose destruye la ventana hija.
//
// Por qué es educada con el usuario:
//  - La ventana padre se crea SIN MAPEAR: no aparece nada en el escritorio (un hijo de una
//    ventana no mapeada es «unviewable» y no se pinta).
//  - Los botones se envían con XSendEvent a la ventana del editor, NO con XTEST: no mueve
//    el ratón real del usuario y no dispara el diálogo de «Escritorio remoto» de GNOME.
//
// Sin DISPLAY X11 (CI sin servidor): sale con rc=0 y aviso — la sonda no puede ejecutarse,
// no es un fallo.
#include "host/plugin_backend.h"
#include "host/vst2_plugin.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <unistd.h>

using namespace chirimbolo;

static int fails = 0;
#define CHECK(cond, ...)                                                   \
  do {                                                                     \
    if (!(cond)) { ++fails; std::printf("FALLO: "); std::printf(__VA_ARGS__); \
                   std::printf("\n"); }                                    \
    else { std::printf("  ok: "); std::printf(__VA_ARGS__); std::printf("\n"); } \
  } while (0)

static void pump(PluginBackend *be, int times = 3) {
  for (int i = 0; i < times; ++i) { be->guiIdle(); usleep(20 * 1000); }
}

static void sendBtn(Display *d, Window w, int type, int x, int y, int button, int state) {
  XEvent ev{};
  ev.xbutton.type = type;
  ev.xbutton.send_event = True;
  ev.xbutton.display = d;
  ev.xbutton.window = w;
  ev.xbutton.root = XDefaultRootWindow(d);
  ev.xbutton.subwindow = w;
  ev.xbutton.time = CurrentTime;
  ev.xbutton.x = x; ev.xbutton.y = y;
  ev.xbutton.x_root = x; ev.xbutton.y_root = y;
  ev.xbutton.state = state;
  ev.xbutton.button = button;
  ev.xbutton.same_screen = True;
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

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "tests/refdsp/build/refcomp.vst.so";

  Display *d = XOpenDisplay(nullptr);
  if (!d) { std::printf("SIN DISPLAY X11: sonda fm5 saltada (no es un fallo)\n"); return 0; }

  // nuestra ventana «contenedora»: 640x480, JAMÁS mapeada → invisible
  Window parent = XCreateSimpleWindow(d, XDefaultRootWindow(d), -1000, -1000, 640, 480, 0, 0, 0x202020);
  XFlush(d);   // OJO: el sujeto abre SU propia conexión X; sin flush, para él el padre
               // aún no existe cuando hace XCreateWindow -> BadWindow (visto 06-dic)

  std::string err;
  auto be = makeBackend(path, err);
  CHECK(be != nullptr, "backend para %s (%s)", path, err.c_str());
  if (!be) return 1;
  CHECK(be->load(path, err), "carga del sujeto (%s)", err.c_str());
  CHECK(be->guiSupportsX11(), "fHasEditor: el sujeto ofrece GUI X11");
  CHECK(be->guiCreate(), "guiCreate (opEditGetRect antes de abrir)");

  uint32_t gw = 0, gh = 0;
  be->guiGetSize(gw, gh);
  CHECK(gw == 460 && gh == 196, "rect prometido 460x196 (leido %ux%u)", gw, gh);

  CHECK(be->guiAttachX11((uint64_t)parent), "effEditOpen con nuestro XID");
  pump(be.get(), 8);

  Window ed = 0;
  unsigned nk = childCount(d, parent, &ed);
  CHECK(nk == 1, "el editor creo UNA ventana hija del XID (nk=%u)", nk);

  int cw = 0, ch = 0;
  if (ed) {
    XWindowAttributes wa{};
    if (XGetWindowAttributes(d, ed, &wa)) { cw = wa.width; ch = wa.height; }
  }
  CHECK(cw == 460 && ch == 196, "la ventana hija mide 460x196 (%dx%d)", cw, ch);

  auto *v2 = dynamic_cast<Vst2Plugin *>(be.get());
  uint32_t rw = 0, rh = 0;
  CHECK(v2 && v2->requestedSize(rw, rh) && rw == 460 && rh == 196,
        "audioMasterSizeWindow(460,196) llego al host (%ux%u)", rw, rh);

  // --- arrastre sobre la fila 2 (Attack): press al 50 %, motion al tope, release ---
  // layout del sujeto: fila i en y=40+24*i; barra en x=170..330; fila2 y=100.
  sendBtn(d, ed, ButtonPress, 250, 100, 1, Button1Mask);
  pump(be.get());
  double p2 = be->getParam(2);
  CHECK(std::fabs(p2 - 0.5) < 0.03, "press en la barra -> knob 2 ~= 0.50 (leido %.3f)", p2);

  auto evs = be->drainPluginEvents();
  CHECK(evs.size() == 1 && evs[0].id == 2 && std::fabs(evs[0].value - 0.5) < 0.03,
        "audioMasterAutomate(2, opt=0.5) en el host (n=%zu)", evs.size());

  sendBtn(d, ed, MotionNotify, 450, 100, 0, Button1Mask);   // fuera de la barra: tope 1.0
  pump(be.get());
  p2 = be->getParam(2);
  CHECK(p2 > 0.98, "arrastre mas alla del final -> knob 2 ~= 1.00 (leido %.3f)", p2);

  sendBtn(d, ed, ButtonRelease, 450, 100, 1, 0);
  pump(be.get());
  evs = be->drainPluginEvents();
  CHECK(evs.size() == 1 && std::fabs(evs[0].value - 1.0) < 0.02,
        "automate final (1.0) y fin de arrastre (n=%zu)", evs.size());

  // --- cerrar el editor: la ventana hija desaparece ---
  be->guiDestroy();
  XSync(d, False);
  nk = childCount(d, parent);
  CHECK(nk == 0, "effEditClose: sin ventanas hijas (nk=%u)", nk);

  be->unload();
  XDestroyWindow(d, parent);
  XCloseDisplay(d);

  if (!fails) { std::printf("== VST2 GUI SONDA OK ==\n"); return 0; }
  std::printf("%d FALLOS\n", fails);
  return 1;
}
