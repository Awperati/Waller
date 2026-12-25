"""Adds your own wallpapers from local files. Nothing is uploaded anywhere."""
import hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path
from .library import data_dir, read_json

VIDEO = {'.mp4', '.webm', '.mkv', '.mov', '.avi', '.m4v', '.gif', '.wmv'}
IMAGE = {'.png', '.jpg', '.jpeg', '.webp', '.bmp', '.tif', '.tiff'}

def added_dir(): return data_dir()/'wallpapers'       # copies made by "waller add"
def linked_dir(): return data_dir()/'linked'          # made from watched folders, points at your files

def kind_of(p):
    """What a file or folder can become, or an empty string."""
    p = Path(p)
    if p.is_dir():
        if (p/'project.json').is_file(): return 'project'
        if (p/'scene.pkg').is_file(): return 'package'
        return 'web' if (p/'index.html').is_file() else ''
    e = p.suffix.lower()
    return 'video' if e in VIDEO else 'image' if e in IMAGE else 'package' if e == '.pkg' else 'web' if e in ('.html', '.htm') else 'zip' if e == '.zip' else ''

def slug(name): return re.sub(r'[^A-Za-z0-9]+', '-', name).strip('-').lower()[:40] or 'wallpaper'

def new_dir(root, name):
    root.mkdir(parents=True, exist_ok=True); base = slug(name); n = 1; d = root/f'my-{base}'
    while d.exists(): n += 1; d = root/f'my-{base}-{n}'
    d.mkdir(); return d

def write(p, obj): p.parent.mkdir(parents=True, exist_ok=True); p.write_text(json.dumps(obj, indent=2, ensure_ascii=False))

def thumbnail(src, out):
    r = subprocess.run(['ffmpeg', '-v', 'quiet', '-y', '-ss', '1', '-i', str(src), '-frames:v', '1', '-vf', 'scale=512:-2', str(out)], stdin=subprocess.DEVNULL)
    if r.returncode or not out.exists(): subprocess.run(['ffmpeg', '-v', 'quiet', '-y', '-i', str(src), '-frames:v', '1', '-vf', 'scale=512:-2', str(out)], stdin=subprocess.DEVNULL)

def build(d, src, title, link):
    """Fills folder d with a wallpaper made from one media file."""
    def put(a, b):
        b.parent.mkdir(parents=True, exist_ok=True); os.symlink(Path(a).resolve(), b) if link else shutil.copy2(a, b)
    kind = kind_of(src); project = {'title': title, 'preview': 'preview.jpg', 'general': {'properties': {}}}
    if kind == 'video':
        f = 'video' + src.suffix.lower(); put(src, d/f); thumbnail(src, d/'preview.jpg'); project |= {'type': 'video', 'file': f}
    elif kind == 'image':
        from PIL import Image, ImageOps
        with Image.open(src) as raw:
            im = ImageOps.exif_transpose(raw).convert('RGBA'); w, h = im.size; (d/'materials').mkdir(); im.save(d/'materials/picture.png', compress_level=1)
            im = im.convert('RGB'); im.thumbnail((512, 512)); im.save(d/'preview.jpg')
        write(d/'models/picture.json', {'autosize': True, 'material': 'materials/picture.json'})
        write(d/'materials/picture.json', {'passes': [{'blending': 'normal', 'cullmode': 'nocull', 'depthtest': 'disabled', 'depthwrite': 'disabled', 'shader': 'genericimage2', 'textures': ['picture']}]})
        write(d/'scene.json', {'camera': {'center': '0 0 -1', 'eye': '0 0 0', 'up': '0 1 0'}, 'general': {'clearcolor': '0 0 0', 'orthogonalprojection': {'width': w, 'height': h}}, 'objects': [{'id': 1, 'name': 'Picture', 'image': 'models/picture.json', 'origin': f'{w/2} {h/2} 0', 'size': f'{w} {h}', 'scale': '1 1 1', 'angles': '0 0 0', 'visible': True}]})
        project |= {'type': 'scene', 'file': 'scene.json'}
    write(d/'project.json', project)

