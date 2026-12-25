#include "egl.h"
#include <cstdlib>
#include <filesystem>
#include <string>
#include "util.h"
static void onGl(GLenum, GLenum type, GLuint, GLenum sev, GLsizei, const GLchar* msg, const void*) {
  if (sev == GL_DEBUG_SEVERITY_NOTIFICATION) return;
  logf(type == GL_DEBUG_TYPE_ERROR ? 1 : 3, "GL: %s", msg);
}
static bool hasDriver() {
  if (epoxy_has_egl_extension(EGL_NO_DISPLAY, "EGL_EXT_platform_base")) return true;
  ERR("no graphics driver was found; on most distributions it is in a package called mesa"); return false;
}
bool eglInit(EglCtx& c, EGLenum platform, void* native) {
  if (!hasDriver()) return false;
  c.dpy = platform ? eglGetPlatformDisplayEXT(platform, native, nullptr) : eglGetDisplay((EGLNativeDisplayType)native);
  if (c.dpy == EGL_NO_DISPLAY || !eglInitialize(c.dpy, nullptr, nullptr)) return false;
  eglBindAPI(EGL_OPENGL_API);
  EGLint a[] = {EGL_SURFACE_TYPE, native ? EGL_WINDOW_BIT : 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_NONE};
  EGLint n = 0; EGLConfig all[64]; if (!eglChooseConfig(c.dpy, a, all, 64, &n) || !n) { ERR("no usable EGL configuration"); return false; }
  c.cfg = all[0];
  for (int i = 0; i < n; i++) { EGLint r; eglGetConfigAttrib(c.dpy, all[i], EGL_RED_SIZE, &r); if (r == 8) { c.cfg = all[i]; break; } }
  bool dbg = getenv("WALLER_GL_DEBUG");
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_CONTEXT_OPENGL_DEBUG, dbg ? EGL_TRUE : EGL_FALSE, EGL_NONE};
  c.ctx = eglCreateContext(c.dpy, c.cfg, EGL_NO_CONTEXT, ca);
  if (c.ctx == EGL_NO_CONTEXT) { ERR("this graphics driver does not offer OpenGL 4.6"); return false; }
  if (!eglMakeCurrent(c.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c.ctx)) return false;
  if (dbg) { glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS); glDebugMessageCallback(onGl, nullptr); }
  INFO("graphics: %s", glGetString(GL_RENDERER));
  // Behave like Direct3D: origin at the top left, depth from 0 to 1.
  glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
  return true;
}
bool eglInitOffscreen(EglCtx& c) {
  if (!hasDriver()) return false;
  // Use the graphics card your monitors are plugged into.
  EGLDeviceEXT devs[16]; EGLint n = 0;
  if (epoxy_has_egl_extension(EGL_NO_DISPLAY, "EGL_EXT_device_enumeration") && eglQueryDevicesEXT(16, devs, &n)) {
    int want = getenv("WALLER_GPU") ? atoi(getenv("WALLER_GPU")) : -1;
    if (want < 0) for (int i = 0; i < n && want < 0; i++) {
      const char* f = eglQueryDeviceStringEXT(devs[i], EGL_DRM_DEVICE_FILE_EXT); if (!f) continue; std::string card = std::string(f).substr(std::string(f).rfind('/') + 1); std::error_code ec;
      for (auto& e : std::filesystem::directory_iterator("/sys/class/drm/" + card + "/", ec)) { std::string st; if (startsWith(e.path().filename(), card.c_str()) && readFile(e.path().string() + "/status", st) && startsWith(st, "connected")) want = i; }
    }
    for (int i = 0; i < n; i++) {
      if (want >= 0 && want != i) continue;
      EglCtx t; t.dpy = eglGetPlatformDisplayEXT(EGL_PLATFORM_DEVICE_EXT, devs[i], nullptr);
      if (t.dpy == EGL_NO_DISPLAY || !eglInitialize(t.dpy, nullptr, nullptr)) continue;
      eglBindAPI(EGL_OPENGL_API); EGLint a[] = {EGL_SURFACE_TYPE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE}, k = 0;
      if (!eglChooseConfig(t.dpy, a, &t.cfg, 1, &k) || !k) continue;
      EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_CONTEXT_OPENGL_DEBUG, getenv("WALLER_GL_DEBUG") ? EGL_TRUE : EGL_FALSE, EGL_NONE};
      t.ctx = eglCreateContext(t.dpy, t.cfg, EGL_NO_CONTEXT, ca); if (t.ctx == EGL_NO_CONTEXT) continue;
      eglMakeCurrent(t.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, t.ctx); c = t;
      if (getenv("WALLER_GL_DEBUG")) { glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS); glDebugMessageCallback(onGl, nullptr); }
      INFO("graphics: %s", glGetString(GL_RENDERER)); glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE); return true;
    }
  }
  return eglInit(c, EGL_PLATFORM_SURFACELESS_MESA, nullptr);
}
