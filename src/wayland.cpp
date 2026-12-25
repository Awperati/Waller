// A normal window, or a surface on the desktop's wallpaper layer.
#include <poll.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#include <algorithm>
#include "fractional-scale-v1-client.h"
#include "output.h"
#include "viewporter-client.h"
#include "wlr-layer-shell-client.h"
#include "xdg-shell-client.h"

struct WlOut { wl_output* o; std::string name; uint32_t id; };
struct WaylandOutput : Output {
  wl_display* dpy = nullptr; wl_registry* reg = nullptr; wl_compositor* comp = nullptr; zwlr_layer_shell_v1* shell = nullptr; xdg_wm_base* wm = nullptr; wl_seat* seat = nullptr; wp_viewporter* vp = nullptr; wp_fractional_scale_manager_v1* fsm = nullptr;
  std::vector<std::unique_ptr<WlOut>> outs; wl_surface* surf = nullptr; zwlr_layer_surface_v1* ls = nullptr; xdg_surface* xs = nullptr; xdg_toplevel* top = nullptr; wl_pointer* ptr = nullptr; wl_egl_window* win = nullptr; EGLSurface es = EGL_NO_SURFACE; wp_viewport* view = nullptr; wp_fractional_scale_v1* fs = nullptr; wl_callback* cb = nullptr;
  int lw = 0, lh = 0; double scale = 1; bool ready = false, frameDue = true, down = false; float mx = 0.5f, my = 0.5f;
  void resize() { if (lw <= 0 || lh <= 0) return; w = std::max(1, (int)(lw * scale + 0.5)); h = std::max(1, (int)(lh * scale + 0.5)); if (view) wp_viewport_set_destination(view, lw, lh); if (win) wl_egl_window_resize(win, w, h, 0, 0); frameDue = true; }
  bool init(bool layer, const std::string& want, int ww, int wh) {
    dpy = wl_display_connect(nullptr); if (!dpy) { ERR("no Wayland desktop was found"); return false; } reg = wl_display_get_registry(dpy);
    static const wl_output_listener ol = {[](void*, wl_output*, int, int, int, int, int, const char*, const char*, int) {}, [](void*, wl_output*, uint32_t, int, int, int) {}, [](void*, wl_output*) {}, [](void*, wl_output*, int) {}, [](void* d, wl_output*, const char* n) { ((WlOut*)d)->name = n; }, [](void*, wl_output*, const char*) {}};
    static const wl_registry_listener rl = {[](void* d, wl_registry* r, uint32_t n, const char* i, uint32_t v) {
      auto& s = *(WaylandOutput*)d; std::string k = i;
      if (k == "wl_compositor") s.comp = (wl_compositor*)wl_registry_bind(r, n, &wl_compositor_interface, std::min(v, 4u)); else if (k == "zwlr_layer_shell_v1") s.shell = (zwlr_layer_shell_v1*)wl_registry_bind(r, n, &zwlr_layer_shell_v1_interface, std::min(v, 4u)); else if (k == "xdg_wm_base") s.wm = (xdg_wm_base*)wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
      else if (k == "wl_seat") s.seat = (wl_seat*)wl_registry_bind(r, n, &wl_seat_interface, 1); else if (k == "wp_viewporter") s.vp = (wp_viewporter*)wl_registry_bind(r, n, &wp_viewporter_interface, 1); else if (k == "wp_fractional_scale_manager_v1") s.fsm = (wp_fractional_scale_manager_v1*)wl_registry_bind(r, n, &wp_fractional_scale_manager_v1_interface, 1);
      else if (k == "wl_output" && v >= 4) { auto o = std::make_unique<WlOut>(); o->id = n; o->o = (wl_output*)wl_registry_bind(r, n, &wl_output_interface, 4); wl_output_add_listener(o->o, &ol, o.get()); s.outs.push_back(std::move(o)); } }, [](void*, wl_registry*, uint32_t) {}};
    wl_registry_add_listener(reg, &rl, this); wl_display_roundtrip(dpy); wl_display_roundtrip(dpy); if (!comp) return false;
    if (!eglInit(egl, EGL_PLATFORM_WAYLAND_KHR, dpy)) return false;
    surf = wl_compositor_create_surface(comp); if (vp) view = wp_viewporter_get_viewport(vp, surf);
    if (fsm && view) { static const wp_fractional_scale_v1_listener fl = {[](void* d, wp_fractional_scale_v1*, uint32_t s) { auto& o = *(WaylandOutput*)d; o.scale = s / 120.0; o.resize(); }}; fs = wp_fractional_scale_manager_v1_get_fractional_scale(fsm, surf); wp_fractional_scale_v1_add_listener(fs, &fl, this); }
    if (layer) {
      if (!shell) { ERR("this desktop has no wallpaper layer. On Plasma use the Waller wallpaper type; elsewhere use --mode x11"); return false; }
      wl_output* o = nullptr; if (!want.empty()) { for (auto& x : outs) if (x->name == want) o = x->o; if (!o) { ERR("monitor %s was not found", want.c_str()); return false; } }
      ls = zwlr_layer_shell_v1_get_layer_surface(shell, surf, o, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, "waller"); zwlr_layer_surface_v1_set_anchor(ls, 15); zwlr_layer_surface_v1_set_exclusive_zone(ls, -1); zwlr_layer_surface_v1_set_size(ls, 0, 0);
      static const zwlr_layer_surface_v1_listener ll = {[](void* d, zwlr_layer_surface_v1* l, uint32_t s, uint32_t a, uint32_t b) { auto& o = *(WaylandOutput*)d; zwlr_layer_surface_v1_ack_configure(l, s); if (a && b) { o.lw = (int)a; o.lh = (int)b; } o.ready = true; o.resize(); }, [](void* d, zwlr_layer_surface_v1*) { ((WaylandOutput*)d)->closed = true; }};
      zwlr_layer_surface_v1_add_listener(ls, &ll, this);
    } else {
      if (!wm) return false; static const xdg_wm_base_listener wl = {[](void*, xdg_wm_base* b, uint32_t s) { xdg_wm_base_pong(b, s); }}; xdg_wm_base_add_listener(wm, &wl, this); lw = ww; lh = wh;
      static const xdg_surface_listener xl = {[](void* d, xdg_surface* x, uint32_t s) { xdg_surface_ack_configure(x, s); auto& o = *(WaylandOutput*)d; o.ready = true; o.resize(); }};
      static const xdg_toplevel_listener tl = {[](void* d, xdg_toplevel*, int a, int b, wl_array*) { auto& o = *(WaylandOutput*)d; if (a > 0 && b > 0) { o.lw = a; o.lh = b; } }, [](void* d, xdg_toplevel*) { ((WaylandOutput*)d)->closed = true; }, [](void*, xdg_toplevel*, int, int) {}, [](void*, xdg_toplevel*, wl_array*) {}};
      xs = xdg_wm_base_get_xdg_surface(wm, surf); xdg_surface_add_listener(xs, &xl, this); top = xdg_surface_get_toplevel(xs); xdg_toplevel_add_listener(top, &tl, this); xdg_toplevel_set_title(top, "Waller"); xdg_toplevel_set_app_id(top, "waller");
    }
    if (seat) {
      // A computer can have no mouse, and one can come and go.
      static const wl_pointer_listener pl = {[](void* d, wl_pointer* p, uint32_t s, wl_surface*, wl_fixed_t x, wl_fixed_t y) { (void)p; (void)s; ((WaylandOutput*)d)->move(x, y); }, [](void* d, wl_pointer*, uint32_t, wl_surface*) { auto& o = *(WaylandOutput*)d; o.down = false; if (o.onMouse) o.onMouse(o.mx, o.my, false, false); }, [](void* d, wl_pointer*, uint32_t, wl_fixed_t x, wl_fixed_t y) { ((WaylandOutput*)d)->move(x, y); },
        [](void* d, wl_pointer*, uint32_t, uint32_t, uint32_t b, uint32_t st) { auto& o = *(WaylandOutput*)d; if (b == 0x110) { o.down = st; if (o.onMouse) o.onMouse(o.mx, o.my, o.down, true); } }, [](void*, wl_pointer*, uint32_t, uint32_t, wl_fixed_t) {}};
      static const wl_seat_listener sl = {[](void* d, wl_seat* st, uint32_t caps) {
        auto& o = *(WaylandOutput*)d; bool has = caps & WL_SEAT_CAPABILITY_POINTER;
        if (has && !o.ptr) { o.ptr = wl_seat_get_pointer(st); wl_pointer_add_listener(o.ptr, &pl, d); }
        else if (!has && o.ptr) { wl_pointer_destroy(o.ptr); o.ptr = nullptr; o.down = false; if (o.onMouse) o.onMouse(o.mx, o.my, false, false); }
      }, [](void*, wl_seat*, const char*) {}};
      wl_seat_add_listener(seat, &sl, this);
    }
    wl_surface_commit(surf); while (!ready && !closed && wl_display_dispatch(dpy) >= 0) {} if (!ready) return false;
    win = wl_egl_window_create(surf, w, h); es = eglCreatePlatformWindowSurface(egl.dpy, egl.cfg, win, nullptr); if (es == EGL_NO_SURFACE || !eglMakeCurrent(egl.dpy, es, es, egl.ctx)) { ERR("the window cannot be drawn to"); return false; } eglSwapInterval(egl.dpy, 0); return true;
  }
  void move(wl_fixed_t x, wl_fixed_t y) { mx = (float)(wl_fixed_to_double(x) / std::max(1, lw)); my = (float)(wl_fixed_to_double(y) / std::max(1, lh)); if (onMouse) onMouse(mx, my, down, true); }
  int fd() override { return wl_display_get_fd(dpy); }
  void dispatch() override { while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy); wl_display_flush(dpy); pollfd p{wl_display_get_fd(dpy), POLLIN, 0}; if (::poll(&p, 1, 0) > 0) wl_display_read_events(dpy); else wl_display_cancel_read(dpy); if (wl_display_dispatch_pending(dpy) < 0) closed = true; }
  bool wants() override { return ready && frameDue; }
  void present(const Draw& d) override {
    d(0, w, h, true); frameDue = false; static const wl_callback_listener cl = {[](void* d, wl_callback* c, uint32_t) { wl_callback_destroy(c); ((WaylandOutput*)d)->frameDue = true; }}; cb = wl_surface_frame(surf); wl_callback_add_listener(cb, &cl, this);
    wl_region* r = wl_compositor_create_region(comp); wl_region_add(r, 0, 0, lw, lh); wl_surface_set_opaque_region(surf, r); wl_region_destroy(r); eglSwapBuffers(egl.dpy, es);
  }
  ~WaylandOutput() override { if (es != EGL_NO_SURFACE) { eglMakeCurrent(egl.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); eglDestroySurface(egl.dpy, es); } if (dpy) wl_display_disconnect(dpy); }
};
std::unique_ptr<Output> makeWayland(bool layer, const std::string& o, int w, int h) { auto r = std::make_unique<WaylandOutput>(); if (!r->init(layer, o, w, h)) return nullptr; return r; }
std::string listOutputs() {
  struct O { std::string name; int w = 0, h = 0, x = 0, y = 0, scale = 1; wl_output* o = nullptr; }; struct S { std::vector<std::unique_ptr<O>> v; bool layer = false; } st;
  wl_display* d = wl_display_connect(nullptr); if (!d) return "[]";
  static const wl_output_listener ol = {[](void* p, wl_output*, int x, int y, int, int, int, const char*, const char*, int) { ((O*)p)->x = x; ((O*)p)->y = y; }, [](void* p, wl_output*, uint32_t f, int w, int h, int) { if (f & 1) { ((O*)p)->w = w; ((O*)p)->h = h; } }, [](void*, wl_output*) {}, [](void* p, wl_output*, int s) { ((O*)p)->scale = s; }, [](void* p, wl_output*, const char* n) { ((O*)p)->name = n; }, [](void*, wl_output*, const char*) {}};
  static const wl_registry_listener rl = {[](void* p, wl_registry* r, uint32_t n, const char* i, uint32_t v) { if (std::string(i) == "zwlr_layer_shell_v1") ((S*)p)->layer = true; if (std::string(i) == "wl_output" && v >= 4) { auto o = std::make_unique<O>(); o->o = (wl_output*)wl_registry_bind(r, n, &wl_output_interface, 4); wl_output_add_listener(o->o, &ol, o.get()); ((S*)p)->v.push_back(std::move(o)); } }, [](void*, wl_registry*, uint32_t) {}};
  wl_registry* r = wl_display_get_registry(d); wl_registry_add_listener(r, &rl, &st); wl_display_roundtrip(d); wl_display_roundtrip(d); std::string s = "[";
  for (auto& o : st.v) s += (s.size() > 1 ? "," : "") + ("{\"name\":\"" + o->name + "\",\"w\":" + std::to_string(o->w) + ",\"h\":" + std::to_string(o->h) + ",\"x\":" + std::to_string(o->x) + ",\"y\":" + std::to_string(o->y) + ",\"kind\":\"" + (st.layer ? "layer" : "wayland") + "\"}");
  wl_display_disconnect(d); return s + "]";
}
