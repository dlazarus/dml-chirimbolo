# Changelog — DML Chirimbolo

Formato tipo *Keep a Changelog*; versiones anotadas con tag `vX.Y.Z`.

## Unreleased

_(nada desde v0.3.0)_

## v0.3.0 — 2026-12-06 — **m9 FORMATOS**: CLAP + VST2 + VST3 + LV2, con paridad medida

Tabla de paridad (`./tests/format_parity.sh`, el mismo DSP de referencia envuelto en los cuatro
formatos — la verdad de campo): **`PARIDAD OK 64/64`**

| medida | CLAP | VST3 | VST2 | LV2 |
|---|---|---|---|---|
| tau ataque/release (knobs 20/100 ms) | 21 / 103 | 21 / 103 | 21 / 103 | 21 / 103 |
| criterio band10 (knobs 20/100) | 55 / 177 | 55 / 177 | 55 / 177 | 55 / 177 |
| tau con knobs 40/200 (el knob VIAJA) | 41 / 203 | 41 / 203 | 41 / 203 | 41 / 203 |
| gain reduction a 0 dBFS | −7,26 dB | −7,26 | −7,26 | −7,26 |
| barrido (GR al final del barrido) | −7,34 dB | −7,34 | −7,34 | −7,34 |
| THD | −90,2 dB | −90,2 | −90,2 | −90,2 |
| EQ (impulso: plana) | −0,03 dB | −0,03 | −0,03 | −0,03 |

GUIs incrustadas en los cuatro (verificadas con sondas automáticas SIN tocar el escritorio y
con fotos en pantalla): `vst2-gui-probe` 14/14, `lv2-gui-probe` 12/12. Plugins VST3 reales
(TDR Nova, EQ Curve Analyzer…) con su GUI dentro de la ventana y el knob moviendo la curva en
vivo. **Aplazado por decisión del usuario**: fm8 (Windows vía yabridge — Wine incompatible en
el equipo de desarrollo) y el «plugin real de terceros» para VST2/LV2 (pide instalar `calf`/
`artyfx`). La CI queda **en local a propósito**: no hay workflow en GitHub (ver DECISIONES).

### Formatos (fm0…fm7, 02–06 dic)
- **fm7 — UI LV2 X11 (06-dic)**: la UI del sujeto es un `.so` APARTE en el bundle (`ui:binary`
  en el manifest, `ui:ui` en el plugin), descubierta por lilv (`lilv_plugin_get_uis` +
  `lilv_ui_is_supported`) y dlopenada por el backend; `ui:parent` pasa el XID del padre **en si**
  (para `ui:X11UI` ni el parent ni el widget devuelto son punteros: son Window IDs), la UI
  anuncia su tamaño con `LV2_UI__resize` y el host la bombea ≥30 Hz con `LV2UI_Idle_Interface`
  (desde el mismo tickPoll del `effEditIdle` de VST2). Knob→plugin: `write_function` con float
  **desnudo** (unidades del manifest, clamp por rangos); plugin→UI: `port_event` por diff.
  Sonda `./build/lv2-gui-probe` → **`LV2 UI SONDA OK` (12/12)** sin nada en pantalla.
  Pagado: lilv 0.28 declara **«Corrupt UI»** si el recurso de la UI lleva dos `rdf:type`
  (`a ui:UI , ui:X11UI`) — basta `ui:X11UI`; `lilv_uis_get` pide `LilvIter*` (la trampa de fm6,
  repetida) y la colección es **dueña** de los `LilvUI` (copiar URI/binario antes de
  `lilv_uis_free`; segfault cazado con gdb).
- **fm5 — editor X11 del sujeto VST2 (06-dic)**: `refcomp.vst.so` ya trae `fHasEditor` y un
  editor X11 propio (ventana HIJA del XID que pasa el host; barras por knob; pide tamaño con
  `audioMasterSizeWindow`; arrastrar → `audioMasterAutomate` + `beginEdit/endEdit`). Sonda
  `./build/vst2-gui-probe` → **`VST2 GUI SONDA OK` (14/14)** sin tocar el escritorio: ventana
  padre NO mapeada + botones por `XSendEvent` (sin XTEST: no mueve el ratón del usuario ni
  dispara el diálogo de «Escritorio remoto» de GNOME).
  - **FIX**: `audioMasterAutomate` lleva el valor normalizado en **`opt` (float)**, no en
    `value` — lo declara el `aeffect.h` oficial 2.4; el host leía `value` y se llevaba siempre 0.
  - El host ahora llama a `effEditIdle` cada 33 ms (tickPoll → `guiIdle()`): sin eso un editor
    VST2 que bombee sus eventos en idle no se entera. `requestedSize()` estaba declarada y
    muerta; definida.
