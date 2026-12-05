#!/usr/bin/env bash
# Construye los SUJETOS DE PARIDAD (m9/fm4): el mismo DSP de referencia envuelto en
# varios formatos de plugin. Cada envoltorio es minimo, a mano, sin SDK compilado.
#
#   ./tests/refdsp/build.sh   ->  build/refcomp.clap
#                               build/refcomp.vst3/Contents/x86_64-linux/refcomp.so
#                               build/refcomp.vst.so        (VST2, fm5)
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
$G -shared -fvisibility=hidden -I "$ROOT/src" \
   refcomp_vst2.cpp -o build/refcomp.vst.so

echo "OK -> tests/refdsp/build/refcomp.clap"
echo "OK -> tests/refdsp/build/refcomp.vst3 (Contents/x86_64-linux/refcomp.so)"
echo "OK -> tests/refdsp/build/refcomp.vst.so (VST2)";
