#!/bin/bash
# Shows a red test picture on a real desktop without a monitor, and checks the screenshot. Usage: desktop.sh sway|gnome|xfce
set -e
export LIBGL_ALWAYS_SOFTWARE=1 MESA_GL_VERSION_OVERRIDE=4.6 HOME=${HOME:-/root} XDG_RUNTIME_DIR=/tmp/run WALLER_LOG=/tmp/daemon.log WALLER_VERBOSE=1 WLR_RENDERER=pixman WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 LIBSEAT_BACKEND=noop; mkdir -p -m 700 $XDG_RUNTIME_DIR; w=$HOME/.local/bin/waller
python3 -c "from PIL import Image; Image.new('RGB', (640, 360), (255, 0, 0)).save('/tmp/red.png')"; mkdir -p tests/ci/out; $w list | grep -q 'red' || $w add /tmp/red.png
cat > /tmp/in.sh <<X
sleep 6; mkdir -p ~/.local/share/Steam/steamapps/common/wallpaper_engine; ln -sfn "$PWD/tests/assets" ~/.local/share/Steam/steamapps/common/wallpaper_engine/assets; mkdir -p ~/.local/share/Steam/steamapps
env | grep -E 'DISPLAY|DESKTOP'; time ~/.local/lib/waller/bin/waller-scene --mode outputs; echo "code $?"; $w monitors; $w option audio_reaction off; $w set red; sleep 8; $w status
case $1 in sway) grim /tmp/shot.png;; gnome) gdbus call --session -d org.gnome.Shell -o /org/gnome/Shell -m org.gnome.Shell.Eval 'Main.overview.hide()' || true; sleep 3; gdbus call --session -d org.gnome.Shell.Screenshot -o /org/gnome/Shell/Screenshot -m org.gnome.Shell.Screenshot.Screenshot false false /tmp/shot.png;; xfce) import -window root /tmp/shot.png;; esac
$w quit; touch /tmp/finished
X
case $1 in
sway) export XDG_CURRENT_DESKTOP=sway; printf 'output * resolution 1280x720\nexec bash /tmp/in.sh >/tmp/in.log 2>&1\n' > /tmp/sway.conf; timeout 60 dbus-run-session sway --unsupported-gpu -c /tmp/sway.conf >/tmp/desk.log 2>&1 & ;;
gnome) export XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_TYPE=wayland; mkdir -p /run/dbus; dbus-daemon --system --fork || true; python3 -m dbusmock --system --template logind >/tmp/logind.log 2>&1 & sleep 2
  timeout 90 dbus-run-session bash -c 'gnome-shell --headless --unsafe-mode --virtual-monitor 1280x720 >/tmp/desk.log 2>&1 & sleep 12; export WAYLAND_DISPLAY=wayland-0 DISPLAY=:0; export XAUTHORITY=$(ls -t $XDG_RUNTIME_DIR/.mutter-Xwaylandauth* 2>/dev/null | head -1); bash /tmp/in.sh >/tmp/in.log 2>&1' & ;;
xfce) export XDG_CURRENT_DESKTOP=XFCE; Xvfb :5 -screen 0 1280x720x24 +extension RANDR >/tmp/x.log 2>&1 & sleep 2; export DISPLAY=:5; timeout 60 dbus-run-session bash -c 'xfwm4 >/tmp/desk.log 2>&1 & bash /tmp/in.sh >/tmp/in.log 2>&1' & ;;
esac
for _ in $(seq 85); do [ -e /tmp/finished ] && break; sleep 1; done
echo "-- desktop"; tail -15 /tmp/desk.log; echo "-- waller"; tail -15 /tmp/daemon.log; echo "-- commands"; cat /tmp/in.log; cp /tmp/shot.png tests/ci/out/$1.png
python3 - <<'P'
from PIL import Image
im = Image.open('/tmp/shot.png').convert('RGB'); w, h = im.size; n = sum(1 for x in range(20) for y in range(20) for r, g, b in [im.getpixel((int((x+.5)*w/20), int((y+.5)*h/20)))] if r > 200 and g < 40 and b < 40); print(im.size, f'{n/4:.0f}% of the screen shows the wallpaper'); 
if n < 300:
    for y in range(9): print(' '.join('%02x%02x%02x' % im.getpixel((int((x+.5)*w/12), int((y+.5)*h/9))) for x in range(12)))
raise SystemExit(n < 300)
P
