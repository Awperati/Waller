"""The waller command."""
import argparse, json, os, subprocess, sys
import dbus
from . import local
from .client import Client, ROOT
from .daemon import DEFAULTS, find, outputs
from .library import Library, condition_true, config_dir, parse_value, read_json

def folders(): return ((read_json(config_dir()/'config.json') or {}).get('options') or {}).get('folders') or []
def settings_of(wid): return ((read_json(config_dir()/'config.json') or {}).get('properties') or {}).get(wid) or {}

def main():
    p = argparse.ArgumentParser(prog='waller', description='Plays Wallpaper Engine wallpapers on the Linux desktop.'); s = p.add_subparsers(dest='cmd', metavar='command')
    def c(n, h, *a):
        q = s.add_parser(n, help=h, description=h)
        for x in a: q.add_argument(*x[0], **x[1])
    A = lambda *n, **k: (n, k); W = A('wallpaper', help='number, name or folder')
    M = A('-m', '--monitor', default='*', help='monitor name, for example DP-1 (default: all)')
    c('window', 'open the picker window (also the default)'); c('list', 'show installed wallpapers', A('search', nargs='?', default=''), A('--json', action='store_true'))
    c('set', 'show a wallpaper', W, M); c('playlist', 'change wallpaper on a timer', A('wallpapers', nargs='+'), M, A('--minutes', type=int, default=30), A('--shuffle', action='store_true')); c('next', 'go to the next wallpaper in the playlist')
    c('stop', 'stop, and put the old desktop background back'); c('start', 'show the last wallpapers again'); c('pause', 'freeze wallpapers'); c('resume', 'continue after pause'); c('status', 'show what is running'); c('monitors', 'show monitor names')
    c('settings', "show a wallpaper's own settings", W); c('change', "change one of a wallpaper's settings", W, A('setting'), A('value')); c('reset', "put a wallpaper's settings back", W)
    c('option', 'show or change general options', A('name', nargs='?', choices=[k for k in DEFAULTS if k != 'folders']), A('value', nargs='?'))
    c('add', 'copy your own video, picture, web page, scene.pkg, zip or folder into Waller', A('path', nargs='+'), A('--title')); c('remove', 'move a wallpaper you added to the trash', W)
    c('folder', 'watch a folder of your own files without copying them', A('action', choices=['add', 'remove', 'list']), A('path', nargs='?')); c('workshop', 'open the Wallpaper Engine Workshop in Steam')
    c('steam-sdk', "copy libsteam_api.so out of Valve's Steamworks SDK, for the Discover page", A('path', help='the SDK zip or folder'))
    c('preview', 'try a wallpaper in a window', W, A('--size', default='1280x720')); c('quit', 'end the background service'); c('daemon', 'run the background service here (started automatically)')
    a = p.parse_args(); cmd = a.cmd or 'window'
    try: return run(cmd, a)
    except (KeyError, ValueError) as e: sys.exit('waller: ' + str(e.args[0] if e.args else e))
    except dbus.DBusException as e: sys.exit('waller: ' + str(e.get_dbus_message()))
    except BrokenPipeError: os._exit(0)

