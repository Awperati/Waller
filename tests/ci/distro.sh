#!/bin/bash
# Installs Waller the way a user would, then checks that each part runs. Expects a container as root.
set -e
. /etc/os-release; echo "== $PRETTY_NAME, $(uname -m)"; export LIBGL_ALWAYS_SOFTWARE=1 MESA_GL_VERSION_OVERRIDE=4.6 HOME=${HOME:-/root}
./install.sh -y
if [ -n "$READY" ] && [ -d build ]; then echo 'the ready-made program was not used'; exit 1; fi
echo "== unit tests"; python3 -B -m unittest discover tests
b=$HOME/.local/lib/waller/bin; echo "== program"; "$b/waller-scene" --mode version; ldd "$b/waller-scene" | grep 'not found' && exit 1
echo "== drawing"; python3 -B tests/smoke.py "$b/waller-shot"
echo "== your own wallpapers"; python3 -c "from PIL import Image; Image.new('RGB', (640, 360), 'red').save('/tmp/Test Picture.png')"; ~/.local/bin/waller add '/tmp/Test Picture.png'; ~/.local/bin/waller list | grep 'Test Picture'
echo "== window"; WALLER_BACKEND=x11 QT_QPA_PLATFORM=offscreen WALLER_SHOT=/tmp/window.png WALLER_LOG=/tmp/daemon.log timeout 60 dbus-run-session -- ~/.local/bin/waller window || bad=1; echo "-- service log"; tail -25 /tmp/daemon.log; if [ -n "$bad" ] || [ ! -s /tmp/window.png ]; then exit 1; fi
if [ -x "$HOME/.local/lib/waller/venv/bin/python" ]; then py=$HOME/.local/lib/waller/venv/bin/python; else py=python3; fi
echo "== summary: scripts $(python3 -c "import ctypes
for n in ('libjavascriptcoregtk-4.1.so.0','libjavascriptcoregtk-6.0.so.1','libjavascriptcoregtk-4.0.so.18'):
    try: ctypes.CDLL(n); print('yes'); break
    except OSError: pass
else: print('NO')"), web outside Plasma $("$py" -c 'import PySide6.QtWebEngineQuick' 2>/dev/null && echo yes || echo NO)"
echo "== uninstall"; ./install.sh --uninstall; test ! -e "$b"
