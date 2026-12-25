#pragma once
#include <string>
#include <vector>
#include "scene.h"
// Runs the JavaScript found inside scenes on the system's JavaScriptCore.
struct MediaState { bool enabled = false; int state = 0; std::string title, artist, album, albumArtist, genres; double position = 0, duration = 0; bool hasThumb = false; vec3 col[5]; };
class ScriptHost {
 public:
  explicit ScriptHost(Scene& s); ~ScriptHost();
  bool ready() const { return ctx_; }
  int create(Layer* l, Effect* e, const std::string& prop, Prop* p);
  void start(); void frame(float dt); bool update(int id, Value& v); void userChanged();
  void media(const MediaState& m, bool props, bool playback, bool thumb, bool timeline);
  std::string eval(const std::string& js);
  Scene& s; void* ctx_ = nullptr; std::string storagePath; bool started = false;
 private:
  struct Inst { void* fn = nullptr; int layer; bool alive = true; bool boolean = false, degrees = false; int errors = 0; double ms = 0; };
  std::vector<Inst> inst_; void* tick_ = nullptr; void* event_ = nullptr;
};
