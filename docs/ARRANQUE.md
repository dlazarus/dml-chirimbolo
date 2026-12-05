# Chirimbolo — ARRANQUE (cómo retomar y comprobar)

## 🔴 Empieza aquí (06-dic-2026 tarde: **m9 CERRADO con v0.3.0**; decidir siguiente hito)

**Cierre de sesión 06-dic (estado exacto al colgar)**: `main` = `de8a278` empujado, tag
`v0.3.0` + release en GitHub, árbol limpio, todo verificado en verde (ver «Cierre 06-dic» más
abajo). Opciones para la sesión nueva, a elección del usuario: **(1) m11 extras** — null-test
A/B, curva de gain reduction, CPU del process(), exportar CSV (`ideas-futuras.md`); **(2)**
cerrar el criterio «plugin real» con `sudo pacman -S calf` o `artyfx` (preguntar antes);
**(3)** fm8 yabridge — sigue aplazado, no tocar. Recomendado: 1. No hay CI en GitHub (decisión:
local); `ci.yml` vive local oculto en `.gitignore`.

**m9 FORMATOS está cerrado**: CLAP + VST2 + VST3 + LV2 con `PARIDAD OK 64/64`, GUIs en los
cuatro (sondas `vst2-gui-probe` 14/14 y `lv2-gui-probe` 12/12 + fotos visuales), tag `v0.3.0`.
Pendientes declarados: «plugin real de terceros» VST2/LV2 (instalar `calf`/`artyfx` pide
`sudo` → preguntar) y fm8 yabridge (APLAZADO: Wine incompatible en este equipo). CI en local a
propósito (decisión del usuario). Siguiente paso: **decidir hito** — m11 (null-test A/B,
espectrograma, CPU, panel de params: `ideas-futuras.md`) u otra vía que pida el usuario.
Verdad de campo sigue siendo: `./build.sh && ./build/dyncrit-test && ./tests/format_parity.sh`
(+ las dos sondas GUI, y `lv2-smoke` desde `tests/refdsp`).

---

### (histórico de la sesión de m9 — 05/06-dic)

**Prioridad 1: m9 FORMATOS.** Ya hechos **fm0** (cabeceras VST3 vendorizadas + sonda), **fm1**
(backend VST3 headless), **fm2** (multi-formato en la app: navegador con dos modos —archivo /
**carpeta `.vst3`** —, chip `CLAP/VST2/VST3`, errores de carga en rojo, `--param` por índice con
 columna «id nativo») y **fm3 (GUI VST3 por X11 funcionando)**: editor de TDR Nova 830×598 y de
EQ Curve Analyzer 688×344 incrustados, y mover un knob del plugin mueve la curva medida en vivo.

**fm5 CERRADO el 06-dic-2026 (sonda automática)**: el sujeto `refcomp.vst.so` ya trae editor X11
(fHasEditor + opEdit*), y `./build/vst2-gui-probe` → **`VST2 GUI SONDA OK` (14/14)** sin tocar el
escritorio: ventana padre NO mapeada + botones por XSendEvent (sin XTEST → no dispara el diálogo
de «Escritorio remoto» de GNOME). Verifica: el editor crea su ventana HIJA del XID del host
(460×196), `audioMasterSizeWindow` llega al host, arrastrar la barra mueve el knob y el
`audioMasterAutomate` llega **con el valor en `opt`** (FIX: el host leía `value`, siempre 0, en
contra del aeffect.h 2.4), y `effEditClose` limpia la ventana hija. tickPoll llama a `guiIdle()`
cada 33 ms (effEditIdle: el host VST2 decente bombea ahí el editor). Queda pendiente SOLO la
foto visual en la app (`./build/chirimbolo tests/refdsp/build/refcomp.vst.so` — pedir CU) y el
VST2 de terceros (pide sudo: preguntar).

**fm4 y fm6 cerrados el mismo día: `./tests/format_parity.sh` → `PARIDAD OK 64/64`**. Es la **verdad de campo de m9** (estilo `harness/level_parity.sh`): el mismo DSP
(`tests/refdsp/refcomp_dsp.h`, header-only) envuelto en `refcomp.clap`, `refcomp.vst3`,
`refcomp.vst.so` y **`refcomp.lv2`** (bundle con `manifest.ttl`, backend sobre lilv), con los
números esperados en `tests/golden.json`. Mismas lecturas en los cuatro:
τ 21/103 ms (knobs 20/100), band10 55/177, τ 41/203 con knobs 40/200 (el knob VIAJA), GR −7,26 dB,
barrido −7,34 dB, THD −90,2 dB, EQ −0,03 dB. En la GUI también verificado: chip `LV2` y
expulsar el LV2 no tumba la app (el `LilvWorld` se fuga a propósito, nunca `dlclose`).

