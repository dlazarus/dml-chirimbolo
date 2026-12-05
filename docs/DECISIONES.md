# Chirimbolo — DECISIONES

- **Nombre**: `Chirimbolo` (el usuario elige; provisional).
- **Idioma UI**: español.
- **Lenguaje/stack**: C++17. UI **GTK3 + Cairo**. Backend gráfico: Cairo sobre
  GtkDrawingArea (grid log-Hz/dB y tiempo/amplitud dibujados a mano).
  Por qué: cabeceras gtk3/cairo ya instaladas; Cairo es lo que ya usa nuestro
  plugin de prueba; sin frameworks pesados (JUCE/Qt descartados).
- **X11/XWayland**: la ventana del host fuerza backend X11 de GTK porque la
  GUI CLAP (neve1073) se auto-incrusta con `XReparentWindow` sobre XID del
  host. Verificado idéntico en REAPER en este equipo. Wayland-nativo imposible
  para incrustar GUIs ajenas (sin foreign-window en GNOME).
- **Sin driver de audio para medir**: alimentación directa a `process()` en
  bucle, más rápido que real (igual que PD "ultra"). PipeWire/JACK solo harían
  falta para hardware externo (fase 2, opcional). Nada de WAV: todo en
  memoria; registro = capturas.
- **Formatos**: CLAP primero (plugin propio neve1073 + SDK ligero). VST3 fase 2
  (vst3sdk; GUI VST3 en Linux a investigar). LV2 opcional (lilv instalado).
- **Sample rate**: selector 44.1/48/88.2/96/192 en la UI; default 48 kHz.
  Cambio en caliente = deactivate/activate (CLAP 1.2 no tiene set_sample_rate).
- **Ventana**: arranque maximizado, redimensionable; panel del plugin según
  `gui.get_size` del plugin (1073: 204×819) con scroll si no cabe; gráfico
  ocupa el resto.
- **Enrutamiento**: v1 con conmutador **LR/MS** (PD-style): LR = señal en ambos
  canales, curvas L y R; MS = señal en Mid, curvas M y S.
- **Dinámica**: gráfico con señal de entrada (referencia) y salida en colores
  distintos + envolvente (pico/RMS seleccionable) encima; segmentos editables,
  default 1 s @ 0 dB → 4 s @ -20 dB (esquema PD de 3 tramos, con pre-tramo
  opcional).
- **THD**: armónicos 2..N con N seleccionable 2–8; THD y THD+N según manual PD.
- **Plugin Doctor original / wine**: aparcado. El exe no arranca en wine y,
  aun arreglándolo (prob. winetricks vcrun), solo cargaría plugins Windows;
  para eso el usuario tiene un Debian con yabridge + wine 9.21. RE con Ghidra:
  opcional, solo para detalles finos si hace falta.
- **Licencia**: implementación independiente basada en la METODOLOGÍA pública
  del manual; cero código/datos de DDMF.
- **Licencia del proyecto (24-nov, decisión del usuario)**: **GPL-3.0-or-later**
  si se publica. `LICENSE` (texto GPLv3) en la raíz; cabeceras SPDX en todo
  `src/`. Encajes: headers CLAP de third_party = MIT-permiso (compatible,
  conservando su aviso); vst3sdk de Steinberg = GPLv3 → sin conflicto para
  fase 2. (Nota: GPL3 es copyleft fuerte, no "permisiva" tipo MIT; es la
  elección del autor y resuelve el SDK.)
- **Registro multi-sesión**: docs/PLAN.md + ARRANQUE.md + HANDOFF.md +
  METODOLOGIA.md + DECISIONES.md; commit por hito y por cierre de sesión;
  convención en Apolo/.pi-agent/AGENTS.md (patrón copiado de rogue-re).
- **CLAP headers**: third_party/clap-include (1.2.9) — build.sh clona si falta
  (mismo método que neve1073-clap/build.sh).
- **VST3 (fm0, 02-dic): SOLO cabeceras del SDK, host escrito por nosotros** —
  `third_party/vst3-include` (tag fijado `v3.7.14_build_55`, 85 headers, 904 KB, lo baja
  `build.sh`). **No** se compila el SDK (`add_subdirectory` descartado): el binario sigue
  compilando en segundos y solo se enlazan los 4 `.cpp` de iids + `funknown.cpp` (las
  definiciones de FUID/FUnknownPrivate, imprescindibles para el link).
  Por qué no `vst3_abi.h` escrito a mano (como el VST2): las vtables las definiría yo de
  memoria, y así las define Steinberg — la sonda `vst3-smoke` lo demuestra cargando plugins
  reales. Plan B si la GUI/`IDataExchange` se atascan: SDK completo con `add_subdirectory`.
  **Licencia** (leída en `LICENSE.txt` del SDK): «licensed under the terms of the Steinberg
  VST3 License, **or alternatively** under the terms of the General Public License (GPL)
  Version 3», a elegir por proyecto; este repo es `GPL-3.0-or-later` → se usa la vía GPL3,
  compatible sin más.