- **CI (06-dic)**: `.github/workflows/ci.yml` ejecuta `dyncrit-test`, `format_parity`, las dos
  sondas GUI (bajo Xvfb), `lv2-smoke` y la regresión CLAP de 5 modos.
- **fm6 — LV2 sobre lilv (05-dic)**: `src/host/lv2_plugin.{h,cpp}` + sujeto propio
  (`tests/refdsp/refcomp_lv2.cpp` con su `manifest.ttl`) + sonda `lv2-smoke`. La tabla de
  paridad pasa a **4 formatos y `PARIDAD OK 64/64`**, y en la GUI el chip dice `LV2` y expulsar
  no tumba la app. Tercer sistema de unidades: los puertos de control llevan el **número
  desnudo** en las unidades del manifest (ms/dB/ratio), ni normalizado ni `clap_id`.
  Pagado: la URI del bundle necesita `/` final; `run()` procesa siempre desde la cabecera de lo
  conectado (el último bloque corto escribía fuera del buffer → heap roto); lilv 0.28 no tiene
  `lilv_plugins_get_by_index` (iterador); `lilv_world_free()` hace `dlclose` → el mundo se FUGA
  (`keepLibraryLoaded`); y `reset()` no puede devolver los knobs al default, que borraba el
  knob recién encolado y el check `dyn40` leía los defaults.
- **fm4 — PARIDAD de formatos (05-dic)**: `./tests/format_parity.sh` + `tests/golden.json` pasan a
  ser **la verdad de campo de m9** → **`PARIDAD OK 48/48`**. El mismo DSP de referencia
  (`tests/refdsp/refcomp_dsp.h`, header-only) envuelto en **CLAP, VST3 y VST2** da lecturas
  idénticas: τ 21/103 ms (knobs 20/100), band10 55/177, **τ 41/203 con knobs 40/200** (el knob
  viaja host→plugin; no es que acierte por el valor por defecto), GR −7,26 dB, barrido −7,34 dB,
  THD −90,2 dB, EQ −0,03 dB. `refcomp.vst3` y `refcomp.vst.so` escritos **a mano** sobre las
  cabeceras (sin `public.sdk` compilado). LV2 sale SKIP hasta fm6.
  - Error pagado en el refactor del DSP: una **local `gLin` que ocultaba el miembro** hacía
    arrancar el polo desde basura → τ~2/5 ms y −33 dB. Añadido `-Wall -Wuninitialized` a los
    `build.sh` de `tests/refcomp` y `tests/refdsp`.
  - El alias VST2 `main` (que el host prueba como respaldo) **no se puede escribir en C++**: se
    crea con `asm(".globl main\n.set main, VSTPluginMain")` y se comprueba con `nm -D`.

- **fm3 HECHO — la GUI de un plugin VST3 dentro del Chirimbolo** (verificado en pantalla 05-dic):
  la vista la crea el **controller** (`createView(Vst::ViewType::kEditor)`), se declara X11
  (`isPlatformTypeSupported("X11EmbedWindowID")`), recibe nuestro `IPlugFrame` (`setFrame`) y se
  incrusta con `attached(xid, "X11EmbedWindowID")` sobre el mismo XID de GTK que ya usábamos para
  CLAP/VST2. `removed()` + `release()` en `guiDestroy()`, llamado **antes** de `unload()`.
  Capturado: **TDR Nova 830×598** y **EQ Curve Analyzer 2 688×344** dentro de la ventana, y
  **arrastrar el knob GAIN de TDR (0,0 → 2,3 dB) mueve la curva medida en vivo**. Expulsar con la
  GUI VST3 incrustada no tumba la aplicación.
  - Los 6 VST3 del sistema ofrecen vista X11 con tamaño: TDR 830×598, Bertom 688×344,
    Signalizer 1114×573, PEEK 1720×880, HYDRATE 1409×980, Chorus Pedal 320×120.
  - `resizeView()` (petición de tamaño desde la **hebra del plugin**) no toca GTK: apunta el número
    y `tickPoll()` reencaja la ventana. La ventana del plugin ya no se puede encoger por debajo del
    tamaño de la GUI (`GDK_HINT_MIN_SIZE`): el hijo X foráneo no participa del scroll de GTK y se
    recortaba sin barras. `unloadPlugin()` devuelve el área de incrustación a su tamaño base.
  - Corregido en `docs/PLAN.md`: en el SDK 3.7 `attached()` **no** lleva factor de escala, no
    existen `plugViewClosed()`/`garbageReceived()`, `IPlugView` no tiene show/hide, y
    `IPlugView`/`IPlugFrame` viven en `namespace Steinberg` (no en `Steinberg::Vst`).