**fm7 CERRADO el 06-dic**: UI LV2 X11 del sujeto (`.so` aparte con `ui:binary`, `ui:parent`
lleva el Window EN SI, `LV2UI_Resize`, idle ≥30 Hz, `write_function` en unidades desnudas,
`port_event` por diff) y sonda `./build/lv2-gui-probe` → **`LV2 UI SONDA OK` (12/12)**, también
sin nada en pantalla. PAGADO: lilv 0.28 exige UN SOLO `rdf:type` en el recurso de la UI
(«Corrupt UI» si declaras `ui:UI` + `ui:X11UI`), `lilv_uis_get` pide `LilvIter*`, y la colección
`LilvUIs` es DUEÑA de los `LilvUI` (copiar URI/binario antes de `lilv_uis_free`).

**VERIFICACIÓN VISUAL HECHA el 06-dic (tarde, con CU concedido)** — resultados literales:
- `./build/chirimbolo tests/refdsp/build/refcomp.vst.so`: chip `VST2`, ventana «Chirimbolo ·
  DML refcomp» con el editor dentro (barras Threshold −10 dB…), y **arrastrar la barra de
  Threshold a −77,44 dB hundió la curva medida** de 0 dB a la zona de −20 dB (ratio 4:1: cuadra
  con la cuenta). La barra de estado llegó a decir «el plugin ha redimensionado su GUI:
  460×196» (ese es el `sizeWindow` por polling de tickPoll funcionando).
- `./build/chirimbolo tests/refdsp/build/refcomp.lv2`: chip `LV2`, UI verde «LV2 UI (X11,
  ui:parent)» incrustada, arrastre igual (Threshold → −77,37, curva hundida) y **expulsar con
  la UI abierta no tumba la app**.
- Pagado de CU: los clics de `gui_action` (ydotool pelado) NO llegaban a esta app; lo que
  funciona es `apolo-mouse.py` (uinput ABS, daemon vivo). Ojo: el botón «marcha» queda TAPADO
  por la ventana del plugin (barra superior desbordada a 1920 px) — ocultar la ventana del
  plugin con su × primero. El × y el foco tampoco respondían a `gui_action`: con apolo-mouse sí.

**fm8 APLAZADO (decisión del usuario, 06-dic)**: el Wine de este equipo no es compatible con
yabridge y cambiar de sistema para probar es un follón → «lo haremos más adelante si es que
llegamos a hacerlo». Windows queda fuera de m9 por decisión, no por límite técnico del motor
(yabridge 5 expone los .dll como VST3/LV2/CLAP nativos; nuestro thottling `CHIRIMBOLO_MAX_RT`
sería lo único nuevo).

**Siguiente paso: CIERRE de m9 sin fm8** — README (formatos + «un `.vst3` es una carpeta» +
sondas), CHANGELOG v0.3.0 con la tabla de paridad pegada, y decidir release/tag. Suelto:
sujeto real de terceros (LV2 `calf`/`artyfx` por `sudo pacman -S` → preguntar; VST2 de terceros
casi no hay en Linux) y empujar `.github/workflows/ci.yml` (ver token abajo).

**Ojo con los sujetos reales**: en este equipo NO hay ni un VST2 ni un LV2 de terceros
(`/usr/lib/lv2` son solo los bundles de la especificación, sin `.so`; no hay `.vst.so`).
Medir uno real pide instalar algo (`calf`, `artyfx`, `amsynth-lv2`… en `extra/`) y eso es `sudo`
→ **preguntar al usuario antes**. Criterios: `docs/PLAN.md` → «Plan vigente — m9 formatos».

## Cierre 06-dic-2026 — resultados literales (GUIs VST2 y LV2 con sonda)

