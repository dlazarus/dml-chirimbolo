#!/usr/bin/env bash
# Construye el compresor de referencia (CLAP minimo, sin GUI) usado para validar
# el estimador de ataque/release del Chirimbolo. Necesita solo g++ y las
# cabeceras CLAP de third_party/ (las aporta ../build.sh si faltan).
set -euo pipefail
cd "$(dirname "$0")"
ROOT=../..
if [ ! -f "$ROOT/third_party/clap-include/clap/entry.h" ]; then
  echo "Faltan cabeceras CLAP: ejecuta antes $ROOT/build.sh" >&2
  exit 1
fi
mkdir -p build
g++ -O2 -Wall -Wuninitialized -std=c++17 -shared -fPIC -fvisibility=hidden \
   -I "$ROOT/third_party/clap-include" \
   refcomp.cpp -o build/refcomp.clap
echo "OK -> tests/refcomp/build/refcomp.clap"
