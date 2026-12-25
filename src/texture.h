#pragma once
#include <epoxy/gl.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "util.h"
#include "vfs.h"

struct Image { int w = 0, h = 0; std::vector<uint8_t> rgba; };
bool decodeImage(const std::string& data, Image& out);

// Runs the system ffmpeg as a helper so videos inside scenes decode off-thread.
class VideoSource {
 public:
  // maxW and maxH let big videos shrink on the graphics card before they are copied.
  explicit VideoSource(const std::string& path, int maxW = 3840, int maxH = 2160);
  ~VideoSource();
  bool ok() const { return w > 0; }
  bool upload(GLuint tex);  // true when a new frame was uploaded
  int w = 0, h = 0; double fps = 30, duration = 0;
  std::atomic<bool> paused{false};
  std::atomic<double> rate{1.0}; std::atomic<int> loops{0};
  bool hasAudio = false;
 private:
  void run();
  std::string path_; std::thread th_; std::atomic<bool> stop_{false};
  std::mutex mu_; std::vector<uint8_t> frame_; bool fresh_ = false; std::atomic<int> pid_{-1}; int srcW_ = 0, srcH_ = 0; bool h26x_ = false, bt601_ = false, full_ = false; GLuint y_ = 0, uv_ = 0, fbo_ = 0;
};

std::vector<std::string> ffmpegCommand(bool needsH26x, const std::string& file);
struct SpriteFrame { int image; float time; float u, v, ax, ay, bx, by; };  // uv = (u,v) + x*(ax,ay) + y*(bx,by)

struct Texture {
  std::vector<GLuint> ids;
  int w = 1, h = 1;    // size of the stored picture, padding included
  int iw = 1, ih = 1;  // size of the visible part
  int format = 0;      // engine format number, used by TEXnFORMAT
  bool clamp = false, nearest = false;
  std::vector<SpriteFrame> frames; float frameTotal = 0; int frameW = 0, frameH = 0;
  std::unique_ptr<VideoSource> video;
  int mips = 1;
  GLuint id() const { return ids.empty() ? 0 : ids[0]; }
  int frameAt(double t) const;
  ~Texture();
};
using TexturePtr = std::shared_ptr<Texture>;

class TextureCache {
 public:
  explicit TextureCache(Vfs& v) : vfs_(v) {}
  TexturePtr get(const std::string& name);  // "effects/x" -> materials/effects/x.tex
  TexturePtr load(const std::string& path);
  TexturePtr loadFile(const std::string& realPath);  // a picture the user picked
  void updateVideos();
  static TexturePtr fromImage(const Image& img, bool clamp = true, bool mips = false);
 private:
  Vfs& vfs_;
  std::unordered_map<std::string, TexturePtr> map_;
};
