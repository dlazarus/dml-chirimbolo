# Chirimbolo — PLAN vigente (fuente de verdad al reanudar)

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
  (create/set_parent/show/get_size). Verificación: `./build/chirimbolo <clap>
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
- [x] **m4 motor medición** — 24-nov: `src/dsp/measurement.{h,cpp}` (hilo
  offline, config por mutex, snapshot doble-buffer + serial, poll UI 50 ms,
  re-activación de sr DENTRO del hilo motor, salida por modo al instante).
  Verificado en vivo: barrido barriendo con curva progresiva en la pantalla.
- [x] **m5 EQ** — cerrado 24-nov: impulso verificado en GUI (plano ≈ -3,5 dB
  por la saturación fija del 1073; coincide con el headless -3,58 dB) y en
  CLI headless (CHIRIMBOLO_MEASURE=eq, sube con HF+16); barrido verificado en
  vivo antes. Toggle impulso/barrido, fase, FFT 8k..64k, store/clear OK.
- [x] **m6 THD** — 24-nov: senoidal coherente (periodos enteros en 16384, sin
  ventana → bins exactos), armónicos 2..N con marcas H2..H6 y ⚠ alias
  (plegado |h·f0 - m·sr), THD (suma lineal de magnitudes, def. PD) y THD+N
  (RSS del resto). Verificado headless (THD 24,7 % a 0 dB por el tanh fijo;
  H2 ≈ -225 dB por simetría impar ✓) y en GUI (espectro + marcas + lecturas).
- [x] **m7 Dinámica** — 24-nov: 2 segmentos editables (def. 1 s @0 dB →
  4 s @-20 dB), envolventes pico entrada (azul) / salida (rojo) a 1 kpts/s,
  marca discontinuo. Verificado headless (compresión tanh en tramo fuerte,
  transparente en débil; con gain +40 todo queda limitado — correcto) y en
  GUI. Falta tramo inicial opcional (m8).
  Errores pagados: (a) `outL.assign()` dentro del bucle → realloc y puntero
  colgando = segfault del plugin; (b) los bucles de modo no miraban `mode_`
  (solo el barrido) → la UI no podía cambiar de modo: añadido stillMine();
  (c) etiquetas de tiempo duplicadas en rejilla (mismo step que rejillas).
- [x] **m8 pulido v1** — 24-nov: LR/MS real en los 3 modos (THD mide M y S y
  muestra THD+N(S)=0,000 % en plugin simétrico ✓; Dyn usa Mid en M/S);
  pre-tramo opcional en Dyn (dur=0 lo apaga; verificado headless
  -60→0→-20 dB); lecturas ataque~/release~ en ms (estimador ±10 % de régimen;
  bug pagado: división entera i/envRate daba n/d); combo "barrido"
  rápido/normal/fino (48/120/288 pasos); hot-swap sr verificado en vivo
  (48→96 kHz, rejilla y curvas OK); toggle fase verificado (curva de fase del
  1073 con slope del HPF de servicio); botones de modo tipo radio (excluyentes,
  GGroup no existe en este GTK → emulado); store/clear verificado (curva gris
  discontinua).
  **BUG GORDO pagado**: `channel_count` ≠ nº de puertos — el host pasaba 1 y
  el plugin procesaba solo L (R=0 → M/S inventados). Ahora se lee el
  channel_count del puerto principal (clap_host fetchCh); mono protegido en
  motor (S=0, M=L). Verificación: THD+N(S)=0,000 % con L/R idénticos.
  Registrar mediciones: Print de GNOME (o portal `apolo-*` de Apolo); no hace
  falta código propio.
- [x] **m8.5 pulido UI + barrido reescrito** — 24-nov (sesión 4, a petición del
  usuario tras probar la v1):
  - EQ por defecto **20 Hz–20 kHz y +20/-20 dB**, con la línea de 0 dB centrada;
  - THD conserva su propio rango (+10/-90 dB) con zoom independiente.
  - **Zoom** en EQ y THD: `ctrl`+rueda **arriba acerca / abajo aleja** (centrado en
    el cursor), click+arrastrar ↘ = zoom al rectángulo, click+arrastrar ↖ =
    restablecer defecto. Los 4 caminos verificados con rueda y arrastre
    inyectados (`apolo-mouse.py down/move/up` + `ydotool key 29:1`). Vista de
    grados: solo se zoomea X y la escala de grados (-180..+180) va a la derecha.
    **Bug pagado** (lo reportó el usuario: «ambas direcciones alejan»): con
    `GDK_SMOOTH_SCROLL_MASK` pedida, bajo Mutter/XWayland la rueda llega como
    `GDK_SCROLL_SMOOTH` con `delta_y = 0` → el código caía siempre en «alejar».
    Se pide solo `GDK_SCROLL_MASK` (UP/DOWN discretos) y el handler admite
    también deltas suaves reales. Leyenda del gráfico ahora muestra el rango.
  - **Barrido reescrito**: puntos COHERENTES en bin exacto (`f = k·sr/N`, N=16384,
    sin ventana), 2 ventanas de régimen + 1 capturada, y **fase** a partir de
    `H = Xout/Xin` (`Xin = -j·amp·N/2`). Verificado headless a -20 dB: barrido y
    impulso dan **+3,45 dB** con fases idénticas (+4,4° a 50 Hz, +0,2° a 1 kHz).
  - **Cero parpadeo**: la curva va pre-dimensionada con NaN y cada punto se
    pinta encima de la anterior; las pasadas sucesivas repintan sin borrar.
  - Botones EQ/Dinámica/THD, LR/M/S e impulso/barrido en **grupos radio**
    (`gtk_toggle_button_set_mode(FALSE)`): la opción activa queda siempre marcada.
  - Marcas de armónicos: **verticales cortas arriba** (12 px) con H2..H6, ya no
    cruzan el gráfico. Controles de EQ se atenúan fuera del modo EQ. Spin nuevo
    "nivel de prueba dB" (impulso y barrido). Etiquetas con chip de fondo.
  Errores pagados: (a) el barrido viejo usaba Hann de 4096 con senoidal NO
  coherente (picaba el máximo en ±3 bins) y, en AGF, `frames` salía MENOR que la
  ventana → la captura conservaba datos de la frecuencia anterior (de ahí el
  "desastre"); (b) `xs.push_back` + curva que se vaciaba al reiniciar la pasada
  = parpadeo; (c) toggle-button suelto se desmarca a la 2ª pulsación (hay que
  usar radio + set_mode FALSE); (d) inyectar ratón con **XTest/libXtst** lanza el
  diálogo GNOME «Escritorio remoto — ¿Permitir interacción?» (el drag por esa
  vía no se puede probar sin compartir el escritorio): probar el drag con el
  usuario o con la herramienta CU normal.
- [x] **m8.6 dos ventanas + carga en caliente** — 25-nov:
  - La app arranca **sin plugin**: solo la ventana de análisis (controles
    atenuados, mensaje «Sin plugin cargado»). La GUI del plugin va en **otra
    ventana**, que se puede cerrar sin salir de la app.
  - Botones nuevos: `cargar plugin…` (GtkFileChooser; filtros CLAP/VST3/*.so;
    arranca en `~/.clap`, si no `/opt/REAPER/Plugins/FX`; recuerda el último dir),
    `expulsar` (descarga y apaga todo) y `mostrar GUI` (recupera la ventana).
  - **Recarga en caliente**: para motor → `unload()` → `load()` → `activate(sr)`
    → `start()` → motor nuevo → re-aplica modo/nivel/FFT/calidad/M-S/grados.
    Verificado: expulsar y recargar el 1073 → curva -3,5 dB otra vez, sin errores.
  - La ventana del plugin se **encaja justa** a la GUI (corrección con signo del
    allocation vs el tamaño pedido del plugin; si no queda franja gris) y se
    coloca a la derecha; `gtk_window_present` para que al recargar no quede detrás
    de la principal maximizada.
  - Errores pagados: ocultar la ventana del plugin al recargar y no traerla
    delante; `fitPluginWindow` solo crecía (nunca encogía) → franja gris.
  - Nota: `/opt/REAPER/Plugins/FX/*.vst.so` son **VST2** (reatune, reaeq,
    reacomp, reasynth…). Para medirlos hace falta un backend VST2 (SDK propio) —
    apuntado en m9 junto a VST3.
- [x] **m8.7 Curva de transferencia (dinámica I/O)** — 01-dic: nueva pestaña
  **Transferencia**: nivel de ENTRADA (eje X) vs nivel de SALIDA (eje Y), ejes
  dB LINEALES, rejilla y **diagonal 1:1** punteada (la pendiente de la curva
  respecto a la diagonal = ratio; rodilla = tipo de codo). Método estándar
  (Plugin Doctor «Ramp» + «compression curve» de Audio Precision): **senoidal**
  de frecuencia fija (def. 1 kHz) con el NIVEL barrido en pasos (def. −100→0 dB,
  paso 1 dB); por punto: 60 % del tiempo de ASENTAMIENTO (debe ser > ataque;
  si se mide antes de asentar la lectura es falsa) y 40 % de medición PEAK de
  salida (ms/punto editable, def. 1000). La rampa SUBE (curva azul = rama de
  ataque) y BAJA (rojo = release): la separación entre ambas = histéresis
  (clave en puertas con histéresis). Guardada (store) en gris discontinuo.
  Zoom ctrl+rueda y a rectángulo con mapa LINEAL (ojo: clampView tiene rama
  especial para Transferencia — los ejes son dB, no Hz: sin topes de Nyquist).
  **CUADRADO SIEMPRE**: se inscribe un cuadrado centrado de lado min(ancho,
  alto) en el área de dibujo (`transferGeom`), con marco; la 1:1 cruza de
  esquina a esquina a 45° reales (el ratio se ve sin distorsión, da igual la
  ventana/monitor). MISMA geometría para dibujar y para zoom (rueda y
  rectángulo con selección limitada al cuadrado) o los clics irían desfasados.
  Ojo: cairo+Sans no glifea →/↑/↓ (salen tofu; ya pasaba con ↘/↖) — la info
  del motor va en ASCII. Headless: `CHIRIMBOLO_MEASURE=transfer` (tabla
  in→out↑/out↓ + ganancia).
- [x] **m8.8 Transferencia cuadrada + curva persistente** — 01-dic (a petición del
  usuario): (a) el gráfico se dibuja en un **cuadrado inscrito** de lado min(ancho,
  alto) centrado (`transferGeom`, misma geometría en dibujo y zoom; la 1:1 cruza de
  esquina a esquina a 45° reales); (b) rejilla en **CUADRADOS**: mismo paso dB en X e Y
  (def. 10/10) y `clampView` fuerza **spans idénticos** en ambos ejes (amplía el menor,
  centrado) para que el cuadro lo sea también en píxeles tras cualquier zoom; (c) la
  curva es **PERSISTENTE** como el barrido de EQ: se pre-dimensiona solo al cambiar la
  configuración y cada rampa pisa puntos sobre los anteriores — la curva nunca se
  borra entera (antes el ciclo completo borraba y tardaba en reaparecer). Verificado
  en GUI: a 13 % de la 2ª pasada la curva completa ya estaba en pantalla. Ojo: los
  cambios de config (f/rango/paso/ms/pto/sr/M-S) sí reinician la curva (esperado).
  Verificado dml1073: plano 0 dB de ganancia hasta ~−12 dB, rodilla tanh hasta
  −6,2 dB de salida con 0 dB de entrada; sube=baja (tanh sin memoria ✓) y en
  GUI barrido punto a punto con progreso. La barrida de NIVEL (no de frecuencia)
  es lo que da la curva; los barridos log-Farina son para lo lineal y aquí NO
  sirven.
- [x] **m8.9 Dinámica: silencio inicial** — 01-dic (a petición del usuario): la señal
  de Dinámica arranca con un **tramo de silencio** (spin «silencio s (0=off)», def.
  1 s; senoidal de amplitud ~0 → la envolvente de entrada marca el suelo). Def.
  completo: **silencio 1 s + débil 1 s (−20 dB) + fuerte 1 s (0 dB) + débil 4 s
  (−20 dB)**; el pre/débil-1 pasa a 1 s y −20 dB por defecto (antes 0 s = off).
  `setDynSilence()` en el motor; el estimador de ataque/release no se ve afectado
  (usa siempre los dos últimos tramos). Headless `CHIRIMBOLO_MEASURE=dyn` con
  `CHIRIMBOLO_SIL_S`. Verificado: envolvente 0→0.1→1.0→0.1 con cambios a 1/2/3 s y
  salida −19.8/−6.2/−19.8 dB; en GUI los tramos y las marcas de discontinuidad OK.
- [x] **m8.10 Dinámica: zoom como las otras pantallas** — 01-dic (a petición del
  usuario): ctrl+rueda (centrado en el cursor), zoom a rectángulo (arrastrar abajo-
  derecha) y restablecer (arrastrar arriba-izquierda) valen ahora también en Dinámica.
  Ejes LINEALES tiempo(s)/amplitud (no log-Hz): vista `S.dyn` + rama propia en
  `clampView` (sin topes de Hz/dB, span mínimo 0.02) y mapa lineal en los handlers;
  rejilla con pasos "bonitos" fraccionarios (0.005..100 s / amplitud) y etiquetas que
  pasan a 3 decimales al zoomear ("0.250 s"). **Autoajuste**: mientras no se ha
  hecho zoom (`dynAuto`) el eje X sigue ajustándose solo a la duración de la señal;
  al zoomear la vista queda fija, y el gesto arriba-izquierda recupera el
  autoajuste. Las envolventes y las marcas de cambio se cortan fuera del zoom. La
  ayuda «ctrl+rueda = zoom…» se muestra también aquí. Ojo: los gestos ctrl+rueda y
  arrastre no son automatizables con las tools CU (sin rueda+ctrl ni drag), igual que
  en Transferencia — quedan verificados por simetría con el código EQ probado.
- [x] **m10 Dinámica: criterio de ataque/release seleccionable (τ 63,2 % por defecto)** —
  02-dic-2026. Investigación de criterios alternativos (fuentes abajo) → se implementan SOLO
  dos, el resto queda apuntado para añadir rápido si algún día hace falta.
  **Qué hay hoy**: banda fija `|envOut − valorRégimen| ≤ 10 % · valorRégimen` sobre la
  envolvente de salida (`measurement.cpp:545-556`), valor de régimen = el ÚLTIMO sample
  de cada tramo. Es un criterio "±10 % del valor final" (≈ t90 si la envolvente sube),
  pero **está normalizado al valor final, no a la distancia recorrida**, y eso es
  asymétrico: ataque 0.1→1.0 se conforma con llegar a 0.90 (90 % del camino), mientras
  que release 1.0→0.1 exige 0.11 (≈ 99 % del camino) → el release sale inflado.
  **Qué se implementa**:
  1. **`tau` (63,2 %) — NUEVO por defecto**. Definición clásica de constante de tiempo
     (JAES 2012 ec. 7; KVR: la convención más extendida en hardware): sobre el escalón,
     `v0` = envolvente JUSTO ANTES del cambio de tramo (régimen previo) y `v1` = valor
     asentado = **media de la cola del tramo** (últimos ~10 samples de la envolvente, no
     un único sample). Avance `p(t) = |v0 − envOut(t)| / |v0 − v1|`; **τ = primer t con
     p ≥ 0.632** desde el borde del tramo. Normalizar a la DISTANCIA hace que ataque y
     release se midan con el mismo listón (requisito: τ es el 63,2 % del camino, no el
     63,2 % del nivel).
  2. **`band10` (±10 %, método actual)** — se conserva tal cual (banda alrededor del valor
     de régimen) para seguir comparando con las lecturas viejas; lo único que cambia es
     que el valor de régimen pasa a ser la media de la cola (más robusto, misma semántica).
  3. **Guarda común**: si `|v0 − v1|` es ínfimo (escalón por debajo del umbral, plugin en
     bypass, compresión superficial) → `n/d` en vez de un 0 ms falso. Umbral: cambio de
     menos del 2 % relativo (≈0.17 dB) entre régimen previo y asentado.
  4. **Selector**: combo `criterio:` en la fila de parámetros de Dinámica, opciones
     `tau 63.2%` (defecto) y `+-10% (t90)` — texto ASCII (cairo+Sans no glifea `τ`, ya
     pasaba con ↘/↑). El motor lo recibe con `setDynCriterion(DynCrit)` y el info pinta el
     criterio usado: `f=1000 Hz · criterio=tau 63.2% · ataque~12 ms · release~180 ms`.
  5. **Headless**: `CHIRIMBOLO_DYN_CRIT=tau|band10` (defecto `tau`), y `CHIRIMBOLO_DEBUG=1`
     imprime `v0/v1/avance` del estimador.
  **No se hace** (simpleza): seguir con envolvente a 1 kHz (resolución 1 ms; suficiente
  para τ ≥ pocos ms; los ataques sub-ms de Fairchild/1176 —200-800 µs y 20-800 µs— no son
  medibles aquí y no es objetivo). Si algún día hace falta, subir `envRate` a 4-20 kHz.
  **Hecho así**: los criterios se sacaron a funciones PURAS en `src/dsp/dyncrit.{h,cpp}
  (dynTailMean / dynHasStep / dynDistCross / dynBandCross)`; `runDyn()` sólo llama y pinta
  el criterio en el info. Batería SIN plugin: `./build/dyncrit-test` (target CMake
  `dyncrit-test`) con envolventes exponenciales sintéticas de τ conocida —
  10 checks, `TODO OK`:
  ataque τ=20 ms → tau=20,0 ms / band10=44,0 ms (= τ·ln 9); release τ=100 ms → tau=100,0 ms
  / band10=447 ms (= τ·ln 90); plugin sin memoria → 0 ms; `dynHasStep` con escalón 0,5 % →
  n/d; cola con spike → régimen estable.
- [x] **m10.1 Plugin de referencia con τ conocida** (`tests/refcomp`) — 02-dic, hecho el
  mismo día al ver que end-to-end con dml1073 (sin memoria) los criterios no podían
  diferenciarse. CLAP mínimo SIN GUI (`tests/refcomp/refcomp.cpp`, `./tests/refcomp/build.sh`
  → `build/refcomp.clap`): peak-hold instantáneo con caída de 5 ms (objetivo de ganancia
  constante) + celda de ganancia con un polo (τ_A al bajar, τ_R al subir). Params: 0 umbral,
  1 ratio, 2 ataque ms, 3 release ms, 4 dominio (0=lineal,1=dB), 5 makeup.
  **Tres arquitecturas probadas y por qué sólo vale la de arriba**: (a) suavizar la
  ganancia con objetivo del valor INSTANTÁNEO → el objetivo oscila con la senoidal, la
  ganancia promedia y el estacionario sale mal (−3,8 dB leídos en vez de −7,5 dB);
  (b) detector ramificado que suaviza el NIVEL (JAES ec. 15) → la ganancia es potencia del
  nivel (depends del ratio) y la trayectoria deja de ser exponencial (τ leído 28 ms con
  knob 20 y ratio 4 — interesante, pero no es patrón); (c) la implementada → exponencial
  exacta.
  **Resultado (verdad de campo, criterio `tau`)**: τA 1/5/20/50/200 ms leídos
  **2/6/21/51/198**; τR 10/100/300/800 leídos **13/103/303/793** (error +1…3 ms = 1 punto
  de envolvente + la caída del peak-hold); ratio 1:1 → **n/d** ✓; smoothing en dB → 16/130
  (el dominio del polo cambia lo que se lee: documentado en METODOLOGIA).
  `band10` sobre el mismo plugin: 55 ms (2,75 τ) y 177 ms (1,77 τ) → confirma que Band10
  no es escala-invariante.
  **Tres bugs que este hito cazó** (estaban en el estimador de m10 y habrían quedado):
  (1) `v0` era el régimen del tramo ANTERIOR en vez de la envolvente del propio borde →
  leía 0 ms; (2) el cambio de tramo era por bloque (256 frames) → la ventana de pico que
  abarcaba el borde guardaba la cresta anterior → release 3 ms en vez de 100 (ahora el
  corte es a nivel de sample); (3) no había control de «hay dinámica» → sin compresión
  daba 0 ms en vez de n/d (ahora se compara la ganancia envOut/envIn de los dos tramos).
  Todo con check en `dyncrit-test` (17 checks, TODO OK).
  **GUI verificada el 02-dic** (capturas): la fila de parámetros de Dinámica con el combo
  nuevo **se salía del maximizado a 1920 px** (el último «dur s» cortado) → etiquetas
  cortas (`silencio s:`, `fuerte dB:`, `débil dB:`); ahora entra entera. El combo cambia el
  criterio EN VIVO (el info pasa de `criterio=tau 63.2%` a `criterio=+-10% (t90)` sin
  re-marcha).

  **Métodos aparcados** (implementables sobre el mismo andamiaje: misma señal de 3-4
  tramos, sólo cambia el post-proceso de la envolvente):
  - **Tolerancia absoluta en dB** (ANSI/ASA S3.22 / IEC 60118-13; la única vía normativa):
    paso 55→90 dB y tiempo en asentarse **dentro de 3 dB**; release 90→55 con **4 dB**
    (más laxo a propósito); tolerancia del medida ±5 ms o ±50 %. Implementación: trabajar
    la envolvente en dB y buscar el primer t con `|dB(t) − dB_estable| ≤ tol`, tol
    configurable (3/4). Invariante al nivel: no colapsa con compresión superficial.
  - **Ajuste exponencial por mínimos cuadrados** de la cola (en lineal o regresión lineal
    en dB → pendiente = tasa dB/s): da τ sin depender de cruces; robusto a sobreimpulsos y
    ruido; y revela τ no enteras/multi-etapa. Coste: una regresión por tramo.
  - **Tasa en dB/s** (Rane: release especificado en dB/s o tiempo para un cambio de 10 dB;
    `release_time = GR × ajuste / 10 dB`): útil porque en detectores log-domain la
    trayectoria es recta en dB → reportar la TASA en lugar de un tiempo.
  - **Multi-etapa / release vs gain reduction**: barrer el nivel del tramo fuerte (2-3
    saltos: -40/-20/0 dB) y reportar τR por salto. Detecta releases program-dependent
    (LA2A: 63 % en 125 ms y atenuación completa ~1100 ms; SSL/Fairchild con dos τR).
  - **Dominio de la modulación (MTF / modulación Efficiency)**: tono con AM a fm variable
    y medir la profundidad de modulación que sobrevive → esquina fc → `τ = 1/(2π fc)`
    (Plomp 1987; Moore 2013). Sirve cuando no hay un τ único y no exige escalones enormes.
  - **Black-box / system identification**: ajustar umbral+ratio+τA+τR minimizando el error
    de salida frente a datos E/S (DAFx 2023 Simionato et al.; state-space ópticos 2024).
  **Fuentes** de la comparativa: Giannoulis/Massberg/Reiss JAES 60(6) 2012 (τ=1−1/e,
  rise 10-90 = τ·ln 9; sesgos de detectores: decoupled mide τR+τA, peak clásico exige
  τR≫τA); Floru JAES 47:788 1999 (en realimentación la τ del detector se divide por 2 —o
  por k+1 en log— ⇒ la τ medida depende del ratio; asentamiento ≥3τ; rizado a 2·f0);
  Rane Dynamics Processors note 155 (86 %/95 % del valor final; dB/s; «no industry
  standard»); MATLAB *Dynamic Range Control* y Shanon *Audio Dynamics Designer* (10→90 %;
  factor 2,2 con τ); KVR DSP t=253149 (63 %/90 %/99 %/10-90 % según fabricante);
  Audioscan *Summary of ANSI S3.22 Tests* + GRAS TN133 (APx «Attack and Release plug-in»,
  3 dB / 4 dB); Moore, *Choice of Compression Speed in Hearing Aids* 2013 (overshoot/
  undershoot); Moore et al. AES 140 2016 (burst de Meltzer, criterio 63 %, THD durante
  compresión y release); Metzler *Audio Measurement Handbook* (bursts para comp/LIM, FFT
  por fases attack/compression/release); manual DDMF PD v2.6 (**no da ningún número** de
  ataque/release, sólo envolvente visual + 0.4-1.5 s por nivel en Ramp «> ataque»).

- [ ] **m9 fase 2** — backend VST3 (vst3sdk, GUI a investigar), LV2 opcional,
  null-test A/B, espectrograma 2D, CPU, panel de params nativo si hace falta.

Wine/Plugin Doctor original: **aparcado** (para Windows, el Debian con
yabridge). El exe original no arranca en wine y ni así mediría plugins Linux.

## Ruta multi-formato — estado m9 (sesión 8, 01-dic)

- **`PluginBackend`** (`src/host/plugin_backend.h`) + `makeBackend()` por extensión: el
  motor de medición va intacto sobre cualquier formato. `ClapPlugin` deriva de la interfaz.
- **VST2 implementado** (`src/host/vst2_abi.h`, `src/host/vst2_plugin.{h,cpp}`): carga,
  master callback, `processReplacing`, params 0..1 + display, chunks, GUI `effEditOpen(XID)`
  con secuestro de ventana top-level (SWELL) vía `XQueryTree`+`XReparentWindow`.
  Traza: `CHIRIMBOLO_DEBUG=1` → `[vst2] master …`.
- **No hay ningún VST2 de terceros instalado** para probarlo. Los 30 `.vst.so` de
  `/opt/REAPER/Plugins/FX` son los Rea* de Cockos y **NO son hospedables fuera de REAPER**
  (piden al host `DB2SLIDER`/`SLIDER2DB` —obligatorios— y luego SWELL+LICE+WDL enteros;
  `libSwell.so` sólo exporta `SWELLAPI_GetFunc` con 337 entradas sin LICE, y el binario
  `reaper` no exporta LICE; ReaPlugs standalone sólo existe para Windows). Detalle con
  evidencia en `HANDOFF.md` → «Estado sesión 8».
- **Siguiente**: m9 **VST3** con `third_party/vst3sdk` (licencia GPL3 compatible): probar
  headless con `~/.vst3/Chorus Pedal.vst3` y **con GUI** con
  `~/Apolo/winvst-linux/work/bin/bx_console-clone.vst3` (mismo DSP que el CLAP ya medido →
  validación cruzada CLAP vs VST3). Alternativa para validar VST2: escribir un plugin VST2
  de referencia en `tests/` (params + GUI X11 que se reparentea al XID del host).

## Verdad de campo

`./build.sh && ./build/chirimbolo ~/Apolo/plugin/neve1073-clap/build/neve1073.clap`
y, desde m3, lanzar la GUI y comprobar interactividad. Nada de fiarse de la
memoria para valores del plugin o de CLAP: mirar headers/fuentes.

## Cierre de sesión (ritual)

1. Compilar y verificar lo tocado.
2. `git add -A && git commit` con mensaje del hito.
3. Sección "Estado sesión N" en `HANDOFF.md`: hecho, pendiente, siguiente paso
   exacto + cómo comprobarlo. Actualizar checkboxes de este PLAN.md.
