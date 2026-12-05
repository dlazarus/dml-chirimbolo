# Chirimbolo — PLAN vigente (fuente de verdad al reanudar)

> Al reanudar el proyecto: leer ESTE fichero y `ARRANQUE.md`. El tracker
> interno de plan-mode se reconstruye del historial y se pudre: no seguirlo.

> ## 🔴 PRIORIDAD 1 (abierta 02-dic-2026, tras v0.2.0): **m9 FORMATOS**
> Empezar la sesión nueva por aquí: **VST3 headless → VST3 GUI → DSP de referencia
> multi-formato (+ paridad) → VST2 de referencia → LV2**. Todo el detalle, con criterios
> de aceptación y la lista de objetos de prueba reales del sistema, está en
> **«Plan vigente — m9 formatos»** más abajo. No tocar el motor DSP mientras esto esté abierto.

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
- Plugin CLAP de prueba actual: `~/mygits/dml-1073/build/dml1073.clap` (el viejo
  `~/Apolo/plugin/neve1073-clap` quedó obsoleto al publicar los repos `dml-*`).
  Patron de dinámica con τ conocida: `tests/refcomp` (en esta repo).
- Sistema ya tiene (verificado 02-dic con `pacman -Q` y `pkg-config`): gtk3, cairo,
  fftw3f, X11, gcc/cmake, **lv2 1.18.10** (cabeceras en `/usr/include/lv2`),
  **lilv 0.28.0** (`pkg-config --libs lilv-0` → `-llilv-0`), serd/sord, wine-staging 11.21.
  CLAP headers 1.2.9 en `third_party/clap-include` (build.sh los clona si faltan).
  **No hay** `vst3sdk` en el sistema ni en `~` (hay que vendorizarlo, ver fm0).
  Sin instalar: no hace falta `sudo` para nada de fm0–fm6 (salvo `suil` si algún día
  se hace la GUI LV2 por esa vía).

## Plan vigente — m9 formatos (🔴 PRIORIDAD 1, abierta 02-dic)

> **Estado (06-dic): m9 CERRADO con v0.3.0.** fm0…fm7 HECHOS (fm8 yabridge aplazado por el
> usuario; «plugin real de terceros» VST2/LV2 pendiente de `sudo`).
> **`./tests/format_parity.sh` → `PARIDAD OK 64/64`** (verdad de campo de m9): el mismo DSP
> (`tests/refdsp/refcomp_dsp.h`) envuelto en **CLAP + VST3 + VST2 + LV2** da las mismas lecturas.
> **Siguiente**: **CIERRE de m9** (README + CHANGELOG v0.3.0 + tag; decisiones del usuario).
> **fm8 APLAZADO** (Wine de este equipo incompatible con yabridge; decisión 06-dic). GUIs
> cerradas con sonda Y con foto visual (06-dic tarde): `vst2-gui-probe` 14/14 + editor VST2
> incrustado y arrastre que hunde la curva (Threshold −77,4 dB → −20 dB); `lv2-gui-probe` 12/12
> + UI LV2 incrustada, arrastre igual y expulsar con UI abierta no tumba.
> Suelto: **no hay sujeto real** (de terceros) ni para VST2 ni para LV2 en este equipo; probar
> uno real pide `sudo` (`calf`, `artyfx`…) y hay que preguntarle al usuario. Comprobaciones de arranque y los hallazgos de crash (TDR Nova + el `dlclose`
> y el `dlerror` nuestros): `docs/ARRANQUE.md`. Los 5 modos con CLAP siguen 10/10 (`dml1073` +
> `refcomp`); TDR Nova da eq/sweep/transfer OK y `thd` es flaky; la GUI VST3 ya funciona (fm3).

Objetivo: que **cualquier formato** entre por `PluginBackend` y dé **los mismos números**
que el CLAP. La interfaz ya está hecha (`src/host/plugin_backend.h`) y el motor de medición
solo la ve a ella: **no hay que tocar DSP nuevo**, solo backends.

### fm0 — Cabeceras y decisiones (medio día) — ✅ HECHO 02-dic

**Qué se hizo y qué se aprendió (sonda `tests/vst3_smoke.cpp`, target `vst3-smoke`):**

- `build.sh` vendoriza **solo cabeceras** del SDK (tag fijado `v3.7.14_build_55`) en
  `third_party/vst3-include`: **85 cabeceras, 904 KB**, sin compilar el SDK. Verificado con
  `rm -rf build third_party/vst3-include && ./build.sh` → los 4 targets salen.
- **vst3sdk es un superproyecto con SUBMODULOS** (`base`, `pluginterfaces`, `public.sdk`,
  `vstgui4`): un `git clone` normal **no baja ni un .h**. Hay que
  `--recurse-submodules` + sparse-checkout (así está en build.sh).
- Para ENLACAR hacen falta 4 .cpp diminutos (definen los FUID/iids) + `funknown.cpp`
  (FUID/FUnknownPrivate): `pluginterfaces/base/{funknown,coreiids}.cpp`,
  `base/source/baseiids.cpp`, `public.sdk/source/common/commoniids.cpp`,
  `public.sdk/source/vst/vstinitiids.cpp`. Sin eso, link roto.
- **Licencia (leída en LICENSE.txt):** «licensed under the terms of the Steinberg VST3
  License, **or alternatively** under the terms of the General Public License (GPL)
  Version 3», a elegir por proyecto. Somos `GPL-3.0-or-later` → vamos por GPL3, compatible.