```
$ ./build.sh                              -> rc=0 (nuevos targets vst2-gui-probe, lv2-gui-probe)
$ ./tests/refdsp/build.sh                 -> refcomp.vst.so con editor + refcomp.lv2/refcomp_ui.so
$ ./build/vst2-gui-probe                  -> == VST2 GUI SONDA OK == (14/14; sin DISPLAY: aviso rc=0)
$ ./build/lv2-gui-probe                   -> == LV2 UI SONDA OK == (12/12)
$ ./build/dyncrit-test                    -> TODO OK
$ ./tests/format_parity.sh                -> PARIDAD OK 64/64  (formatos medidos: 4)
$ (cd tests/refdsp && ./build/lv2-smoke)  -> == LV2 SONDA OK   (rutas relativas: ejecutar DESDE tests/refdsp)
$ CHIRIMBOLO_MEASURE=dyn ./build/chirimbolo-cli tests/refdsp/build/refcomp.lv2  -> RESULTADO: OK
```

Las dos sondas GUI son **sin nada en pantalla** (ventana padre NO mapeada + botones por
XSendEvent, sin XTEST → no disparan el diálogo de «Escritorio remoto» de GNOME): valen como
verdad de campo sin pedir permiso. Las FOTOS en la app (`./build/chirimbolo <sujeto.vst.so>` y
`<sujeto.lv2>` con «mostrar GUI») siguen pendientes de que el usuario dé CU. FIX importante
del día: `msAutomate` del host VST2 leía el valor en `value` (siempre 0) — el SDK 2.4 lo pasa
en `opt`; y tickPoll ahora llama `guiIdle()` (effEditIdle / LV2 idle) cada 33 ms.

## Cierre 05-dic-2026 — resultados literales (para reanudar sin dudas)

```
$ ./build.sh                              -> rc=0
$ ./build/dyncrit-test                    -> TODO OK
$ ./tests/format_parity.sh                -> PARIDAD OK 64/64  (formatos medidos: 4)
$ ./tests/refdsp/build/lv2-smoke          -> == LV2 SONDA OK
$ ./build/vst3-smoke ~/.vst3/"TDR Nova.vst3" -> RESULTADO: OK
$ for m in eq sweep thd transfer dyn; do CHIRIMBOLO_MEASURE=$m \
    ./build/chirimbolo-cli ~/mygits/dml-1073/build/dml1073.clap; done  -> 5x RESULTADO: OK
```

GUI verificada en pantalla (05-dic, captura): `./build/chirimbolo tests/refdsp/build/refcomp.lv2`
→ chip **LV2**, barra «DML refcomp [LV2] · 2 in / 2 out · lat 0 · 6 params», impulso plano a 0 dB
con la marcha corrida, y «expulsar» sin crash (el `LilvWorld` se fuga, nunca `dlclose`).

**Siguiente acción exacta** *(→ hecha el 06-dic: fm5 cerrado con `vst2-gui-probe`; lo que sigue
es fm7 — UI LV2)*: cerrar **fm5 — GUI VST2** (editor X11 del sujeto). Añadir al sujeto
`tests/refdsp/refcomp_vst2.cpp` el editor (`opEditGetRect`/`opEditOpen` con el XID de GTK,
`opEditIdle`, `opEditClose`) llamando a `audioMasterSizeWindow` para pedir tamaño, y comprobar
con `./build/chirimbolo tests/refdsp/build/refcomp.vst.so` que el botón «mostrar GUI» incrusta el
editor y que `resizeView` reencaja la ventana. Éxito = el editor aparece dentro de la ventana y
la curva sigue midiéndose con la GUI abierta (lo que ya se logró con VST3 en fm3). Ojo: `dyn` con
plugins reales inestables (TDR Nova) no entra en la batería; y si algo se cuelga, `timeout`.

Pendiente suelto de fm3 (no bloquea nada): **Chorus Pedal** — **resuelto headless el 06-dic**:
`vst3-smoke` OK, los 5 modos `RESULTADO: OK` y `gui x11: sí (embebible)`. La «prueba fallida»
del inventario era del crash viejo (doble `dlerror`/`dlclose`, arreglado en fm2); solo falta la
foto de su GUI dentro de la app (CU).

**No volver a meter `dlclose()` en los backends** (fm2): ver «Otro crash, ESTE nuestro» abajo.

Antes de tocar nada, comprobar que lo ya hecho sigue en verde:

