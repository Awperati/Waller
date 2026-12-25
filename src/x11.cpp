// The wallpaper as an X11 desktop window. Used on X11 desktops, and on GNOME through XWayland.
#include <algorithm>
#include <vector>
#include "output.h"  // before the X11 headers, which define names such as Bool and None
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>

struct Mon { std::string name; int x, y, w, h; };
static std::vector<Mon> monitors(Display* d) {
  std::vector<Mon> v; int n = 0; XRRMonitorInfo* m = XRRGetMonitors(d, DefaultRootWindow(d), True, &n);
  for (int i = 0; i < n; i++) { char* a = XGetAtomName(d, m[i].name); v.push_back({a ? a : "", m[i].x, m[i].y, m[i].width, m[i].height}); if (a) XFree(a); }
  if (m) XRRFreeMonitors(m); return v;
}
struct X11Output : Output {
  Display* d = nullptr; Window root = 0, win = 0; EGLSurface es = EGL_NO_SURFACE; Mon mon; bool down = false, over = false; float mx = -9, my = -9; double looked = 0; int cover = 0;
  Atom atom(const char* n) { return XInternAtom(d, n, False); }
  std::vector<unsigned long> prop(Window w, const char* n, Atom type) {
    Atom t; int f = 0; unsigned long c = 0, left; unsigned char* p = nullptr; std::vector<unsigned long> v;
    if (XGetWindowProperty(d, w, atom(n), 0, 1024, False, type, &t, &f, &c, &left, &p) == Success && p && f == 32) v.assign((unsigned long*)p, (unsigned long*)p + c);
    if (p) XFree(p);
    return v;
  }
  bool init(const std::string& want) {
    // Windows come and go while we look at them, so X errors must not end the program.
    XSetErrorHandler([](Display*, XErrorEvent*) { return 0; });
    d = XOpenDisplay(nullptr); if (!d) { ERR("no X11 desktop was found"); return false; }
    root = DefaultRootWindow(d); auto ms = monitors(d); bool ok = false; for (auto& m : ms) if (m.name == want || (want.empty() && !ok)) { mon = m; ok = true; }
    if (!ok) { ERR("monitor %s was not found", want.c_str()); return false; }
    w = mon.w; h = mon.h; if (!eglInit(egl, EGL_PLATFORM_X11_KHR, d)) return false;
    EGLint id = 0; eglGetConfigAttrib(egl.dpy, egl.cfg, EGL_NATIVE_VISUAL_ID, &id); XVisualInfo q{}; q.visualid = (VisualID)id; int n = 0; XVisualInfo* vi = XGetVisualInfo(d, VisualIDMask, &q, &n); if (!vi) { ERR("no matching X11 picture format"); return false; }
    XSetWindowAttributes a{}; a.colormap = XCreateColormap(d, root, vi->visual, AllocNone); a.event_mask = ButtonPressMask | ButtonReleaseMask | StructureNotifyMask;
    win = XCreateWindow(d, root, mon.x, mon.y, (unsigned)w, (unsigned)h, 0, vi->depth, InputOutput, vi->visual, CWColormap | CWEventMask | CWBorderPixel | CWBackPixel, &a); XFree(vi);
    auto atoms = [&](const char* k, std::vector<Atom> v) { XChangeProperty(d, win, atom(k), XA_ATOM, 32, PropModeReplace, (unsigned char*)v.data(), (int)v.size()); };
    atoms("_NET_WM_WINDOW_TYPE", {atom("_NET_WM_WINDOW_TYPE_DESKTOP")}); atoms("_NET_WM_STATE", {atom("_NET_WM_STATE_BELOW"), atom("_NET_WM_STATE_STICKY"), atom("_NET_WM_STATE_SKIP_TASKBAR"), atom("_NET_WM_STATE_SKIP_PAGER")});
    unsigned long all = 0xFFFFFFFF; XChangeProperty(d, win, atom("_NET_WM_DESKTOP"), XA_CARDINAL, 32, PropModeReplace, (unsigned char*)&all, 1);
    unsigned long bare[5] = {2, 0, 0, 0, 0}; XChangeProperty(d, win, atom("_MOTIF_WM_HINTS"), atom("_MOTIF_WM_HINTS"), 32, PropModeReplace, (unsigned char*)bare, 5);
    XSizeHints sh{}; sh.flags = USPosition | USSize | PPosition | PSize | PMinSize | PMaxSize; sh.x = mon.x; sh.y = mon.y; sh.width = sh.min_width = sh.max_width = w; sh.height = sh.min_height = sh.max_height = h; XSetWMNormalHints(d, win, &sh);
    XWMHints wh{}; wh.flags = InputHint; wh.input = False; XSetWMHints(d, win, &wh); XClassHint ch{(char*)"waller", (char*)"Waller"}; XSetClassHint(d, win, &ch); XStoreName(d, win, "Waller");
    XMapWindow(d, win); XMoveWindow(d, win, mon.x, mon.y); XLowerWindow(d, win); XRRSelectInput(d, root, RRScreenChangeNotifyMask); XSync(d, False);
    es = eglCreatePlatformWindowSurface(egl.dpy, egl.cfg, &win, nullptr); if (es == EGL_NO_SURFACE || !eglMakeCurrent(egl.dpy, es, es, egl.ctx)) { ERR("the window cannot be drawn to"); return false; }
    eglSwapInterval(egl.dpy, 0); return true;
  }
  int fd() override { return ConnectionNumber(d); }
  // 2 when a fullscreen window is in front on this monitor, 1 when it is maximized.
  int look() {
    auto act = prop(root, "_NET_ACTIVE_WINDOW", XA_WINDOW); if (act.empty() || !act[0] || act[0] == win) return 0;
    int x = 0, y = 0; Window c; XWindowAttributes at; if (!XGetWindowAttributes(d, act[0], &at) || !XTranslateCoordinates(d, act[0], root, at.width / 2, at.height / 2, &x, &y, &c)) return 0;
    if (x < mon.x || y < mon.y || x >= mon.x + mon.w || y >= mon.y + mon.h) return 0;
    bool full = false, a = false, b = false; for (auto s : prop(act[0], "_NET_WM_STATE", XA_ATOM)) { full |= s == atom("_NET_WM_STATE_FULLSCREEN"); a |= s == atom("_NET_WM_STATE_MAXIMIZED_VERT"); b |= s == atom("_NET_WM_STATE_MAXIMIZED_HORZ"); if (s == atom("_NET_WM_STATE_HIDDEN")) return 0; }
    return full ? 2 : a && b ? 1 : 0;
  }
  int covered() override { return cover; }
  void dispatch() override {
    while (XPending(d)) {
      XEvent e; XNextEvent(d, &e);
      if (e.type == ButtonPress && e.xbutton.button == 1) down = true; else if (e.type == ButtonRelease && e.xbutton.button == 1) down = false; else if (e.type == DestroyNotify && e.xdestroywindow.window == win) closed = true; else if (e.type != ConfigureNotify || e.xconfigure.window != root) continue;
      if (onMouse && (e.type == ButtonPress || e.type == ButtonRelease)) onMouse(mx, my, down, true);
    }
    Window r, c; int x, y, a, b; unsigned m; bool in = false; if (XQueryPointer(d, root, &r, &c, &x, &y, &a, &b, &m)) in = x >= mon.x && y >= mon.y && x < mon.x + mon.w && y < mon.y + mon.h;
    float nx = (float)(x - mon.x) / mon.w, ny = (float)(y - mon.y) / mon.h; if (onMouse && (in || over) && (nx != mx || ny != my)) { mx = nx; my = ny; onMouse(mx, my, down, in); } over = in;
    if (double t = nowSec(); t - looked > 0.4) { looked = t; cover = look(); }
  }
  bool wants() override { return !closed; }
  void present(const Draw& dr) override { dr(0, w, h, true); eglSwapBuffers(egl.dpy, es); }
  ~X11Output() override { if (es != EGL_NO_SURFACE) { eglMakeCurrent(egl.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); eglDestroySurface(egl.dpy, es); } if (d) { if (win) XDestroyWindow(d, win); XCloseDisplay(d); } }
};
std::unique_ptr<Output> makeX11(const std::string& o) { auto r = std::make_unique<X11Output>(); if (!r->init(o)) return nullptr; return r; }
std::string listX11() {
  Display* d = XOpenDisplay(nullptr); if (!d) return "[]"; std::string s = "[";
  for (auto& m : monitors(d)) s += (s.size() > 1 ? "," : "") + ("{\"name\":\"" + m.name + "\",\"w\":" + std::to_string(m.w) + ",\"h\":" + std::to_string(m.h) + ",\"x\":" + std::to_string(m.x) + ",\"y\":" + std::to_string(m.y) + ",\"kind\":\"x11\"}");
  XCloseDisplay(d); return s + "]";
}