- **La sonda recorre el ciclo de vida real** (secuencia copiada del host de referencia del
  SDK: `public.sdk/source/vst/hosting/plugprovider.cpp::setupPlugin` y
  `samples/vst-hosting/editorhost`): `GetPluginFactory` → `createInstance(IComponent)` →
  `IPluginBase::initialize(IHostApplication)` → controller → buses → `setupProcessing` →
  `process()` de un bloque de silencio → `getLatencySamples/getTailSamples`.
- **Resultado en los 6 VST3 reales del sistema: ciclo completo OK** (componente, controller,
  buses, `process(256 silencios)` OK). Ej.: TDR Nova → 2 buses de entrada (estéreo +
  sidechain), latencia 184 muestras, tail 184.

**Cosas que escribí de memoria y RESULTAN FALSAS (verificado contra cabeceras 3.7.14):**

| Suposición | Real (3.7.14) |
|---|---|
| `setupProcess()` / `startProcess()` / `stopProcess()` | `setupProcessing(ProcessSetup&)` + `setProcessing(bool)`; start/stop **no existen** |
| `canProcessSampleSize(256)` | recibe el **tamaño simbólico** (`kSample32`), no el tamaño de bloque — con 256 da `false` |
| `ProcessSetup::maxSamples` | `maxSamplesPerBlock` |
| `ParameterInfo::unitImage` | `units` (y `shortTitle`) |
| `MediaTypes::kAudio`, `BusTypes::kInput` | enumeradores **llanos**: `kAudio`, `kInput`, `kOutput`, `kMain` |
| `kSpeakerArrLR` | `SpeakerArr::kStereo` / `SpeakerArr::kMono` (namespace `SpeakerArr`) |
| categorías `"Component"` / `"Controller"` | `kVstAudioEffectClass` = **"Audio Module Class"**, `kVstComponentControllerClass` = **"Component Controller Class"** |
| controller creado con `IComponent` | el SDK lo crea con **`IEditController`** (`plugprovider.cpp`); con `IComponent` falla |
| `IHostApplication::getVersion` | en este SDK es `getName` + **`createInstance`** (no getVersion) |
| `ProcessData::inputs = float**` | `AudioBusBuffers*` (un bus estéreo = 1 bus con `numChannels=2`) |

**Hallazgo que mandó el fm1 (ya resuelto):** el controller devuelve **`params: 0`** en los 6
plugins hasta que el host hace el **apretón de manos componente↔controller** (poner `IComponentHandler` con
`controller->setComponentHandler()`, `component->setQueryInterface(controller)` /
`controller->setQueryInterface(component)` y conectar `IDataExchange`). Referencias del SDK
para hacerlo: `public.sdk/source/vst/hosting/{connectionproxy,hostdataexchangehandler,hostclasses,parameterchanges,processdata}.cpp`.
**Así está hecho en fm1** (`connectComponentAndController()` en `src/host/vst3_plugin.cpp`);
sin eso `--param` no ve nada porque no hay parámetros que listar.

**Ojo con los gemelos de winvst-linux:** `bx-console-clone.vst3` y `d_smoke.vst3` **petan
(SIGSEGV) en `getFactoryInfo`** cargados con estas cabeceras (construidos con SDK 3.7).
La validación cruzada CLAP↔VST3 por tanto **no puede usarlos tal cual**: hay que reconstruirlos
o, mejor, hacer `refcomp.vst3` propio en **fm4**. Anotado en la tabla de abajo.

### fm0 · pasos originales (histórico)
- Vendorizar **solo cabeceras** VST3 en `third_party/vst3-include` (como `clap-include`:
  `build.sh` las clona si faltan, versión fijada en el doc). Ruta recomendada: **host escrito
  a mano estilo `vst2_abi.h`**, sin compilar el SDK (build sigue siendo de segundos).
  Plan B documentado: SDK completo con `add_subdirectory` si la GUI/`IDataExchange` se atasca.
- **LV2**: enlazar **lilv** (ya instalado) para bundles con manifest, y además ruta directa
  `dlopen` + `lv2_descriptor(0)` para bundles SIN manifest — **verificado el 02-dic**: los
  clones `bx-console-clone.lv2` y `d_smoke.lv2` **no traen `manifest.ttl`**, así que lilv no
  los ve; en cambio exportan `lv2_generate_ttl` (se puede generar el data-TTL en vuelo).
- Aceptación: `./build.sh` sigue limpio en un clone recién hecho, sin red más que el clone de
  las cabeceras.

### fm1 — VST3 headless (audio + params) — **HECHO (27-dic)**

