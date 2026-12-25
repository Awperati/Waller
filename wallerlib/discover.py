"""The Discover page: browse the Wallpaper Engine Workshop and subscribe without opening Steam."""
import json, sys, time
from PySide6.QtCore import QObject, QProcess, QSize, Qt, QTimer, QUrl, Signal
from PySide6.QtGui import QDesktopServices, QIcon, QPixmap
from PySide6.QtNetwork import QNetworkAccessManager, QNetworkReply, QNetworkRequest
from PySide6.QtWidgets import (QCheckBox, QComboBox, QDialog, QFileDialog, QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem, QMessageBox, QPushButton, QScrollArea, QSplitter, QStackedWidget, QStyle, QVBoxLayout, QWidget)
from .client import ROOT
from . import steam

def count(n): return f'{n/1e6:.1f}M' if n >= 1e6 else f'{n/1e3:.0f}K' if n >= 1e4 else f'{n/1e3:.1f}K' if n >= 1e3 else str(n)
def size(n): return f'{n/1e9:.1f} GB' if n >= 1e9 else f'{n/1e6:.0f} MB' if n >= 1e6 else f'{max(1, n//1000)} KB'

class Link(QObject):
    """Runs `python -m wallerlib.steam` and passes JSON lines both ways."""
    event, reply = Signal(dict), Signal(dict)
    def __init__(self, parent):
        super().__init__(parent); self.p = QProcess(self); self.p.setWorkingDirectory(str(ROOT)); self.buf = b''; self.n = 0; self.wants = {}
        self.p.readyReadStandardOutput.connect(self.read); self.p.finished.connect(lambda *_: self.event.emit({'event': 'gone'}))
    def start(self): self.buf = b''; self.p.start(sys.executable, ['-m', 'wallerlib.steam'])
    def stop(self):
        if self.p.state() != QProcess.NotRunning: self.p.write(b'{"cmd": "quit"}\n'); self.p.waitForFinished(3000) or self.p.kill()
    def ask(self, cmd, done, **k):
        self.n += 1; self.wants[self.n] = done; self.p.write((json.dumps({'n': self.n, 'cmd': cmd, **k}) + '\n').encode()); return self.n
    def read(self):
        self.buf += bytes(self.p.readAllStandardOutput()); *lines, self.buf = self.buf.split(b'\n')
        for l in lines:
            try: d = json.loads(l)
            except ValueError: continue   # libsteam_api prints its own notes
            if 'event' in d: self.event.emit(d)
            elif (f := self.wants.pop(d.get('n'), None)): f(d)

