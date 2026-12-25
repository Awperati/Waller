#!/bin/bash
# Installs what Waller needs with your distribution's own package manager.
# Usage: ./deps.sh [-y] [--build]     --build adds what is needed to compile.
yes=; build=; for a in "$@"; do case $a in -y) yes=1;; --build) build=1;; esac; done
root() { if [ "$(id -u)" = 0 ]; then "$@"; elif command -v sudo >/dev/null; then sudo "$@"; else su -c "$*"; fi; }
have() { command -v "$1" >/dev/null 2>&1; }
if have rpm-ostree && [ -e /run/ostree-booted ]; then pm=ostree
elif have pacman; then pm=pacman; elif have apt-get; then pm=apt; elif have zypper; then pm=zypper; elif have dnf; then pm=dnf; elif have apk; then pm=apk; elif have xbps-install; then pm=xbps
else echo "I do not know this distribution's package manager. README.md lists what Waller needs." >&2; exit 1; fi
case $pm in
apt) try() { root apt-get install -y --no-install-recommends "$@"; }
  need="ffmpeg python3 python3-dbus python3-gi python3-pil"
  nice="python3-venv libnss3 libxcb-cursor0 libxkbcommon-x11-0 python3-pyside6.qtwidgets python3-pyside6.qtqml python3-pyside6.qtquick python3-pyside6.qtwebenginequick qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtwebengine qml6-module-org-kde-layershell qt6-wayland libjavascriptcoregtk-4.1-0 libepoxy0 libpipewire-0.3-0 libpulse0 libxrandr2 libegl1 libwayland-egl1 liblz4-1 libpng16-16 libfreetype6 libharfbuzz0b libfontconfig1 libx11-6"
  dev="g++ meson ninja-build pkg-config wayland-protocols libwayland-dev libwayland-bin libepoxy-dev libegl-dev libshaderc-dev glslang-dev spirv-tools liblz4-dev libpng-dev libjpeg-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev libpulse-dev libpipewire-0.3-dev libx11-dev libxrandr-dev";;
dnf|ostree) if [ $pm = dnf ]; then try() { root dnf install -y --setopt=install_weak_deps=False "$@"; }; else try() { root rpm-ostree install --idempotent --allow-inactive "$@"; }; fi
  need="python3 python3-dbus python3-gobject-base python3-pillow"; have ffmpeg || need="$need ffmpeg-free"
  nice="python3-pyside6 qt6-qtwebengine layer-shell-qt javascriptcoregtk4.1 libepoxy pipewire-libs pulseaudio-libs libXrandr lz4-libs libpng freetype harfbuzz fontconfig libwayland-egl mesa-libEGL"
  dev="gcc-c++ meson ninja-build wayland-protocols-devel wayland-devel libepoxy-devel mesa-libEGL-devel libshaderc-devel lz4-devel libpng-devel libjpeg-turbo-devel freetype-devel harfbuzz-devel fontconfig-devel pulseaudio-libs-devel pipewire-devel libX11-devel libXrandr-devel";;
pacman) try() { root pacman -S --needed --noconfirm "$@"; }
  need="ffmpeg python python-dbus python-gobject python-pillow pyside6"
  nice="qt6-webengine qt6-wayland layer-shell-qt webkit2gtk-4.1 libepoxy pipewire libpulse libxrandr lz4 libpng freetype2 harfbuzz fontconfig wayland"
  dev="gcc meson pkgconf wayland wayland-protocols libepoxy shaderc lz4 libpng libjpeg-turbo freetype2 harfbuzz fontconfig libpulse pipewire libx11 libxrandr mesa";;
zypper) try() { root zypper --non-interactive install --no-recommends "$@"; }
  need="ffmpeg python3 python3-dbus-python python3-gobject python3-Pillow"
  nice="python3-pyside6 qt6-webengine-imports layer-shell-qt6-imports libjavascriptcoregtk-4_1-0 libepoxy0 libpipewire-0_3-0 libpulse0 libXrandr2 liblz4-1 libpng16-16 libfreetype6 libharfbuzz0 fontconfig libwayland-egl1 Mesa-libEGL1"
  dev="gcc-c++ meson ninja wayland-devel wayland-protocols-devel libepoxy-devel Mesa-libEGL-devel shaderc-devel liblz4-devel libpng16-devel libjpeg8-devel freetype2-devel harfbuzz-devel fontconfig-devel libpulse-devel pipewire-devel libX11-devel libXrandr-devel";;
apk) try() { root apk add "$@"; }
  need="ffmpeg python3 py3-dbus py3-gobject3 py3-pillow"
  nice="py3-pyside6 qt6-qtwebengine layer-shell-qt webkit2gtk-4.1 libepoxy pipewire libpulse libxrandr font-dejavu"
  dev="g++ meson pkgconf wayland-dev wayland-protocols libepoxy-dev mesa-dev shaderc-dev lz4-dev libpng-dev libjpeg-turbo-dev freetype-dev harfbuzz-dev fontconfig-dev pulseaudio-dev pipewire-dev libx11-dev libxrandr-dev linux-headers";;
xbps) try() { root xbps-install -y "$@"; }
  need="ffmpeg python3 python3-dbus python3-gobject python3-Pillow"
  nice="python3-pyside6 qt6-webengine layer-shell-qt libwebkit2gtk41 libepoxy pipewire libpulseaudio libXrandr liblz4 libpng freetype harfbuzz fontconfig libEGL"
  dev="gcc meson ninja pkg-config wayland-devel wayland-protocols libepoxy-devel MesaLib-devel shaderc liblz4-devel libpng-devel libjpeg-turbo-devel freetype-devel harfbuzz-devel fontconfig-devel pulseaudio-devel pipewire-devel libX11-devel libXrandr-devel";;
esac
[ -n "$build" ] && need="$need $dev"
echo "Waller needs these packages:"; echo "$need $nice" | fold -s -w 90 | sed 's/^/  /'
if [ -z "$yes" ]; then read -r -p "Install them now with $pm? [y/N] " a; [[ $a = [yY]* ]] || exit 1; fi
# Names differ a little between releases, so when a group fails, go one by one and report what is missing.
missing=; for group in "$need" "$nice"; do try $group || for p in $group; do try "$p" >/dev/null 2>&1 || missing="$missing $p"; done; done
[ -n "$missing" ] && echo "Not available here:$missing"
[ $pm = ostree ] && echo "Restart the computer, then run ./install.sh again."
exit 0
