"""Shows a web wallpaper on desktops with a wallpaper layer, or in a plain window."""
import ctypes, json, os, sys, threading
from pathlib import Path
from PySide6.QtCore import QObject, Signal, QUrl
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtWebEngineQuick import QtWebEngineQuick

QML = """
import QtQuick
import QtQuick.Window
%s
Window { id: w; color: "black"; title: "Waller"; width: 1280; height: 720; property var st: ({}); property string out: ""
  %s
  Loader { anchors.fill: parent; active: !!w.st.page; source: "WebWallpaper.qml"; onLoaded: { item.page = Qt.binding(() => w.st.page || ""); item.bridge = Qt.binding(() => w.st.bridge || ""); item.audioMuted = Qt.binding(() => !!w.st.muted) } } }
"""
def desktop_window(w):
    """Marks a window as part of the desktop, so it stays behind everything else."""
    x = ctypes.CDLL('libX11.so.6'); x.XOpenDisplay.restype = ctypes.c_void_p; x.XInternAtom.restype = ctypes.c_ulong; d = ctypes.c_void_p(x.XOpenDisplay(None)); win = ctypes.c_ulong(int(w.winId()))
    atom = lambda n: x.XInternAtom(d, n.encode(), 0)
    def put(k, *names): v = (ctypes.c_ulong*len(names))(*map(atom, names)); x.XChangeProperty(d, win, ctypes.c_ulong(atom(k)), ctypes.c_ulong(4), 32, 0, v, len(names))
    put('_NET_WM_WINDOW_TYPE', '_NET_WM_WINDOW_TYPE_DESKTOP'); put('_NET_WM_STATE', '_NET_WM_STATE_BELOW', '_NET_WM_STATE_STICKY', '_NET_WM_STATE_SKIP_TASKBAR', '_NET_WM_STATE_SKIP_PAGER'); x.XCloseDisplay(d)
class In(QObject): got = Signal(str); end = Signal()
def main():
    out = sys.argv[sys.argv.index('--output')+1] if '--output' in sys.argv else ''
    x11 = '--x11' in sys.argv
    if x11: os.environ['QT_QPA_PLATFORM'] = 'xcb'
    QtWebEngineQuick.initialize(); app = QGuiApplication(sys.argv[:1]); app.setDesktopFileName('waller')
    layer = 'import org.kde.layershell as LS', 'flags: Qt.FramelessWindowHint; LS.Window.layer: LS.Window.LayerBackground; LS.Window.anchors: LS.Window.AnchorTop | LS.Window.AnchorBottom | LS.Window.AnchorLeft | LS.Window.AnchorRight; LS.Window.exclusionZone: -1; LS.Window.scope: "waller"; LS.Window.keyboardInteractivity: LS.Window.KeyboardInteractivityNone; screen: Qt.application.screens.find(s => s.name === "%s") || Qt.application.screens[0]' % out.replace('"', '')
    data = Path(__file__).resolve().parent.parent/'data'; e = QQmlApplicationEngine(); e.loadData((QML % (('', 'visible: false; flags: Qt.FramelessWindowHint | Qt.WindowStaysOnBottomHint') if x11 else layer if out else ('', ''))).encode(), QUrl.fromLocalFile(str(data/'main.qml')))
    if not e.rootObjects(): sys.exit(1)
    w = e.rootObjects()[0]
    if x11:
        s = next((s for s in app.screens() if s.name() == out), app.primaryScreen()); w.setScreen(s); w.setGeometry(s.geometry()); w.create(); desktop_window(w)
    w.show(); io = In()
    def got(l):
        o = json.loads(l)
        if 'page' in o: w.setProperty('st', o)
        elif 'muted' in o or 'volume' in o: st = w.property('st'); st = st.toVariant() if hasattr(st, 'toVariant') else dict(st); st['muted'] = o.get('muted', o.get('volume') == 0); w.setProperty('st', st)
    io.got.connect(got); io.end.connect(app.quit)
    def read():
        for l in sys.stdin: io.got.emit(l)
        io.end.emit()
    threading.Thread(target=read, daemon=True).start(); sys.stdout.flush(); code = app.exec(); os._exit(code)
if __name__ == '__main__': main()