> **Qué se hizo**: `src/host/vst3_plugin.{h,cpp}` implementa `PluginBackend` (carga del
> bundle, handshake, buses, latencia/tail, `activateAt`, `process`, params) y se conecta en
> `backend_factory.cpp` por extensión. Verificado con TDR Nova: **76 params**, buses Stereo +
> SideChain, latencia 184 y **los 5 modos dan `RESULTADO: OK`**.
>
> **Lo que el smoke no preveía y resultó imprescindible** (nada de esto estaba en la memoria):
> - el apretón de manos es `IConnectionPoint::connect()` en **ambos sentidos**, más el
>   `setQueryInterface` cruzado (el `IComponent` del controller es el processor y viceversa),
>   y `IDataExchange` con `MsgConnect` en ambas direcciones — sin eso: **0 params**;
> - hay que dar **`IComponentHandler` + `IComponentHandler2`** al controller (`valueChanged`
>   está en la 2; `performEdit` en 3.7 lleva **2** args, no 3);
> - `beginEditFromHost`/`endEditFromHost` **no** son de `IEditController`: son de
>   **`IEditControllerHostEditing`**, interfaz aparte que hay que queryear;
> - un cambio de param va por **tres caminos**: gesto de edición + `setParamNormalized` en el
>   controller (de ahí al processor por data-exchange) + punto en `inputParameterChanges`;
> - `clear()` de las colas de parámetros **solo vacía puntos, nunca destruye el objeto**: un
>   plugin puede guardarse el `IParamValueQueue*` que le devolvimos y reutilizarlo después.
>
> **Hallazgo (crash) — TDR Nova al cambiar parámetros**: cambiar **Band 1 Ratio** da
> **SIGSEGV flaky (~40-60 %)** en la hebra interna del propio plugin (`NovaFFT`): la pila de
> gdb solo tiene frames del `.so` de TDR (ninguno nuestro) y pasa **igual a ritmo real**
> (`CHIRIMBOLO_MAX_RT=1`: 2/6) que sin límite (4/6). Con el valor por defecto de ese param no
> peta nunca (3/3). Es una **carrera interna de TDR Nova**, no del Chirimbolo. Para pruebas de
> params usar Bertom / Signalizer / HYDRATE.
>
> **Extra que deja fm1**: `CHIRIMBOLO_MAX_RT=<velocidad>` limita el ritmo del motor (1 =
> tiempo real; por defecto seguimos más rápido que real). No arregla el crash de TDR, pero es
> lo que necesitará **fm8/yabridge** y sirve para comparar contra un host real.
Ruta de carga verificada con `nm -D` sobre plugins reales: los `.so` exportan
`GetPluginFactory` (nada de `bundleEntry`, eso es macOS), y en este sistema los bundles
usan **`<Nombre>.vst3/Contents/x86_64-linux/<Nombre>.so`** (no el viejo `x86_64/`; aceptar
ambas y también `.so` suelto).
Pasos: `src/host/vst3_abi.h` (FUnknown/FID, IPluginFactory/2/3, IComponent, IAudioProcessor,
IController, IParameterChanges/IParamValueQueue, IHostApplication, IComponentHandler,
ProcessSetup/ProcessData) **cotejado campo a campo con las cabeceras vendorizadas** →
`src/host/vst3_plugin.{h,cpp}`: factory → clase de audio → `createInstance(IComponent)` →
`initialize(ctx)` con **`IHostApplication` propio** (algunos plugins bifurcan por nombre de
host) → controller con `IComponentHandler` stub → params desde `IController::getParameterInfo`
con **tabla índice↔`Vst::ParamID`** (los ids VST3 son uint32 arbitrarios; la interfaz trabaja
por índice) → buses `setBusArrangements(kMainStereo)` → `activate(true)`/`setupProcess` /
`startProcess`/`setActive(true)` → `process()` con **`inputParameterChanges` implementado por
nosotros** (~60 líneas) para volcar `queueParam()` antes de cada bloque y drenar
`outputParameterChanges` → `drainPluginEvents()` → `latency()` con `getLatencySamples()`.
Añadir flag `CHIRIMBOLO_VST3_OFFLINE=1` (probar `ProcessSetup::kOffline|kNoQueuing`, que es
nuestro modo natural, y comparar curvas con/sin).
**Aceptación**: los 5 modos headless dan `RESULTADO: OK` sobre los sujetos de abajo y las
curvas EQ/THD/Transferencia del clon **coinciden con su gemelo CLAP en ±0,2 dB**.
**Resultado medido (27-dic)**: TDR Nova — **eq/sweep/thd/transfer estables y OK**; **`dyn` NO es
estable** en este plugin (SIGSEGV propio, incluso con `CHIRIMBOLO_MAX_RT=1`: 2/2 OK en una serie
y 1/2 crash en el clon limpio — el ritmo real *reduce* pero no elimina). 76 params visibles y
`--param` funciona (con la salvedad del Ratio). **fm1 se cierra con 4/5 modos en TDR Nova**: el
quinto modo se valida en los otros sujetos (refcomp/dml1073 sí dan dyn OK en VST3? aún no probado
=> tarea de fm2). La paridad con el gemelo CLAP aún no: eso es fm4.

### fm2 — Conectar en la app — **HECHO (05-dic)**