class Discover(QDialog):
    changed = Signal(str)   # a wallpaper finished downloading, or was unsubscribed
    def __init__(self, parent):
        super().__init__(parent); self.setWindowTitle('Discover wallpapers'); self.resize(1180, 760); self.items = {}; self.rows = {}; self.page = 0; self.more = False; self.busy = False; self.ask_id = 0; self.watch = set(); self.expect = {}; self.sel = None
        self.net = QNetworkAccessManager(self); self.pics = {}
        top = QHBoxLayout(); self.search = QLineEdit(placeholderText='Search the Workshop'); self.search.returnPressed.connect(self.fresh); self.wait = QTimer(self, singleShot=True, interval=600); self.wait.timeout.connect(self.fresh); self.search.textEdited.connect(lambda _: self.wait.start())
        self.sort = QComboBox()
        for t, v in (('Trending this week', 'trend'), ('Most popular', 'popular'), ('Most recent', 'new'), ('Top rated', 'votes')): self.sort.addItem(t, v)
        self.kind = QComboBox()
        for t in ('All types',) + steam.TYPES: self.kind.addItem(t, t if t in steam.TYPES else '')
        self.mature = QCheckBox('Show mature'); steam_btn = QPushButton('Open in Steam'); steam_btn.clicked.connect(lambda: QDesktopServices.openUrl(QUrl('steam://url/SteamWorkshopPage/431960')))
        for c in (self.sort, self.kind): c.currentIndexChanged.connect(self.fresh)
        self.mature.toggled.connect(self.fresh)
        for x in (self.search, self.sort, self.kind, self.mature, steam_btn): top.addWidget(x)
        top.setStretch(0, 1)
        self.list = QListWidget(viewMode=QListWidget.IconMode, iconSize=QSize(192, 108), gridSize=QSize(212, 172), resizeMode=QListWidget.Adjust, movement=QListWidget.Static, wordWrap=True, uniformItemSizes=True)
        self.list.currentItemChanged.connect(lambda i, _: self.select(i)); self.list.verticalScrollBar().valueChanged.connect(self.scrolled)
        side = QWidget(); sl = QVBoxLayout(side); self.pic = QLabel(alignment=Qt.AlignCenter); self.pic.setMinimumHeight(216); self.title = QLabel(wordWrap=True); f = self.title.font(); f.setPointSizeF(f.pointSizeF()*1.3); f.setBold(True); self.title.setFont(f)
        self.facts = QLabel(wordWrap=True); self.tags = QLabel(wordWrap=True); self.tags.setStyleSheet('color: palette(placeholder-text)')
        row = QHBoxLayout(); self.sub = QPushButton('Subscribe'); self.sub.clicked.connect(self.toggle); self.page_btn = QPushButton('Workshop page'); self.page_btn.clicked.connect(lambda: self.sel and QDesktopServices.openUrl(QUrl(f'steam://url/CommunityFilePage/{self.sel}'))); row.addWidget(self.sub, 1); row.addWidget(self.page_btn)
        self.status = QLabel(wordWrap=True); self.desc = QLabel(wordWrap=True, textFormat=Qt.PlainText, alignment=Qt.AlignTop | Qt.AlignLeft); ds = QScrollArea(widgetResizable=True); ds.setFrameShape(QScrollArea.NoFrame); ds.setWidget(self.desc)
        for x in (self.pic, self.title, self.facts, self.tags): sl.addWidget(x)
        sl.addLayout(row); sl.addWidget(self.status); sl.addWidget(ds, 1); side.setEnabled(False); self.side = side
        sp = QSplitter(); sp.addWidget(self.list); sp.addWidget(side); sp.setStretchFactor(0, 3); sp.setStretchFactor(1, 2)
        self.note = QLabel(alignment=Qt.AlignCenter, wordWrap=True); self.fix = QPushButton(); self.fix.clicked.connect(self.repair); nb = QWidget(); nl = QVBoxLayout(nb); nl.addStretch(1); nl.addWidget(self.note); h = QHBoxLayout(); h.addStretch(1); h.addWidget(self.fix); h.addStretch(1); nl.addLayout(h); nl.addStretch(1)
        browse = QWidget(); bl = QVBoxLayout(browse); bl.setContentsMargins(0, 0, 0, 0); bl.addLayout(top); bl.addWidget(sp, 1); self.foot = QLabel(); bl.addWidget(self.foot)
        self.stack = QStackedWidget(); self.stack.addWidget(nb); self.stack.addWidget(browse); QVBoxLayout(self).addWidget(self.stack)
        self.tick = QTimer(self, interval=1000); self.tick.timeout.connect(self.poll)
        self.link = Link(self); self.link.event.connect(self.on_event); self.connect_steam()
    # ---- talking to Steam ----
    def connect_steam(self): self.show_note('Connecting to Steam…'); self.link.start()
    def show_note(self, text, button=''): self.note.setText(text); self.fix.setText(button); self.fix.setVisible(bool(button)); self.stack.setCurrentIndex(0)
    def on_event(self, e):
        k = e['event']
        if k == 'ready': self.stack.setCurrentIndex(1); self.tick.start(); self.fresh()
        elif k == 'nolib': self.need = 'sdk'; self.show_note("Discover talks to Steam with Valve's Steamworks library, which Waller cannot include.\n\nDownload the Steamworks SDK from partner.steamgames.com/downloads (free, with your Steam account), then choose its zip here.", 'Choose the SDK zip…')
        elif k == 'error': self.need = 'retry'; self.show_note(f"Steam did not answer: {e.get('error')}\n\nStart Steam and sign in, then try again. You also need Wallpaper Engine in your Steam library.", 'Try again')
        elif k == 'gone' and self.stack.currentIndex() == 1: self.tick.stop(); self.need = 'retry'; self.show_note('The connection to Steam ended.', 'Reconnect')
    def repair(self):
        if self.need == 'sdk':
            f = QFileDialog.getOpenFileName(self, 'Steamworks SDK zip', '', 'Steamworks SDK (*.zip libsteam_api.so)')[0]
            if not f: return
            try: steam.install_sdk(f)
            except (OSError, ValueError) as e: return QMessageBox.warning(self, 'Waller', str(e))
        self.connect_steam()
    # ---- browsing ----
    def fresh(self, *_):
        self.wait.stop(); self.list.clear(); self.items = {}; self.rows = {}; self.page = 0; self.more = True; self.select(None); self.ask_id += 1; self.busy = False; self.next_page()
    def next_page(self):
        if self.busy or not self.more or self.stack.currentIndex() != 1: return
        self.busy = True; self.page += 1; mine = self.ask_id; self.foot.setText('Loading…')
        self.link.ask('query', lambda d: self.got(d, mine), text=self.search.text(), sort=self.sort.currentData(), type=self.kind.currentData(), mature=self.mature.isChecked(), page=self.page)
    def got(self, d, mine):
        if mine != self.ask_id: return
        self.busy = False
        if 'error' in d: self.more = False; self.foot.setText(d['error']); return
        for it in d['items']:
            if it['id'] in self.items: continue
            self.items[it['id']] = it; i = QListWidgetItem(self.style().standardIcon(QStyle.SP_FileIcon), f"{it['title']}\n{count(it['subscribers'])} subscribers"); i.setData(Qt.UserRole, it['id']); i.setToolTip(it['title']); i.setSizeHint(QSize(204, 166)); self.list.addItem(i); self.badge(i)
            self.rows[it['id']] = i
            if it['preview']: self.fetch(it['preview'], lambda p, fid=it['id'], gen=mine: gen == self.ask_id and (row := self.rows.get(fid)) and row.setIcon(QIcon(self.crop(p, 192, 108))))
        self.more = d['returned'] > 0 and len(self.items) < d['total']; total = d['total']
        self.foot.setText(f"{count(total)} wallpapers found" if total else 'Nothing found'); QTimer.singleShot(0, self.scrolled)
    def scrolled(self, *_):
        s = self.list.verticalScrollBar()
        if s.maximum() - s.value() < 300: self.next_page()
    def fetch(self, url, use):
        if url in self.pics: return use(self.pics[url])
        r = self.net.get(QNetworkRequest(QUrl(url)))
        def done():
            p = QPixmap()
            if r.error() == QNetworkReply.NoError and p.loadFromData(bytes(r.readAll())): self.pics[url] = p; use(p)
            r.deleteLater()
        r.finished.connect(done)
    @staticmethod
    def crop(p, w, h): p = p.scaled(w, h, Qt.KeepAspectRatioByExpanding, Qt.SmoothTransformation); return p.copy((p.width()-w)//2, (p.height()-h)//2, w, h)
    def badge(self, i):
        it = self.items[i.data(Qt.UserRole)]; mark = '' if not it['subscribed'] else '✓ ' if it['installed'] else '↓ '
        i.setText(f"{mark}{it['title']}\n{count(it['subscribers'])} subscribers")
    # ---- one wallpaper ----
    def select(self, i):
        self.sel = i.data(Qt.UserRole) if i else None; it = self.items.get(self.sel); self.side.setEnabled(bool(it))
        if not it: self.title.setText('Choose a wallpaper'); self.pic.clear(); self.facts.clear(); self.tags.clear(); self.desc.clear(); self.status.clear(); return
        self.title.setText(it['title']); votes = it['up'] + it['down']; liked = f" · {round(100*it['up']/votes)}% liked" if votes else ''
        self.facts.setText(f"{it['type']} · {size(it['size'])} · {it['subscribers']:,} subscribers{liked}"); self.tags.setText(', '.join(t for t in it['tags'] if t not in (it['type'], 'Wallpaper')))
        self.desc.setText(it['description'] or 'No description.'); self.pic.clear()
        if it['preview']: self.fetch(it['preview'], lambda p, fid=it['id']: self.sel == fid and self.pic.setPixmap(p.scaled(384, 216, Qt.KeepAspectRatio, Qt.SmoothTransformation)))
        self.show_state()
    def show_state(self):
        it = self.items.get(self.sel)
        if not it: return
        self.sub.setText('Unsubscribe' if it['subscribed'] else 'Subscribe'); self.sub.setEnabled(not it.get('asking'))
        self.status.setText('Asking Steam…' if it.get('asking') else 'Unsubscribed. Steam deletes its files after you close Discover.' if it['installed'] and not it['subscribed'] else 'Installed. It is in your wallpapers.' if it['installed'] else f"Downloading… {round(100*it['progress'])}%" if it['subscribed'] and it['progress'] else 'Waiting for Steam to download it…' if it['subscribed'] else '')
    def toggle(self):
        it = self.items.get(self.sel)
        if not it or it.get('asking'): return
        it['asking'] = True; self.show_state(); fid = it['id']; on = not it['subscribed']
        def done(d):
            it.pop('asking', None)
            if 'error' in d: QMessageBox.warning(self, 'Waller', d['error'])
            else:
                # Steam's item state lags its answer by a few seconds, so trust the answer until the state agrees.
                it.update(subscribed=on, installed=on and d['installed'], downloading=on and not d['installed'], progress=0); self.expect[fid] = (on, time.time()); self.watch.add(fid)
            self.refresh(fid)
        self.link.ask('subscribe' if on else 'unsubscribe', done, id=fid)
    def refresh(self, fid):
        if (row := self.rows.get(fid)): self.badge(row)
        if fid == self.sel: self.show_state()
    def poll(self):
        if not self.watch: return
        def done(d):
            for fid, s in (d.get('states') or {}).items():
                it = self.items.get(fid); on, since = self.expect.get(fid, (None, 0))
                if not it: self.watch.discard(fid); continue
                if on is not None and s['subscribed'] != on:
                    if time.time() - since < 30: continue   # Steam has not caught up yet
                    on = s['subscribed']
                it.update(s); self.refresh(fid)
                if s['installed'] or not s['subscribed']: self.watch.discard(fid); self.expect.pop(fid, None); self.changed.emit(fid)
        self.link.ask('state', done, ids=sorted(self.watch))
    def done(self, r): self.tick.stop(); self.link.stop(); super().done(r)
    def closeEvent(self, e): self.tick.stop(); self.link.stop(); super().closeEvent(e)