- **fm2 HECHO — el multi-formato llega a la aplicación** (verificado en la GUI el 05-dic):
  - el navegador de archivos tiene **dos modos**: «Cargar» (archivo `.clap` / `.so`) y
    **«Carpeta VST3…»** (elige el bundle `Nombre.vst3` ENTERO, que es una carpeta; arranca en
    `~/.vst3`). GTK3 no permite mezclar archivos y carpetas en un mismo chooser
    (`ACTION_OPEN` vs `ACTION_SELECT_FOLDER`), de ahí los dos botones.
  - **chip de backend en el cabecero**: `CLAP` / `VST2` / `VST3` (azul) o **«sin backend»**
    (rojo) — se ve QUÉ formato se está usando sin abrir la consola.
  - **errores de carga en la barra de estado, en rojo** (antes solo salían por consola), con el
    backend implicado: «no hay backend para esta ruta», «no se pudo cargar (VST3) …»,
    «activate() falló …», o ««/home/dani» no es un bundle .vst3 …» al equivocar el modo.
  - la barra dice ahora `nombre [BACKEND] · 2 in / 1 out · lat 184 · 76 params`.
  - **`--param` pasa a ser por ÍNDICE** y la tabla del CLI imprime una columna **«id nativo»**
    con el identificador real del plugin (CLAP: `clap_id`; VST3: `ParamID` en hex, p. ej.
    `0x0034` = Band 1 Frequency de TDR Nova). Nuevo `PluginBackend::nativeParamId()` y
    `paramsIdIsNative()` (en CLAP el id expuesto ya es el nativo; en VST3/VST2 no).
- **Arreglado otro crash nuestro al fallar `dlopen`** (afectaba a los **tres** backends): el
  mensaje de error se construía con `dlerror() ? dlerror() : "?"`, y `dlerror()` **consume** el
  error → la segunda llamada devuelve `null` → `std::string + nullptr` → SIGSEGV en libc. Cualquier
  ruta que no fuera un plugin (p. ej. `~/.vst3/NOEXISTE.vst3`) **tumbaba la aplicación en vez de
  avisar**. Ahora los tres capturan el mensaje en una variable; la barra roja puede por fin
  mostrar «dlopen: … cannot open shared object file».
- **Arreglado un crash nuestro al «expulsar» un VST3** (hallazgo 05-dic, core en la GUI al
  expulsar TDR Nova con la medición en marcha): `unload()` hacía **`dlclose()`** y las hebras
  propias del plugin (`NovaFFT`) seguían corriendo → SIGSEGV ejecutando código ya desmapeado
  (`#0 0x…bfcfe in ?? ()`, sin frames nuestros). Ahora **ningún backend hace `dlclose`**:
  `keepLibraryLoaded()` guarda el handle y deja el mapa vivo hasta que muera el proceso, igual
  que los host reales (REAPER, Bitwig, yabridge). Cuesta ~MBs por plugin distinto; a cambio
  expulsar/recargar es seguro. Verificado: 5 ciclos carga→proceso→descarga de TDR Nova sin
  crash y «expulsar» con marcha ON en la GUI.
- Ojo (no es nuestro): `thd` con TDR Nova es **flaky** — 1 de 4 corridas dio SIGSEGV interno del
  plugin a mitad del barrido. eq/sweep/transfer estables; `dyn` sigue fuera de la batería.

- **Un clon limpio + `./build.sh` funciona de cero** (verificado 27-dic: descarga las cabeceras del
  SDK y compila los 4 targets). En ese clon: `dyncrit-test` → `TODO OK`, `refcomp` → ataque~21 ms /
  release~103 ms, `dml1073` y TDR Nova (eq) → `RESULTADO: OK`.
- **Cabeceras VST3 vendorizadas**: `build.sh` baja **solo los headers** del SDK de Steinberg
  (tag fijado `v3.7.14_build_55`; 85 headers, 904 KB) a `third_party/vst3-include`, más los
  4 `.cpp` mínimos que definen los iids/FUID. No se compila el SDK: el build sigue
  costando segundos. Decisión y licencia (VST3 License **o** GPL v3 → vamos por GPL3) en
  `docs/DECISIONES.md`.
