"""Finds installed wallpapers and works out their settings. Never writes to Steam's folders."""
import html, json, os, re
from pathlib import Path

HOME = Path.home()
STEAM = [HOME/'.local/share/Steam', HOME/'.steam/steam', HOME/'.var/app/com.valvesoftware.Steam/.local/share/Steam', HOME/'snap/steam/common/.local/share/Steam']

def config_dir(): return Path(os.environ.get('XDG_CONFIG_HOME') or HOME/'.config')/'waller'
def data_dir(): return Path(os.environ.get('WALLER_DATA') or Path(os.environ.get('XDG_DATA_HOME') or HOME/'.local/share')/'waller')
def cache_dir(): return Path(os.environ.get('XDG_CACHE_HOME') or HOME/'.cache')/'waller'

def read_json(p):
    try: return json.loads(Path(p).read_text(encoding='utf-8-sig'), strict=False)
    except (OSError, ValueError): return None

def steam_libraries():
    out = []
    for root in STEAM:
        try: text = (root/'steamapps/libraryfolders.vdf').read_text(errors='replace')
        except OSError: text = ''
        for p in [str(root)] + [m.replace('\\\\', '\\') for m in re.findall(r'"path"\s+"([^"]+)"', text)]:
            q = Path(p).resolve()
            if (q/'steamapps').is_dir() and q not in out: out.append(q)
    return out

class Wallpaper:
    def __init__(self, path, project):
        self.path = Path(path); self.project = project; self.id = self.path.name; self.title = str(project.get('title') or self.id)
        self.base = self.path; self.base_project = project; self.preset = project.get('preset') if isinstance(project.get('preset'), dict) else {}
        self.missing = ''; self.added = self.mine = False
    def resolve(self, lib):
        dep = str(self.project.get('dependency') or '')
        if self.project.get('file') or not dep: return self
        d = lib.items.get(dep)
        if d: d.resolve(lib); self.base, self.base_project = d.base, d.base_project
        else: self.missing = f'needs wallpaper {dep}, which is not installed'
        return self
    @property
    def file(self): return str(self.base_project.get('file') or '')
    @property
    def type(self):
        t = str(self.base_project.get('type') or '').lower()
        if not t:
            e = self.file.lower().rsplit('.', 1)[-1]; t = {'json': 'scene', 'html': 'web', 'htm': 'web', 'mp4': 'video', 'webm': 'video', 'mkv': 'video'}.get(e, 'unknown')
        return t
    @property
    def preview(self):
        p = self.path/str(self.project.get('preview') or 'preview.jpg'); return p if p.is_file() else None
    @property
    def tags(self): return self.project.get('tags') or []
    def properties(self):
        g = self.base_project.get('general') or {}; p = g.get('properties') or {}
        return {k: dict(v) for k, v in sorted(p.items(), key=lambda kv: (kv[1].get('order', kv[1].get('index', 0)) or 0)) if isinstance(v, dict)}
    def local_value(self, prop, value):
        """Presets keep pictures next to themselves, so turn those names into full paths."""
        if prop.get('type') in ('file', 'scenetexture', 'directory') and isinstance(value, str) and value and not value.startswith('/'):
            for b in (self.path, self.base):
                if (b/value).exists(): return str(b/value)
        return value
    def overrides(self, user):
        props = self.properties(); out = {}
        for src in (self.preset, user or {}):
            for k, v in src.items():
                if v is None or (k not in props and not k.startswith('wec_') and k != 'rate'): continue
                out[k] = self.local_value(props.get(k, {}), v)
        return out
    def effective(self, user):
        props = self.properties(); o = self.overrides(user)
        for k, p in props.items():
            if k in o: p['value'] = o[k]
        return props
    def supports_audio(self): return bool((self.base_project.get('general') or {}).get('supportsaudioprocessing'))