def run(cmd, a):
    if cmd == 'window': from .gui import main as m; return m()
    if cmd == 'daemon': from .daemon import main as m; return m()
    if cmd == 'workshop': return subprocess.run(['xdg-open', 'steam://url/SteamWorkshopPage/431960']).returncode
    if cmd == 'steam-sdk': from .steam import install_sdk; print(f'Copied it to {install_sdk(a.path)}. Discover can talk to Steam now.'); return
    if cmd == 'monitors':
        from .daemon import backend, x11_outputs
        for o in x11_outputs() if backend() == 'x11' else outputs(): print(f"{o['name']}\t{o['w']}x{o['h']}")
        return
    if cmd == 'add':
        for x in a.path:
            for n in local.add(x, a.title): print('added', n)
        cl = Client(start=False); cl.running and cl.Reload(); return
    lib = Library(folders())
    if cmd == 'list':
        l = [w for w in lib.items.values() if a.search.lower() in w.title.lower() or a.search in w.id]
        if a.json: print(json.dumps([{'id': w.id, 'title': w.title, 'type': w.type, 'folder': str(w.path), 'problem': w.missing} for w in l], ensure_ascii=False, indent=2)); return
        for w in l: print(f"{w.id:<24} {w.type:<8} {w.title}{'  ('+w.missing+')' if w.missing else ''}")
        return
    if cmd in ('settings', 'preview', 'change', 'reset', 'set', 'remove'): w = lib.get(a.wallpaper)
    if cmd == 'settings':
        pr = w.effective(settings_of(w.id))
        for k, q in pr.items():
            if q.get('type') in ('group', 'text', None) or not condition_true(q.get('condition'), pr): continue
            o = '  [' + ', '.join(str(x.get('value')) for x in q.get('options') or []) + ']' if q.get('type') == 'combo' else f"  [{q.get('min')} to {q.get('max')}]" if q.get('type') == 'slider' else ''
            print(f"{k:<28} {str(q.get('value')):<30} {lib.label(w, q.get('text'))}{o}")
        return
    if cmd == 'remove': local.remove(w.id); print('moved to the trash:', w.title); cl = Client(start=False); cl.running and cl.Reload(); return
    if cmd == 'preview':
        if w.missing: raise ValueError(w.missing)
        if w.type == 'web': return preview_web(w)
        return subprocess.run([find('waller-scene'), '--assets', str(lib.assets or ''), '--size', a.size, '--props', json.dumps(w.overrides(settings_of(w.id))), str(w.base)], stdin=subprocess.DEVNULL).returncode
    if cmd in ('stop', 'quit', 'pause', 'resume', 'status', 'next'):
        cl = Client(start=False)
        if not cl.running: print('Waller is not running.'); return
    else: cl = Client()
    if not cl.running: raise ValueError('the background service did not start')
    if cmd == 'set':
        if w.missing: raise ValueError(w.missing)
        if w.type not in ('scene', 'video', 'web'): raise ValueError(f'"{w.title}" is a Windows program, which Waller cannot run')
        cl.Reload(); cl.show(a.monitor, w.id); print(f'showing {w.title}')
    elif cmd == 'playlist': cl.playlist(a.monitor, [lib.get(x).id for x in a.wallpapers], a.minutes, a.shuffle)
    elif cmd == 'next': cl.Next()
    elif cmd == 'stop': cl.stop()
    elif cmd == 'start':
        cl.Stop(False); st = cl.state()
        if st['plasma']:
            for n in st['screens']: cl.plasma_on(n)
    elif cmd in ('pause', 'resume'): cl.Pause(cmd == 'pause')
    elif cmd == 'quit': cl.Quit()
    elif cmd == 'status':
        for n, r in cl.state()['running'].items(): t = lib.items.get(r['wallpaper'] or ''); print(f"{n}: {t.title if t else 'nothing'}{' (paused)' if r['paused'] else ''}")
    elif cmd == 'change':
        pr = w.properties(); q = pr.get(a.setting)
        if not q and not (a.setting.startswith('wec_') or a.setting == 'rate'): raise ValueError(f'"{w.title}" has no setting called {a.setting}')
        cl.SetProperty(w.id, a.setting, json.dumps(parse_value(q or {'type': 'slider'}, a.value)))
    elif cmd == 'reset': cl.ResetProperties(w.id)
    elif cmd == 'option':
        if a.value is None:
            for k, v in cl.state()['options'].items():
                if k != 'folders' and a.name in (None, k): print(k, json.dumps(v))
            return
        d = DEFAULTS[a.name]; v = a.value
        if isinstance(d, bool): v = v.lower() in ('1', 'true', 'yes', 'on')
        elif isinstance(d, int): v = int(v)
        elif v not in {'fit': ('cover', 'contain', 'stretch'), 'pause': ('never', 'maximized', 'fullscreen')}[a.name]: raise ValueError('choose never, maximized or fullscreen' if a.name == 'pause' else 'choose cover, contain or stretch')
        cl.Option(a.name, json.dumps(v))
    elif cmd == 'folder':
        l = cl.state()['options']['folders']
        if a.action == 'list': print('\n'.join(l)); return
        if not a.path: raise ValueError('name a folder')
        f = os.path.realpath(os.path.expanduser(a.path))
        if a.action == 'add' and not os.path.isdir(f): raise ValueError(f'{a.path} is not a folder')
        l = [x for x in l if x != f] + ([f] if a.action == 'add' else []); cl.Option('folders', json.dumps(l))

def preview_web(w):
    from .daemon import NAME; from pathlib import Path; from .daemon import file_url
    page = {'page': file_url(w.base/w.file), 'bridge': 'window.__waller={mouse(){},pause(){}};' + "{let l;const P=%s;Object.defineProperty(window,'wallpaperPropertyListener',{configurable:true,get:()=>l,set:v=>{l=v;setTimeout(()=>v.applyUserProperties&&v.applyUserProperties(P),0)}});for(const n of ['wallpaperRegisterAudioListener','wallpaperRegisterMediaStatusListener','wallpaperRegisterMediaPropertiesListener','wallpaperRegisterMediaThumbnailListener','wallpaperRegisterMediaPlaybackListener','wallpaperRegisterMediaTimelineListener'])window[n]=()=>{};window.wallpaperMediaIntegration={PLAYBACK_STOPPED:0,PLAYBACK_PLAYING:1,PLAYBACK_PAUSED:2};window.wallpaperRequestRandomFileForProperty=()=>{};}" % json.dumps(w.effective(settings_of(w.id)))}
    q = subprocess.Popen([sys.executable, '-m', 'wallerlib.webview'], cwd=ROOT, stdin=subprocess.PIPE, text=True); q.stdin.write(json.dumps(page)+'\n'); q.stdin.flush()
    try: return q.wait()
    except KeyboardInterrupt: q.terminate()
if __name__ == '__main__': main()