- Nueva **sonda `./build/vst3-smoke`** (`tests/vst3_smoke.cpp`): sin argumentos comprueba que
  las cabeceras compilan y enlazan; con la ruta de un `.vst3` recorre el ciclo de vida real
  (`GetPluginFactory` → componente → `initialize(IHostApplication)` → controller → buses →
  `setupProcessing` → `process()` → latencia/tail) imprimiendo el `tresult` de cada paso.
- **Verificado contra 6 VST3 reales del sistema** (TDR Nova, Bertom EQCurveAnalyzer2,
  HYDRATE, PEEK, Signalizer, Chorus Pedal): ciclo completo **OK**, buses correctos (TDR Nova:
  estéreo + sidechain, latencia 184 muestras). Los gemelos `bx-console-clone.vst3` /
  `d_smoke.vst3` de winvst-linux **petan en `getFactoryInfo`** → no sirven de validación
  cruzada tal cual (hay que reconstruirlos o hacer `refcomp.vst3` en fm4).
- **Hallazgo que marca fm1**: los controllers devuelven **0 parámetros** hasta que el host
  hace el apretón de manos componente↔controller (`setComponentHandler` + `setQueryInterface`
  cruzado + `IDataExchange`). Referencias del SDK anotadas en `docs/PLAN.md` (fm1).
- **fm1 HECHO — backend VST3 headless** (`src/host/vst3_plugin.{h,cpp}` + `backend_factory.cpp`):
  carga del bundle, apretón de manos componente↔controller, buses, latencia/tail, `activateAt`,
  `process()` con colas de parámetros y stub de GUI para fm3. Con **TDR Nova**: **76 parámetros**
  visibles, buses estéreo + sidechain, latencia 184 y `RESULTADO: OK` en eq/sweep/thd/transfer;
  **`dyn` no es estable en TDR Nova** (crash propio, ver abajo). Regresión CLAP sin cambios (10/10).
- Lo que hacía falta **además** del handshake (medido, no estaba en la memoria):
  `IConnectionPoint::connect()` en ambos sentidos; **`IComponentHandler` + `IComponentHandler2`**
  (`valueChanged` está en la 2 y `performEdit` lleva 2 args en 3.7); **`IEditControllerHostEditing`**
  para los gestos `begin/endEditFromHost` (no son de `IEditController`); cambiar un param por tres
  caminos (gesto + `setParamNormalized` en el controller + punto en `inputParameterChanges`); y
  **no destruir** las colas `IParamValueQueue` — un plugin se guarda el puntero y lo reutiliza.
- Nuevo **`CHIRIMBOLO_MAX_RT=<velocidad>`**: limita el motor a tiempo real (1 = real; por defecto
  seguimos más rápido que real). Hace falta con plugins de hebras internas y para fm8/yabridge.
- **Hallazgo (crash): TDR Nova se cae solo** — SIGSEGV en su hebra interna `NovaFFT` al llegarle
  audio más rápido que real en `dyn` (4/4 sin límite; a ritmo real mejora pero no desaparece), al
  cambiar **Band 1 Ratio** (flaky 40-60 %) y a veces al enumerar parámetros (~[52]). La pila de gdb
  solo tiene frames del `.so` de TDR: carreras internas del plugin, no del Chirimbolo. Consecuencia
  práctica: la batería de regresión usa refcomp/dml1073 para `dyn` y TDR Nova para eq/sweep/thd/transfer.
- Selector de archivos de la GUI: en GTK3 **no se pueden elegir carpetas** con `ACTION_OPEN` (no
  existe `set_select_folder`); mientras tanto un bundle `.vst3` se cargaba eligiendo el `.so` de
  `Contents/x86_64-linux/` (el factory detecta la ruta `.vst3/`; verificado: `lat=184`).
  **Resuelto en fm2** con el botón «Carpeta VST3…» (arriba).
- `docs/PLAN.md` (fm0) guarda la **tabla de trampas del ABI** cazadas al cotejar con las
  cabeceras: `setupProcessing`/`setProcessing` (no `startProcess`), `canProcessSampleSize`
  recibe el **tamaño simbólico**, `ProcessSetup::maxSamplesPerBlock`, `ParameterInfo::units`,
  enumeradores llanos `kAudio/kInput/kOutput/kMain`, `SpeakerArr::kStereo`, categorías
  `"Audio Module Class"`/`"Component Controller Class"`, y el controller se instancia con
  **`IEditController`** (no `IComponent`).

