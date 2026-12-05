#!/usr/bin/env bash
# inside.sh — se ejecuta DENTRO del contenedor ubuntu:22.04 (ver Dockerfile).
# Monta el AppDir de Chirimbolo y empaqueta el AppImage en /out.
#
# /src = repositorio montado de solo lectura. Se copia a /work para no tocar nada
# del árbol del host (evita ficheros root en build/).
set -euo pipefail

SRC=${SRC:-/src}
OUT=${OUT:-/out}
PKG="$SRC/packaging/appimage"

VERSION=$(grep -m1 'project(chirimbolo VERSION' "$SRC/CMakeLists.txt" | sed -E 's/.*VERSION ([0-9.]+).*/\1/')
echo "== Chirimbolo v$VERSION — AppImage (ubuntu:22.04 / glibc $(ldd --version | head -1 | grep -o '[0-9.]*$'))"

# ---------------------------------------------------------------- 1. compilar
cp -a "$SRC" /work-src
cd /work-src
./build.sh -DCMAKE_BUILD_TYPE=Release
[ -x build/chirimbolo ] && [ -x build/chirimbolo-cli ] || { echo "ERROR: faltan binarios"; exit 1; }

APPDIR=/work-src/AppDir
rm -rf "$APPDIR"
mkdir -p "$APPDIR"/usr/bin \
         "$APPDIR"/usr/lib \
         "$APPDIR"/usr/share/applications \
         "$APPDIR"/usr/share/icons/hicolor/512x512/apps \
         "$APPDIR"/usr/share/glib-2.0/schemas \
         "$APPDIR"/usr/share/themes

cp build/chirimbolo build/chirimbolo-cli "$APPDIR/usr/bin/"
cp "$PKG/AppRun"            "$APPDIR/AppRun";        chmod +x "$APPDIR/AppRun"
cp "$PKG/chirimbolo.desktop" "$APPDIR/"
cp "$PKG/chirimbolo.desktop" "$APPDIR/usr/share/applications/"
cp "$PKG/chirimbolo.png"     "$APPDIR/"
cp "$PKG/chirimbolo.png"     "$APPDIR/usr/share/icons/hicolor/512x512/apps/"

# ------------------------------------------------- 2. librerías a empaquetar
# Se empaquetan GTK/Pango/Cairo/fftw/lilv etc.; se EXCLUYEN las que siempre
# aporta el sistema destino y las que no deben duplicarse (X11/GL: los plugins
# incrustados usan el Xlib del sistema; fontconfig: coherencia con las fuentes).
EXCLUDE='^(ld-linux|linux-vdso|libc\.so|libm\.so|libdl\.so|libpthread\.so|librt\.so|libnsl\.so|libresolv\.so|libutil\.so|libanl\.so|libX|libdrm|libgbm|libEGL|libGL|libglapi|libwayland|libfontconfig|libfreetype|libdbus|libsystemd|libgnutls|libgpg-error|libgcrypt|libhogweed|libnettle|libunistring|libp11-kit|libtasn1|libidn2|libssl|libcrypto|libcap)'
# OJO: libselinux/libmount/libblkid/libpcre2/libffi SÍ se empaquetan (falló en Arch,
# que no trae libselinux: glib/gtk los necesita vía gio->mount->selinux).

