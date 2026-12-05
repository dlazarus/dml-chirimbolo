# DML Chirimbolo

> [!WARNING]
> **Proyecto en desarrollo (preview, v0.3.0).** El motor y la GUI funcionan, pero está
> verde: sin estabilidad garantizada. Formatos: **CLAP, VST2, VST3 y LV2** con paridad
> medida entre los cuatro (mismo DSP leído igual en los cuatro). Windows vía yabridge:
> aplazado. Se publica tal cual, con el progreso a la vista.

> [!NOTE]
> **Nota del autor:** no sé programar. Esta app está hecha íntegramente con *vibe coding* (la escriben agentes de IA bajo mi dirección, y yo la uso y pruebo). Tampoco soy un experto en GitHub: tenlo en cuenta al leer el código; si abres un issue y tardo en responder, no es desidia — estoy aprendiendo.

**Chirimbolo** es una app **Linux** para **medir el comportamiento de plugins de audio sin DAW**:
carga el plugin en un motor offline (más rápido que tiempo real) y dibuja sus curvas — respuesta
en frecuencia, distorsión, dinámica — con la **GUI del plugin incrustada** para mover sus mandos
mientras se barre el espectro.

Reimplementación independiente, para Linux, de la idea de **DDMF Plugin Doctor** (sin código ni
datos de DDMF; la metodología documentada está en [`docs/METODOLOGIA.md`](docs/METODOLOGIA.md)).

![Chirimbolo midiendo un plugin con su GUI incrustada](docs/screenshot.png)

*La captura: Chirimbolo barriendo la respuesta de un previo/EQ (DML 1073) con la GUI del plugin
incrustada a la derecha (en la captura la app aún se llamaba "plugdoc", el nombre antiguo).*

## Probar sin instalar: AppImage

En [Releases](../../releases) hay un **AppImage** para Linux x86_64 (Ubuntu 22.04/24.04,
Debian 12+, Fedora 36+, Mint 21+…): un solo fichero con GTK y librerías dentro.

```bash
chmod +x Chirimbolo-v0.3.0-x86_64.AppImage
./Chirimbolo-v0.3.0-x86_64.AppImage
```

Si tu distro no tiene FUSE/libfuse2 (Fedora, Arch…) usa
`--appimage-extract-and-run`; con `--cli <plugin>` se lanza el CLI de medición.
Se construye solo en GitHub Actions ([`.github/workflows/appimage.yml`](.github/workflows/appimage.yml));
localmente, `./packaging/appimage/make-appimage.sh` (necesita Docker).

## Qué hace hoy

- **Formatos** (m9, con tabla de paridad entre los cuatro — mismo DSP, mismas lecturas):
  - **CLAP 1.2**: completo (params, GUI X11, re-activate, hot-swap de sr).
  - **VST2** (backend propio sobre la ABI 2.4 de Steinberg, incluida la curva SWELL/Cockos
    `DB2SLIDER/SLIDER2DB`): audio + **editor X11** (`effEditOpen` con el XID del host,
    `audioMasterSizeWindow`, automate por `opt`). Los Rea* de Cockos no son hospedables fuera
    de REAPER, y en Linux casi no hay VST2 de terceros: el formato está cubierto con sujeto
    propio (`tests/refdsp`).
  - **VST3** (backend propio sobre las cabeceras del SDK, `GetPluginFactory`, buses,
    `IEditController` + `IPlugView`): audio + **GUI X11 incrustada** — medido con plugins
    reales (TDR Nova, EQ Curve Analyzer…).
  - **LV2** (sobre `lilv`): el manifest ES el discovery; los knobs son puertos con **número
    desnudo** en las unidades del manifest; audio + **UI `ui:X11UI`** (`ui:parent`, resize,
    `write_function`, `port_event`, idle ≥30 Hz).
  - Un **`.vst3` es una carpeta** (bundle): en el navegador hay que usar «Carpeta VST3/LV2…»;
    un `.lv2` también es carpeta (con su `manifest.ttl`).
  - **Windows (yabridge): aplazado** por decisión del usuario (Wine incompatible en el equipo
    de desarrollo; no bloquea nada: yabridge expone los `.dll` como formatos nativos ya
    soportados).
