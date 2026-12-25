"""The background service. Starts one renderer per monitor and feeds it mouse, music and settings."""
import http.server, json, os, queue, random, secrets, signal, subprocess, sys, threading, time, urllib.parse
from pathlib import Path
import dbus, dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib
from .library import Library, config_dir, read_json
from .media import Media

NAME, PATH = 'org.waller.Waller', '/org/waller/Waller'
ROOT = Path(__file__).resolve().parent.parent
DEFAULTS = {'fps': 60, 'volume': 100, 'muted': False, 'fit': 'cover', 'audio_reaction': True, 'pause': 'fullscreen', 'pause_on_battery': False, 'folders': []}
PICTURES = {'.jpg', '.jpeg', '.png', '.gif', '.webp', '.bmp'}

def find(name):
    for p in (ROOT/'data'/name, ROOT/'build'/name, ROOT/'bin'/name):
        if p.exists(): return str(p)
    return name
def file_url(p): return 'file://' + urllib.parse.quote(str(p))
def backend():
    """How wallpapers reach the screen: plasma, layer (wlroots, KWin), x11 (X11, and GNOME through XWayland)."""
    b = os.environ.get('WALLER_BACKEND')
    if b in ('plasma', 'layer', 'x11'): return b
    if 'KDE' in os.environ.get('XDG_CURRENT_DESKTOP', '').split(':') and os.environ.get('KDE_SESSION_VERSION', '6') == '6': return 'plasma'
    return 'layer' if any(o.get('kind') == 'layer' for o in outputs()) else 'x11'
def ask_outputs(mode):
    try: r = subprocess.run([find('waller-scene'), '--mode', mode], capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.TimeoutExpired) as e: print('waller: cannot list the monitors:', e, file=sys.stderr, flush=True); return []
    if r.returncode: print(f'waller: cannot list the monitors (code {r.returncode}):', r.stderr.strip()[-300:], file=sys.stderr, flush=True)
    try: return json.loads(r.stdout or '[]')
    except ValueError: return []
def x11_outputs(): return ask_outputs('outputs-x11')
def outputs(): return ask_outputs('outputs')

class Screen:
    def __init__(self, name): self.name = name; self.size = (0, 0); self.serial = 0; self.state = {'kind': 'none'}; self.proc = None; self.waiters = []; self.shown = None; self.fails = 0; self.next = 0; self.since = 0; self.paused = False

