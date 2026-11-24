# plugdoc — PLAN vigente (fuente de verdad al reanudar)

> Al reanudar el proyecto: leer ESTE fichero y `ARRANQUE.md`. El tracker
> interno de plan-mode se reconstruye del historial y se pudre: no seguirlo.

## Qué es

Medidor de plugins de audio para Linux (estilo DDMF Plugin Doctor, de quien
se toma la METODOLOGÍA documentada, no código). Carga plugins CLAP (y más
adelante VST3/LV2) de forma nativa, muestra su GUI incrustada y mide en bucle
continuo "más rápido que real" (sin driver de audio): al mover un knob del
plugin, el gráfico responde en decenas de ms. Todo en memoria; registrar una
medición = captura de pantalla.

Decisiones: `DECISIONES.md`. Especificación de mediciones: `METODOLOGIA.md`.

## Entorno clave (verificado 24-nov-2026)

- Arch + GNOME/Wayland; la app corre con **GTK3 backend X11 (XWayland)** porque
  la GUI CLAP del plugin se incrusta por X11 (`XReparentWindow` sobre XID del
  host — probado igual en REAPER 7.84 con este sistema).
- Plugin de prueba: `~/Apolo/plugin/neve1073-clap/build/neve1073.clap`
  (stereo, 9 params, GUI x11+Cairo 204×819, EQ/HPF/saturación tanh/fase).
  **NO usar** `Chorus Pedal.vst3` (prueba fallida).
- Sistema ya tiene: gtk3, cairo, fftw3f, X11, gcc/cmake, lilv (para LV2 futuro).
  CLAP headers 1.2.9 en `third_party/clap-include` (build.sh los clona si faltan).

## Hitos

- [x] **m1 esqueleto** — estructura, docs, git, AGENTS.
- [x] **m2 host CLAP** — `src/host/clap_host.{h,cpp}`: dlopen→factory→create,
  activate(sr,min,max), params (eventos entrantes/salientes), state, GUI x11
  (create/set_parent/show/get_size). Verificación: `./build/plugdoc-cli <clap>
  --param 0=40 --sr 96000` → 9 params, `param 0 pedido=40 leido=40`, saturación
  (peak limitado), HPF corta. OK 24-nov.
  - Ojo: CLAP **1.2** quitó `set_sample_rate`/`set_block_size`/`get_descriptor`
    y renombró `push→try_push`, `attach_to_window→set_parent`. Cambiar sr =
    re-activar. Errores ya pagados, no volver a tropezar.
- [x] **m3 UI GTK3** — 24-nov verificado: ventana maximizada, pestañas
  EQ/Dinámica/THD conmutando grids (log-Hz/dB y tiempo/amplitud), panel
  derecho con la GUI del 1073 incrustada e INTERACTIVA (rueda sobre knob rojo
  → gira el puntero). Boot limpio sin Gtk-CRITICAL (guards en callbacks).
  Ojo: el scrolled del panel necesita min-content-width+size_request
  explícitos o el gráfico hexpand se lo come (tira de 40 px, error pagado).
  Ojo: popups de combos no salen en screencast (XWayland override-redirect).
  Pendiente de ver con motor: hot-swap sample rate (handler ya escrito).
- [ ] **m4 motor medición** — hilo offline ultra (throttle suave), doble buffer
  a UI 30-60 fps, codificación M/S.
- [ ] **m5 EQ** — impulso→FFT (16k/32k/64k, amplitud+fase) + barrido por pasos
  (log/lin, f1-f2) del fundamental; store/clear curva.
- [ ] **m6 THD** — senoidal f/nivel, Blackman-Harris coherente, armónicos 2..8,
  THD y THD+N (def. METODOLOGIA), picos espejo por aliasing, lecturas.
- [ ] **m7 Dinámica** — segmentos editables (def. 1 s @0 dB → 4 s @-20 dB),
  frecuencia ajustable; tiempo vs amplitud ±: entrada y salida en colores +
  envolvente pico/RMS.
- [ ] **m8 pulido v1** — zoom/escalas, L/R y M/S en todos los modos, capturas
  portal GNOME, ritual de cierre.
- [ ] **m9 fase 2** — backend VST3 (vst3sdk, GUI a investigar), LV2 opcional,
  null-test A/B, espectrograma 2D, CPU, panel de params nativo si hace falta.

Wine/Plugin Doctor original: **aparcado** (para Windows, el Debian con
yabridge). El exe original no arranca en wine y ni así mediría plugins Linux.

## Verdad de campo

`./build.sh && ./build/plugdoc-cli ~/Apolo/plugin/neve1073-clap/build/neve1073.clap`
y, desde m3, lanzar la GUI y comprobar interactividad. Nada de fiarse de la
memoria para valores del plugin o de CLAP: mirar headers/fuentes.

## Cierre de sesión (ritual)

1. Compilar y verificar lo tocado.
2. `git add -A && git commit` con mensaje del hito.
3. Sección "Estado sesión N" en `HANDOFF.md`: hecho, pendiente, siguiente paso
   exacto + cómo comprobarlo. Actualizar checkboxes de este PLAN.md.