> Hecho y **verificado en la GUI** (no solo compilado): chip, dos modos del navegador, errores
> en rojo y `--param` por índice con el id real.
>
> - **Navegador con dos modos**. GTK3 **no puede** mezclar archivos y carpetas en un mismo
>   chooser: `ACTION_OPEN` solo deja archivos y `ACTION_SELECT_FOLDER` solo carpetas (por eso
>   no existe `gtk_file_chooser_set_select_folder`). Solución: botón **«Carpeta VST3…»** que abre
>   un segundo chooser de carpetas arrancando en `~/.vst3`, y `loadPlugin(carpeta)` → el factory
>   ve `.vst3` → `Vst3Plugin::load` → `resolveBinary()` encuentra el `.so` interno. El modo
>   archivo (`Cargar`) queda para `.clap`/`.so` (y ya **no** hay filtro `*.vst3`: un patrón de
>   GtkFileFilter no casa con una carpeta, así que era una trampa visual).
> - **Chip del backend** en el cabecero (`S.backendChip`, CSS propio aplicado con
>   `applyCss()` tras `gtk_init`): `CLAP`/`VST2`/`VST3` en azul, **«sin backend»** en rojo. La
>   barra de estado ahora lleva el backend y la latencia: `TDR Nova [VST3] · 2 in / 1 out ·
>   lat 184 · 76 params`.
> - **Errores de carga en la GUI**: `setStatusErr()` pinta la barra en rojo y repite por stderr
>   (antes los fallos de backends solo se veían por consola). Incluye el caso «modo carpeta
>   pero la carpeta no es un bundle»: `«/home/dani» no es un bundle .vst3…`.
> - **`--param` por ÍNDICE + columna «id nativo»** en la tabla del CLI. Añadido a la interfaz:
>   `PluginBackend::nativeParamId(index)` y `paramsIdIsNative()`. CLAP expone ya su `clap_id`
>   (`paramsIdIsNative()=true`); VST3 devuelve el `ParamID` en hex (`0x0030`…`0x70727374` el de
>   Program en TDR Nova) y VST2 habla por índice. Ojo: en CLAP el `ParamInfo.id` **es** el
>   clap_id, no la posición — de ahí el flag, para no imprimir un mapeo falso.
>
> **CRASH NUESTRO cazado en fm2 — `dlclose()` al expulsar.** Al pulsar «expulsar» con un VST3
> (TDR Nova) y la medición en marcha, la GUI petaba con SIGSEGV en una dirección **ya
> desmapeada** (`#0 0x…bfcfe in ?? ()`, `si_code: SEGV_MAPERR`, ni un frame nuestro ni del
> plugin en la pila — y el `.so` de TDR no aparecía en `info sharedlibrary` del core): el
> `unload()` hacía `dlclose()` y la hebra propia del plugin (`NovaFFT`) siguió corriendo sobre
> código que ya no estaba. **Ningún backend hace `dlclose` ahora**: los tres (CLAP, VST2, VST3)
> llaman a `keepLibraryLoaded()` (`backend_factory.cpp`), que guarda el handle y deja el mapa
> vivo hasta que muera el proceso — igual que los host reales (REAPER, Bitwig, yabridge). Coste:
> unos MB por plugin distinto. Verificado con 5 ciclos carga→`process()`→descarga de TDR Nova
> (`rc=0`) y «expulsar» con marcha ON en la GUI.
>
> **Y otro bug nuestro cazado al probar los errores**: los tres backends construían el mensaje
> con `dlerror() ? dlerror() : "?"` — pero `dlerror()` **consume** el error, la segunda llamada
> devuelve `null` y `std::string + nullptr` petaba en libc. O sea: una ruta que no era un plugin
> (p. ej. `~/.vst3/NOEXISTE.vst3`) **tumbaba la app** en vez de avisar. Los tres capturan ahora el
> mensaje en una variable (`const char *e = dlerror();`) y lo usan una vez.
>
> **Aparte (no es nuestro)**: `thd` con TDR Nova es flaky (1/4 SIGSEGV interno a mitad del
> barrido). `vst3-smoke` sigue dando `RESULTADO: OK` en los **6** VST3 del sistema → son los
> candidatos de fm3 (Bertom = GUI pesada; Chorus Pedal = la «prueba fallida» a diagnosticar).

**Lo que pedía fm2** (cumplido): `backend_factory.cpp` (`.vst3` como **directorio** y su `.so`
interno), selector de ficheros GTK capaz de elegir directorios, chip `backendName()`
(CLAP/VST2/VST3/LV2) en el cabecero y **errores de carga en la GUI** (hoy solo salen por
consola). El `--param` del CLI pasa a ser por **índice**, imprimiendo el mapeo al id real del
plugin.

### fm3 — VST3 GUI (X11) — **HECHO (05-dic)**

