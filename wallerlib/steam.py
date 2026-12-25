"""Browses and subscribes to Workshop wallpapers through the Steam client, the way Wallpaper Engine does.

It needs libsteam_api.so from Valve's Steamworks SDK, which Waller may not ship: `waller steam-sdk ZIP` copies it in.
The Steam calls run in their own process, `python -m wallerlib.steam`, because Steam shows Wallpaper Engine as
running for as long as that process lives. It reads one JSON request per line and writes one JSON answer per line.
"""
import ctypes as C, json, os, re, select, struct, sys, time, zipfile
from pathlib import Path
from .library import data_dir

APP = 431960
SORTS = {'trend': 3, 'popular': 12, 'new': 1, 'votes': 0, 'relevance': 11}   # EUGCQuery values
TYPES = ('Scene', 'Video', 'Web')
# Offsets inside SteamUGCDetails_t (9772 bytes, packed to 4 on Linux), checked against SDK 1.65 with offsetof.
DETAILS, QUERY_DONE = 9772, 280
CALL_DONE, CB_QUERY, CB_SUBSCRIBE, CB_UNSUBSCRIBE = 703, 3401, 1313, 1315
SUBSCRIBED, INSTALLED, NEEDS_UPDATE, DOWNLOADING, PENDING = 1, 4, 8, 16, 32

def lib_path():
    """Where Waller keeps its copy of libsteam_api.so, or None when there is none yet."""
    for p in (os.environ.get('WALLER_STEAM_API'), data_dir()/'steam/libsteam_api.so'):
        if p and Path(p).is_file(): return Path(p)
    return None

def install_sdk(path):
    """Copies the 64-bit Linux libsteam_api.so out of a Steamworks SDK zip or folder. Returns where it went."""
    path = Path(path).expanduser(); out = data_dir()/'steam/libsteam_api.so'; want = 'redistributable_bin/linux64/libsteam_api.so'
    if path.is_dir(): src = next(iter(sorted(path.rglob(want))), None); data = src.read_bytes() if src else None
    elif zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as z: name = next((n for n in z.namelist() if n.endswith(want)), None); data = z.read(name) if name else None
    elif path.name == 'libsteam_api.so': data = path.read_bytes()
    else: raise ValueError(f'{path} is not a Steamworks SDK zip or folder')
    if not data or data[:4] != b'\x7fELF': raise ValueError(f'{path} has no 64-bit Linux libsteam_api.so in it')
    out.parent.mkdir(parents=True, exist_ok=True); tmp = out.with_suffix('.tmp'); tmp.write_bytes(data); tmp.chmod(0o755); tmp.replace(out); return out

def text(raw, a, b): return raw[a:b].split(b'\0', 1)[0].decode('utf-8', 'replace')
def plain(s):
    """Workshop descriptions use BBCode such as [b] and [url=...]; keep only the words."""
    return re.sub(r'\n{3,}', '\n\n', re.sub(r'\[/?[a-z0-9*]+(=[^\]]*)?\]', '', s.replace('\r', ''), flags=re.I)).strip()

def parse_details(raw):
    """Turns one SteamUGCDetails_t into the fields the Discover page shows."""
    fid, result = struct.unpack_from('<Qi', raw, 0); tags = [t for t in text(raw, 8183, 9208).split(',') if t]
    up, down, score = struct.unpack_from('<IIf', raw, 9748); size, = struct.unpack_from('<Q', raw, 9764); legacy, = struct.unpack_from('<i', raw, 9484)
    updated, = struct.unpack_from('<I', raw, 8168); banned = raw[8180] != 0
    return {'id': str(fid), 'ok': result == 1 and not banned, 'title': text(raw, 24, 153), 'description': plain(text(raw, 153, 8153)), 'tags': tags,
            'type': next((t for t in tags if t in TYPES), ''), 'rating': next((t for t in tags if t in ('Everyone', 'Questionable', 'Mature')), ''),
            'up': up, 'down': down, 'score': round(score, 3), 'size': size or max(legacy, 0), 'updated': updated}

