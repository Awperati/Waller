#!/bin/bash
# Installs Waller for your user only. Only missing packages need root, and you are asked first.
# Options: -y answers yes, --pip allows PySide6 from PyPI, --uninstall removes Waller.
# Set PREFIX to change the place.
set -e
cd "$(dirname "$(readlink -f "$0")")"
prefix=${PREFIX:-$HOME/.local}; share=${XDG_DATA_HOME:-$prefix/share}; lib=$prefix/lib/waller
if [ "$1" = --uninstall ]; then
  [ -x "$prefix/bin/waller" ] && { "$prefix/bin/waller" stop || true; "$prefix/bin/waller" quit || true; }
  rm -rf "$lib" "$share/plasma/wallpapers/org.waller.wallpaper"
  rm -f "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/waller.desktop" "$prefix/bin/waller" "$share/applications/waller.desktop" "$share/icons/hicolor/scalable/apps/waller.svg" "$share/dbus-1/services/org.waller.Waller.service"
  echo "Waller is removed. Your settings and added wallpapers stay in ~/.config/waller and ~/.local/share/waller."; exit
fi
# Ready-made programs come with the release download; a source checkout compiles them.
runs() { portable/bin/waller-scene --mode version >/dev/null 2>&1; }
ready=; [ -x portable/bin/waller-scene ] && ready=1
yes=; pip=; for a in "$@"; do case $a in -y) yes=1;; --pip) pip=1;; esac; done
py=python3; base() { command -v ffmpeg >/dev/null && command -v ffprobe >/dev/null && python3 -c 'import dbus, PIL; from gi.repository import GLib' 2>/dev/null; }
tools() { if [ -n "$ready" ]; then runs; return; fi; { command -v g++ && command -v meson && pkg-config --exists shaderc epoxy; } || flatpak list --runtime --columns=ref | grep -q org.freedesktop.Sdk/; }
qt() { "$1" -c 'import PySide6.QtWidgets' 2>/dev/null; }
if ! base || ! tools >/dev/null 2>&1 || ! qt python3; then ./deps.sh ${yes:+-y} $([ -n "$ready" ] || echo --build) || true; fi
if [ -n "$ready" ] && ! runs; then
  echo "The ready-made program does not run on this system, so it will be compiled instead:"; portable/bin/waller-scene --mode version 2>&1 | tail -2; ready=
  tools >/dev/null 2>&1 || ./deps.sh ${yes:+-y} --build || true
fi
base || { echo "Python's dbus, gi or Pillow module, or ffmpeg, is still missing. README.md lists what Waller needs." >&2; exit 1; }
# Some releases do not package Qt for Python. It can come from PyPI, into Waller's own folder.
if ! qt python3; then
  if qt "$lib/venv/bin/python"; then py=$lib/venv/bin/python
  else
    if [ -z "$pip$yes" ]; then read -r -p "Your distribution has no PySide6 package. Download it from PyPI (about 600 MB) into $lib/venv? [y/N] " a; [[ $a = [yY]* ]] && pip=1; fi
    [ -n "$pip$yes" ] && python3 -m venv --system-site-packages "$lib/venv" && "$lib/venv/bin/pip" install -q PySide6 && py=$lib/venv/bin/python
  fi
  qt "$py" || { echo "PySide6 is missing, so the picker window cannot open." >&2; exit 1; }
fi
"$py" -c 'import PySide6.QtWebEngineQuick' 2>/dev/null || echo "Note: Qt WebEngine for Python is missing. Web wallpapers will only work in Plasma."
if [ -n "$ready" ]; then bin=portable/bin; else ./build.sh; bin=build; fi
[ -x "$prefix/bin/waller" ] && "$prefix/bin/waller" quit >/dev/null 2>&1 || true
mkdir -p "$lib/bin" "$prefix/bin" "$share/plasma/wallpapers" "$share/applications" "$share/icons/hicolor/scalable/apps" "$share/dbus-1/services"
rm -rf "$lib/wallerlib" "$lib/data" "$share/plasma/wallpapers/org.waller.wallpaper"
mkdir "$lib/wallerlib"; cp wallerlib/*.py "$lib/wallerlib/"; cp -r data "$lib/data"; install -m755 "$bin/waller-scene" "$bin/waller-shot" bin/waller "$lib/bin/"; rm -rf "$lib/lib"; [ -n "$ready" ] && cp -r portable/lib "$lib/lib"
ln -sfn "$lib/bin/waller" "$prefix/bin/waller"; cp -r plasma "$share/plasma/wallpapers/org.waller.wallpaper"; cp data/waller.svg "$share/icons/hicolor/scalable/apps/"
printf '[D-BUS Service]\nName=org.waller.Waller\nExec=%s daemon\n' "$lib/bin/waller" > "$share/dbus-1/services/org.waller.Waller.service"
printf '[Desktop Entry]\nType=Application\nName=Waller\nComment=Plays Wallpaper Engine wallpapers\nExec=%s window\nIcon=waller\nCategories=Utility;Settings;DesktopSettings;\nKeywords=wallpaper;background;\n' "$lib/bin/waller" > "$share/applications/waller.desktop"
if [ "$XDG_CURRENT_DESKTOP" != KDE ]; then mkdir -p "${XDG_CONFIG_HOME:-$HOME/.config}/autostart"; printf '[Desktop Entry]\nType=Application\nName=Waller\nExec=%s daemon\nNotShowIn=KDE;\n' "$lib/bin/waller" > "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/waller.desktop"; fi
echo "Waller is installed. Open it from the application menu, or run: $prefix/bin/waller"
