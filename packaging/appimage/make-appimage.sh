#!/usr/bin/env bash
# make-appimage.sh — construye el AppImage de Chirimbolo en Docker (hito m10).
#
#   ./packaging/appimage/make-appimage.sh
#
# Requiere el demonio de Docker arrancado (sudo systemctl start docker).
# El binario se compila dentro de ubuntu:22.04 (glibc 2.35) para que el
# AppImage funcione en Ubuntu 22.04/24.04, Debian 12+, Fedora 36+, Mint 21+.
# Resultado: dist/Chirimbolo-v<ver>-x86_64.AppImage
set -euo pipefail
cd "$(dirname "$0")/../.."

command -v docker >/dev/null || { echo "ERROR: docker no está instalado"; exit 1; }
docker info >/dev/null 2>&1 || { echo "ERROR: el demonio de Docker no está arrancado (sudo systemctl start docker)"; exit 1; }

mkdir -p dist
docker build -t chirimbolo-appimage packaging/appimage
docker run --rm -v "$PWD":/src:ro -v "$PWD/dist":/out chirimbolo-appimage
ls -lh dist/*.AppImage
sha256sum dist/*.AppImage | tee dist/SHA256SUMS
