#pragma once
#include <deque>
#include <memory>
#include <vector>
#include "scene.h"

struct Particle {
  vec3 p, v, rot, av, color{1, 1, 1}; float size = 20, alpha = 1, life = 1, age = 0, frame = 0, seed[4]; uint32_t serial = 0; int order = 0;
  float dSize = 1, dAlpha = 1; vec3 dColor{1, 1, 1}; std::vector<vec3> trail; float trailT = 0;
};
struct PDef;
struct PSim {
  const PDef* def = nullptr; std::vector<Particle> ps; std::vector<float> emitAcc, emitAge; std::vector<bool> burst; double t = 0; bool stopped = false;
  uint32_t follow = 0; bool anchored = false; vec3 anchor; std::vector<std::vector<std::unique_ptr<PSim>>> kids;
};
struct PDef {
  Json j; std::vector<MatPass> mats; int flags = 0, maxcount = 1000; float seqMul = 1; int animMode = 0; TexturePtr tex; int frames = 0; float fw = 1, fh = 1, ratio = 1;
  struct Cp { vec3 off; int flags = 0; bool pointer = false; }; Cp cp[8]; struct Kid { std::unique_ptr<PDef> def; int type = 0; vec3 origin, scale{1, 1, 1}, angles; float prob = 1; int maxcount = 20; }; std::vector<Kid> kids;
};
struct ParticleSystem {
  Scene& s; Layer& l; std::unique_ptr<PDef> def; PSim root; Json over; uint32_t serial = 1; bool started = false, emitting = true; float warm = 0;
  GLuint vao = 0, vbo = 0, ibo = 0, rvao = 0, rvbo = 0; size_t quads = 0;
  ParticleSystem(Scene& a, Layer& b) : s(a), l(b) {} ~ParticleSystem();
  static std::unique_ptr<ParticleSystem> load(Scene&, Layer&, const std::string& path, const Json& over);
  void update(float dt); void draw(); void materials(std::vector<Prop*>& out); void burst(int n) { pendingBurst += n; }
 private:
  int pendingBurst = 0; float ov(const char* k) const; vec3 cpPos(const PSim& m, int i) const;
  std::unique_ptr<PDef> read(const std::string& path, int depth);
  void step(PSim& m, float dt, int depth); void spawn(PSim& m, const Json& em, vec3 org, float perc); void op(PSim& m, const Json& o, float dt);
  void collect(PSim& m, const PDef* d, std::vector<PSim*>& out); void drawDef(const PDef& d); float audio(const Json& o) const;
};
