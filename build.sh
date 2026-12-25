#!/bin/bash
# Builds Waller. Uses your own compiler when it has everything needed, otherwise
# the Flatpak developer kit (org.freedesktop.Sdk), so nothing must be installed.
set -e
cd "$(dirname "$(readlink -f "$0")")"
run() { if [ ! -f build/build.ninja ]; then w=; [ -d build/meson-private ] && w=--wipe; meson setup $w $MESON_ARGS build >build.log 2>&1 || { cat build.log; exit 1; }; rm -f build.log; fi; ninja -C build "$@"; }
if [ "$1" = --inside ]; then shift; run "$@"; exit; fi
if command -v g++ >/dev/null && command -v meson >/dev/null && command -v ninja >/dev/null && pkg-config --exists x11 xrandr epoxy shaderc liblz4 libpng libjpeg freetype2 harfbuzz fontconfig wayland-client wayland-protocols libpulse-simple libpipewire-0.3 2>/dev/null; then run "$@"; exit; fi
sdk=$(flatpak list --runtime --columns=ref 2>/dev/null | grep -o 'org.freedesktop.Sdk/x86_64/[0-9.]*' | sort -V | tail -1)
if [ -z "$sdk" ]; then echo "No compiler found. Install g++, meson and the -devel packages listed in README.md, or: flatpak install flathub org.freedesktop.Sdk//26.08" >&2; exit 1; fi
exec flatpak run --user --filesystem="$PWD" --command=bash "$sdk" "$PWD/build.sh" --inside "$@"
