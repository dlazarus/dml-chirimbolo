# plugdoc — ARRANQUE (cómo retomar y comprobar)

## Compilar

```bash
cd ~/Apolo/plugdoc && ./build.sh
```

Genera `build/plugdoc-cli` (verificación del host) y, cuando exista la UI
(m3+), `build/plugdoc`.

## Verificación CLI (hito m2, siempre debe pasar)

```bash
./build/plugdoc-cli ~/Apolo/plugin/neve1073-clap/build/neve1073.clap
```

Espera: `Apolo 1073`, 1 in/1 out, `gui x11: sí`, 9 parámetros (tabla con
Input Gain -20..60 etc.), sanity `+2.9 dB`, `salida finita: sí`, `RESULTADO: OK`.

## Medidas headless (motor, sin GUI)

```bash
PLUGDOC_MEASURE=thd ./build/plugdoc-cli <plugin> --param 0=40   # THD/THD+N
PLUGDOC_MEASURE=dyn PLUGDOC_PRE_DB=-60 ./build/plugdoc-cli <plugin>  # 3 tramos
PLUGDOC_MEASURE=eq  PLUGDOC_HF=16 ./build/plugdoc-cli <plugin>       # impulso
PLUGDOC_MS=1 …                                                       # forzar M/S
```

## Capturar una medición

`Impr Pant` de GNOME (o `gnome-screenshot`); el portal de Apolo también vale.

Con parámetros (prueba de eventos host→plugin y re-activación):

```bash
./build/plugdoc-cli ~/Apolo/plugin/neve1073-clap/build/neve1073.clap \
    --param 0=40 --param 6=4 --sr 96000
```

Espera: `param 0 pedido=40.000 leido=40.000 (+40.0 dB)`, `param 6 ... (300)`,
salida saturada pero finita y por debajo del pico de entrada sin HPF.

## Lanzar la GUI (a partir de m3)

```bash
./build/plugdoc ~/Apolo/plugin/neve1073-clap/build/neve1073.clap
```

Espera: ventana maximizada, pestañas EQ/Dinámica/THD, gráfico con rejilla y
la GUI del 1073 a la derecha, interactiva. Si la GUI del plugin no aparece:
comprobar que `GDK_BACKEND` no forcejea (el código fuerza x11) y mirar stderr.

## Notas

- El plugin de prueba vive en el árbol de neve1073-clap; si se recompila ahí,
  usar siempre su `build/neve1073.clap`.
- Cambiar sample rate = re-activate del plugin (CLAP 1.2). No existe
  set_sample_rate.
- Grim NO vale para capturas en GNOME; usar el portal (fluxo `apolo-*` del
  proyecto Apolo) o la herramienta de capturas de GNOME.
