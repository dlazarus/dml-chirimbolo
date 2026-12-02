# Chirimbolo — METODOLOGÍA de medición

Especificación tomada del manual oficial de DDMF Plugin Doctor v2.6
(https://ddmf.eu/pdfmanuals/PlugindoctorManual.pdf, descargado 24-nov-2026).
Es la referencia de "qué debemos cumplir": implementación independiente, sin
código ni datos de DDMF.

## Lineal (EQ / respuesta en frecuencia)

- Señal de entrada:
  - **Delta**: impulso (primer sample = 1·10^(dB/20), resto 0). Aporta todas
    las frecuencias por igual: toda desviación de curva plana viene del plugin.
  - **Random**: ruido blanco pico 0 dB (respuesta plana en media; fase
    aleatoria).
- Análisis: FFT de la salida. Tamaño por defecto **16384** samples
  ("Higher"/"Highest" = ×2/×4). Magnitud = |FFT|; Fase = arg(FFT).
- Nuestra ampliación: modo **barrido** (equivalente a Harmonic→Sweep 1D en
  modo "fundamental"): senoidal que barre f1→f2 (log o lin) y se traza la
  amplitud del fundamental por frecuencia. Difiere de la curva lineal en
  plugins no lineales (p. ej. saturación), donde el impulso no vale.

## Armónica (THD)

- **THD**: senoidal pura (f y nivel ajustables). Salida: pico grande en f0 y
  picos en múltiplos enteros (armónicos). Definición PD:
  `THD = (suma de magnitudes de picos en k·f0, k≥2) / magnitud(f0)`.
  Alias: armónicos teóricos > Nyquist se reflejan ("rebote") y aparecen como
  picos en frecuencias NO enteras de f0 → indicador de aliasing.
- **THD+N** = magnitud de "todo lo demás" (armónicos + ruido entre ellos) /
  magnitud(f0). (Nosotros: resto = salida menos fundamental sustraído.)
- **IMD** (PD): dos senoides 60 Hz @0 dB + 7 kHz @-12 dB; IMD = RMS de 10
  picos laterales a ±60 Hz alrededor de 7 kHz (6400–7600 Hz) / magnitud 7 kHz.
- **Sweep 1D**: barrido continuo; traza THD por frecuencia o fundamental.
  Nota PD: THD→0 al acercarse f a Nyquist/… (no caben armónicos); frecuencia
  mínima = 10 ciclos quepan en el buffer.
- **Sweep 2D**: barrido senoidal ~6 s; espectrograma log(|STFT|) tiempo×freq;
  fundamental en rojo, líneas de armónicos; las que rebotan en Nyquist =
  aliasing. (Fase 2.)

## Dinámica

- **Ramp**: senoidal con nivel que sube -100→0 dB en pasos de 1 dB y vuelve a
  bajar, en bucle. Para cada nivel se registra la **amplitud máxima** de la
  salida → curva ganancia/nivel vs entrada. Tiempo de medida por paso: entre
  0.4 y 1.5 s (debe superar el ataque del compresor, si no la lectura es mala).
- **Attack/Release**: secuencia de **3 segmentos** de senoidal (misma
  frecuencia, niveles y duraciones configurables). Típico: tramo bajo umbral →
  tramo sobre umbral (muestra el **ataque**) → tramo bajo umbral (muestra el
  **release**). Se visualiza la señal de salida en el tiempo.
  Nuestro default: silencio 1 s + [1 s @ -20 dB] → [1 s @ 0 dB] → [4 s @ -20 dB];
  mostramos ALSO la entrada de referencia y la envolvente pico a 1 kHz.
  **DDMF no da ningún número** de ataque/release: el manual (v2.6) sólo dice que
  «one can see how fast a compressor reacts» mirando la señal. La lectura numérica
  del Chirimbolo es una ampliación propia → ver «Criterios» abajo.

### Criterios de ataque/release (implementación propia, selector en la UI)

Código: `src/dsp/dyncrit.{h,cpp}` (funciones puras) · batería sin plugin:
`./build/dyncrit-test` · selector: combo `criterio:` en Dinámica o
`CHIRIMBOLO_DYN_CRIT=tau|band10` (defecto `tau`).

Común a los dos criterios: se usan los **dos últimos tramos**; `v0` = régimen
asentado JUSTO ANTES del cambio de tramo (media de la cola del tramo previo) y
`v1` = régimen asentado al final del tramo (**media de los últimos 8 puntos** de
la envolvente, no el último sample: inmune a spikes); si el escalón es < 2 %
relativo (~0,17 dB — bypass, tramo bajo umbral, compresión superficial) se lee
**`n/d`**, nunca un 0 ms falso.

- **`tau` (63,2 %) — por defecto.** Constante de tiempo clásica (1 − 1/e):
  tiempo en **recorrer el 63,2 % del camino** `|v1 − v0|`. Es la definición real de
  τ y da el mismo listón al ataque (0,1→1,0) y al release (1,0→0,1). En una
  exponencial pura, τ leída = τ del sistema. Para pasar a t90: `t90 ≈ 2,2 τ`.
- **`band10` (±10 %, método histórico).** Primera envolvente dentro de una banda
  de ±10 % **alrededor del valor FINAL**. Para una exponencial:
  `t = τ·ln(|v0−v1| / (0,10·|v1|))`, o sea **τ·ln 9 ≈ 2,2 τ al subir** (los
  «t90» de siempre) pero **τ·ln 90 ≈ 4,5 τ al bajar** → el release sale inflado.
  Se conserva sólo para comparar con lecturas antiguas (verificado:
  ataque τ=20 ms → 44 ms; release τ=100 ms → 447 ms, `dyncrit-test`).

**Conversión de unidades** (por si se comparan lecturas con hojas de datos):
τ (63,2 %) ↔ 10-90 % = **2,2 τ** ↔ 86 % = **2 τ** ↔ 95 % = **3 τ** ↔ ±10 % del
valor final = 2,2 τ (subiendo) / 4,5 τ (bajando).

**Métodos aparcados** (sólo post-proceso de la misma envolvente; detalles y
fuentes en `PLAN.md` → m10): tolerancia absoluta en dB estilo **ANSI/ASA S3.22**
(paso 55→90 dB, asentarse en 3 dB; release 90→55 en 4 dB), **ajuste exponencial
por mínimos cuadrados** (o regresión lineal en dB → tasa dB/s), **tasa dB/s**
estilo Rane, **release vs gain reduction** (multi-etapa / program-dependent),
**dominio de la modulación (MTF)** y **identificación black-box**.

Limitación conocida: la envolvente va a **1 kHz → resolución 1 ms**. Ataques
sub-milisegundo (Fairchild 200-800 µs, 1176 20-800 µs) no son medibles aquí; si
algún día hace falta, subir `envRate` a 4-20 kHz.

## Otras (referencia para fase 2)

- Osciloscopio: onda de salida (sen/cuadr/diente/tri) y modo "waveshape"
  (x=entrada, y=salida; delay ajustable, default latencia reportada).
- Hammerstein: series de potencia 1..7 con filtro por orden (Volterra diag).
- Performance: samples procesados por callback (CPU del plugin).
- Latencia: PD la lee de los plugins; ajustar "HW latency" solo para hardware.
- Cadena: hasta 6 plugins en serie por cadena; 2 cadenas; modos 1|2 y 1-2
  (null test restando en fase); LR ↔ M/S (curvas = L/R o M/S).
- Settings: sr global; quality=buffer/FFT 16384×(1,2,4); speed Realtime→ultra
  (offline: cuanto más rápido, más CPU).

## Errores a evitar (lección del original y de nuestro m2)

- Medir THD con FFT no coherente o con ventana rectangular → suelo de ruido
  alto y armónicos fantasma. Usar ventana coherente (Blackman-Harris) y
  substraer el fundamental con sus lóbulos laterales para THD+N.
- Barrido con menos de ~10 ciclos por punto de frecuencia → subestimación.
- CLAP 1.2: sin set_sample_rate (re-activar); try_push; set_parent.
