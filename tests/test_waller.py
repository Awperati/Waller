"""Run with: python3 -m unittest discover tests. Needs ffmpeg and Pillow, not Wallpaper Engine."""
import json, os, struct, subprocess, sys, tempfile, unittest, zipfile
from pathlib import Path
from unittest import mock
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from wallerlib import library, local

class Settings(unittest.TestCase):
    P = {'a': {'value': True}, 'n': {'value': 3}, 's': {'value': '2'}}
    def test_conditions(self):
        for c, want in (('a.value == true', True), ("a.value && s.value == '1'", False), ("s.value == 2 || n.value > 5", True), ('!(a.value) || n.value >= 3', True), ('', True), ('missing.value == true', False)): self.assertEqual(library.condition_true(c, self.P), want, c)
    def test_values(self):
        self.assertEqual(library.parse_value({'type': 'color'}, '#ff0000').split()[0], '1.00000'); self.assertIs(library.parse_value({'type': 'bool'}, 'on'), True); self.assertEqual(library.parse_value({'type': 'combo', 'options': [{'label': 'One', 'value': '1'}]}, 'One'), '1')
        with self.assertRaises(ValueError): library.parse_value({'type': 'color'}, 'red')

class Local(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory(); self.d = Path(self.t.name); m = mock.patch.dict(os.environ, {'WALLER_DATA': str(self.d/'data')}); m.start(); self.addCleanup(m.stop); self.addCleanup(self.t.cleanup); m = mock.patch.object(library, 'STEAM', []); m.start(); self.addCleanup(m.stop)
        from PIL import Image
        self.src = self.d/'src'; (self.src/'deep').mkdir(parents=True); Image.new('RGB', (64, 32), 'red').save(self.src/'deep/red pic.png'); (self.src/'page').mkdir(); (self.src/'page/index.html').write_text('hi')
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc=s=64x32:d=2', '-c:v', 'libvpx-vp9', str(self.src/'clip.webm')], check=True)
    def types(self, extra=()): return sorted((w.title, w.type) for w in library.Library(extra).items.values())
    def test_add_folder(self): local.add(self.src); self.assertEqual(self.types(), [('clip', 'video'), ('page', 'web'), ('red pic', 'scene')])
    def test_add_copies(self):
        n = local.add(self.src/'clip.webm', 'Mine')[0]; (self.src/'clip.webm').unlink(); w = library.Library().items[n]; self.assertEqual(w.title, 'Mine'); self.assertTrue((w.base/w.file).is_file()); self.assertTrue(w.preview)
    def test_watch_folder_links(self): self.assertEqual(self.types([self.src]), [('clip', 'video'), ('page', 'web')]); self.assertEqual(len(self.types([self.src])), 2)
    def test_zip(self):
        z = self.d/'w.zip'
        with zipfile.ZipFile(z, 'w') as f: f.writestr('Thing/project.json', json.dumps({'title': 'Zipped', 'type': 'web', 'file': 'index.html'})); f.writestr('Thing/index.html', 'x')
        local.add(z); self.assertEqual(self.types(), [('Zipped', 'web')])
    def test_package(self): p = self.d/'scene.pkg'; p.write_bytes(struct.pack('<i', 8)+b'PKGV0001'+struct.pack('<i', 0)); local.add(p, 'Packed'); self.assertEqual(self.types(), [('Packed', 'scene')])
    def test_bad_input_leaves_nothing(self):
        (self.d/'x.txt').write_text('no')
        with self.assertRaises(ValueError): local.add(self.d/'x.txt')
        (self.d/'bad.zip').write_text('no')
        with self.assertRaises(Exception): local.add(self.d/'bad.zip')
        self.assertEqual(self.types(), []); self.assertFalse(any(local.added_dir().iterdir()) if local.added_dir().exists() else False)
    def test_remove_refuses_paths(self):
        local.add(self.src/'clip.webm')
        for n in ('../src', '', '.', 'nothing'):
            with self.assertRaises(ValueError): local.remove(n)
    def test_preset(self):
        a = local.added_dir(); (a/'base').mkdir(parents=True); (a/'base/project.json').write_text(json.dumps({'title': 'Base', 'type': 'web', 'file': 'i.html', 'general': {'properties': {'c': {'type': 'bool', 'value': False}, 'f': {'type': 'file'}}}})); (a/'pre/files').mkdir(parents=True); (a/'pre/files/x.png').write_text(''); (a/'pre/project.json').write_text(json.dumps({'title': 'Pre', 'dependency': 'base', 'preset': {'c': True, 'f': 'files/x.png', 'gone': 1}}))
        w = library.Library().items['pre']; self.assertEqual(w.type, 'web'); self.assertEqual(w.overrides({}), {'c': True, 'f': str(a/'pre/files/x.png')})

class Parallax(unittest.TestCase):
    def test_choice_reaches_renderer(self):
        w = library.Wallpaper('/nowhere', {'title': 'S', 'type': 'scene', 'file': 'scene.json', 'general': {'properties': {}}})
        self.assertEqual(w.overrides({'wec_parallax': 1, 'wec_parallaxstrength': 40}), {'wec_parallax': 1, 'wec_parallaxstrength': 40})
    def test_strength_shows_only_when_on(self):
        c = 'wec_parallax.value == 1'
        self.assertTrue(library.condition_true(c, {'wec_parallax': {'value': 1}}))
        for v in (0, 2): self.assertFalse(library.condition_true(c, {'wec_parallax': {'value': v}}))
if __name__ == '__main__': unittest.main()
