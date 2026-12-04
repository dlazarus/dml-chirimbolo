# Ideas futuras para DML Chirimbolo

> Recogida de ideas para el desarrollo, escrita el **02-dic-2026** (tras v0.2.0:
> criterio τ 63,2 % en Dinámica + compresor de referencia `tests/refcomp`).
> Escaleta de trabajo, no un compromiso: los hitos oficiales están en
> [`docs/PLAN.md`](docs/PLAN.md).
>
> Esfuerzo: ● fácil · ●● medio · ●●● grande.
>
> Idea de fondo: lo más rentable ahora no es medir cosas nuevas, sino **poder mover
> los knobs del plugin desde la app** — casi todo lo demás se apoya en eso.
>
> **Excepción**: la sección «Formatos» se PROMOCIÓ a plan y es la **PRIORIDAD 1** desde el
> 02-dic (m9, desglosado en `docs/PLAN.md` → «Plan vigente — m9 formatos»). Lo demás de este
> fichero sigue siendo escaleta: eso es **m11** (secundario, no empezar mientras m9 esté abierto).

## Las 6 que más dan por lo que cuestan

| # | Idea | Por qué | Esf. |
|---|---|---|---|
| 1 | **Panel de parámetros nativo** (sliders de los params del plugin, ya en m9) | Sin esto no puedes barrer threshold/drive/gain en vivo. Es la plataforma de medio mapa: transferencia vs knob, THD vs knob, τ vs knob. | ●● |
| 2 | **Curva de Gain Reduction en Dinámica** + lectura de GR máx y GR asentada en dB | Es lo que la gente busca de un compresor; ya tienes `envIn/envOut` (el control de ganancia lo calcula la medición actual). Trazo extra + dos números. | ● |
| 3 | **Exportar CSV/PNG** de la curva y de las lecturas | Te llevas los datos a una hoja, comparas plugins fuera, y es requisito de cualquier informe. | ● |
| 4 | **Delta con/sin (bypass) en EQ** — pintar `out − in` en dB | Es EL gráfico para EQs y dinámicos (lo que usa todo el mundo para ver qué hace un plugin). CLAP declara bypass; si no, `state` save/restore + comparar. | ●● |
| 5 | **Cargar un WAV propio y medir con música real** (no solo señales sintéticas) | «¿Qué le hace este compresor a MI batería?» Cambia la app de instrumento de laboratorio a herramienta de uso. | ●● |
| 6 | **Inventario por lotes**: `chirimbolo-cli --batch ~/vst3` → tabla (EQ planitud, THD, ruido, latencia, params, τ) | Convierte el CLI que ya existe en un censo de tus plugins, con ficha por plugin. Muy poco DSP nuevo. | ●● |

## Medición (ampliar qué se mide)

- **Latencia** reportada (CLAP `get_latency`) + *group delay* desde el impulso ya medido → columna en la ficha. ●
- **Umbral y ratio efectivos automáticos** desde la pestaña Transferencia: ajuste por mínimos cuadrados de las dos rectas + detección de rodilla (soft/hard) en dB. ●
- **Ataque/release por banda**: correr la medida en 100 Hz / 1 kHz / 8 kHz → descubre multibanda y dependencias frecuenciales. ●●
- **Overshoot/ringing de limitador**: sobretiro tras el borde y pre/post-ringing en muestras (criterio Moore AES 140, ya citado en PLAN). ●●
- **Ruido propio y *breathing***: usar el tramo de silencio que ya existe para medir la salida con entrada en silencio (nS) y su modulación con el nivel. ●
- **Correlación estéreo / imagen** (para wideners, phasers): barra de correlación entrada vs salida. ●
- **MTF / modulación AM** (dominio de la modulación, criterio «aparcado» de la METODOLOGIA): señal modulada a 4/10/40 Hz y lectura de profundidad de ganancia. ●●●
- **CPU por plugin** (ya apuntado en m9): tiempo por bloque en modo offline → µs/muestra. ●

## Rigor (que las lecturas sean creíbles)

- **Null test / autocalibración** (está en m9): medir el propio Chirimbolo contra sí mismo y publicar el «error de medida» en cada pestaña. Da credibilidad a los números. ●●
- **Familia de plugins de referencia en `tests/`**: como el `refcomp` — un **EQ pasante**, un **delay conocido**, un **saturador estático**, un **limiter** y un **ruido fijo**. Cada métrica nueva se valida contra su patrón; eso es lo que ha estado funcionando (τ 1 ms → 2 ms leído, 200 ms → 198 ms). ●● por plugin.
- **Golden files**: las lecturas esperadas de `refcomp`/`dml1073` en un JSON y comparación en cada build → detecta derivas del DSP. ●
- **Aviso del dominio del detector** (documentado: suavizado lineal vs dB da 21/103 vs 16/130 en el mismo plugin): que la UI lo recuerde cuando la lectura sea sospechosa. ●

## Formatos — 🔴 MOVIDO A PLAN COMO PRIORIDAD 1 (m9, abierto 02-dic)

