#pragma once
#include <functional>
#include <memory>
#include <string>
#include "egl.h"
#include "scene.h"
// Where finished pictures go. render() hands over a framebuffer of the given size.
struct Output {
  using Draw = std::function<void(GLuint fbo, int w, int h, bool flip)>;
  EglCtx egl; int w = 0, h = 0; std::function<void(float, float, bool, bool)> onMouse; bool closed = false;
  virtual ~Output() = default;
  virtual int fd() { return -1; }             // extra thing to wait on
  virtual uint32_t nodeId() { return 0; }     // stream address, when there is one
  virtual int covered() { return 0; }         // 1: maximized window in front, 2: fullscreen
  virtual void dispatch() {}                  // handle pending events
  virtual bool wants() = 0;                   // true when a new picture is useful
  virtual void present(const Draw& d) = 0;
};
std::unique_ptr<Output> makeWayland(bool layer, const std::string& output, int w, int h);
std::unique_ptr<Output> makeStream(const std::string& name, int w, int h, int fps);
std::unique_ptr<Output> makeX11(const std::string& output);
std::string listOutputs();  // monitors as a JSON list
std::string listX11();