### Docs
- **m9 FORMATOS declarado PRIORIDAD 1** (abierto 02-dic): `docs/PLAN.md` gana una sección
  «Plan vigente — m9 formatos» con los sub-hitos **fm0…fm8**, criterios de aceptación por paso
  y la tabla de **objetos de prueba reales** del equipo (6 VST3 nativos en `~/.vst3`, los
  gemelos `bx-console-clone`/`d_smoke` en CLAP+VST3+LV2, `dml1073.clap`, `tests/refcomp`).
- `docs/ARRANQUE.md` refrescado y verificado: bloque «🔴 Empieza aquí» con la batería de
  regresión (5 modos × 2 plugins), rutas corregidas (`~/mygits/dml-chirimbolo`,
  `chirimbolo-cli`, `dml1073.clap`) y valores de paridad impulso↔barrido medidos hoy
  (+0,22 dB impulso / +0,11 dB barrido, fases coincidentes).
- Corregida la nota VST3 vieja de ARRANQUE, que era **incorrecta** (`ExportPlugin`/
  `IComponentTable`/`createView(kPlatformTypeX11EmbedWindowID)`): lo verificado con `nm -D` es
  **`GetPluginFactory`** en `<Nombre>.vst3/Contents/x86_64-linux/<Nombre>.so`.
- Nuevo `ideas-futuras.md` (escaleta de mejoras; la parte de formatos se promovió a m9 y el
  resto queda como **m11**, secundario).

## v0.2.0 — 2026-12-02

Ataque y release con un criterio serio: **constante de tiempo τ (63,2 %)** por defecto,
selector en la pestaña Dinámica, y un **compresor de referencia con τ conocida** que
valida la medición de punta a punta (y cazó tres fallos del estimador).

### Dinámica — criterio de ataque/release seleccionable
- Nuevo estimador **`tau` (63,2 %)**, ahora **por defecto**: constante de tiempo clásica
  (1 − 1/e) medida como **fracción del camino recorrido** entre el régimen previo y el
  asentado. Ataque y release quedan medidos con el mismo listón.
- El criterio anterior pasa a ser **`+-10% (t90)`** (banda ±10 % **alrededor del valor
  final**): sigue disponible, pero lee ~2,2 τ en el ataque y ~4,5 τ en el release — el
  release salía inflado por definición.
- Ambos criterios: régimen asentado = **media de la cola del tramo** (antes: último sample
  suelto) y **`n/d`** cuando el escalón es < 2 % (bypass / tramo bajo umbral) en vez de un
  0 ms falso.
- Selector en la pestaña Dinámica (`criterio:`) y en headless con `CHIRIMBOLO_DYN_CRIT`.
- Criterios aislados en `src/dsp/dyncrit.{h,cpp}` + batería **`./build/dyncrit-test`**
  (envolventes exponenciales sintéticas con τ conocida: 17 checks, `TODO OK`).
- **Tres fallos del estimador corregidos** (cazados con el plugin de referencia):
  - el punto de partida era el régimen del tramo **anterior**; ahora es la envolvente
    **justo después del borde** (en un compresor la envolvente salta con la senoidal;
    con el valor viejo leía 0 ms).
  - el cambio de tramo se hacía **por bloque** (256 frames = 5,3 ms): la ventana de pico
    que abarcaba el borde guardaba la cresta anterior y contaminaba la lectura (release
    3 ms en vez de 100). Ahora el corte es **a nivel de sample**.
  - sin compresión real (ratio 1:1, bypass, todo bajo umbral) ahora da **`n/d`**: se
    compara la **ganancia** `envOut/envIn` de los dos tramos, que anula el makeup gain.
- Nuevo **compresor de referencia** en `tests/refcomp` (CLAP mínimo, sin GUI, τ en el knob):
  `./tests/refcomp/build.sh`. Validación end-to-end: τA 1/5/20/50/200 ms → leídos
  **2/6/21/51/198**; τR 10/100/300/800 → **13/103/303/793**; ratio 1:1 → n/d.
- Arreglo de UI: con el combo nuevo la fila de parámetros de Dinámica **se salía de la
  ventana maximizada** (el último «dur s» quedaba cortado) → etiquetas cortas.
- Documentado que lo que se mide es la τ de la **trayectoria de la envolvente de salida**:
  cambia con el dominio del polo (lineal vs dB: 21/103 vs 16/130 en el mismo plugin) y con
  la topología — **no** es el valor del knob del fabricante (Rane: «no industry standard»).
