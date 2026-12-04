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