bundle() {
  local queue=("$@") f path b
  while [ ${#queue[@]} -gt 0 ]; do
    f="${queue[0]}"; queue=("${queue[@]:1}")
    while read -r path; do
      [ -f "$path" ] || continue
      b=$(basename "$path")
      [[ "$b" =~ $EXCLUDE ]] && continue
      if [ ! -e "$APPDIR/usr/lib/$b" ]; then
        cp -L "$path" "$APPDIR/usr/lib/$b"
        chmod u+w "$APPDIR/usr/lib/$b"
        queue+=("$APPDIR/usr/lib/$b")
      fi
    done < <(ldd "$f" | sed -n 's/.*=> \(\/[^ ]*\) (0x.*/\1/p')
  done
}
bundle "$APPDIR/usr/bin/chirimbolo" "$APPDIR/usr/bin/chirimbolo-cli"

# gdk-pixbuf: cargadores de imágenes (PNG/SVG) con su caché regenerada
LOADERS_SRC=$(find /usr/lib -maxdepth 4 -type d -path '*gdk-pixbuf-2.0/*/loaders' | head -1)
if [ -n "$LOADERS_SRC" ]; then
  VERDIR=$(basename "$(dirname "$LOADERS_SRC")")        # 2.10.0
  DEST="$APPDIR/usr/lib/gdk-pixbuf-2.0/$VERDIR/loaders"
  mkdir -p "$DEST"
  cp -L "$LOADERS_SRC"/*.so "$DEST/"; chmod u+w "$DEST"/*.so
  bundle "$DEST"/*.so
  # En Ubuntu el binario NO está en PATH: vive en /usr/lib/x86_64-linux-gnu/gdk-pixbuf-2.0/
  QUERY=$(find /usr/lib -maxdepth 4 -name 'gdk-pixbuf-query-loaders' -type f | head -1)
  [ -n "$QUERY" ] || { echo "ERROR: no encuentro gdk-pixbuf-query-loaders"; exit 1; }
  "$QUERY" "$DEST"/*.so > "${DEST%/*}/loaders.cache"
  # Plantilla con @APPDIR@: el punto de montaje del AppImage cambia en cada arranque y
  # GDK 2.42 no admite rutas relativas -> AppRun materializa esta plantilla en runtime.
  sed "s|$DEST|@APPDIR@/usr/lib/gdk-pixbuf-2.0/$VERDIR/loaders|g" "${DEST%/*}/loaders.cache" > "${DEST%/*}/loaders.cache.in"
fi

# GSettings: esquemas de GTK (el selector de ficheros los necesita)
cp /usr/share/glib-2.0/schemas/*.xml "$APPDIR/usr/share/glib-2.0/schemas/" 2>/dev/null || true
glib-compile-schemas "$APPDIR/usr/share/glib-2.0/schemas"

# Tema Adwaita + tema de iconos Adwaita (GTK aborta con_assert si un icono falla al
# cargar: sin el tema empaquetado, un host sin adwaita-icon-theme rompería la GUI)
[ -d /usr/share/themes/Adwaita ] && cp -a /usr/share/themes/Adwaita "$APPDIR/usr/share/themes/"
[ -d /usr/share/icons/Adwaita ] && cp -a /usr/share/icons/Adwaita "$APPDIR/usr/share/icons/"
[ -f /usr/share/icons/hicolor/index.theme ] && cp /usr/share/icons/hicolor/index.theme "$APPDIR/usr/share/icons/hicolor/"

# RPATH: los binarios buscan en ../lib; las .so entre sí, en su propio directorio
for f in "$APPDIR"/usr/bin/*;            do patchelf --set-rpath '$ORIGIN/../lib' "$f"; done
for f in "$APPDIR"/usr/lib/*.so*;        do patchelf --set-rpath '$ORIGIN' "$f" 2>/dev/null || true; done
for f in "$APPDIR"/usr/lib/gdk-pixbuf-2.0/*/*/loaders/*.so; do patchelf --set-rpath '$ORIGIN/../../..' "$f" 2>/dev/null || true; done

echo "   $(ls "$APPDIR"/usr/lib/*.so* | wc -l) librerías empaquetadas, $(du -sh "$APPDIR" | cut -f1)"

# ------------------------------------------------------------- 3. empaquetar
# runtime-x86_64 de AppImageKit (estático; arranca en cualquier glibc >= 2.x) +
# squashfs de la raíz. Método manual documentado, sin necesidad de FUSE.
if [ ! -f /work-runtime ]; then
  wget -q https://github.com/AppImage/AppImageKit/releases/download/continuous/runtime-x86_64 \
       -O /work-runtime
fi
chmod +x /work-runtime
mksquashfs "$APPDIR" /work-fs.sqsh -root-owned -noappend -comp xz -b 256K >/dev/null

OUTFILE="$OUT/Chirimbolo-v${VERSION}-x86_64.AppImage"
cat /work-runtime /work-fs.sqsh > "$OUTFILE"
chmod +x "$OUTFILE"
echo "== OK: $OUTFILE ($(du -h "$OUTFILE" | cut -f1))"
