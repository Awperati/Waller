"""Follows the music player that is playing, through the MPRIS standard."""
import base64, colorsys, hashlib, io, threading, urllib.parse, urllib.request
import dbus
from gi.repository import GLib
from .library import cache_dir

P = 'org.mpris.MediaPlayer2.'
def lum(c): return 0.2126*c[0] + 0.7152*c[1] + 0.0722*c[2]
def palette(im):
    """Five colours from cover art: three main ones, one for text, one with strong contrast."""
    q = im.convert('RGB').resize((64, 64)).quantize(8); pal = q.getpalette(); cs = [tuple(v/255 for v in pal[i*3:i*3+3]) for n, i in sorted(q.getcolors(), reverse=True)]
    main = cs[0]; rest = sorted(cs[1:] or [main], key=lambda c: -(colorsys.rgb_to_hsv(*c)[1] + sum(abs(a-b) for a, b in zip(c, main)))); second = rest[0]; third = rest[1] if len(rest) > 1 else second
    strong = (0, 0, 0) if lum(main) > 0.45 else (1, 1, 1); text = max(cs, key=lambda c: abs(lum(c)-lum(main)))
    if abs(lum(text)-lum(main)) < 0.35: text = strong
    return [main, second, third, text, strong]

class Media:
    def __init__(self, bus, changed):
        self.bus, self.changed = bus, changed; self.owners = {}; self.props = {}; self.state = {}; self.art_key = None; self.thumb = ''; self.data_url = ''; self.colors = []; self.active = None
        bus.add_signal_receiver(self.owner, 'NameOwnerChanged', 'org.freedesktop.DBus')
        bus.add_signal_receiver(self.update, 'PropertiesChanged', 'org.freedesktop.DBus.Properties', path='/org/mpris/MediaPlayer2', sender_keyword='sender')
        bus.add_signal_receiver(self.seeked, 'Seeked', P+'Player', path='/org/mpris/MediaPlayer2', sender_keyword='sender')
        for n in bus.list_names():
            if n.startswith(P): self.fetch(str(n))
        GLib.timeout_add(1000, self.tick)
    def fetch(self, name):
        try: self.owners[str(self.bus.get_name_owner(name))] = name; o = dbus.Interface(self.bus.get_object(name, '/org/mpris/MediaPlayer2', introspect=False), 'org.freedesktop.DBus.Properties')
        except dbus.DBusException: return
        def got(p): self.props[name] = dict(p); self.publish()
        o.GetAll(P+'Player', reply_handler=got, error_handler=lambda e: None, timeout=5)
    def owner(self, name, old, new):
        if not name.startswith(P): return
        if old: self.owners.pop(str(old), None); self.props.pop(str(name), None); self.publish()
        if new: self.fetch(str(name))
    def update(self, iface, ch, inv, sender=None):
        n = self.owners.get(str(sender))
        if n and iface == P+'Player': self.props.setdefault(n, {}).update(ch); self.publish()
    def seeked(self, pos, sender=None):
        n = self.owners.get(str(sender))
        if n: self.props.setdefault(n, {})['Position'] = pos; self.publish()
    def pick(self):
        rank = {'Playing': 0, 'Paused': 1}; l = sorted((rank.get(str(p.get('PlaybackStatus')), 2), n != self.active, n) for n, p in self.props.items()); return l[0][2] if l and l[0][0] < 2 else None
    def tick(self):
        n = self.active
        if n and str(self.props.get(n, {}).get('PlaybackStatus')) == 'Playing':
            o = dbus.Interface(self.bus.get_object(n, '/org/mpris/MediaPlayer2', introspect=False), 'org.freedesktop.DBus.Properties')
            def got(v):
                if n in self.props: self.props[n]['Position'] = v; self.publish()
            o.Get(P+'Player', 'Position', reply_handler=got, error_handler=lambda e: None, timeout=2)
        return True
    def publish(self):
        n = self.active = self.pick(); p = self.props.get(n, {}); m = p.get('Metadata') or {}
        def s(k): v = m.get(k); return ', '.join(map(str, v)) if isinstance(v, (list, tuple)) else str(v or '')
        art = s('mpris:artUrl')
        if art != self.art_key: self.art_key = art; self.thumb = self.data_url = ''; self.colors = []; (threading.Thread(target=self.load, args=(art,), daemon=True).start() if art else None)
        st = {'state': {'Playing': 1, 'Paused': 2}.get(str(p.get('PlaybackStatus')), 0), 'title': s('xesam:title'), 'artist': s('xesam:artist'), 'album': s('xesam:album'), 'albumArtist': s('xesam:albumArtist') or s('xesam:artist'), 'genres': s('xesam:genre'), 'position': int(p.get('Position') or 0)//1000000, 'duration': int(m.get('mpris:length') or 0)//1000000, 'thumb': self.thumb, 'colors': self.colors}
        if st != self.state: self.state = st; self.changed()
    def load(self, url):
        try:
            from PIL import Image
            if url.startswith('file://'): raw = open(urllib.parse.unquote(url[7:]), 'rb').read(32 << 20)
            elif url.startswith(('https://', 'http://')): raw = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'}), timeout=10).read(32 << 20)
            elif url.startswith('data:'): raw = base64.b64decode(url.split(',', 1)[1])
            else: return
            im = Image.open(io.BytesIO(raw)).convert('RGB'); im.thumbnail((512, 512)); d = cache_dir()/'covers'; d.mkdir(parents=True, exist_ok=True); f = d/(hashlib.sha1(raw).hexdigest()[:16]+'.png'); im.save(f); b = io.BytesIO(); im.save(b, 'PNG')
            for old in sorted(d.glob('*.png'), key=lambda x: x.stat().st_mtime)[:-20]: old.unlink()
            res = str(f), 'data:image/png;base64,'+base64.b64encode(b.getvalue()).decode(), palette(im)
        except Exception: return
        def done():
            if self.art_key == url: self.thumb, self.data_url, self.colors = res; self.publish()
        GLib.idle_add(done)
    def web(self):
        """The same facts in the form web wallpapers expect."""
        s = self.state
        if not s: return {'status': {'enabled': True}}
        o = {'status': {'enabled': True}, 'playback': {'state': s['state']}, 'timeline': {'position': s['position'], 'duration': s['duration']}, 'properties': {'title': s['title'], 'subTitle': '', 'artist': s['artist'], 'albumTitle': s['album'], 'albumArtist': s['albumArtist'], 'genres': s['genres'], 'contentType': 'music'}}
        if self.colors: h = ['#%02x%02x%02x' % tuple(round(v*255) for v in c) for c in self.colors]; o['thumbnail'] = {'thumbnail': self.data_url, **dict(zip(('primaryColor', 'secondaryColor', 'tertiaryColor', 'textColor', 'highContrastColor'), h))}
        return o