- Documentados los métodos aparcados (ANSI S3.22 en dB, ajuste exponencial, tasa dB/s,
  release vs gain reduction, modulación/MTF, black-box) con sus fuentes reales
  (JAES 2012, Floru 1999, Rane 155, MATLAB/Shanon, KVR, ANSI S3.22 + GRAS TN133,
  Moore 2013 y AES 140, Metzler, manual DDMF v2.6): `docs/METODOLOGIA.md` y `docs/PLAN.md`.

## v0.1.0 — 2026-12-01

Primera release. Preview: proyecto en desarrollo, publicado tal cual.

### Host de plugins
- **CLAP 1.2** completo: dlopen → factory → activate/process, params entrantes/salientes,
  state, y **GUI x11 incrustada** (`set_parent` por XID bajo XWayland, probado con
  reparent como REAPER).
- **VST2** experimental: ABI propio sin SDK, `processReplacing`, params, chunks y
  `effEditOpen(XID)` con secuestro de ventana SWELL. (Los Rea* de Cockos piden el entorno
  SWELL/LICE de REAPER y no son cargables fuera de REAPER.)
- Factoría `PluginBackend` por extensión (`.clap`, `.dll/.so` VST2); VST3 y LV2 planificados.
- **Carga en caliente**: arranca sin plugin; cargar/expulsar/recargar sin reiniciar.

### Motor de medición (offline, más rápido que real, en hilo)
- **EQ por impulso**: FFT 8 k–64 k, módulo + fase.
- **EQ por barrido coherente punto a punto**: frecuencia ajustada a bin exacto (sin ventana
  ni fugas); curva **persistente** — no se borra entre pasadas, se redibuja sobre sí misma.
- **THD/THD+N** con senoidal coherente: armónicos H2–H6 marcados sobre espectro, aviso de
  armónicos alias (plegados), definiciones al estilo Plugin Doctor.
- **Dinámica (envolventes)**: señal configurable — **silencio inicial + débil + fuerte +
  débil** (def. 1 s + 1 s @ −20 dB + 1 s @ 0 dB + 4 s @ −20 dB) — envolventes pico de
  entrada/salida a 1 kHz, marcas de cambio y estimación de ataque/release.
- **Curva de transferencia (entrada→salida)**: barrido de NIVEL de una senoidal (def. 1 kHz,
  −100→0 dB en pasos de 1 dB, ms/punto editable con 60 % de asentamiento); rampa que sube
  (azul) y que baja (rojo) para revelar histéresis (puertas/expansores); gráfico
  **cuadrado** con rejilla de cuadros (mismo paso dB en ambos ejes) y diagonal 1:1;
  persistente, se redibuja punto a punto sin borrarse.
- **LR y M/S real** en todas las medidas; **hot-swap de sample rate** (44,1–192 k) con
  re-activación del plugin dentro del hilo del motor.

### UI (GTK3, backend X11/XWayland)
- Ventana de análisis maximizada + ventana separada para la GUI del plugin (cerrable sin
  salir; reencajada justa y colocada a la derecha).
- Pestañas EQ / Dinámica / THD / Transferencia con fila de parámetros por modo.
- **Zoom en todas las pestañas**: ctrl+rueda centrado en el cursor, zoom a rectángulo
  (arrastrar abajo-derecha), restablecer (arrastrar arriba-izquierda); ejes log-Hz/dB en
  EQ/THD, lineales tiempo/amplitud en Dinámica (con autoajuste de duración mientras no se
  hace zoom) y lineales dB/dB en el cuadrado de Transferencia.
- Toggle de fase (grados), combos de FFT y calidad de barrido, botones de modo tipo radio,
  `store`/`clear` (curva guardada en gris discontinuo).

### CLI de verificación
- `chirimbolo-cli`: cordura de carga, tabla de parámetros, rms/pico de señal de prueba y
  medidas headless por variable de entorno (`CHIRIMBOLO_MEASURE=eq|sweep|thd|dyn|transfer`).

### Documentación
- `README.md`, `docs/METODOLOGIA.md` (qué se mide y cómo), `docs/DECISIONES.md`,
  `docs/PLAN.md` (hitos m1–m8.10) y `docs/ARRANQUE.md` (reanudar el desarrollo).

### Licencia
- GPL-3.0-or-later. Proyecto independiente, no afiliado a DDMF; reimplementación desde
  cero de la metodología de Plugin Doctor (sin código ni datos de DDMF).
