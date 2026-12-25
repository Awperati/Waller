// Tells Waller where the pointer is and which monitors are covered. Loaded only while Waller runs.
const S = 'org.waller.Waller', P = '/org/waller/Waller';
let last = 0; const t = new QTimer(); t.singleShot = true; t.timeout.connect(send);
function send() { last = Date.now(); const p = workspace.cursorPos, o = workspace.screenAt(p); if (!o) return; const g = o.geometry; callDBus(S, P, S, 'Cursor', o.name, (p.x - g.x) / g.width, (p.y - g.y) / g.height); }
workspace.cursorPosChanged.connect(() => { if (Date.now() - last >= 15) send(); else if (!t.active) t.start(15); });
const c = new QTimer(); c.singleShot = true; c.interval = 150; c.timeout.connect(cover); let was = '';
function cover() {
  const r = {};
  for (const w of workspace.windowList()) {
    if (!w.normalWindow || w.minimized || !w.output || w.hidden) continue;
    if (w.desktops.length && !w.desktops.some(d => d === workspace.currentDesktop)) continue;
    const k = w.fullScreen ? 2 : (w.maximizeMode === 3 ? 1 : 0);
    r[w.output.name] = Math.max(r[w.output.name] || 0, k, 0);
  }
  const s = JSON.stringify(r); if (s !== was) { was = s; callDBus(S, P, S, 'Covered', s); }
}
const go = () => c.start();
function watch(w) { for (const s of ['fullScreenChanged', 'maximizedChanged', 'minimizedChanged', 'frameGeometryChanged', 'outputChanged', 'desktopsChanged']) if (w[s]) w[s].connect(go); go(); }
workspace.windowList().forEach(watch); workspace.windowAdded.connect(watch); workspace.windowRemoved.connect(go); workspace.currentDesktopChanged.connect(go); send(); go();
