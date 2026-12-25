#!/bin/bash
# Installs Waller for your user only. Nothing needs root. Set PREFIX to change the place.
set -e
cd "$(dirname "$(readlink -f "$0")")"
prefix=${PREFIX:-$HOME/.local}; share=${XDG_DATA_HOME:-$prefix/share}; lib=$prefix/lib/waller
if [ "$1" = --uninstall ]; then
  [ -x "$prefix/bin/waller" ] && { "$prefix/bin/waller" stop || true; "$prefix/bin/waller" quit || true; }
  rm -rf "$lib" "$share/plasma/wallpapers/org.waller.wallpaper"
  rm -f "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/waller.desktop" "$prefix/bin/waller" "$share/applications/waller.desktop" "$share/icons/hicolor/scalable/apps/waller.svg" "$share/dbus-1/services/org.waller.Waller.service"
  echo "Waller is removed. Your settings and added wallpapers stay in ~/.config/waller and ~/.local/share/waller."; exit
fi
for c in python3 ffmpeg ffprobe; do command -v $c >/dev/null || { echo "Please install $c first (see README.md)." >&2; exit 1; }; done
python3 -c 'import dbus, gi, PIL, PySide6.QtWebEngineQuick' 2>/dev/null || { echo "Please install the Python packages listed in README.md first." >&2; exit 1; }
./build.sh
[ -x "$prefix/bin/waller" ] && "$prefix/bin/waller" quit >/dev/null 2>&1 || true
mkdir -p "$lib/bin" "$prefix/bin" "$share/plasma/wallpapers" "$share/applications" "$share/icons/hicolor/scalable/apps" "$share/dbus-1/services"
rm -rf "$lib/wallerlib" "$lib/data" "$share/plasma/wallpapers/org.waller.wallpaper"
mkdir "$lib/wallerlib"; cp wallerlib/*.py "$lib/wallerlib/"; cp -r data "$lib/data"; install -m755 build/waller-scene bin/waller "$lib/bin/"
ln -sfn "$lib/bin/waller" "$prefix/bin/waller"; cp -r plasma "$share/plasma/wallpapers/org.waller.wallpaper"; cp data/waller.svg "$share/icons/hicolor/scalable/apps/"
printf '[D-BUS Service]\nName=org.waller.Waller\nExec=%s daemon\n' "$lib/bin/waller" > "$share/dbus-1/services/org.waller.Waller.service"
printf '[Desktop Entry]\nType=Application\nName=Waller\nComment=Plays Wallpaper Engine wallpapers\nExec=%s window\nIcon=waller\nCategories=Utility;Settings;DesktopSettings;\nKeywords=wallpaper;background;\n' "$lib/bin/waller" > "$share/applications/waller.desktop"
if [ "$XDG_CURRENT_DESKTOP" != KDE ]; then mkdir -p "${XDG_CONFIG_HOME:-$HOME/.config}/autostart"; printf '[Desktop Entry]\nType=Application\nName=Waller\nExec=%s daemon\nNotShowIn=KDE;GNOME;\n' "$lib/bin/waller" > "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/waller.desktop"; fi
echo "Waller is installed. Open it from the application menu, or run: $prefix/bin/waller"
