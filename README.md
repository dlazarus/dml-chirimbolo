# DML Chirimbolo

> [!WARNING]
> **Proyecto en desarrollo (preview).** El motor y la GUI funcionan, pero está
> verde: sin releases todavía, sin estabilidad garantizada y con formato
> soportado solo parcialmente (CLAP sí; VST2 experimental; VST3/LV2 en el
> horizonte). Se publica tal cual, con el progreso a la vista.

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

## Qué hace hoy

- **Formatos**: CLAP 1.2 (completo) y **VST2** (backend propio vía ABI/SWELL, experimental — los
  plugins que solo funcionan dentro de REAPER, como los Rea* de Cockos, no son cargables fuera de REAPER).
  VST3 y LV2: planificados ([`docs/PLAN.md`](docs/PLAN.md)).
- **Medidas**: respuesta en frecuencia (barrido log con FFTW3, o impulso/delta), **THD por
  "grados"** (barrido de nivel), dinámica (envolventes de ataque/release), y comparación: la curva
  *store* se pinta de gris discontinuo encima de la nueva.
- **Enrutado**: LR y **M/S real**, con pre-énfasis por tramo y hot-swap de sample rate.
- **GUI GTK3** (backend X11, va bien bajo XWayland): pestañas EQ/Dinámica/THD, zoom con
  ctrl+rueda, dos ventanas (app + plugin) y **carga en caliente** (arranca sin plugin).
- **CLI de verificación** (`chirimbolo-cli`): cordura de carga, lista de parámetros, rms/pico de
  una senal de prueba — útil como test en cada build.

## Compilar

Dependencias (Arch): `cmake gcc pkg-config fftw3 gtk3 libx11`
(Debian/Ubuntu: `cmake build-essential libfftw3-dev libgtk-3-dev libx11-dev`).

```bash
./build.sh              # → build/chirimbolo (GUI) y build/chirimbolo-cli
./build/chirimbolo      # arranca sin plugin: "cargar plugin…" acepta .clap / .dll(VST2 x86)
```

`build.sh` clona las cabeceras CLAP 1.2.9 en `third_party/clap-include` si faltan.

Prueba rápida por consola (con cualquier `.clap` a mano):

```bash
./build/chirimbolo-cli ruta/algun.clap --param 8=1 --sr 48000
```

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