class Library:
    def __init__(self, extra=()):
        self.items = {}; self.assets = None; self.engine = None; dirs = []
        for s in steam_libraries():
            e = s/'steamapps/common/wallpaper_engine'
            if (e/'assets').is_dir() and not self.engine: self.engine, self.assets = e, e/'assets'
            dirs += [e/'projects/defaultprojects', e/'projects/myprojects', e/'projects/backup', s/'steamapps/workshop/content/431960']
        from . import local
        for d in dirs + [local.added_dir()]:
            if d.is_dir():
                for p in sorted(d.iterdir()): self.put(p, d == local.added_dir())
        for f in extra:
            for p in local.sync_folder(f): self.put(p, False, True)
        for w in self.items.values(): w.resolve(self)
        self._ui = None
    def put(self, p, added=False, watched=False):
        j = read_json(p/'project.json')
        if isinstance(j, dict): w = self.items[p.name] = Wallpaper(p, j); w.added = added; w.mine = added or watched
    def get(self, key):
        if key in self.items: return self.items[key]
        p = Path(key).expanduser()
        if p.name == 'project.json': p = p.parent
        j = read_json(p/'project.json') if p.is_dir() else None
        if j: return Wallpaper(p.resolve(), j).resolve(self)
        hits = [w for w in self.items.values() if key.lower() in w.title.lower() or w.id.startswith(key)]
        exact = [w for w in hits if w.title.lower() == key.lower()]
        if len(exact or hits) == 1: return (exact or hits)[0]
        raise KeyError(f'"{key}" matches {len(hits)} wallpapers' if hits else f'no wallpaper called "{key}"')
    def label(self, w, text):
        """Setting names can be keys into the wallpaper's or the engine's translations."""
        text = str(text or ''); loc = (w.base_project.get('general') or {}).get('localization') or {}
        lang = (os.environ.get('LANG') or 'en_US').split('.')[0].replace('_', '-').lower()
        for l in [lang] + [k for k in loc if k.split('-')[0] == lang.split('-')[0]] + ['en-us'] + list(loc):
            if text in (loc.get(l) or {}): return clean(loc[l][text])
        if text.startswith('ui_'):
            if self._ui is None:
                self._ui = {}
                for l in ('en-us', lang): self._ui.update((read_json(self.engine/'locale'/f'ui_{l}.json') or {}) if self.engine else {})
            if text in self._ui: return clean(self._ui[text])
            text = text.removeprefix('ui_browse_properties_').removeprefix('ui_').replace('_', ' ').capitalize()
        return clean(text)

def clean(s): return html.unescape(re.sub(r'\s+', ' ', re.sub(r'<[^>]*>', ' ', str(s)))).strip()

def condition_true(cond, props):
    """Evaluates the small JavaScript conditions that hide settings, without running code."""
    toks = re.findall(r"\s*(===|!==|==|!=|>=|<=|&&|\|\||[()!<>]|-?\d+(?:\.\d+)?|'[^']*'|\"[^\"]*\"|[A-Za-z_][\w.]*)", cond or ''); pos = 0
    if not toks: return True
    def peek(): return toks[pos] if pos < len(toks) else None
    def take():
        nonlocal pos; pos += 1; return toks[pos-1]
    def atom():
        t = take()
        if t == '(':
            v = either()
            if peek() == ')': take()
            return v
        if t == '!': return not atom()
        if t[0] in '\'"': return t[1:-1]
        if t in ('true', 'false'): return t == 'true'
        if re.match(r'-?\d', t): return float(t)
        return (props.get(t.split('.')[0]) or {}).get('value')
    def same(a, b):
        if isinstance(a, bool) and isinstance(b, bool): return a == b
        try: return float(a) == float(b)
        except (TypeError, ValueError): return str(a) == str(b)
    def comp():
        a = atom()
        while peek() in ('==', '===', '!=', '!==', '>', '<', '>=', '<='):
            o, b = take(), atom()
            if o in ('==', '==='): a = same(a, b)
            elif o in ('!=', '!=='): a = not same(a, b)
            else:
                try: x, y = float(a), float(b); a = {'>': x > y, '<': x < y, '>=': x >= y, '<=': x <= y}[o]
                except (TypeError, ValueError): a = False
        return a
    def both():
        v = comp()
        while peek() == '&&': take(); w = comp(); v = v and w
        return v
    def either():
        v = both()
        while peek() == '||': take(); w = both(); v = v or w
        return v
    try: return bool(either())
    except IndexError: return True

def parse_value(prop, text):
    """Turns what someone typed on the command line into the right kind of value."""
    t = prop.get('type')
    if t == 'bool': return str(text).lower() in ('1', 'true', 'yes', 'on')
    if t == 'slider': return float(text)
    if t == 'color':
        m = re.fullmatch(r'#?([0-9a-fA-F]{6})', str(text).strip())
        if m: return ' '.join(f'{int(m[1][i:i+2], 16)/255:.5f}' for i in (0, 2, 4))
        if len(str(text).split()) != 3: raise ValueError('a colour looks like #ff8800')
    if t == 'combo':
        for o in prop.get('options') or []:
            if str(text) in (str(o.get('value')), str(o.get('label'))): return o.get('value')
        raise ValueError('choose one of: ' + ', '.join(str(o.get('value')) for o in prop.get('options') or []))
    if t in ('file', 'scenetexture', 'directory') and text: return str(Path(text).expanduser().resolve())
    return text