- **LV2 (fm6): enlazar `lilv`** (ya instalado: `lilv 0.28.0`, `lv2 1.18.10`, serd/sord;
  `pkg-config --cflags --libs lilv-0` funciona → **cero instalaciones nuevas**, cumple la
  regla de no instalar sin permiso). lilv se come el `manifest.ttl`, los URID y las options,
  que escrito a mano son 2-3 sesiones extra. **Peros verificados (02-dic)**: los bundles
  `bx-console-clone.lv2`/`d_smoke.lv2` **no traen manifest** → lilv no los ve (habrá que
  escribir el manifest del bundle de referencia, o una ruta directa `dlopen` +
  `lv2_descriptor(0)`); y **no hay ningún plugin LV2 real instalado**, así que el sujeto de
  pruebas lo fabricamos nosotros (fm4).
- **Binarios en la release — AppImage APARCADO (01-dic, decisión del usuario)**:
  v0.1.0 se publica solo con código fuente (tar.gz/zip que genera GitHub) +
  instrucciones de compilación en el README. La idea de adjuntar un **.AppImage**
  autocontenido (GTK3/FFTW3/X11 dentro; un archivo chmod +x y a correr, estándar
  para apps Linux entre distros) gusta, pero se deja **para más adelante** porque
  estamos en versiones muy tempranas. Nota técnica por si vuelve: un binario
  pelado no vale (se enlaza a la glibc/GTK de Arch; en distros con glibc vieja
  probablemente no arranca); haría falta `appimagetool` (no instalado — pedir
  permiso de descarga), empaquetar GUI+CLI y probar la incrustación x11 del
  plugin dentro del AppImage.

## Decisiones de m9 (fm4 y fm6), 05-dic-2026

- **Sujeto de paridad = un DSP propio envuelto en cada formato, escrito a mano** (05-dic).
  Un solo cuerpo de audio (`tests/refdsp/refcomp_dsp.h`, header-only) con cuatro envoltorios
  (`.clap`, `.vst3`, `.vst.so`, `.lv2`). Por qué: si las lecturas difieren entre formatos, el
  bicho está en el envoltorio/host y el sujeto común lo aísla; con plugins de terceros no se
  puede saber (cada uno hace otra cosa). Qué descarta: usar un plugin real como sujeto y
  comparar formatos contra él. Coste asumido: hay que escribir el `GetPluginFactory` VST3 y el
  `AEffect` VST2 a mano (~250 y ~130 líneas, sin `public.sdk` compilado).
- **`tests/format_parity.sh` + `tests/golden.json` son la verdad de campo de m9** (05-dic).
  Estilo `harness/level_parity.sh`: salida `PARIDAD OK n/total`, código de salida 0/1, y los
  números esperados + tolerancias viven en un JSON (no en la prosa del PLAN, que se pudre).
  Cada pasada lleva un `RESULTADO: OK` y una lectura numérica; hay checks con knobs 40/200 y
  makeup −6 dB para que no valga acertar por el valor por defecto. Los rangos de conversión a
  normalizado del script salen de la MISMA tabla que `refcomp_dsp.h` (fuente única).
- **LV2: knobs como puertos `ControlPort` en unidades desnudas, no por átomos** (05-dic).
  Un `ControlPort` del manifest lleva `lv2:minimum/maximum/default` y viaja el número tal cual
  (ms, dB, ratio). Por qué: es lo mínimo que entiende cualquier host LV2 y ejercita el tercer
  idioma de unidades del proyecto; la ruta de átomos (`LV2_Atom_Float` por un puerto de evento)
  es lo que usan los plugins reales y queda para fm7/plugins de terceros. Qué descarta de
  momento: eventos `atom` de entrada/salida y la interfaz `State` (el backend devuelve `false`
  en `saveState/loadState`).
- **El `LilvWorld` se FUGA: nunca `lilv_world_free()`** (05-dic). Extensión de la regla
  «no `dlclose`» pagada en fm2 (SIGSEGV al expulsar TDR Nova con hebras propias): lilv cierra
  con `dlclose` las librerías que abrió al instanciar, y eso es el mismo crash con otro nombre.
  El mundo se guarda con `keepLibraryLoaded((void*)world)`, igual que los handles de los `.so`.
  Coste: ~un mundo por plugin cargado/expulsado, muere con el proceso. Verificado: expulsar el
  LV2 en la GUI no peta.
- **Regla para TODOS los backends: `reset()` no toca los parámetros** (05-dic). El motor llama
  a `reset()` en plena medición (medido: `measurement.cpp` líneas ~533 y ~742); si un backend
  entiende `reset()` como «volver a los valores por defecto» (el `activate()` de LV2 invita a
  ese malentendido) se borra el knob que el host acaba de encolar: en la paridad, el `dyn40`
  del LV2 leía 21/103 ms (defaults) en vez de 41/203. `reset()` = estado interno del plugin.
