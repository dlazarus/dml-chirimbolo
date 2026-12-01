#!/usr/bin/env bash
# plugometro — construir
#   ./build.sh            -> build/plugometro-cli + build/plugometro (si hay UI)
set -euo pipefail
cd "$(dirname "$0")"

if [ ! -f third_party/clap-include/clap/entry.h ]; then
  echo "Clonando cabeceras CLAP (1.2.9)..."
  git clone --depth 1 --branch 1.2.9 https://github.com/free-audio/clap third_party/clap-tmp
  mkdir -p third_party/clap-include
  cp -r third_party/clap-tmp/include/* third_party/clap-include/
  rm -rf third_party/clap-tmp
fi

mkdir -p build
cd build
cmake .. "$@" >/dev/null
make -j"$(nproc)"
