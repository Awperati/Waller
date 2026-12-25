"""The picker window: browse, choose a monitor, change settings, add your own files."""
import json, os, subprocess, sys
from pathlib import Path
from PySide6.QtCore import QSize, Qt, QThread, QTimer, Signal
from PySide6.QtGui import QColor, QIcon, QPixmap
from PySide6.QtWidgets import (QAbstractItemView, QApplication, QCheckBox, QColorDialog, QComboBox, QFileDialog, QFormLayout, QHBoxLayout, QInputDialog, QLabel, QLineEdit, QListWidget, QListWidgetItem, QMainWindow, QMenu, QMessageBox, QPushButton, QScrollArea, QSlider, QSplitter, QStyle, QToolButton, QVBoxLayout, QWidget)
from . import local
from .client import Client, ROOT
from .daemon import outputs
from .library import Library, condition_true

class Adder(QThread):
    done = Signal(list, str)
    def __init__(self, paths): super().__init__(); self.paths = paths
    def run(self):
        out, err = [], []
        for p in self.paths:
            try: out += local.add(p)
            except Exception as e: err.append(str(e))
        self.done.emit(out, '\n'.join(err))

class Window(QMainWindow):
    def __init__(self):
        super().__init__(); self.setWindowTitle('Waller'); self.resize(1180, 760); self.setAcceptDrops(True); self.cl = Client(); self.st = self.cl.state(); self.w = None; self.jobs = []
        top = QHBoxLayout(); self.search = QLineEdit(placeholderText='Search'); self.search.textChanged.connect(self.filter); self.kind = QComboBox(); self.kind.addItems(['All', 'Scene', 'Video', 'Web', 'Added by me']); self.kind.currentTextChanged.connect(self.filter)
        self.mon = QComboBox(); self.mon.addItem('All monitors', '*')
        for o in self.st['monitors'] or outputs(): self.mon.addItem(f"{o['name']}  {o['w']}×{o['h']}", o['name'])
        add = QToolButton(text='Add your own', popupMode=QToolButton.InstantPopup); m = QMenu(add); m.addAction('Files…', self.add_files); m.addAction('Folder…', self.add_folder); m.addAction('Watch a folder…', self.watch); add.setMenu(m)
        ws = QPushButton('Discover'); ws.setToolTip('Browse the Workshop and subscribe to wallpapers'); ws.clicked.connect(self.discover); self.disc = None; ref = QPushButton('Refresh'); ref.clicked.connect(self.reload)
        for x in (self.search, self.kind, self.mon, add, ws, ref): top.addWidget(x)
        top.setStretch(0, 1)
        self.list = QListWidget(viewMode=QListWidget.IconMode, iconSize=QSize(192, 108), gridSize=QSize(212, 156), resizeMode=QListWidget.Adjust, movement=QListWidget.Static, wordWrap=True, uniformItemSizes=True, selectionMode=QAbstractItemView.ExtendedSelection)
        self.list.currentItemChanged.connect(lambda i, _: self.select(i)); self.list.itemDoubleClicked.connect(lambda i: self.use()); self.list.setContextMenuPolicy(Qt.CustomContextMenu); self.list.customContextMenuRequested.connect(self.menu)
        side = QWidget(); sl = QVBoxLayout(side); self.title = QLabel('Choose a wallpaper', wordWrap=True); f = self.title.font(); f.setPointSizeF(f.pointSizeF()*1.3); f.setBold(True); self.title.setFont(f); self.info = QLabel(wordWrap=True)
        row = QHBoxLayout(); self.go = QPushButton('Use this wallpaper'); self.go.clicked.connect(self.use); self.reset = QPushButton('Reset settings'); self.reset.clicked.connect(self.do_reset); row.addWidget(self.go); row.addWidget(self.reset)
        self.scroll = QScrollArea(widgetResizable=True); self.scroll.setFrameShape(QScrollArea.NoFrame)
        for x in (self.title, self.info): sl.addWidget(x)
        sl.addLayout(row); sl.addWidget(self.scroll, 1); sp = QSplitter(); sp.addWidget(self.list); sp.addWidget(side); sp.setStretchFactor(0, 3); sp.setStretchFactor(1, 2)
        bot = QHBoxLayout(); o = self.st['options']; self.pause = QPushButton('Pause', checkable=True, checked=self.st['paused']); self.pause.toggled.connect(lambda b: self.cl.Pause(b)); stop = QPushButton('Stop'); stop.setToolTip('Stops wallpapers and puts the old background back'); stop.clicked.connect(lambda: self.guard(self.cl.stop))
        mute = QCheckBox('Mute', checked=o['muted']); mute.toggled.connect(lambda b: self.option('muted', b)); vol = QSlider(Qt.Horizontal, maximum=100, value=int(o['volume'])); vol.setMaximumWidth(140); vol.valueChanged.connect(lambda v: self.option('volume', v))
        def pick(key, items):
            c = QComboBox()
            for t, v in items: c.addItem(t, v)
            c.setCurrentIndex(max(0, c.findData(o[key]))); c.currentIndexChanged.connect(lambda i: self.option(key, c.itemData(i))); return c
        for x in (self.pause, stop, mute, vol, QLabel('Speed limit'), pick('fps', [(f'{n} pictures/s', n) for n in (15, 24, 30, 60, 120, 144, 165, 240)]), QLabel('Fit'), pick('fit', [('Fill', 'cover'), ('Whole picture', 'contain'), ('Stretch', 'stretch')]), QLabel('Pause behind'), pick('pause', [('Fullscreen windows', 'fullscreen'), ('Maximized windows', 'maximized'), ('Nothing', 'never')])): bot.addWidget(x)
        bot.addStretch(1); c = QWidget(); l = QVBoxLayout(c); l.addLayout(top); l.addWidget(sp, 1); l.addLayout(bot); self.setCentralWidget(c); self.fill()
    def guard(self, f, *a):
        try: r = f(*a); self.st = self.cl.state(); return r
        except Exception as e: QMessageBox.warning(self, 'Waller', str(getattr(e, 'get_dbus_message', lambda: e)()))
    def option(self, k, v): self.guard(self.cl.Option, k, json.dumps(v))
    def fill(self, choose=None):
        self.lib = Library(self.st['options']['folders']); self.list.clear(); self.todo = []; now = {r['wallpaper'] for r in self.st['running'].values()}
        for w in sorted(self.lib.items.values(), key=lambda w: (not w.mine, w.title.lower())):
            if w.type not in ('scene', 'video', 'web'): continue
            i = QListWidgetItem(self.style().standardIcon(QStyle.SP_FileIcon), w.title); i.setData(Qt.UserRole, w.id); i.setToolTip(w.title); i.setSizeHint(QSize(204, 150)); self.list.addItem(i); self.todo.append((i, w))
            if w.id == choose or (not choose and w.id in now): self.list.setCurrentItem(i)
        self.filter(); QTimer.singleShot(0, self.thumbs)
    def thumbs(self):
        for i, w in self.todo[:4]:
            if w.preview:
                p = QPixmap(str(w.preview))
                if not p.isNull(): p = p.scaled(192, 108, Qt.KeepAspectRatioByExpanding, Qt.SmoothTransformation); i.setIcon(QIcon(p.copy((p.width()-192)//2, (p.height()-108)//2, 192, 108)))
        self.todo = self.todo[4:]
        if self.todo: QTimer.singleShot(0, self.thumbs)
    def filter(self, *_):
        t, k = self.search.text().lower(), self.kind.currentText()
        for n in range(self.list.count()):
            i = self.list.item(n); w = self.lib.items[i.data(Qt.UserRole)]; i.setHidden(t not in w.title.lower() or not (k == 'All' or (k == 'Added by me' and w.mine) or w.type == k.lower()))
    def reload(self): self.guard(self.cl.Reload); self.fill(self.w.id if self.w else None)
    def discover(self):
        from .discover import Discover
        if not self.disc: self.disc = Discover(self); self.disc.changed.connect(lambda _: self.reload()); self.disc.finished.connect(lambda _: (setattr(self, 'disc', None), QTimer.singleShot(4000, self.reload)))   # Steam deletes unsubscribed files once Discover lets go
        self.disc.show(); self.disc.raise_(); self.disc.activateWindow()
    def select(self, i):
        self.w = self.lib.items.get(i.data(Qt.UserRole)) if i else None
        if self.w: self.title.setText(self.w.title); self.info.setText(self.w.missing or f"{self.w.type.capitalize()} wallpaper"); self.go.setEnabled(not self.w.missing); self.form()
    def use(self):
        ids = [i.data(Qt.UserRole) for i in self.list.selectedItems()]
        if len(ids) > 1:
            m, ok = QInputDialog.getInt(self, 'Playlist', f'Change between these {len(ids)} wallpapers every how many minutes?', 30, 1, 1440)
            if ok: self.guard(self.cl.playlist, self.mon.currentData(), ids, m, True)
        elif self.w: self.guard(self.cl.Reload); self.guard(self.cl.show, self.mon.currentData(), self.w.id)
    def do_reset(self):
        if self.w: self.guard(self.cl.ResetProperties, self.w.id); self.form()
    def menu(self, pos):
        i = self.list.itemAt(pos); w = i and self.lib.items[i.data(Qt.UserRole)]
        if not w: return
        m = QMenu(self); m.addAction('Use this wallpaper', self.use); m.addAction('Open its folder', lambda: subprocess.Popen(['xdg-open', str(w.path)]))
        if w.id.isdigit(): m.addAction('Open its Workshop page', lambda: subprocess.Popen(['xdg-open', f'steam://url/CommunityFilePage/{w.id}']))
        if w.added: m.addAction('Move to trash', lambda: self.trash(w))
        m.exec(self.list.viewport().mapToGlobal(pos))
    def trash(self, w):
        if QMessageBox.question(self, 'Waller', f'Move "{w.title}" to the trash?') == QMessageBox.Yes: self.guard(local.remove, w.id); self.w = None; self.reload()
    # ---- your own files ----
    def add_files(self): self.start(QFileDialog.getOpenFileNames(self, 'Add videos, pictures, web pages, packages or zips')[0])
    def add_folder(self): self.start([d] if (d := QFileDialog.getExistingDirectory(self, 'Add a wallpaper folder')) else [])
    def watch(self):
        if d := QFileDialog.getExistingDirectory(self, 'Watch a folder'): self.option('folders', [x for x in self.st['options']['folders'] if x != d]+[d]); self.reload()
    def start(self, paths):
        if not paths: return
        j = Adder(paths); self.jobs.append(j); self.statusBar().showMessage('Adding…')
        def done(ids, err):
            self.statusBar().showMessage(f'Added {len(ids)}' if ids else '', 5000); self.guard(self.cl.Reload); self.fill(ids[0] if ids else None)
            if err: QMessageBox.warning(self, 'Waller', err)
        j.done.connect(done); j.start()
    def dragEnterEvent(self, e): e.acceptProposedAction() if e.mimeData().hasUrls() else None
    def dropEvent(self, e): self.start([u.toLocalFile() for u in e.mimeData().urls() if u.isLocalFile()])
    # ---- settings of the chosen wallpaper ----
    def put(self, k, v, again=False):
        self.props[k]['value'] = v; self.guard(self.cl.SetProperty, self.w.id, k, json.dumps(v)); self.conditions()
    def conditions(self):
        for k, row in self.rows.items(): self.fl.setRowVisible(row, condition_true(self.props[k].get('condition'), self.props))
    def form(self):
        w = self.w; body = QWidget(); self.fl = fl = QFormLayout(body); fl.setRowWrapPolicy(QFormLayout.WrapLongRows); self.rows = {}; self.props = w.effective(self.st['properties'].get(w.id, {})); own = self.st['properties'].get(w.id, {})
        for k, t in (('wec_brs', 'Brightness'), ('wec_con', 'Contrast'), ('wec_sa', 'Saturation'), ('wec_hue', 'Hue')):
            if w.type != 'web': self.props[k] = {'type': 'slider', 'min': -100 if k != 'wec_hue' else 0, 'max': 100, 'text': t, 'value': own.get(k, w.preset.get(k) or 0)}
        if w.type == 'video': self.props['rate'] = {'type': 'slider', 'min': 10, 'max': 200, 'text': 'Playback speed', 'value': own.get('rate', 100)}
        if w.type == 'scene':  # many scenes switch parallax on with no strength, so let the user decide
            self.props['wec_parallax'] = {'type': 'combo', 'text': 'Mouse parallax', 'options': [{'label': "Wallpaper's own", 'value': 0}, {'label': 'On', 'value': 1}, {'label': 'Off', 'value': 2}], 'value': int(float(own.get('wec_parallax', w.preset.get('wec_parallax')) or 0))}
            self.props['wec_parallaxstrength'] = {'type': 'slider', 'min': 0, 'max': 100, 'text': 'Parallax strength (0 = automatic)', 'condition': 'wec_parallax.value == 1', 'value': own.get('wec_parallaxstrength', w.preset.get('wec_parallaxstrength') or 0)}
        for k, p in self.props.items():
            if (x := self.editor(k, p)) is None: continue
            t = p.get('type'); text = self.lib.label(w, p.get('text')) or k
            if t in ('group', 'text', None): x.setText(f'<b>{text}</b>' if t == 'group' else text); fl.addRow(x)
            else: lab = QLabel(text, wordWrap=True); lab.setMinimumWidth(130); fl.addRow(lab, x)
            self.rows[k] = x
        self.conditions(); self.scroll.setWidget(body)
    def editor(self, k, p):
        t, v = p.get('type'), p.get('value')
        if t == 'bool': c = QCheckBox(checked=bool(v)); c.toggled.connect(lambda b: self.put(k, b)); return c
        if t == 'slider':
            lo, hi = float(p.get('min') or 0), float(p.get('max') if p.get('max') is not None else 100); whole = not p.get('fraction') and lo == int(lo) and hi == int(hi); step = float(p.get('step') or (1 if whole else (hi-lo)/200 or 1)); n = max(1, round((hi-lo)/step)); x = QWidget(); l = QHBoxLayout(x); l.setContentsMargins(0, 0, 0, 0); s = QSlider(Qt.Horizontal, maximum=n); lab = QLabel(f'{float(v or 0):g}'); lab.setMinimumWidth(42); s.setValue(round((float(v or 0)-lo)/step)); wait = QTimer(x, singleShot=True, interval=40)
            def cur(): return round(lo+s.value()*step, 5)
            wait.timeout.connect(lambda: self.put(k, cur())); s.valueChanged.connect(lambda _: (lab.setText(f'{cur():g}'), wait.start())); l.addWidget(s); l.addWidget(lab); return x
        if t == 'color':
            b = QPushButton()
            def paint(): c = QColor.fromRgbF(*[min(1, max(0, float(q))) for q in (str(self.props[k].get('value') or '1 1 1').split()+['0']*3)[:3]]); b.setText(c.name()); b.setStyleSheet(f"background:{c.name()};color:{'black' if c.lightnessF() > .5 else 'white'}"); return c
            def choose():
                c = QColorDialog.getColor(paint(), self)
                if c.isValid(): self.put(k, f'{c.redF():.5f} {c.greenF():.5f} {c.blueF():.5f}'); paint()
            paint(); b.clicked.connect(choose); return b
        if t == 'combo':
            c = QComboBox()
            for o in p.get('options') or []: c.addItem(self.lib.label(self.w, o.get('label')), o.get('value'))
            c.setCurrentIndex(max(0, next((n for n, o in enumerate(p.get('options') or []) if str(o.get('value')) == str(v)), 0))); c.currentIndexChanged.connect(lambda i: self.put(k, c.itemData(i))); return c
        if t == 'textinput': e = QLineEdit(str(v or '')); e.editingFinished.connect(lambda: e.text() != str(self.props[k].get('value') or '') and self.put(k, e.text())); return e
        if t in ('file', 'scenetexture', 'directory'):
            b = QPushButton(Path(str(v)).name if v else 'Choose…')
            def choose():
                f = QFileDialog.getExistingDirectory(self) if t == 'directory' else QFileDialog.getOpenFileName(self)[0]
                if f: self.put(k, f); b.setText(Path(f).name)
            b.clicked.connect(choose); return b
        if t in ('group', 'text', None): return QLabel(wordWrap=True)
        return None

def main():
    app = QApplication.instance() or QApplication(sys.argv[:1]); app.setApplicationName('Waller'); app.setDesktopFileName('waller'); w = Window(); w.show()
    if s := os.environ.get('WALLER_SHOT'): QTimer.singleShot(3000, lambda: (w.grab().save(s), app.quit()))   # used by the tests
    return app.exec()
if __name__ == '__main__': sys.exit(main())
