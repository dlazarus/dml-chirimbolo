# Chirimbolo — ARRANQUE (cómo retomar y comprobar)

## Compilar

```bash
cd ~/Apolo/Chirimbolo && ./build.sh
```

Genera `build/chirimbolo` (verificación del host) y, cuando exista la UI
(m3+), `chirimbolo`.

## Verificación CLI (hito m2, siempre debe pasar)

```bash
./build/chirimbolo ~/Apolo/plugin/neve1073-clap/build/neve1073.clap
```

Espera: `Apolo 1073`, 1 in/1 out, `gui x11: sí`, 9 parámetros (tabla con
Input Gain -20..60 etc.), sanity `+2.9 dB`, `salida finita: sí`, `RESULTADO: OK`.

## Medidas headless (motor, sin GUI)

```bash
CHIRIMBOLO_MEASURE=thd ./build/chirimbolo <plugin> --param 0=40   # THD/THD+N
CHIRIMBOLO_MEASURE=dyn CHIRIMBOLO_PRE_DB=-60 ./build/chirimbolo <plugin>  # 3 tramos
   # def.: silencio 1s + debil(-20) 1s + fuerte(0) 1s + debil(-20) 4s
   # vars: CHIRIMBOLO_SIL_S=<s> (0=off silencio), CHIRIMBOLO_NO_PRE (apaga debil-1)
   #       CHIRIMBOLO_DYN_CRIT=tau|band10  (def. tau = 63,2 % del camino; band10 = +-10 %
   #       del valor final). CHIRIMBOLO_DEBUG=1 imprime vPre/vStrong/vWeak del estimador
CHIRIMBOLO_MEASURE=transfer ./build/chirimbolo <plugin>   # curva entrada vs salida
   # vars: CHIRIMBOLO_TR_F=1000 TR_FROM=-60 TR_TO=0 TR_STEP=6 TR_MS=200 (def. headless)
   # imprime tabla in_dB | out_subiendo | out_bajando | ganancia
# bateria del estimador ataque/release (SIN plugin, sin modelo, sin GPU):
./build/dyncrit-test                                    # -> "TODO OK"
# patron con tau CONOCIDA (CLAP minimo, sin GUI) — el tau leido debe ser el knob:
./tests/refcomp/build.sh                                # -> tests/refcomp/build/refcomp.clap
CHIRIMBOLO_MEASURE=dyn ./build/chirimbolo-cli tests/refcomp/build/refcomp.clap
   # def. tauA=20 tauR=100 -> ataque~21 ms · release~103 ms
   # --param 2=<tauA ms>  --param 3=<tauR ms>  --param 1=1 (ratio 1:1 -> n/d)
   # --param 4=1 (suavizado en dB) -> lee 16/130: el dominio del polo cambia la lectura
CHIRIMBOLO_MEASURE=eq  CHIRIMBOLO_HF=16 ./build/chirimbolo <plugin>       # impulso
CHIRIMBOLO_MEASURE=sweep CHIRIMBOLO_SWEEP_STEPS=160 ./build/chirimbolo <plugin>  # barrido
CHIRIMBOLO_MS=1 …                                                       # forzar M/S
CHIRIMBOLO_IMP_DB=-20 …                                                 # nivel de prueba (impulso y barrido)
```

**Paridad impulso vs barrido** (comprobación de que el barrido mola bien):

```bash
env CHIRIMBOLO_MEASURE=eq     CHIRIMBOLO_IMP_DB=-20 ./build/chirimbolo <clap>
env CHIRIMBOLO_MEASURE=sweep  CHIRIMBOLO_IMP_DB=-20 CHIRIMBOLO_SWEEP_STEPS=160 ./build/chirimbolo <clap>
```

Espera (neve1073, sin EC): las dos planas en **+3,45 dB** y las mismas fases
(+4,4° a 50 Hz, +2,2° a 100 Hz, +0,2° a 1 kHz). A 0 dB difieren (~1,5 dB) porque
el 1073 satura: el impulso transitorio se comprime menos que la senoidal
estacionaria — es real, no un error de medida.

## Arranque fase 2 (m9: multi-formato)

Estado (sesión 8): **`PluginBackend` ya existe** (`src/host/plugin_backend.h` +
`makeBackend()` en `backend_factory.cpp`); `ClapPlugin` deriva de ella y **VST2 está
implementado** (`src/host/vst2_abi.h`, `src/host/vst2_plugin.{h,cpp}`). El motor de
medición (`src/dsp/measurement.cpp`) no toca formatos → no cambia nada al añadir backends.

```bash
./build/chirimbolo plugin.clap          # → «host CLAP»
./build/chirimbolo algo.vst.so          # → «host VST2» (elegido por extensión)
CHIRIMBOLO_DEBUG=1 ./build/chirimbolo x.vst.so    # traza [vst2] master … (queries del host)
```

