# Entorno de construcción del AppImage (hito m10).
# Ubuntu 22.04: glibc 2.35 + gcc 11 -> el binario funciona en Ubuntu 22.04/24.04,
# Debian 12+, Fedora 36+, Linux Mint 21+. Arch NO vale como base (glibc demasiado nueva).
FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive
# librsvg2-common (NO librsvg2-2): es el paquete que trae libpixbufloader-svg.so,
# el cargador de SVG de gdk-pixbuf; sin él, GTK no dibuja los iconos del tema.
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates git cmake make g++ gcc pkg-config \
      libgtk-3-dev libfftw3-dev liblilv-dev libx11-dev libglib2.0-bin \
      librsvg2-common adwaita-icon-theme \
      patchelf squashfs-tools file wget \
    && rm -rf /var/lib/apt/lists/*

COPY inside.sh /opt/inside.sh
RUN chmod +x /opt/inside.sh

ENTRYPOINT ["/opt/inside.sh"]