```bash
cd ~/mygits/dml-chirimbolo && ./build.sh            # baja CLAP y las cabeceras VST3 si faltan
./build/dyncrit-test                                # -> "TODO OK" (17 checks)
./tests/format_parity.sh                            # -> "PARIDAD OK 64/64"  (m9: 4 formatos)
   # requiere jq; construye solos los sujetos de tests/refdsp/build.sh
./build/chirimbolo-cli tests/refdsp/build/refcomp.vst.so   # sujeto VST2 propio
./build/chirimbolo-cli tests/refdsp/build/refcomp.vst3     # sujeto VST3 propio (bundle)
./build/chirimbolo-cli tests/refdsp/build/refcomp.lv2      # sujeto LV2 (la CARPETA, no el .so)
./tests/refdsp/build/lv2-smoke                             # sonda lilv -> "LV2 SONDA OK"
./tests/refcomp/build.sh                            # patron con tau conocida
CHIRIMBOLO_MEASURE=dyn ./build/chirimbolo-cli tests/refcomp/build/refcomp.clap
   # -> ataque~21 ms · release~103 ms (knobs 20/100, criterio tau por defecto)
./build/vst3-smoke ~/.vst3/"TDR Nova.vst3"          # ciclo de vida VST3 (param=76 tras el handshake)
CHIRIMBOLO_MEASURE=eq ./build/chirimbolo-cli ~/.vst3/"TDR Nova.vst3"     # VST3 midiendo (OK)
./build/chirimbolo-cli ~/.vst3/"TDR Nova.vst3" 2>&1 | sed -n '1,12p'
   # tabla de params: INDICE + id NATIVO (0x0030 Band 1 selected … 0x70727374 Program)
   # --param se usa por INDICE:  ./build/chirimbolo-cli ~/.vst3/"TDR Nova.vst3" --param 4=0.1
./build/chirimbolo-cli ~/.vst3/"NOEXISTE.vst3"   # error LIMPIO: «ERROR carga: dlopen: … No such
   # file or directory», rc=1 y SIN core (antes de fm2 esto petaba por el doble dlerror())
# dyn con TDR Nova NO entra en la bateria: es INESTABLE (crash incluso a ritmo real).
# Para dyn usar tests/refcomp (tau conocida) o dml1073. Ver el hallazgo del crash abajo.
```

**Otro crash, ESTE NUESTRO (arreglado en fm2 — no volver a `dlclose`)**: al «expulsar» un VST3
con la medición en marcha, la GUI petaba con SIGSEGV en una dirección **ya desmapeada** (`#0
0x…bfcfe in ?? ()`, `SEGV_MAPERR`, sin frames nuestros ni del plugin en la pila). Causa:
`unload()` hacía `dlclose()` y la hebra `NovaFFT` del plugin seguía corriendo sobre código que
ya no estaba. Ahora **ningún backend descarga el `.so`**: los tres llaman a `keepLibraryLoaded()`
(`backend_factory.cpp`), que guarda el handle y deja el mapa vivo hasta morir el proceso (lo que
hacen REAPER/Bitwig/yabridge). Comprobación:

```bash
timeout 60 ./build/chirimbolo ~/.vst3/"TDR Nova.vst3"   # y dentro: marcha → expulsar → recargar
```

Espera: la ventana **sigue viva** tras expulsar con marcha ON, el chip pasa a «sin backend» y al
recargar vuelve a «VST3». (Reciclar librerías: ~MBs por plugin distinto, a propósito.)

**fm3 — la GUI de un VST3 dentro del Chirimbolo** (verificado 05-dic; no hay test automático, hay
que mirarlo): 

```bash
timeout 60 ./build/chirimbolo ~/.vst3/"TDR Nova.vst3"     # o Bertom / Signalizer / PEEK / HYDRATE
```

Espera: ventana «Chirimbolo · TDR Nova» con la interfaz del plugin dentro (830×598), chip `VST3`,
barra «TDR Nova [VST3] — GUI incrustada 830x598», y con «marcha» pulsado, **arrastrar el knob GAIN
del plugin cambia la curva medida en vivo** (medido: 0,0 → 2,3 dB se ve en el gráfico). Los 6 VST3
del sistema crean vista X11 y dan tamaño (sonda de 76 líneas si hace falta: ver PLAN fm3).