> **Aceptación cumplida, vista en pantalla**: editor de un VST3 real dentro de nuestra ventana
> (TDR Nova 830×598 y EQ Curve Analyzer 2 688×344, chip `VST3`), y **arrastrar el knob GAIN de
> TDR Nova (0,0 → 2,3 dB) mueve la curva medida en vivo**. Expulsar con la GUI VST3 incrustada no
> tumba la app (el `guiDestroy()` despega la vista antes de desactivar/destruir nada).
>
> Secuencia real (cotejada con `pluginterfaces/gui/iplugview.h`, **no** de memoria):
> `controller_->createView(Vst::ViewType::kEditor)` → `isPlatformTypeSupported(
> kPlatformTypeX11EmbedWindowID)` → `setFrame(HostPlugFrame)` → `getSize(ViewRect&)` →
> `attached((void*)xid, kPlatformTypeX11EmbedWindowID)` → `removed()` + `release()`.
>
> **Lo que estaba mal escrito arriba y es falso en el SDK 3.7**:
> - `attached()` **no** lleva factor de escala: es `attached(void* parent, FIDString type)`.
> - No se llama a `createInstance(FID_IPlugView)`: la vista la da **`IEditController::createView(
>   "editor")`** (`Vst::ViewType::kEditor`), y devuelve el `IPlugView` ya creado (lo poseemos).
> - **`plugViewClosed()` / `garbageReceived()` no existen en 3.7**: el host simplemente llama a
>   `removed()`.
> - `IPlugView` **no tiene show/hide**: la vista se mapea al `attached()`; nuestras `guiShow/guiHide`
>   solo informan (la UI oculta su ventana GTK, que se lleva la incrustada dentro).
> - `IPlugView` e `IPlugFrame` viven en `namespace Steinberg`, **no** en `Steinberg::Vst`.
> - `resizeView` llega **desde la hebra del plugin**: `HostPlugFrame` no toca GTK, solo apunta el
>   número (`noteViewSize`) y `tickPoll()` reencaja la ventana. Además `GDK_HINT_MIN_SIZE` en la
>   ventana del plugin: por debajo del tamaño de la GUI el hijo X foráneo se recorta sin scroll.
>
> **Sondeo de los 6 VST3 del sistema** (crear la vista sin adjuntar): todos ofrecen vista X11 y
> reportan tamaño — TDR Nova 830×598, Bertom 688×344, Signalizer 1114×573, PEEK 1720×880,
> HYDRATE 1409×980, Chorus Pedal 320×120. La sonda cabe en 76 líneas si hace falta como test.
>
> **Pendiente de fm3 (no bloquea fm4)**: `Chorus Pedal` (la «prueba fallida» del inventario) aún no
> se ha diagnosticado con la GUI ya funcional, y `drainPluginEvents()` no se consume en la UI (no
> hay lista de parámetros que refrescar; los knobs del plugin ya afectan al DSP por su cuenta).

**Lo que pedía fm3**: vista creada desde el **controller**, con `getSize/attached/removed`,
reutilizando el reparenteo y el `requestedSize` ya resueltos para VST2. **Aceptación**: editor de
un VST3 real dentro de la ventana, redimensiona, y mover un knob cambia la curva medida en vivo.

### fm4 — DSP de referencia multi-formato + paridad — ✅ 05-dic-2026 (CLAP+VST3+VST2)
**Verde: `./tests/format_parity.sh` → `PARIDAD OK 48/48`** (3 formatos × 8 pasadas; LV2 sale
SKIP por pendiente de fm6). Estructura: un solo cuerpo de audio, cuatro envoltorios —
`tests/refdsp/refcomp_dsp.h` (header-only, sacado de `tests/refcomp/refcomp.cpp`, que se queda
solo con la capa CLAP) + `refcomp_vst3.cpp` + `refcomp_vst2.cpp`, con `tests/refdsp/build.sh`.

Tabla medida (misma cifra en los tres formatos):

| lectura | CLAP | VST3 | VST2 |
|---|---|---|---|
| τ ataque / release (knob 20/100) | 21 / 103 ms | 21 / 103 | 21 / 103 |
| τ criterio ±10 % (band10) | 55 / 177 ms | 55 / 177 | 55 / 177 |
| τ con knobs 40/200 (el knob viaja) | 41 / 203 ms | 41 / 203 | 41 / 203 |
| release con makeup −6 dB | 103 ms | 103 | 103 |
| Transferencia a 0 dBFS (GR) | −7,26 dB | −7,26 | −7,26 |
| Barrido a 1 kHz | −7,34 dB | −7,34 | −7,34 |
| THD a 0 dBFS | −90,2 dB | −90,2 | −90,2 |
| EQ a 1 kHz | −0,03 dB | −0,03 | −0,03 |

Pagado en el refactor: una **local `gLin` que ocultaba el miembro** hacía arrancar el polo
desde basura → ataque~2 ms / release~5 ms y −33 dB en vez de 21/103 y −7,3 dB. Añadido
`-Wall -Wuninitialized` a `tests/refcomp/build.sh` y `tests/refdsp/build.sh` para que no
vuelva a pasar en silencio. En el envoltorio VST3: `PClassInfo/2/W` con ctor → memset avisa
(`-Wclass-memaccess`) y `BusInfo` en 3.7 no tiene `kSupportsSpeakerArrangement`; en 3.7 no
existe `kInvalidClass` (es `kInvalidArgument`).

La fila LV2 se añadió el mismo día en fm6: la tabla ya tiene **cuatro formatos y 64 checks**
(`PARIDAD OK 64/64`).

<details><summary>Enunciado original</summary>

Extraer el DSP de `tests/refcomp` a `tests/refdsp/refcomp_dsp.h` (header-only) y envolverlo en
`refcomp.clap` (ya existe) + **`refcomp.vst3`** + **`refcomp.lv2`** + **`refcomp.vst.so`**.
La parte fina es escribir un `GetPluginFactory` mínimo propio.
**`tests/format_parity.sh` + `tests/golden.json`**: mismas lecturas esperadas en todos los
formatos (τ leída 21/103 ms ±2 con knobs 20/100; band10 55/177 ±10; GR 7,32 dB a 0 dBFS;
EQ plana ±0,2 dB). Salida `PARIDAD OK n/total`, estilo `harness/level_parity.sh`.
**Este script pasa a ser la verdad de campo de m9.**

</details>

### fm5 — Cerrar el backend VST2 — ✅ 06-dic-2026 (audio en paridad + editor X11 con sonda)
**Cerrado**: el backend VST2 ya no es código virgen — `tests/refdsp/refcomp_vst2.cpp` da su
fila en la tabla de paridad (16/16 checks verdes), con knobs normalizados, nombres/etiquetas
por dispatcher y `opGetParamDisplay` en unidades naturales. Pagado: el alias `main` no se
puede escribir en C++ → `asm(".globl main\n.set main, VSTPluginMain")` (verificado con `nm -D`).

