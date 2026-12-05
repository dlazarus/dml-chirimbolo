#!/usr/bin/env bash
# Construye los SUJETOS DE PARIDAD (m9/fm4): el mismo DSP de referencia envuelto en
# varios formatos de plugin. Cada envoltorio es minimo, a mano, sin SDK compilado.
#
#   ./tests/refdsp/build.sh   ->  build/refcomp.clap
#                               build/refcomp.vst3/Contents/x86_64-linux/refcomp.so
#                               build/refcomp.vst.so        (VST2, fm5)
#                               build/refcomp.lv2/          (LV2, fm6: manifest.ttl + refcomp.so)
#                               build/lv2-smoke             (sonda lilv, no entra en paridad)
#
# Necesita: g++ + las cabeceras CLAP y VST3 que baja ./build.sh (third_party/).
set -euo pipefail
cd "$(dirname "$0")"
ROOT=../..
G="g++ -O2 -Wall -Wuninitialized -std=c++17 -fPIC"
V3="$ROOT/third_party/vst3-include"
CL="$ROOT/third_party/clap-include"
[ -f "$CL/clap/entry.h" ]       || { echo "Faltan cabeceras CLAP: ejecuta $ROOT/build.sh" >&2; exit 1; }
[ -f "$V3/pluginterfaces/base/funknown.h" ] || { echo "Faltan cabeceras VST3: ejecuta $ROOT/build.sh" >&2; exit 1; }
mkdir -p build

# --- CLAP (el envoltorio vive en tests/refcomp, es el mismo desde m2) ---
( cd ../refcomp && ./build.sh >/dev/null )
cp -f ../refcomp/build/refcomp.clap build/refcomp.clap

# --- VST3: .vst3 es un DIRECTORIO; el binario en Contents/x86_64-linux/ (layout verificado) ---
mkdir -p build/refcomp.vst3/Contents/x86_64-linux
$G -shared -fvisibility=hidden \
   -I "$V3" -I "$ROOT/src" \
   refcomp_vst3.cpp \
   "$V3/pluginterfaces/base/funknown.cpp" "$V3/pluginterfaces/base/coreiids.cpp" \
   "$V3/base/source/baseiids.cpp" "$V3/public.sdk/source/common/commoniids.cpp" \
   "$V3/public.sdk/source/vst/vstinitiids.cpp" \
   -o build/refcomp.vst3/Contents/x86_64-linux/refcomp.so

# --- VST2: un .so pelado (aqui *.vst.so, que es como se suele llamar) ---
# -lX11: el editor del sujeto (fm5) abre su propia conexión X para crear la ventana hija
$G -shared -fvisibility=hidden -I "$ROOT/src" \
   refcomp_vst2.cpp -lX11 -o build/refcomp.vst.so

# --- LV2: un BUNDLE (carpeta *.lv2) con manifest.ttl + el .so. Sin manifest, lilv no lo ve. ---
if pkg-config --exists lv2 2>/dev/null || [ -d /usr/include/lv2/core ]; then
  mkdir -p build/refcomp.lv2
  $G -shared -fvisibility=hidden -I /usr/include      refcomp_lv2.cpp -o build/refcomp.lv2/refcomp.so
  # UI X11 (m9/fm7): .so aparte en el MISMO bundle, declarada con ui:binary en el manifest
  $G -shared -fvisibility=hidden -I /usr/include      refcomp_lv2ui.cpp -lX11 -o build/refcomp.lv2/refcomp_ui.so
  cp -f manifest.ttl build/refcomp.lv2/manifest.ttl
  # sonda lilv: carga el bundle por su URI file:// y ejercita puertos/activate/run
  if pkg-config --exists lilv-0; then
    $G lv2_smoke.cpp $(pkg-config --cflags --libs lilv-0) -o build/lv2-smoke
    echo "OK -> tests/refdsp/build/refcomp.lv2 + lv2-smoke (lilv $(pkg-config --modversion lilv-0))"
  else
    echo "AVISO: lilv-0 no esta (sudo pacman -S lilv): se omite lv2-smoke" >&2
  fi
else
  echo "AVISO: faltan cabeceras LV2 (/usr/include/lv2): se omite el sujeto LV2" >&2
fi

echo "OK -> tests/refdsp/build/: refcomp.clap, refcomp.vst3/ (bundle), refcomp.vst.so (VST2),"
echo "   refcomp.lv2/ (LV2: manifest.ttl + refcomp.so) y lv2-smoke (sonda lilv)"