- **LV2: los puertos que no son audio ni control se dejan SIN conectar** (05-dic). Conectarles
  un buffer inventado (átomos, MIDI, event) es peor que no conectar: el plugin esperaría una
  estructura (`LV2_Atom_Sequence`) y leería basura. Consecuencia honesta: un LV2 que necesite
  átomos para recibir sus knobs no sonará aquí hasta fm7; lo dirá la prueba, no se simula.
- **Sujetos reales de terceros (VST2 y LV2): aparcados hasta que el usuario autorice `sudo`**
  (05-dic, verificado). En este equipo no hay NI UN `.vst.so` ni un LV2 real: `/usr/lib/lv2`
  son 25 bundles de la especificación, ninguno con `.so`; `~/.lv2` no existe. Los candidatos de
  `extra/` (`calf`, `artyfx`, `amsynth-lv2`, `blop.lv2`) se instalan con pacman → se pide permiso
  explícito (regla del proyecto). Mientras tanto el criterio «plugin real medido de punta a
  punta» queda cubierto solo para CLAP (dml1073) y VST3 (TDR Nova y 5 más).

## Decisiones de m9 (fm5, fm7 y cierre v0.3.0), 06-dic-2026

- **Confiar en la fuente, no en la memoria: `audioMasterAutomate` pasa el valor en `opt`**
  (06-dic). El host VST2 leía `value` (siempre 0) «porque sí». Cotejado con el `aeffect.h`
  oficial del SDK 2.4: `[index]: index of parameter, [opt]: parameter value`. Pagado como bug
  silencioso: la sonda lo cazó (el automate llegaba con 0). Regla: cualquier convención de ABI
  que se afirme, contra el header oficial ese mismo día.
- **El host llama a `effEditIdle` / `LV2UI_Idle_Interface` por su cuenta** (06-dic, tickPoll
  cada 33 ms → `guiIdle()`). No esperar a que el plugin pida `audioMasterIdle`: hay editores
  (nuestro sujeto, y no pocos reales) que bobebean sus eventos X11 en el idle y sin ese pulso
  del host se congelan. En CLAP/VST3 `guiIdle()` es no-op.
- **Sondas GUI SIN escritorio: ventana padre NO mapeada + `XSendEvent`, nunca XTEST** (06-dic).
  Un padre sin mapear hace el editor «unviewable» (no se pinta nada en la pantalla del usuario)
  y los botones sintéticos por `XSendEvent` los acepta cualquier `XCheckWindowEvent`, mientras
  que XTEST movería el ratón real y dispararía el diálogo de «Escritorio remoto» de GNOME. Con
  esto fm5/fm7 tienen verdad de campo verificable en CI/Xvfb sin pedir permiso de CU. Pagado
  del padre propio: hay que `XFlush` tras crearlo (el plugin abre SU conexión X y si aún no ve
  la ventana, `XCreateWindow` → BadWindow).
- **LV2 UI: UN solo `rdf:type` y la colección `LilvUIs` es DUEÑA de los `LilvUI`** (06-dic).
  lilv 0.28 declara «Corrupt UI» si la UI declara `a ui:UI , ui:X11UI` a la vez (basta
  `ui:X11UI`, que ya es subclase); y tras `lilv_uis_free` los punteros `LilvUI` quedan colgando
  (segfault en `lilv_node_as_string` cazado con gdb): copiar URI y binario ANTES de liberar.
  `lilv_uis_get` pide `LilvIter*`, la misma trampa de fm6 con `lilv_plugins_*`.
- **El `.so` de la UI, como el del plugin: `keepLibraryLoaded`, nunca `dlclose`** (06-dic).
  Misma razón que fm2/world de lilv: hebras del plugin sobre código desmapeado = SIGSEGV al
  expulsar.
- **CI: en LOCAL a propósito** (decisión del usuario, 06-dic). El workflow está escrito y
  probado localmente (dyncrit + format_parity + sondas bajo Xvfb + lv2-smoke + 5 modos), pero
  push de `.github/` pide al token el scope `workflow` y no compensa ahora: la verdad de campo
  son las órdenes de `docs/ARRANQUE.md`, pasadas a mano al cerrar sesión. Se reactivaría si se
  trabaja desde otra máquina (p. ej. un futuro fm8). `ci.yml` queda local, oculto en `.gitignore`.
- **fm8 (Windows vía yabridge): APLAZADO** (decisión del usuario, 06-dic). El Wine de este
  equipo no es compatible con yabridge y cambiar de sistema solo para eso no vale; no bloquea
  el cierre de m9 (yabridge expondría los `.dll` como formatos ya soportados; lo único nuevo
  sería el throttle a ritmo real).
- **Cierre de m9 con dos criterios pendientes, declarados**: «plugin real de terceros» para
  VST2/LV2 (pide `sudo` — `calf`/`artyfx` — y no se instaló) y Windows/yabridge (aparcado).
  Se documentan como pendientes en README/CHANGELOG en vez de dar el hito por redondo.