**Hecho 06-dic (GUI)**: el sujeto tiene editor X11 propio (barras por knob; ventana HIJA del
XID del host; pide tamaño con `audioMasterSizeWindow`; arrastrar → `audioMasterAutomate` con el
valor en `opt` + `beginEdit/endEdit`). La sonda `tests/vst2_gui_probe.cpp`
(`./build/vst2-gui-probe`) lo verifica **sin nada en pantalla**: 14/14 → `VST2 GUI SONDA OK`.
Pagado: el host leía el automate en `value` (siempre 0 según el SDK 2.4; el valor viaja en
`opt`); ahora tickPoll llama a `guiIdle()`/`effEditIdle` cada 33 ms; y `requestedSize()` estaba
declarada y muerta — definida ya. **Pendiente**: un VST2 real de terceros. En este equipo no hay ningún `.vst.so` (Cockos/REAPER y Bitwig Studio 5 traen VST2
propios, pero no son hospedables fuera de su DAW). Opciones: compilar un VST2 de terceros
(p. ej. un effects/ de la SDK de Steinberg) o tirar de un instalador de plugin Windows con
yabridge (fm8). Mientras no haya GUI VST2, el reparenteo VST2 queda probado solo por herencia
de CLAP/VST3.

<details><summary>Enunciado original</summary>

Hoy el backend VST2 **no tiene ni un sujeto de pruebas** (verificado: no hay ningún `.vst.so`
de terceros; los Rea* de Cockos no son hospedables). `tests/refvst2/`: AEffect con nuestro
propio `vst2_abi.h`, params, `audioMasterSizeWindow` y editor X11 para probar el reparenteo,
sobre `refdsp`. Aceptación: entra en la tabla de paridad y la GUI se reparentea.

</details>

### fm6 — LV2 con lilv — **HECHO (05-dic)**, menos el «LV2 real de terceros»
**Verde: `./tests/format_parity.sh` → `PARIDAD OK 64/64` con los CUATRO formatos** (la fila LV2
entra con las mismas cifras: τ 21/103, band10 55/177, τ 41/203 con knobs 40/200, GR −7,26 dB,
barrido −7,34 dB, THD −90,2 dB, EQ −0,03 dB). **Verificado también en la GUI** (05-dic,
captura): chip `LV2`, barra `DML refcomp [LV2] · 2 in / 2 out · lat 0 · 6 params`, curva de
impulso plana a 0 dB con la marcha corrida y **expulsar con el LV2 cargado no tumba la app**.

Hecho: `src/host/lv2_plugin.{h,cpp}` (backend sobre lilv), `tests/refdsp/refcomp_lv2.cpp`,
`tests/refdsp/manifest.ttl` y la sonda `tests/refdsp/lv2_smoke.cpp` (`LV2 SONDA OK`). CMake:
`pkg_check_modules(LILV lilv-0)` → `CHIRIMBOLO_HAVE_LV2` (sin lilv el backend se apaga, como el
VST3 sin SDK). El navegador de la app acepta ahora carpetas `.lv2` (botón «Carpeta VST3/LV2…»).

Lo que LV2 hace de otra manera (pagado y anotado, no adivinado):
 - **El manifest ES el discovery**: no hay factory que enumerar. Bundle = carpeta `*.lv2` con
   `manifest.ttl` + `.so`, y la URI del bundle tiene que **terminar en `/`** o lilv no lo ve.
 - **Los knobs son PUERTOS** (`ControlPort`) y el número que viaja es **desnudo, en las unidades
   del manifest** (ms/dB/ratio): el tercer idioma junto al normalizado 0..1 de VST2/VST3 y al
   `clap_id` de CLAP. Los min/max/default salen del manifest
   (`lilv_plugin_get_port_ranges_float`, de golpe). El **id nativo** que imprime la tabla es el
   `lv2:symbol` (`threshold`, `attack`…).
 - `run()` procesa **siempre desde la cabecera** de los buffers conectados: no hay «sigue donde
   quedaste». Conexión estable + copiar los bloques (como en VST2). **Error pagado**: pasar el
   bloque entero cuando el stream no es múltiple del bloque escribe fuera del buffer y corrompe
   el heap (SIGSEGV dentro del `run()` del plugin, «free(): invalid size»).
 - El **sample rate se fija en `instantiate()`**: cambiarlo obliga a reinstanciar (no existe el
   `activate(sr)` de otros formatos).
 - Hay **puertos de control de SALIDA** (medidores): añadido un `gain_db` al sujeto; no se
   exponen como params.
 - lilv 0.28 **no** tiene `lilv_plugins_get_by_index`: se recorre con
   `lilv_plugins_begin/next/get/is_end`.
 - **El `LilvWorld` se FUGA a propósito** (`keepLibraryLoaded((void*)world)`):
   `lilv_world_free()` hace `dlclose` de las librerías que abrió, que es justo el crash que ya
   pagamos en fm2 al expulsar TDR Nova. Verificado: expulsar el LV2 no peta.
 - **Trampa de la paridad**: el motor llama a `reset()` en medio de la medida; si `reset()`
   devuelve los knobs al default (como sugiere el `activate()` de LV2), el knob que el host
   acaba de encolar **se borra** y la medida sale con los defaults → el check `dyn40` leía
   21/103 en vez de 41/203. `reset()` = estado interno, NUNCA parámetros.