def state_of(bits, done=0, total=0):
    return {'subscribed': bool(bits & SUBSCRIBED), 'installed': bool(bits & INSTALLED) and not bits & NEEDS_UPDATE,
            'downloading': bool(bits & (DOWNLOADING | PENDING | NEEDS_UPDATE)) and bool(bits & SUBSCRIBED), 'progress': round(done/total, 3) if total else 0}

class SteamError(Exception): pass

class Steam:
    def __init__(self, lib):
        os.environ['SteamAppId'] = os.environ['SteamGameId'] = str(APP)
        L = self.L = C.CDLL(str(lib)); u64, u32, b, vp, i32 = C.c_uint64, C.c_uint32, C.c_bool, C.c_void_p, C.c_int32
        def f(n, res, *args): fn = getattr(L, n); fn.restype = res; fn.argtypes = list(args); return fn
        init = f('SteamAPI_InitFlat', C.c_int, C.c_char_p); self.shutdown = f('SteamAPI_Shutdown', None)
        self.run_frame = f('SteamAPI_ManualDispatch_RunFrame', None, i32); self.next_cb = f('SteamAPI_ManualDispatch_GetNextCallback', b, i32, vp)
        self.free_cb = f('SteamAPI_ManualDispatch_FreeLastCallback', None, i32); self.call_result = f('SteamAPI_ManualDispatch_GetAPICallResult', b, i32, u64, vp, C.c_int, C.c_int, C.POINTER(b))
        u = lambda n, res, *a: f('SteamAPI_ISteamUGC_' + n, res, vp, *a)
        self.create = u('CreateQueryAllUGCRequestPage', u64, C.c_int, C.c_int, u32, u32, u32); self.send = u('SendQueryUGCRequest', u64, u64); self.release = u('ReleaseQueryUGCRequest', b, u64)
        self.search = u('SetSearchText', b, u64, C.c_char_p); self.need_tag = u('AddRequiredTag', b, u64, C.c_char_p); self.skip_tag = u('AddExcludedTag', b, u64, C.c_char_p)
        self.trend_days = u('SetRankedByTrendDays', b, u64, u32); self.cached = u('SetAllowCachedResponse', b, u64, u32); self.long_text = u('SetReturnLongDescription', b, u64, b)
        self.result = u('GetQueryUGCResult', b, u64, u32, vp); self.preview = u('GetQueryUGCPreviewURL', b, u64, u32, C.c_char_p, u32); self.stat = u('GetQueryUGCStatistic', b, u64, u32, C.c_int, C.POINTER(u64))
        self.sub = u('SubscribeItem', u64, u64); self.unsub = u('UnsubscribeItem', u64, u64); self.bits = u('GetItemState', u32, u64); self.info = u('GetItemDownloadInfo', b, u64, C.POINTER(u64), C.POINTER(u64))
        err = C.create_string_buffer(1024)
        if init(err) != 0: raise SteamError(err.value.decode('utf-8', 'replace') or 'Steam could not be reached')
        f('SteamAPI_ManualDispatch_Init', None)(); self.pipe = f('SteamAPI_GetHSteamPipe', i32)(); self.ugc = f('SteamAPI_SteamUGC_v021', vp)(); self.pending = {}
    def state(self, fid):
        done, total = C.c_uint64(), C.c_uint64(); bits = self.bits(self.ugc, int(fid)); self.info(self.ugc, int(fid), C.byref(done), C.byref(total)); return state_of(bits, done.value, total.value)
    def query(self, req, done):
        words = str(req.get('text') or '').strip(); sort = req.get('sort') or 'trend'
        if words and sort == 'trend': sort = 'relevance'
        q = self.create(self.ugc, SORTS.get(sort, 3), 0, APP, APP, max(1, int(req.get('page') or 1)))
        if q == 0xffffffffffffffff: return done({'error': 'Steam would not start the search'})
        if words: self.search(self.ugc, q, words.encode())
        if sort == 'trend': self.trend_days(self.ugc, q, int(req.get('days') or 7))
        if req.get('type') in TYPES: self.need_tag(self.ugc, q, req['type'].encode())
        for t in ['Application'] + ([] if req.get('mature') else ['Mature']): self.skip_tag(self.ugc, q, t.encode())
        self.long_text(self.ugc, q, True); self.cached(self.ugc, q, 60)
        def got(raw):
            try:
                if raw is None: return done({'error': 'Steam did not answer the search'})
                res, n, total = struct.unpack_from('<iII', raw, 8)
                if res != 1: return done({'error': f'Steam answered the search with error {res}'})
                items, d, url, subs = [], C.create_string_buffer(DETAILS), C.create_string_buffer(1024), C.c_uint64()
                for i in range(n):
                    if not self.result(self.ugc, q, i, d): continue
                    it = parse_details(d.raw)
                    if not it['ok'] or it['type'] not in TYPES: continue
                    url.value = b''; self.preview(self.ugc, q, i, url, 1024); subs.value = 0; self.stat(self.ugc, q, i, 0, C.byref(subs))
                    it.update(preview=url.value.decode(), subscribers=subs.value, **self.state(it['id'])); items.append(it)
                done({'items': items, 'total': total, 'page': max(1, int(req.get('page') or 1)), 'returned': n})
            finally: self.release(self.ugc, q)
        self.wait(self.send(self.ugc, q), CB_QUERY, QUERY_DONE, got)
    def change(self, fid, on, done):
        def got(raw):
            res = struct.unpack_from('<i', raw, 0)[0] if raw else 0
            done({'id': str(fid), **self.state(fid)} if res == 1 else {'error': f'Steam refused (error {res})', 'id': str(fid)})
        self.wait((self.sub if on else self.unsub)(self.ugc, int(fid)), CB_SUBSCRIBE if on else CB_UNSUBSCRIBE, 12, got)
    def wait(self, call, cb, size, done): self.pending[call] = (cb, size, done, time.time())
    def pump(self):
        self.run_frame(self.pipe); msg = C.create_string_buffer(20)
        while self.next_cb(self.pipe, msg):
            icb, = struct.unpack_from('<i', msg, 4); pub, = struct.unpack_from('<Q', msg, 8); job = None
            if icb == CALL_DONE:
                call, = struct.unpack_from('<Q', C.string_at(pub, 16), 0); job = self.pending.pop(call, None)
                if job:
                    out, failed = C.create_string_buffer(job[1]), C.c_bool()
                    ok = self.call_result(self.pipe, call, out, job[1], job[0], C.byref(failed)); raw = out.raw if ok and not failed.value else None
            self.free_cb(self.pipe)
            if job: job[2](raw)
        for call, job in list(self.pending.items()):
            if time.time() - job[3] > 30: self.pending.pop(call); job[2](None)

def serve(inp=sys.stdin, out=sys.stdout):
    def say(x): out.write(json.dumps(x) + '\n'); out.flush()
    lib = lib_path()
    if not lib: return say({'event': 'nolib'})
    try: s = Steam(lib)
    except (OSError, SteamError, AttributeError) as e: return say({'event': 'error', 'error': str(e)})
    say({'event': 'ready'})
    try:
        while True:
            if select.select([inp], [], [], 0.05)[0]:
                line = inp.readline()
                if not line: break
                try: r = json.loads(line)
                except ValueError: continue
                n = r.get('n'); reply = lambda x, n=n: say({'n': n, **x})
                if r.get('cmd') == 'query': s.query(r, reply)
                elif r.get('cmd') in ('subscribe', 'unsubscribe'): s.change(r.get('id'), r['cmd'] == 'subscribe', reply)
                elif r.get('cmd') == 'state': reply({'states': {str(i): s.state(i) for i in r.get('ids') or [] if str(i).isdigit()}})
                elif r.get('cmd') == 'quit': break
            s.pump()
    finally: s.shutdown()

if __name__ == '__main__': serve()