- **Medidas** (cuatro pestañas):
  - **EQ**: respuesta en frecuencia por **impulso** (FFT 8 k–64 k, módulo y fase) o por
    **barrido log punto a punto coherente** (curva persistente: no se borra, se redibuja
    sobre sí misma).
  - **THD**: senoidal coherente con armónicos H2–H6 marcados (y aviso de alias), THD y
    THD+N, más espectro.
  - **Dinámica**: envolventes de entrada/salida sobre una señal configurable — silencio
    inicial + tramo débil + fuerte + débil — con lecturas de **ataque/release** y selector
    de criterio: **`tau 63.2%`** (constante de tiempo clásica, 63,2 % del camino
    recorrido — por defecto) o **`+-10% (t90)`** (método histórico: banda sobre el valor
    final; lee ~2,2 τ al subir y ~4,5 τ al bajar). Si el escalón es ínfimo → `n/d`.
  - **Transferencia**: **curva de transferencia** entrada→salida (nivel barrido en pasos
    de dB sobre senoidal, como la «compression curve» de siempre): gráfico **cuadrado**
    con rejilla de cuadros y diagonal 1:1, rampa que sube (azul) y baja (rojo) para ver
    la **histéresis** de puertas/expansores.
  - Comparación en todas: la curva *store* se pinta de gris discontinuo encima de la nueva.
- **Enrutado**: LR y **M/S real**, hot-swap de sample rate (re-activación del plugin en
  vuelo).
- **GUI GTK3** (backend X11, va bien bajo XWayland): zoom en **todas** las pestañas
  (ctrl+rueda y a rectángulo; arriba-izquierda restablece), dos ventanas (app + plugin) y
  **carga en caliente** (arranca sin plugin).
- **CLI de verificación** (`chirimbolo-cli`): cordura de carga, lista de parámetros, rms/pico de
  una senal de prueba — útil como test en cada build.

## Compilar

Dependencias (Arch): `cmake gcc pkg-config fftw3 gtk3 libx11 lv2 lilv`
(Debian/Ubuntu: `cmake build-essential libfftw3-dev libgtk-3-dev libx11-dev lv2-dev liblilv-dev`).
Sin `lilv` el backend LV2 se apaga solo en CMake (como el VST3 sin cabeceras); el resto sigue.

```bash
./build.sh              # → build/ con chirimbolo (GUI), chirimbolo-cli, dyncrit-test, vst3-smoke,
                        #   vst2-gui-probe y lv2-gui-probe
./build/chirimbolo      # arranca sin plugin: "cargar plugin…" acepta .clap / .vst.so (VST2),
                        #   y con "Carpeta VST3/LV2…" los bundles .vst3 / .lv2
```

`build.sh` baja además las cabeceras del VST3 SDK (`third_party/vst3-include`, solo headers).

`build.sh` clona las cabeceras CLAP 1.2.9 en `third_party/clap-include` si faltan.

Prueba rápida por consola (con cualquier `.clap` a mano):

```bash
./build/chirimbolo-cli ruta/algun.clap --param 8=1 --sr 48000
```

Verificación sin plugin (no hacen falta modelo ni GPU):

```bash
./build/dyncrit-test        # estimador de ataque/release: envolventes de tau conocida
./tests/refdsp/build.sh     # el mismo DSP de referencia envuelto en CLAP+VST3+VST2+LV2
./tests/format_parity.sh    # LA VERDAD DE CAMPO: mismas lecturas en los 4 formatos -> "PARIDAD OK"
./build/vst2-gui-probe      # editor VST2: reparenteo + sizeWindow + automate (sin nada en pantalla)
./build/lv2-gui-probe       # UI LV2 X11: ui:parent + resize + write_function + port_event
```

Las dos sondas GUI no mapean ventana ni mueven el ratón real (padre sin mapear + eventos
sintéticos `XSendEvent`), así que corren sin escritorio — también bajo `xvfb`.

> Este proyecto prueba **en local** (las órdenes de arriba, pasadas a mano al cerrar sesión):
> no hay CI en GitHub a propósito — el archivo `ci.yml` existe pero queda local hasta que
> algún día compense (p. ej. trabajando desde otra máquina). Ver `docs/DECISIONES.md`.

En la pestaña **Dinámica** el criterio del ataque/release es selectable: **`tau 63.2%`**
(constante de tiempo, por defecto) o **`+-10% (t90)`** (método histórico).

## Documentación

- [`docs/METODOLOGIA.md`](docs/METODOLOGIA.md) — qué se mide y cómo (señales, barridos, THD).
- [`docs/DECISIONES.md`](docs/DECISIONES.md) — por qué se eligió cada camino.
- [`docs/ARRANQUE.md`](docs/ARRANQUE.md) — cómo se retoma el desarrollo.
- [`docs/PLAN.md`](docs/PLAN.md) — hoja de ruta y hitos.

## Licencia y marcas

- Código: **GPL-3.0-or-later** (ver `LICENSE`).
- Chirimbolo es un proyecto **independiente y no afiliado**. Está *inspirado* en **Plugin Doctor**
  de **DDMF**, que es marca de su propietario; no usa código, assets ni datos de DDMF, y la
  metodología está reimplementada desde cero.