> Esto ya no es una idea: está planificado y es lo primero de la próxima sesión.
> Ver `docs/PLAN.md` → «Plan vigente — m9 formatos» (fm0…fm8 con criterios de aceptación).

- **VST3** — abre el 90 % del catálogo. Verificado 02-dic: hay 6 VST3 nativos en `~/.vst3`
  (TDR Nova, Bertom_EQCurveAnalyzer2, HYDRATE, PEEK, Signalizer, Chorus Pedal) y sus `.so`
  exportan `GetPluginFactory`; el bundle es `<Nombre>.vst3/Contents/x86_64-linux/<Nombre>.so`.
  Validación cruzada de oro: `bx-console-clone.{clap,vst3,lv2}` y `d_smoke.{clap,vst3,lv2}`
  (mismo DSP en 3 formatos, en `~/Apolo/winvst-linux/work/bin/`). ●●●
- **VST2 de referencia en `tests/`** — verificado 02-dic: no hay NINGÚN VST2 de terceros en el
  sistema, así que el backend VST2 está **sin probar**; un VST2 propio con GUI X11 reparenteada
  lo valida (y entra en la tabla de paridad de formatos). ●●
- **LV2** — `lv2 1.18.10` + `lilv 0.28.0` **ya instalados** (no hace falta sudo), pero no hay
  ningún plugin LV2 real en el sistema y los clones de winvst-linux **no traen `manifest.ttl`**
  (lilv no los ve; sus `.so` exportan `lv2_descriptor` y `lv2_generate_ttl`) → hay que fabricar
  el bundle de referencia con su manifest. ●●●
- **yabridge** (plugins Windows entrantes como CLAP/VST3/LV2 — el README de yabridge 5.x
  confirma que expone VST2/VST3/CLAP de Windows como nativos): no es ejecutar Plugin Doctor
  bajo Wine, es meter los `.dll` por la puerta de yabridge (fm8). Riesgo: nuestro motor va más
  rápido que real y yabridge asume ritmo realtime → hace falta throttle propio. ●●●

## GUI / uso diario

- **Guardar y comparar presets**: CLAP `state` → instantáneas con nombre en un JSON por plugin; pintar la curva del preset A vs B (el mecanismo *store* en gris discontinuo ya existe). **No lo tiene Plugin Doctor.** ●●
- **Arrastrar y soltar** el `.clap`/`.vst3` sobre la ventana. ●
- **Atajos de teclado**: `space` marcha/para, `E/D/T/H` pestañas, `S` store, `R` reset zoom, `C` comparar. ●
- **Marcadores anotados en el gráfico** (τ, umbral, GR, latencia) con líneas y valores, y ejes en dB configurables. ●
- **Osciloscopio / waveform** con zoom (ver clipping y forma de onda real, no solo envolvente). ●●
- **Espectrograma 2D** (está en m9): bombeo, *smear*, ringing a la vista. ●●●
- **Señales predefinidas** (ruido rosa, burst de Meltzer, impulso, rampa, 50 Hz + armónicos) en un desplegable. ●
- **Errores de carga visibles en la GUI** (por qué no cargó un plugin), no solo en consola. ●
- **Config persistida** (`~/.config/chirimbolo`: tamaños, últimos plugins, criterio) y modo oscuro. ●
- **Traducción EN** (gettext) si quieres que alguien más la use. ●●

## Proyecto / mantenimiento

- **CI de GitHub Actions**: compilar y correr `dyncrit-test` + la regresión contra `refcomp.clap` (construido en el CI). Protege la «verdad de campo» sin que tú muevas un dedo. ●●
- **README con capturas** de las 4 pestañas (se entiende el proyecto de un vistazo). ●
- **Licencia vs vst3sdk (GPL3)**: revisarlo antes de mezclar código del SDK en un repo público. ●
- **AppImage**: sigue aparcado (decisión en `docs/DECISIONES.md`); si algún día se quiere portable, un **tarball con las libs patcheadas** o Flatpak es menos doloroso. ●●●

## Elegiría tres para la próxima sesión

1. **Panel de parámetros nativo** (#1) — desbloquea todo lo demás.
2. **Curva de GR + umbral/ratio automáticos en Transferencia** (#2) — la ficha «de compresor» completa, con lo ya medido.
3. **Exportar CSV + ficha por plugin** (#3 y #6) — que las medidas salgan de la app y se puedan comparar.

Colofón natural de lo hecho el 02-dic: un **«asistente de caracterización»** que corra solo
(τ ataque/release a 2 niveles, umbral/ratio desde la transferencia, THD a −1 dBFS, ruido,
latencia, planitud EQ) y escupa **la ficha técnica del plugin**. Con `tests/refcomp` ya se
sabe cuál debe ser la respuesta correcta, así que se puede testear de punta a punta.

## Referencias cruzadas

- Hitos y estado: [`docs/PLAN.md`](docs/PLAN.md) (m9 = fase 2; métodos aparcados en m10).
- Cómo se mide hoy: [`docs/METODOLOGIA.md`](docs/METODOLOGIA.md).
- Cómo se retoma el desarrollo: [`docs/ARRANQUE.md`](docs/ARRANQUE.md).