class Service(dbus.service.Object):
    def __init__(self, bus, loop):
        super().__init__(bus, PATH); self.bus, self.loop = bus, loop; self.file = config_dir()/'config.json'; c = read_json(self.file); self.cfg = c if isinstance(c, dict) else {}
        self.cfg.setdefault('screens', {}); self.cfg.setdefault('properties', {}); self.opt = DEFAULTS | self.cfg.get('options', {}); self.cfg['options'] = self.opt
        self.lib = Library(self.opt['folders']); self.screens = {}; self.covered = {}; self.user_paused = self.battery = False; self.backend = backend(); self.kde = self.backend == 'plasma'; self.clients = []; self.audio = None; self.kwin = False
        self.token = secrets.token_urlsafe(16); self.media = Media(bus, self.media_changed); self.web()
        if self.kde: bus.watch_name_owner('org.kde.KWin', lambda o: self.kwin_script() if o else setattr(self, 'kwin', False))
        GLib.timeout_add_seconds(5, self.tick); self.apply()
    # ---- settings ----
    def save(self):
        self.file.parent.mkdir(parents=True, exist_ok=True); t = self.file.with_suffix('.new'); t.write_text(json.dumps(self.cfg, indent=2, ensure_ascii=False)); t.replace(self.file)
    def user(self, wid): return self.cfg['properties'].get(wid, {})
    # ---- small web server on this computer only: settings and sound for web wallpapers ----
    def web(self):
        svc = self
        class H(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'
            def log_message(self, *a): pass
            def do_GET(self):
                u = urllib.parse.urlsplit(self.path); q = dict(urllib.parse.parse_qsl(u.query)); parts = u.path.strip('/').split('/')
                if len(parts) != 2 or not secrets.compare_digest(parts[0], svc.token): self.send_error(404); return
                if parts[1] == 'random':
                    b = svc.random_file(q.get('id', ''), q.get('key', '')).encode(); self.send_response(200); self.send_header('Access-Control-Allow-Origin', '*'); self.send_header('Content-Type', 'text/plain; charset=utf-8'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b); return
                if parts[1] != 'events': self.send_error(404); return
                c = {'q': queue.Queue(200), 'id': q.get('id', ''), 'screen': q.get('screen', ''), 'audio': 'audio' in q}; self.send_response(200); self.close_connection = True
                for k, v in (('Access-Control-Allow-Origin', '*'), ('Content-Type', 'text/event-stream'), ('Cache-Control', 'no-store'), ('Connection', 'close')): self.send_header(k, v)
                self.end_headers(); GLib.idle_add(svc.client_add, c)
                try:
                    while True:
                        try: m = c['q'].get(timeout=15)
                        except queue.Empty: m = None
                        self.wfile.write(b': still here\n\n' if m is None else b'data: '+m+b'\n\n'); self.wfile.flush()
                except OSError: pass
                finally: GLib.idle_add(svc.client_gone, c)
        s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H); s.daemon_threads = True; self.base = f'http://127.0.0.1:{s.server_address[1]}/{self.token}'; threading.Thread(target=s.serve_forever, daemon=True).start()
    def push(self, c, obj):
        try: c['q'].put_nowait(json.dumps(obj).encode())
        except queue.Full: pass
    def client_add(self, c):
        self.clients.append(c); w = self.lib.items.get(c['id']); s = self.screens.get(c['screen'])
        if w: self.push(c, {'general': {'fps': self.opt['fps']}, 'props': self.web_props(w), 'paused': bool(s and s.paused), **self.media.web()})
        self.audio_check()
    def client_gone(self, c):
        if c in self.clients: self.clients.remove(c)
        self.audio_check()
    def audio_check(self):
        want = self.opt['audio_reaction'] and any(c['audio'] for c in self.clients)
        if want and not self.audio:
            self.audio = p = subprocess.Popen([find('waller-scene'), '--mode', 'audio'], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE)
            def pump():
                for line in p.stdout:
                    m = b'{"audio":'+line.strip()+b'}'
                    for c in list(self.clients):
                        if c['audio']:
                            try: c['q'].put_nowait(m)
                            except queue.Full: pass
                p.wait()
            threading.Thread(target=pump, daemon=True).start()
        elif self.audio and not want: self.audio.terminate(); self.audio = None
    def web_props(self, w):
        out = {}
        for k, p in w.effective(self.user(w.id)).items():
            v = p.get('value'); p = {a: b for a, b in p.items() if a in ('type', 'value', 'text', 'min', 'max', 'options', 'order', 'mode')}
            if p.get('type') in ('file', 'directory', 'scenetexture'): p['value'] = urllib.parse.quote(str(v or '').lstrip('/'))
            out[k] = p
        return out
    def random_file(self, wid, key):
        w = self.lib.items.get(wid); p = w and w.effective(self.user(wid)).get(key)
        try: l = [f for f in Path(p['value']).iterdir() if f.suffix.lower() in PICTURES] if p and p.get('type') == 'directory' and p.get('value') else []
        except OSError: l = []
        return urllib.parse.quote(str(random.choice(l)).lstrip('/')) if l else ''
    # ---- renderers ----
    def bridge(self, w, s): return Path(find('bridge.js')).read_text().replace('@BASE@', self.base).replace('@ID@', w.id).replace('@SCREEN@', s.name)
    def set_state(self, s, st):
        s.serial += 1; s.state = st | {'serial': s.serial}; w, s.waiters = s.waiters, []
        for ok in w: ok(json.dumps(s.state))
    def current(self, s):
        c = self.cfg['screens'].get(s.name) or self.cfg['screens'].get('*') or {}; w = self.lib.items.get(c.get('wallpaper') or ''); return None if self.cfg.get('stopped') or not w or w.missing else w
    def stop_proc(self, s):
        p, s.proc = s.proc, None
        if p and p.poll() is None:
            p.terminate(); GLib.timeout_add(3000, lambda: p.poll() is None and p.kill() and False)
    def show(self, s, force=False):
        w = self.current(s); want = (w.id, s.size) if w else None
        if want == s.shown and not force: return
        self.stop_proc(s); s.shown = want; s.since = time.monotonic()
        if not w: self.set_state(s, {'kind': 'none'}); return
        if self.kde and s.size[0] < 2: s.shown = None; return
        if w.type == 'web':
            page = file_url(w.base/w.file); st = {'kind': 'web', 'page': page, 'bridge': self.bridge(w, s), 'muted': bool(self.opt['muted'] or not self.opt['volume'])}
            if self.kde: self.set_state(s, st)
            else: s.proc = subprocess.Popen([sys.executable, '-m', 'wallerlib.webview', '--output', s.name, *(['--x11'] if self.backend == 'x11' else [])], cwd=ROOT, stdin=subprocess.PIPE); self.tell(s, st); self.watch(s, s.proc)
            return
        if w.type not in ('scene', 'video'): self.set_state(s, {'kind': 'none'}); return
        if w.type == 'scene' and not self.lib.assets: print('Wallpaper Engine is not installed in Steam, and scenes need its shared files.', file=sys.stderr); self.set_state(s, {'kind': 'none'}); return
        a = [find('waller-scene'), '--follow', '--assets', str(self.lib.assets or ''), '--props', json.dumps(w.overrides(self.user(w.id))), '--fps', str(self.opt['fps']), '--fit', self.opt['fit'], '--volume', str(self.opt['volume']/100)]
        if self.opt['muted']: a.append('--muted')
        if not self.opt['audio_reaction']: a.append('--no-audio-reaction')
        if os.environ.get('WALLER_VERBOSE'): a.append('-v')
        a += ['--mode', 'stream', '--name', f'waller-{s.name}', '--size', '%dx%d' % s.size] if self.kde else ['--mode', self.backend, '--output', s.name]
        s.proc = p = subprocess.Popen(a+[str(w.base)], stdin=subprocess.PIPE, stdout=subprocess.PIPE); self.watch(s, p); s.paused = False
        def said(o):
            if s.proc is p and 'node' in o and self.kde: self.set_state(s, {'kind': 'stream', 'node': o['node']})
            if s.proc is p and 'covered' in o: self.covered[s.name] = o['covered']; self.pause_check()
            return False
        def lines():
            for t in p.stdout: GLib.idle_add(said, json.loads(t))
        threading.Thread(target=lines, daemon=True).start()
        self.tell(s, {'media': self.media.state}) if self.media.state else None; self.pause_check()
    def watch(self, s, p):
        def gone(pid, status, *a):
            p.returncode = p.returncode if p.returncode is not None else status
            if s.proc is not p: return
            s.proc = None; s.fails = 0 if time.monotonic()-s.since > 60 else s.fails+1; print(f'The wallpaper on {s.name} stopped by itself.', file=sys.stderr)
            if s.fails < 4: s.shown = None; GLib.timeout_add_seconds(2*s.fails or 1, lambda: self.show(s) and False)
            else: self.set_state(s, {'kind': 'none'})
        GLib.child_watch_add(GLib.PRIORITY_DEFAULT, p.pid, gone)
    def tell(self, s, obj):
        if s.proc and s.proc.stdin:
            try: s.proc.stdin.write((json.dumps(obj)+'\n').encode()); s.proc.stdin.flush()
            except OSError: pass
    def monitors(self): return x11_outputs() if self.backend == 'x11' else outputs()
    def apply(self):
        if not self.kde:
            now = {o['name']: o for o in self.monitors()}
            for n in now: self.screens.setdefault(n, Screen(n))
            for n in [n for n in self.screens if n not in now]: self.stop_proc(self.screens.pop(n))
        for s in self.screens.values(): self.show(s)
        self.kwin_script()
    # ---- what else is happening on the desktop ----
    def media_changed(self):
        for s in self.screens.values(): self.tell(s, {'media': self.media.state})
        m = self.media.web()
        for c in self.clients: self.push(c, m)
    def pause_check(self):
        lim = {'fullscreen': 2, 'maximized': 1}.get(self.opt['pause'], 9)
        for s in self.screens.values():
            p = self.user_paused or self.battery or self.covered.get(s.name, 0) >= lim
            if p != s.paused:
                s.paused = p; self.tell(s, {'pause': p})
                for c in self.clients:
                    if c['screen'] == s.name: self.push(c, {'paused': p})
    def tick(self):
        off = False
        if self.opt['pause_on_battery']:
            for f in Path('/sys/class/power_supply').glob('*/online'):
                try: off = f.read_text().strip() == '0' and (f.parent/'type').read_text().strip() == 'Mains'
                except OSError: pass
        if off != self.battery: self.battery = off; self.pause_check()
        now = time.monotonic()
        for n, c in list(self.cfg['screens'].items()):
            pl = c.get('playlist')
            if not pl or not pl.get('items') or self.cfg.get('stopped'): continue
            c.setdefault('_next', now + pl.get('minutes', 30)*60)
            if now >= c['_next']: self.advance(n)
        if not self.kde and {o['name'] for o in self.monitors()} != set(self.screens): self.apply()
        return True
    def advance(self, n):
        c = self.cfg['screens'][n]; pl = c['playlist']; l = [i for i in pl['items'] if i in self.lib.items]; cur = c.get('wallpaper')
        if not l: return
        c['wallpaper'] = random.choice([i for i in l if i != cur] or l) if pl.get('shuffle') else l[(l.index(cur)+1) % len(l) if cur in l else 0]
        c['_next'] = time.monotonic() + pl.get('minutes', 30)*60; self.store(); self.apply()
    def store(self):
        keep = {n: c.pop('_next', None) for n, c in self.cfg['screens'].items()}; self.save()
        for n, v in keep.items():
            if v is not None: self.cfg['screens'][n]['_next'] = v
    def kwin_script(self):
        if not self.kde: return
        want = any(self.current(s) for s in self.screens.values())
        if want == self.kwin: return
        try:
            o = dbus.Interface(self.bus.get_object('org.kde.KWin', '/Scripting', introspect=False), 'org.kde.kwin.Scripting'); o.unloadScript('waller', timeout=3)
            if want:
                i = int(o.loadScript(find('kwin.js'), 'waller', timeout=3, signature='ss')); dbus.Interface(self.bus.get_object('org.kde.KWin', f'/Scripting/Script{i}', introspect=False), 'org.kde.kwin.Script').run(timeout=3)
            self.kwin = want
        except dbus.DBusException as e: print('KWin did not accept the pointer script:', e.get_dbus_message(), file=sys.stderr)
    # ---- commands ----
    @dbus.service.method(NAME, in_signature='siii', out_signature='s', async_callbacks=('ok', 'err'))
    def Wait(self, screen, w, h, serial, ok, err):
        s = self.screens.setdefault(str(screen), Screen(str(screen))); size = (int(w), int(h))
        if size != s.size and min(size) > 1: s.size = size; self.show(s); self.kwin_script()
        if serial != s.serial: ok(json.dumps(s.state | {'serial': s.serial})); return
        for old in s.waiters: old(json.dumps(s.state | {'serial': s.serial}))
        s.waiters = [ok]
        def late():
            if ok in s.waiters: s.waiters.remove(ok); ok(json.dumps(s.state | {'serial': s.serial}))
            return False
        GLib.timeout_add_seconds(18, late)
    @dbus.service.method(NAME, in_signature='sdd', out_signature='')
    def Cursor(self, screen, x, y):
        n = str(screen); prev = getattr(self, 'at', None); self.at = n
        if prev and prev != n and prev in self.screens: self.tell(self.screens[prev], {'mouse': [-1, -1, False]})
        s = self.screens.get(n)
        if not s or s.paused: return
        self.tell(s, {'mouse': [round(x, 5), round(y, 5), getattr(self, 'held', False)]})
        for c in self.clients:
            if c['screen'] == n: self.push(c, {'mouse': [round(x, 5), round(y, 5)]})
    @dbus.service.method(NAME, in_signature='sddb', out_signature='')
    def Button(self, screen, x, y, down):
        self.held = bool(down); s = self.screens.get(str(screen))
        if s: self.tell(s, {'mouse': [float(x), float(y), bool(down)]})
    @dbus.service.method(NAME, in_signature='s', out_signature='')
    def Covered(self, js): self.covered = json.loads(js); self.pause_check()
    @dbus.service.method(NAME, in_signature='ss', out_signature='')
    def Set(self, screen, wid):
        """Shows a wallpaper on one monitor, or on all with '*'."""
        wid = str(wid)
        if wid not in self.lib.items: self.lib = Library(self.opt['folders'])
        if wid and wid not in self.lib.items: raise dbus.DBusException(f'no wallpaper called {wid}', name=NAME+'.Error')
        if str(screen) == '*': self.cfg['screens'] = {}
        self.cfg['screens'][str(screen)] = {'wallpaper': wid}; self.cfg['stopped'] = False
        for s in self.screens.values(): s.fails = 0
        self.store(); self.apply()
    @dbus.service.method(NAME, in_signature='sasib', out_signature='')
    def Playlist(self, screen, items, minutes, shuffle):
        if str(screen) == '*': self.cfg['screens'] = {}
        self.cfg['screens'][str(screen)] = {'wallpaper': '', 'playlist': {'items': [str(i) for i in items], 'minutes': max(1, int(minutes)), 'shuffle': bool(shuffle)}}; self.cfg['stopped'] = False; self.advance(str(screen))
    @dbus.service.method(NAME, in_signature='', out_signature='')
    def Next(self):
        for n, c in list(self.cfg['screens'].items()):
            if c.get('playlist'): self.advance(n)
    @dbus.service.method(NAME, in_signature='sss', out_signature='')
    def SetProperty(self, wid, key, value):
        wid, key, v = str(wid), str(key), json.loads(value); u = self.cfg['properties'].setdefault(wid, {}); u[key] = v; self.store(); self.changed(wid, {key: v})
    @dbus.service.method(NAME, in_signature='s', out_signature='')
    def ResetProperties(self, wid):
        old = self.cfg['properties'].pop(str(wid), {}); self.store(); w = self.lib.items.get(str(wid)); p = w.effective({}) if w else {}; self.changed(str(wid), {k: p[k].get('value') if k in p else (100 if k == 'rate' else 0) for k in old})
    def changed(self, wid, values):
        w = self.lib.items.get(wid)
        if not w: return
        pr = w.properties()
        for s in self.screens.values():
            if s.shown and s.shown[0] == wid: self.tell(s, {'set': {k: w.local_value(pr.get(k, {}), v) for k, v in values.items()}})
        for c in self.clients:
            if c['id'] == wid: self.push(c, {'props': self.web_props(w)})
    @dbus.service.method(NAME, in_signature='ss', out_signature='')
    def Option(self, key, value):
        k, v = str(key), json.loads(value)
        if k not in DEFAULTS: raise dbus.DBusException(f'no option called {k}', name=NAME+'.Error')
        self.opt[k] = v; self.store()
        if k in ('fps', 'fit', 'muted', 'volume'):
            for s in self.screens.values(): self.tell(s, {k: v/100 if k == 'volume' else v})
            for s in self.screens.values():
                if s.state.get('kind') == 'web' and k in ('muted', 'volume'): self.set_state(s, s.state | {'muted': bool(self.opt['muted'] or not self.opt['volume'])})
            for c in self.clients: self.push(c, {'general': {'fps': self.opt['fps']}})
        elif k == 'audio_reaction':
            self.audio_check()
            for s in self.screens.values(): self.show(s, True)
        elif k == 'folders': self.lib = Library(v); self.apply()
        self.pause_check()
    @dbus.service.method(NAME, in_signature='', out_signature='')
    def Reload(self): self.lib = Library(self.opt['folders']); self.apply()
    @dbus.service.method(NAME, in_signature='b', out_signature='')
    def Pause(self, p): self.user_paused = bool(p); self.pause_check()
    @dbus.service.method(NAME, in_signature='b', out_signature='')
    def Stop(self, stopped): self.cfg['stopped'] = bool(stopped); self.store(); self.apply()
    @dbus.service.method(NAME, in_signature='', out_signature='s')
    def State(self):
        return json.dumps({'options': self.opt, 'screens': {n: {k: v for k, v in c.items() if k != '_next'} for n, c in self.cfg['screens'].items()}, 'properties': self.cfg['properties'], 'stopped': bool(self.cfg.get('stopped')), 'paused': self.user_paused, 'plasma': self.kde, 'backend': self.backend, 'monitors': [] if self.kde else self.monitors(), 'running': {n: {'kind': s.state.get('kind') if self.kde else ('window' if s.proc else 'none'), 'wallpaper': s.shown[0] if s.shown else None, 'paused': s.paused, 'size': s.size} for n, s in self.screens.items()}})
    @dbus.service.method(NAME, in_signature='', out_signature='')
    def OpenWindow(self): subprocess.Popen([sys.executable, '-m', 'wallerlib.gui'], cwd=ROOT, start_new_session=True)
    @dbus.service.method(NAME, in_signature='', out_signature='')
    def Quit(self): GLib.idle_add(self.loop.quit)
    def close(self):
        if self.audio: self.audio.terminate()
        for s in self.screens.values(): self.stop_proc(s)
        if self.kwin:
            try: dbus.Interface(self.bus.get_object('org.kde.KWin', '/Scripting', introspect=False), 'org.kde.kwin.Scripting').unloadScript('waller', timeout=2)
            except dbus.DBusException: pass

def main():
    DBusGMainLoop(set_as_default=True); bus = dbus.SessionBus()
    if bus.request_name(NAME, dbus.bus.NAME_FLAG_DO_NOT_QUEUE) not in (dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER, dbus.bus.REQUEST_NAME_REPLY_ALREADY_OWNER): print('Waller is already running.'); return
    loop = GLib.MainLoop(); s = Service(bus, loop)
    for sig in (signal.SIGINT, signal.SIGTERM): signal.signal(sig, lambda *_: loop.quit())
    try: loop.run()
    finally: s.close()
if __name__ == '__main__': main()
