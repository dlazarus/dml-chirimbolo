#!/usr/bin/env bash
# chirimbolo — construir
#   ./build.sh            -> build/chirimbolo-cli + build/chirimbolo (si hay UI)
set -euo pipefail
cd "$(dirname "$0")"

if [ ! -f third_party/clap-include/clap/entry.h ]; then
  echo "Clonando cabeceras CLAP (1.2.9)..."
  git clone --depth 1 --branch 1.2.9 https://github.com/free-audio/clap third_party/clap-tmp
  mkdir -p third_party/clap-include
  cp -r third_party/clap-tmp/include/* third_party/clap-include/
  rm -rf third_party/clap-tmp
fi

# Cabeceras del SDK VST3 (m9): SOLO headers + los .cpp minimos de iids.
# Ojo: vst3sdk es un superproyecto con SUBMODULOS (base/pluginterfaces/public.sdk):
# sin --recurse-submodules no hay ni un .h (verificado 02-dic).
VST3_TAG=v3.7.14_build_55
if [ ! -f third_party/vst3-include/pluginterfaces/base/funknown.h ]; then
  echo "Vendorizando cabeceras VST3 ($VST3_TAG)..."
  T=$(mktemp -d)/vst3sdk
  git clone --depth 1 --branch "$VST3_TAG" --sparse --recurse-submodules --shallow-submodules \
      https://github.com/steinbergmedia/vst3sdk "$T" >/dev/null
  git -C "$T" sparse-checkout set base pluginterfaces public.sdk >/dev/null 2>&1 || true
  git -C "$T" submodule update --depth 1 --init base pluginterfaces public.sdk >/dev/null 2>&1 || true
  V=third_party/vst3-include
  mkdir -p "$V/pluginterfaces" "$V/base/source" \
           "$V/public.sdk/source/main" "$V/public.sdk/source/common" "$V/public.sdk/source/vst"
  cp -r "$T/pluginterfaces/base" "$T/pluginterfaces/vst" "$T/pluginterfaces/gui" "$V/pluginterfaces/"
  for d in main common vst; do
    find "$T/public.sdk/source/$d" -maxdepth 1 -name '*.h' -exec cp {} "$V/public.sdk/source/$d/" \;
  done
  # Los .cpp que hay que ENLACAR (definen FUID/FUnknownPrivate y todos los FID/iids):
  cp "$T/pluginterfaces/base/funknown.cpp" "$T/pluginterfaces/base/coreiids.cpp" "$V/pluginterfaces/base/"
  cp "$T/base/source/baseiids.cpp" "$V/base/source/"
  cp "$T/public.sdk/source/common/commoniids.cpp" "$V/public.sdk/source/common/"
  cp "$T/public.sdk/source/vst/vstinitiids.cpp" "$V/public.sdk/source/vst/"
  find "$V" -type d -name test -exec rm -rf {} + 2>/dev/null || true
  rm -rf "$(dirname "$T")"
  echo "  -> third_party/vst3-include ($(find "$V" -name '*.h' | wc -l) cabeceras, $(du -sh "$V" | cut -f1))"
fi

mkdir -p build
cd build
cmake .. "$@" >/dev/null
make -j"$(nproc)"