**Hallazgo que hay que recordar (crash del plugin)**: TDR Nova se cae solo (SIGSEGV en su hebra `NovaFFT`,
sin frames nuestros en la pila) si le llega audio más rápido que real en `dyn` (4/4 sin límite,
limitar el ritmo a real **reduce pero no elimina** los crashes), al cambiar **Band 1 Ratio**
(flaky 40-60 %) y a veces al enumerar sus parámetros (~índice [52]). Es del plugin, no nuestro:
**eq/sweep/transfer con TDR son estables**; `thd` es **flaky** (1 de 4 corridas dio SIGSEGV
interno a mitad del barrido, 05-dic). Para `dyn` y para pruebas de params usar otro sujeto
(refcomp, dml1073, Bertom, Signalizer, HYDRATE).

La sonda VST3 (`tests/vst3_smoke.cpp`) baja las cabeceras del SDK con `./build.sh` (tag
`v3.7.14_build_55`, 904 KB, **solo headers** — el SDK es superproyecto con submodulos, por eso
el clone usa `--recurse-submodules`). Imprime el `tresult` de cada paso, así que un fallo dice
dónde duele. Ver `docs/PLAN.md` (fm0) para la lista de trampas del ABI ya cazadas.

Regresión rápida de los 5 modos × 2 plugins (deben dar `RESULTADO: OK` los 10):

```bash
for m in eq sweep thd transfer dyn; do for p in tests/refcomp/build/refcomp.clap ~/mygits/dml-1073/build/dml1073.clap; do
  printf "%-9s %-14s " "$m" "$(basename $p)"
  CHIRIMBOLO_MEASURE=$m timeout 120 ./build/chirimbolo-cli "$p" 2>&1 | grep -c "RESULTADO: OK"; done; done
```

## Compilar

```bash
cd ~/mygits/dml-chirimbolo && ./build.sh
```

Genera `build/chirimbolo-cli` (verificación del host, headless) y `build/chirimbolo` (GUI).
`build.sh` clona las cabeceras CLAP en `third_party/clap-include` si faltan.

## Verificación CLI (hito m2, siempre debe pasar)

```bash
./build/chirimbolo-cli ~/mygits/dml-1073/build/dml1073.clap
```

Espera: tabla de parámetros, 1 in/1 out, `gui x11: sí`, sanity de nivel, `salida finita: sí`,
`RESULTADO: OK`. (El viejo `~/Apolo/plugin/neve1073-clap` quedó obsoleto tras publicar los
repos `dml-*`.)

## Medidas headless (motor, sin GUI)

```bash
CHIRIMBOLO_MEASURE=thd ./build/chirimbolo-cli <plugin> --param 0=40   # THD/THD+N
CHIRIMBOLO_MEASURE=dyn CHIRIMBOLO_PRE_DB=-60 ./build/chirimbolo-cli <plugin>  # 3 tramos
   # def.: silencio 1s + debil(-20) 1s + fuerte(0) 1s + debil(-20) 4s
   # vars: CHIRIMBOLO_SIL_S=<s> (0=off silencio), CHIRIMBOLO_NO_PRE (apaga debil-1)
   #       CHIRIMBOLO_DYN_CRIT=tau|band10  (def. tau = 63,2 % del camino; band10 = +-10 %
   #       del valor final). CHIRIMBOLO_DEBUG=1 imprime vPre/vStrong/vWeak del estimador
CHIRIMBOLO_MEASURE=transfer ./build/chirimbolo-cli <plugin>   # curva entrada vs salida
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
CHIRIMBOLO_MEASURE=eq  CHIRIMBOLO_HF=16 ./build/chirimbolo-cli <plugin>       # impulso
CHIRIMBOLO_MEASURE=sweep CHIRIMBOLO_SWEEP_STEPS=160 ./build/chirimbolo-cli <plugin>  # barrido
CHIRIMBOLO_MS=1 …                                                       # forzar M/S
CHIRIMBOLO_IMP_DB=-20 …                                                 # nivel de prueba (impulso y barrido)
```

**Paridad impulso vs barrido** (comprobación de que el barrido mola bien):

```bash
env CHIRIMBOLO_MEASURE=eq     CHIRIMBOLO_IMP_DB=-20 ./build/chirimbolo-cli <clap>
env CHIRIMBOLO_MEASURE=sweep  CHIRIMBOLO_IMP_DB=-20 CHIRIMBOLO_SWEEP_STEPS=160 ./build/chirimbolo-cli <clap>
```