**Lo que NO se pudo cumplir**: «un LV2 real del sistema medido de punta a punta». No hay ni un
plugin LV2 de terceros en este equipo (verificado: `/usr/lib/lv2` tiene 25 bundles y **ningún
`.so`** — son los bundles de la especificación: atom, core, ui, units…; `~/.lv2` no existe).
Candidatos en `extra/` (verificado con `pacman -Ss`): `calf`, `artyfx`, `amsynth-lv2`,
`blop.lv2`, `bslizr`… Instalarlos pide `sudo` → **hay que pedirlo al usuario** (regla de no
instalar sin consentimiento). `calf` es el que más variedad da (compresores/ecualizadores, con
átomos); `artyfx` es el más ligero.

Queda pendiente del formato: **UI LV2** (`lv2ui_descriptor`, fm7) y la interfaz **State**
(`saveState/loadState` devuelven false).

<details><summary>Enunciado original</summary>

`src/host/lv2_plugin.{h,cpp}`: bundle → instancia; puertos (audio/control, min/max/default,
log/entero) → `ParamInfo` normalizado; `connect_port` de todos; `lv2_run`;
`lv2_activate/deactivate/cleanup`; sample rate y block length por `LV2_Options_Interface`;
latencia desde `lv2:latency`. **Escribir el `manifest.ttl` de `refcomp.lv2`** (sin manifest,
lilv no lo carga — ver fm0).
**Aceptación**: `refcomp.lv2` en la tabla de paridad (necesita un manifest propio, ver fm0)
y un LV2 real del sistema medido de punta a punta.

</details>

### fm7 — LV2 GUI — ✅ 06-dic-2026 (sonda `LV2 UI SONDA OK` 12/12)
Hecho: UI X11 del sujeto (`lv2ui_descriptor`, tipo `ui:X11UI`) en `.so` APARTE dentro del
bundle (`ui:binary`), descubierta por lilv (`lilv_plugin_get_uis` + `lilv_ui_is_supported`),
incrustada como hija del XID del host y bombeada a ≥30 Hz desde tickPoll (`LV2UI_Idle_Interface`).
Knob→plugin: `write_function` con float **desnudo** (unidades del manifest; clamp por rangos).
Plugin→UI: `port_event` por diff de los floats conectados. La sonda `tests/lv2_gui_probe.cpp`
lo verifica sin nada en pantalla (padre no mapeado + botones por `XSendEvent`).
Lo que LV2 hace de otra manera (pagado y anotado, no adivinado):
 - `ui:parent`: para `ui:X11UI` el Window del padre viaja **en `data` en sí** (no puntero a él),
   y el `LV2UI_Widget` que devuelve la UI tampoco es puntero: es el Window ID del hijo.
 - **Un solo `rdf:type`** para el recurso de la UI: lilv 0.28 dice «Corrupt UI» si declara
   `a ui:UI , ui:X11UI` a la vez. Basta `a ui:X11UI` (ya es subclase de `ui:UI`).
 - `lilv_uis_get` pide `LilvIter*` (la misma trampa de fm6) y **la colección es dueña de los
   `LilvUI`**: hay que copiar URI/binario ANTES de `lilv_uis_free` (segfault cazado con gdb).
 - El `.so` del UI, como el del plugin: `keepLibraryLoaded`, nunca `dlclose`.

Queda del formato: State/presets sigue sin implementar (igual que fm6), y la foto visual en la
app real (pendiente de CU).

### fm8 — Windows vía yabridge — 🕓 APLAZADO (decisión del usuario, 06-dic-2026)
El Wine de este equipo **no es compatible con yabridge** y cambiar de sistema solo para esto
no vale la pena: «lo haremos más adelante si es que llegamos a hacerlo». Queda documentado el
camino por si algún día se retoma (en otro equipo, p. ej. el Debian con yabridge+wine 9.21 que
ya se montó para winvst-linux): yabridge 5.x expone VST2/VST3/CLAP de Windows como
**VST3/LV2/CLAP nativos** → Windows entra por los backends que YA existen; lo único nuevo
sería `CHIRIMBOLO_MAX_RT=1` (throttle a ritmo real, porque yabridge asume realtime y nuestro
motor va más rápido que real). **No bloquea el cierre de m9.**

### Cierre de m9 (sin fm8) — pendiente de decisiones del usuario
README (formatos + «un `.vst3` es una carpeta» + sondas), CHANGELOG **v0.3.0** con la tabla de
paridad, tag + release. Pendientes del criterio «plugin real de terceros»: LV2 entra con
`calf`/`artyfx` (`sudo pacman -S`, preguntar); VST2 de terceros nativos de Linux casi no
existen hoy (criterio razonablemente sustituible por el yabridge futuro o por darlo por no
aplicable). La CI ya está escrita; falta empujarla (token sin scope `workflow`).