def finish_folder(d, title):
    """Gives a copied folder a project.json when it has none."""
    p = read_json(d/'project.json')
    if not isinstance(p, dict):
        if (d/'scene.pkg').is_file(): p = {'type': 'scene', 'file': 'scene.json'}
        elif (d/'index.html').is_file(): p = {'type': 'web', 'file': 'index.html'}
        else: raise ValueError('that folder has no project.json, scene.pkg or index.html')
        p |= {'title': title, 'general': {'properties': {}}}
    if title and not p.get('title'): p['title'] = title
    write(d/'project.json', p)

def add(path, title=None, depth=0):
    """Copies a wallpaper into Waller's own library. Returns the new names."""
    src = Path(path).expanduser().resolve()
    if not src.exists(): raise ValueError(f'{path} does not exist')
    kind = kind_of(src)
    if not kind and src.is_dir():
        out = []
        for p in sorted(src.iterdir()):
            if p.name.startswith('.'): continue
            if kind_of(p): out += add(p)
            elif p.is_dir() and not p.is_symlink() and depth < 3: out += add(p, None, depth+1)
        if not out and not depth: raise ValueError(f'no wallpapers, videos, pictures or web pages were found in {path}')
        return out
    if not kind: raise ValueError(f'{src.name} is not a video, picture, web page, scene.pkg, zip or wallpaper folder')
    if src.is_dir() and (src in added_dir().resolve().parents or src == added_dir().resolve()): raise ValueError('that folder contains the Waller library itself')
    name = title or (src.stem if src.is_file() else src.name); d = new_dir(added_dir(), name)
    try:
        if src.is_dir(): shutil.copytree(src, d, dirs_exist_ok=True); finish_folder(d, name)
        elif kind == 'zip':
            with zipfile.ZipFile(src) as z:
                if sum(i.file_size for i in z.infolist()) > 20 << 30: raise ValueError('that zip unpacks to more than 20 GB')
                z.extractall(d)
            kids = list(d.iterdir())
            if not kind_of(d) and len(kids) == 1 and kids[0].is_dir():
                t = kids[0].rename(d/'.unpacked')
                for k in list(t.iterdir()): k.rename(d/k.name)
                t.rmdir()
            finish_folder(d, name)
        elif kind == 'package': shutil.copy2(src, d/'scene.pkg'); finish_folder(d, name)
        elif kind == 'web': shutil.copy2(src, d/'index.html'); finish_folder(d, name)
        else: build(d, src, name, False)
        if title: p = read_json(d/'project.json'); p['title'] = title; write(d/'project.json', p)
    except BaseException: shutil.rmtree(d, ignore_errors=True); raise   # only the folder made above
    return [d.name]

def remove(name):
    """Moves one wallpaper that was added here to the trash."""
    d = added_dir()/name
    if not name or '/' in name or name.startswith('.') or not d.is_dir(): raise ValueError('only wallpapers you added yourself can be removed here')
    if subprocess.run(['gio', 'trash', str(d)], capture_output=True).returncode: raise ValueError('the trash did not accept it')

def sync_folder(folder):
    """Makes a wallpaper for each loose video or picture in a watched folder. Yields wallpaper folders."""
    folder = Path(folder).expanduser(); root = linked_dir(); seen = set()
    if not folder.is_dir(): return
    if kind_of(folder) in ('project',): yield folder; return
    for p in sorted(folder.iterdir()):
        k = kind_of(p)
        if k == 'project': yield p; continue
        if k not in ('video', 'image', 'web', 'package'): continue
        try: st = p.stat()
        except OSError: continue
        d = root/f"my-{slug(p.stem)}-{hashlib.sha1(f'{p.resolve()}:{st.st_mtime_ns}'.encode()).hexdigest()[:8]}"
        if not (d/'project.json').is_file():
            d.mkdir(parents=True, exist_ok=True)
            try:
                if p.is_dir() or k in ('web', 'package'):
                    for c in (p.iterdir() if p.is_dir() else [p]):
                        t = d/(c.name if p.is_dir() else 'index.html' if k == 'web' else 'scene.pkg')
                        if not t.is_symlink(): os.symlink(c.resolve(), t)
                    finish_folder(d, p.stem)
                else: build(d, p, p.stem, True)
            except (OSError, ValueError): shutil.rmtree(d, ignore_errors=True); continue
        yield d
