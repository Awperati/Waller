#pragma once
#include <epoxy/egl.h>
#include <epoxy/gl.h>
struct EglCtx { EGLDisplay dpy = EGL_NO_DISPLAY; EGLContext ctx = EGL_NO_CONTEXT; EGLConfig cfg = nullptr; };
// native == nullptr gives a windowless context. device picks a render node by substring of its renderer.
bool eglInit(EglCtx& c, EGLenum platform, void* native);
bool eglInitOffscreen(EglCtx& c);
