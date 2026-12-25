"""Talks to the background service, and starts it when needed."""
import json, os, subprocess, sys, time
from pathlib import Path
import dbus
from .library import data_dir, read_json
NAME, PATH = 'org.waller.Waller', '/org/waller/Waller'
ROOT = Path(__file__).resolve().parent.parent
PLUGIN = 'org.waller.wallpaper'

class Client:
    def __init__(self, start=True):
        self.running, self.o = False, None
        try: self.bus = dbus.SessionBus()
        except dbus.DBusException:
            if start: raise
            return  # no desktop session, for example over ssh: there is no service to tell
        if start and not self.bus.name_has_owner(NAME):
            log = open(os.environ.get('WALLER_LOG') or os.devnull, 'a'); subprocess.Popen([sys.executable, '-m', 'wallerlib.daemon'], cwd=ROOT, stdin=subprocess.DEVNULL, stdout=log, stderr=log, start_new_session=True)
            for _ in range(100):
                if self.bus.name_has_owner(NAME): break
                time.sleep(0.05)
        self.running = self.bus.name_has_owner(NAME); self.o = dbus.Interface(self.bus.get_object(NAME, PATH, introspect=False), NAME) if self.running else None
    def state(self): return json.loads(self.o.State())
    def __getattr__(self, k): return getattr(self.o, k)
    # ---- Plasma draws its own desktop, so its wallpaper type has to be set to Waller ----
    def plasma_script(self, js): return str(dbus.Interface(self.bus.get_object('org.kde.plasmashell', '/PlasmaShell', introspect=False), 'org.kde.PlasmaShell').evaluateScript(js))
    def plasma_on(self, screen='*'):
        f = data_dir()/'plasma-before.json'
        cur = json.loads(self.plasma_script('print(JSON.stringify(desktops().map(d => [d.id, d.wallpaperPlugin, d.screen])))') or '[]'); before = read_json(f) or {}
        for i, p, s in cur:
            if p != PLUGIN: before[str(i)] = p
        f.parent.mkdir(parents=True, exist_ok=True); f.write_text(json.dumps(before))
        self.plasma_script('const n=%s, k=n==="*"?-1:screenForConnector(n); for (const d of desktops()) if (n==="*" || d.screen===k) d.wallpaperPlugin="%s";' % (json.dumps(screen), PLUGIN))
    def plasma_off(self):
        before = read_json(data_dir()/'plasma-before.json') or {}
        self.plasma_script('const b=%s; for (const d of desktops()) if (d.wallpaperPlugin==="%s") d.wallpaperPlugin=b[d.id]||"org.kde.image";' % (json.dumps(before), PLUGIN))
    def show(self, screen, wid):
        self.o.Set(screen, wid)
        if self.state()['plasma']: self.plasma_on(screen)
    def playlist(self, screen, items, minutes, shuffle):
        self.o.Playlist(screen, dbus.Array(items, signature='s'), minutes, shuffle)
        if self.state()['plasma']: self.plasma_on(screen)
    def stop(self):
        kde = self.state()['plasma']; self.o.Stop(True)
        if kde: self.plasma_off()
