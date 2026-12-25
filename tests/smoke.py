"""Draws a test picture through the whole renderer and checks the colours. Usage: smoke.py path/to/waller-shot"""
import os, shutil, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from PIL import Image
from wallerlib import local, library
with tempfile.TemporaryDirectory() as t:
    os.environ |= {'WALLER_DATA': t+'/data', 'XDG_CACHE_HOME': t+'/cache'}; library.STEAM = []
    im = Image.new('RGB', (320, 180), (255, 0, 0)); im.paste((0, 0, 255), (0, 90, 320, 180)); im.paste((0, 255, 0), (160, 0, 320, 90)); im.save(t+'/pic.png'); n = local.add(t+'/pic.png')[0]
    r = subprocess.run([sys.argv[1], str(local.added_dir()/n), '-a', str(Path(__file__).resolve().parent/'assets'), '-o', t+'/out.png', '-s', '320x180', '-t', '0.2', '-v'], capture_output=True, text=True); print(r.stdout+r.stderr, 'exit', r.returncode)
    if r.returncode and shutil.which('gdb'): subprocess.run(['gdb', '-q', '-batch', '-ex', 'run', '-ex', 'bt 12', '--args', *r.args])
    if r.returncode: sys.exit('the drawing program failed')
    out = Image.open(t+'/out.png').convert('RGB'); got = [out.getpixel(p) for p in ((80, 45), (240, 45), (80, 135))]; print(got)
    ok = all(all(abs(a-b) < 12 for a, b in zip(g, w)) for g, w in zip(got, ((255, 0, 0), (0, 255, 0), (0, 0, 255)))); print('picture is right' if ok else 'picture is WRONG'); sys.exit(not ok)