Espera (dml1073 a −20 dB, sin EQ; verificado 02-dic): las dos planas — impulso
**+0,22 dB**, barrido **+0,11 dB** (la diferencia de ~0,1 dB entre los dos métodos
es normal: el barrido coherente mide por bin exacto) — y **las mismas fases**: +4,4° a
50 Hz, +2,2° a 100 Hz, +0,2° a 1 kHz, +0,0° a 10 kHz. A 0 dB sí difieren porque el 1073
satura: el impulso transitorio se comprime menos que la senoidal estacionaria — es real,
no un error de medida.

## Arranque fase 2 (m9: multi-formato) — ver PLAN «Plan vigente»

Estado (02-dic): **`PluginBackend` ya existe** (`src/host/plugin_backend.h` +
`makeBackend()` en `backend_factory.cpp`); `ClapPlugin` deriva de ella y **VST2 está
implementado** (`src/host/vst2_abi.h`, `src/host/vst2_plugin.{h,cpp}`), pero **sin ningún
sujeto de pruebas**. El motor de medición (`src/dsp/measurement.cpp`) no toca formatos → no
cambia nada al añadir backends.

```bash
./build/chirimbolo-cli plugin.clap       # → host CLAP
./build/chirimbolo-cli algo.vst.so       # → host VST2 (elegido por extensión)
CHIRIMBOLO_DEBUG=1 ./build/chirimbolo-cli x.vst.so   # traza [vst2] master … (queries del host)
```

**Hechos verificados el 02-dic** (no fiarse de la memoria ni de notas viejas):
- Los `.vst3` de este equipo son ELF x86_64 y exportan **`GetPluginFactory`** (comprobado con
  `nm -D` sobre `TDR Nova.so` y `bx-console-clone.so`). **No** hay `bundleEntry` en Linux (eso
  es macOS) ni `ExportPlugin`/`IComponentTable` (eso era la nota vieja, **incorrecta**).
- El `.vst3` es un **directorio**: `~/.vst3/<Nombre>.vst3/Contents/x86_64-linux/<Nombre>.so`
  (aceptar también el layout viejo `<Nombre>.vst3/x86_64/<Nombre>.so` y `.so` suelto).
- Sujetos VST3 reales: `~/.vst3/{TDR Nova, Bertom_EQCurveAnalyzer2, HYDRATE, PEEK, Signalizer,
  Chorus Pedal}.vst3`. Validación cruzada de oro: `~/Apolo/winvst-linux/work/bin/
  bx-console-clone.{clap,vst3,lv2}` y `d_smoke.{clap,vst3,lv2}` — mismo DSP en 3 formatos.
- LV2: sistema con **lv2 1.18.10 + lilv 0.28.0** (cabeceras y `pkg-config lilv-0` OK). Pero
  los clones `bx-console-clone.lv2` / `d_smoke.lv2` **no traen `manifest.ttl`** → lilv no los
  ve; sus `.so` exportan `lv2_descriptor` y `lv2_generate_ttl` (hay que escribir el manifest
  propio o cargar por `dlopen` directo). **No hay ningún plugin LV2 real instalado**.
- **No hay ningún VST2** en el sistema (de terceros) y no hay `vst3sdk` local.
- yabridge 5.x (README) expone VST2/VST3/CLAP de Windows como **VST3/LV2/CLAP nativos**: por
  ahí entrarían los `.dll` de Windows sin tocar Wine desde la app (bonus fm8; ojo: nuestro
  motor va más rápido que real y yabridge asume ritmo realtime → thottle propio).
5. Extras pendientes (m11, secundaria): null-test A/B, espectrograma 2D (aliasing), CPU del
   process(), curva de gain reduction, exportar CSV — ver `ideas-futuras.md`.

## Capturar una medición

`Impr Pant` de GNOME (o `gnome-screenshot`); el portal de Apolo también vale.

Con parámetros (prueba de eventos host→plugin y re-activación):

```bash
./build/chirimbolo ~/mygits/dml-1073/build/dml1073.clap \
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

- El plugin de prueba es `~/mygits/dml-1073/build/dml1073.clap` (repo aparte);
  el viejo árbol `~/Apolo/plugin/neve1073-clap` quedó obsoleto. Si se mueve la carpeta
  de este repo: `rm -rf build` (CMake cachea rutas absolutas).
- Cambiar sample rate = re-activate del plugin (CLAP 1.2). No existe
  set_sample_rate.
- Grim NO vale para capturas en GNOME; usar el portal (fluxo `apolo-*` del
  proyecto Apolo) o la herramienta de capturas de GNOME.