### Objetos de prueba reales en este equipo (inventariado 02-dic)
| Ruta | Formato | Para qué sirve |
|---|---|---|
| `~/.vst3/TDR Nova.vst3` | VST3 (ELF x86_64, `GetPluginFactory` ✓) | **sujeto principal**: EQ dinámico/multibanda → Transfers y Dinámica |
| `~/.vst3/Bertom_EQCurveAnalyzer2.vst3` | VST3 | análisis/espectro, GUI pesada (estrés de fm3) |
| `~/.vst3/{HYDRATE,PEEK,Signalizer,Chorus Pedal}.vst3` | VST3 | variedad de factories/GUI; Chorus Pedal = la «prueba fallida» a diagnosticar |
| `~/Apolo/winvst-linux/work/bin/bx-console-clone.{clap,vst3,lv2}` | 3 formatos, **mismo DSP** | validación cruzada CLAP↔VST3 **BLOQUEADA**: la sonda cae en `getFactoryInfo` (SIGSEGV, 02-dic) → reconstruir o sustituir por `refcomp.vst3` (fm4) |
| `~/Apolo/winvst-linux/work/bin/d_smoke.{clap,vst3,lv2}` | 3 formatos, pequeño (60-88 KB) | igual: **SIGSEGV** en `getFactoryInfo` con cabeceras 3.7.14 |
| `~/mygits/dml-1073/build/dml1073.clap` | CLAP | regresión CLAP (no debe romperse al añadir backends) |
| `tests/refcomp/build/refcomp.clap` | CLAP | patrón con τ conocida (base de fm4) |
| `/usr/lib/lv2/*` | solo **especificación** LV2 (cabeceras/bundles de spec) | no hay plugins LV2 reales instalados → hay que fabricarlos (fm4) |
| ninguno | VST2 | fm5 existe por esto |

### NO hacer mientras m9 esté abierto
No tocar el motor DSP; no ir a la GUI VST3 antes de la paridad headless; nada de MIDI/eventos;
nada de `getState/setState` (VST3 `IStream`) hasta que haga falta para presets; nada de
Wine/yabridge con los formatos nativos sin paridad; nada de GUI LV2 antes del audio LV2.

### Riesgos
*Layout* de vtables (mitiga: cabeceras fijadas + paridad numérica contra el CLAP gemelo);
plugins que bifurcan por nombre de host (`IHostApplication` honesto); params que solo viven en
el controller (plan B: `IDataExchange`); builds largos si se usa el SDK completo (`timeout 300`,
y mejor no compilar el SDK); GUIs VST3 que no acatan el reparenteo (mismo secuestro de ventana
top-level que en VST2).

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

- [x] **m9 fase 2 — FORMATOS (🔴 PRIORIDAD 1, 02→06-dic) — CERRADO con v0.3.0 (06-dic)**,
  con dos criterios declarados como pendientes: «plugin real de terceros» VST2/LV2 (pide `sudo`)
  y Windows/yabridge (fm8 APLAZADO por decisión del usuario). Ver CHANGELOG v0.3.0.
  Desglosado arriba en
  **«Plan vigente — m9 formatos»** con sub-hitos fm0…fm8 y criterios de aceptación.
  **Hechos (05/06-dic): fm0, fm1, fm2, fm3, fm4, fm5, fm6 y fm7** → `./tests/format_parity.sh`
  cierra la mesa: **`PARIDAD OK 64/64` con CLAP + VST3 + VST2 + LV2** (mismo DSP, tres
  sistemas de unidades), `./build/vst2-gui-probe` → `VST2 GUI SONDA OK` (GUI VST2) y
  `./build/lv2-gui-probe` → `LV2 UI SONDA OK` (UI LV2 X11).
  **Quedan (06-dic)**: el **cierre** (README, CHANGELOG v0.3.0, tag — decidir) y el criterio
  «plugin real de terceros» (LV2: `calf`/`artyfx` por `sudo` → preguntar; VST2 nativos de Linux
  casi no existen). **fm8 (yabridge) APLAZADO** por decisión del usuario (Wine incompatible en
  este equipo). La CI ya está escrita y probada localmente; empujarla pide dar al token el scope
  `workflow` (o subirla a mano desde la web de GitHub).
- [ ] **m11 fase 2 (secundaria)** — null-test A/B, espectrograma 2D, CPU, panel de params
  nativo, curva de gain reduction, exportar CSV (ver `ideas-futuras.md`).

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

```bash
./build.sh
./build/dyncrit-test                        # -> TODO OK   (el metro)
./tests/format_parity.sh                    # -> PARIDAD OK 48/48   (m9: los formatos)
./build/chirimbolo ~/mygits/dml-1073/build/dml1073.clap      # GUI; el sujeta CLAP propio
./build/chirimbolo tests/refdsp/build/refcomp.vst3           # (tambien .vst.so y refcomp.clap)
for m in eq sweep thd transfer dyn; do CHIRIMBOLO_MEASURE=$m ./build/chirimbolo-cli <plugin>; done
```

Nada de fiarse de la memoria para valores del plugin o del formato: mirar headers/fuentes y
medir. El sujeto `~/Apolo/plugin/neve1073-clap` quedó obsoleto (ahora `~/mygits/dml-1073`);
NO usar `~/.vst3/Chorus Pedal.vst3` (prueba fallida).

## Cierre de sesión (ritual)

1. Compilar y verificar lo tocado.
2. `git add -A && git commit` con mensaje del hito.
3. Sección "Estado sesión N" en `HANDOFF.md`: hecho, pendiente, siguiente paso
   exacto + cómo comprobarlo. Actualizar checkboxes de este PLAN.md.