1. Compilar y pasar la verificación CLI de arriba (CLAP no debe romperse).
2. **Siguiente: backend VST3.** vst3sdk de Steinberg en `third_party/vst3sdk` (GPL3;
   compatible con la licencia GPL3 del proyecto). `dlopen` del `.vst3/Contents/x86_64-linux`
   (el `.vst3` es un DIR), `ExportPlugin(LinuxGetPluginFactory)`, `IComponent`/`IProcessor`,
   params normalizados 0..1, `IComponentTable` para el catálogo, GUI:
   `createView(kPlatformTypeX11EmbedWindowID)` + `attached(IPlatformUI*, const void *hwnd)`
   pasando el XID de nuestro contenedor. Probar headless con `~/.vst3/Chorus Pedal.vst3`
   (GUI rota: sólo DSP) y **con GUI** con `~/Apolo/winvst-linux/work/bin/bx_console-clone.vst3`
   → mismo DSP que el CLAP ya medido = validación cruzada real.
3. **VST2 está hecho pero sin banco de pruebas**: los `.vst.so` de REAPER son los Rea* de
   Cockos y **no son hospedables fuera de REAPER** en Linux (piden al host DB2SLIDER/
   SLIDER2DB y luego SWELL+LICE+WDL enteros; evidencia en HANDOFF «Estado sesión 8»).
   Opciones para probar la ruta VST2: (a) escribir un plugin VST2 de referencia en `tests/`
   (AEffect + params + GUI X11 que se reparentea al XID), o (b) conseguir un VST2 Linux de
   terceros (Airwindows, DPF, Carla build).
4. LV2 opcional: `lilv` ya instalado en el sistema (`bx_console-clone.lv2` sirve de prueba).
5. Extras pendientes: null-test A/B, espectrograma 2D (aliasing), medida de CPU del process().

## Capturar una medición

`Impr Pant` de GNOME (o `gnome-screenshot`); el portal de Apolo también vale.

Con parámetros (prueba de eventos host→plugin y re-activación):

```bash
./build/chirimbolo ~/Apolo/plugin/neve1073-clap/build/neve1073.clap \
    --param 0=40 --param 6=4 --sr 96000
```

Espera: `param 0 pedido=40.000 leido=40.000 (+40.0 dB)`, `param 6 ... (300)`,
salida saturada pero finita y por debajo del pico de entrada sin HPF.

## Lanzar la GUI

```bash
./chirimbolo                       # arranca SIN plugin (solo ventana de análisis)
./chirimbolo <plugin.clap>         # y carga ese plugin al arrancar
```

Flujo normal: `cargar plugin…` → navegador (empieza en `~/.clap`, si no en
`/opt/REAPER/Plugins/FX`; filtros CLAP/VST3/*.so) → la **GUI del plugin se abre en
su propia ventana** (a la derecha, ajustada a su tamaño); cerrarla solo la oculta
→ `mostrar GUI` la recupera. `expulsar` descarga el plugin y vuelve al estado
inicial. Se puede cambiar de plugin en caliente sin reiniciar.

Espera: ventana maximizada, botones EQ/Dinámica/THD (grupo exclusivo: la
pestaña activa queda siempre marcada), LR/M/S y impulso/barrido igual, gráfico
con rejilla 20 Hz–20 kHz y +20/-20 dB (0 dB centrado) y la GUI del 1073 a la
derecha, interactiva. Si la GUI del plugin no aparece: comprobar que
`GDK_BACKEND` no forcejea (el código fuerza x11) y mirar stderr.

**Zoom en EQ y THD** (verificado inyectando rueda y arrastre reales):
`ctrl`+rueda **arriba ACERCA** (×0.8 por notch) y abajo aleja (×1.25), centrado
en el cursor; click+arrastrar ↘ = zoom al rectángulo seleccionado,
click+arrastrar ↖ = vuelve a los límites por defecto. En la vista `grados` solo
se zoomea el eje X (la escala de grados va fija a la derecha, -180°..+180°). La
leyenda del gráfico muestra el rango activo (`…–… Hz · +…/-… dB`).

Error pagado: si el widget pide `GDK_SMOOTH_SCROLL_MASK`, bajo Mutter/XWayland la
rueda llega como `GDK_SCROLL_SMOOTH` con `delta_y = 0` (sin signo) → el zoom no
se enteraba o siempre alejaba. Se pide solo `GDK_SCROLL_MASK` para que GDK
entregue UP/DOWN discretos (el handler admite además deltas suaves reales).

Trazas: `CHIRIMBOLO_DEBUG=1 ./chirimbolo <clap>` imprime `[scroll]`, `[zoom]`,
`[zoom-rect]`, `[motion]`. Para probar arrastre/rueda sin manos:
`python3 ~/Apolo/.pi-agent/bin/apolo-mouse.py down X Y` / `move X Y` / `up`, y
`scroll X Y DY` con `ydotool key 29:1` / `29:0` (Ctrl). **NO usar XTest/libXtst**:
dispara el diálogo GNOME de «Escritorio remoto».

**Barrido**: se dibuja punto a punto encima de la curva anterior (no borra el
gráfico → sin parpadeo); al terminar la pasada vuelve a empezar pintando
encima. Los popups de combos no salen en screencast (XWayland
override-redirect): navegar con flechas+Enter.

## Notas

- El plugin de prueba vive en el árbol de neve1073-clap; si se recompila ahí,
  usar siempre su `build/neve1073.clap`.
- Cambiar sample rate = re-activate del plugin (CLAP 1.2). No existe
  set_sample_rate.
- Grim NO vale para capturas en GNOME; usar el portal (fluxo `apolo-*` del
  proyecto Apolo) o la herramienta de capturas de GNOME.
