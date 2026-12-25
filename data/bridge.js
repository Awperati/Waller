// Gives web wallpapers the functions Wallpaper Engine provides.
(function () {
  if (window.__waller) return;
  const BASE = '@BASE@', ID = '@ID@', SCREEN = '@SCREEN@';
  const audio = [], media = {status: [], properties: [], thumbnail: [], playback: [], timeline: []}, last = {};
  let listener, props = null, sent = false, general = null, paused = false, es = null, wantAudio = false;
  const safe = (f, ...a) => { try { f && f(...a); } catch (e) { console.error(e); } };
  const applyAll = () => { if (!listener || !props || document.readyState === 'loading') return; if (general) safe(listener.applyGeneralProperties && listener.applyGeneralProperties.bind(listener), general); safe(listener.applyUserProperties && listener.applyUserProperties.bind(listener), props); sent = true; if (paused) safe(listener.setPaused && listener.setPaused.bind(listener), true); };
  Object.defineProperty(window, 'wallpaperPropertyListener', {configurable: true, get: () => listener, set: v => { listener = v; setTimeout(applyAll, 0); }});
  document.addEventListener('DOMContentLoaded', () => setTimeout(applyAll, 0));
  const reg = k => cb => { media[k].push(cb); if (last[k]) setTimeout(() => safe(cb, last[k]), 0); };
  window.wallpaperRegisterAudioListener = cb => { audio.push(cb); if (!wantAudio) { wantAudio = true; connect(); } };
  window.wallpaperRegisterMediaStatusListener = reg('status'); window.wallpaperRegisterMediaPropertiesListener = reg('properties'); window.wallpaperRegisterMediaThumbnailListener = reg('thumbnail'); window.wallpaperRegisterMediaPlaybackListener = reg('playback'); window.wallpaperRegisterMediaTimelineListener = reg('timeline');
  window.wallpaperMediaIntegration = {PLAYBACK_STOPPED: 0, PLAYBACK_PLAYING: 1, PLAYBACK_PAUSED: 2, playback: {STOPPED: 0, PLAYING: 1, PAUSED: 2}};
  window.wallpaperRequestRandomFileForProperty = (name, cb) => fetch(BASE + '/random?id=' + encodeURIComponent(ID) + '&key=' + encodeURIComponent(name)).then(r => r.text()).then(f => safe(cb, name, f));
  // Nothing moves while paused, so a covered wallpaper costs almost nothing.
  const raf = window.requestAnimationFrame.bind(window), held = new Map(); let next = 1e9, stopped = [];
  window.requestAnimationFrame = f => { if (!paused) return raf(f); held.set(++next, f); return next; };
  const caf = window.cancelAnimationFrame.bind(window); window.cancelAnimationFrame = i => { if (!held.delete(i)) caf(i); };
  function pause(p) {
    if (p === paused) return; paused = p; if (listener) safe(listener.setPaused && listener.setPaused.bind(listener), p);
    if (p) { stopped = [...document.querySelectorAll('video,audio')].filter(m => !m.paused); stopped.forEach(m => m.pause()); } else { stopped.forEach(m => m.play().catch(() => {})); stopped = []; const h = [...held.values()]; held.clear(); h.forEach(f => raf(f)); }
  }
  let mx = 0, my = 0, down = false, target = null, over = null;
  function mouse(x, y, d) {
    const cx = x * innerWidth, cy = y * innerHeight, el = document.elementFromPoint(cx, cy) || document.documentElement; if (!el) return;
    const o = {bubbles: true, cancelable: true, composed: true, view: window, clientX: cx, clientY: cy, screenX: cx, screenY: cy, movementX: cx - mx, movementY: cy - my, button: 0, buttons: d ? 1 : 0, pointerId: 1, isPrimary: true, pointerType: 'mouse'};
    const fire = (t, e, x) => e.dispatchEvent(new (t.startsWith('pointer') ? PointerEvent : MouseEvent)(t, Object.assign({}, o, x)));
    if (el !== over) { if (over) { fire('pointerout', over); fire('mouseout', over); fire('mouseleave', over, {bubbles: false}); } over = el; fire('pointerover', el); fire('mouseover', el); fire('mouseenter', el, {bubbles: false}); }
    if (cx !== mx || cy !== my) { mx = cx; my = cy; fire('pointermove', el); fire('mousemove', el); }
    if (d && !down) { target = el; fire('pointerdown', el); fire('mousedown', el); } if (!d && down) { fire('pointerup', el); fire('mouseup', el); if (el === target) fire('click', el); target = null; } down = d;
  }
  window.__waller = {mouse, pause};
  function connect() {
    if (es) es.close(); es = new EventSource(BASE + '/events?id=' + encodeURIComponent(ID) + '&screen=' + encodeURIComponent(SCREEN) + (wantAudio ? '&audio=1' : ''));
    es.onmessage = e => {
      const m = JSON.parse(e.data);
      if (m.audio) { if (!paused) for (const f of audio) safe(f, m.audio); return; }
      if (m.mouse) { mouse(m.mouse[0], m.mouse[1], down); return; }
      if (m.general) { general = m.general; if (sent && listener) safe(listener.applyGeneralProperties && listener.applyGeneralProperties.bind(listener), general); }
      if (m.props) { if (!props || !sent) { props = Object.assign(props || {}, m.props); applyAll(); } else { const ch = {}; for (const k in m.props) if (JSON.stringify(m.props[k]) !== JSON.stringify(props[k])) ch[k] = props[k] = m.props[k]; if (Object.keys(ch).length && listener) safe(listener.applyUserProperties && listener.applyUserProperties.bind(listener), ch); } }
      if ('paused' in m) pause(m.paused);
      for (const k in media) if (m[k] && JSON.stringify(m[k]) !== JSON.stringify(last[k])) { last[k] = m[k]; for (const f of media[k]) safe(f, m[k]); }
    };
  }
  connect();
})();
