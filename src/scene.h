#pragma once
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include "json.h"
#include "shader.h"
#include "texture.h"
#include "util.h"
#include "vfs.h"

struct Value {
  float f[4] = {0, 0, 0, 0}; int n = 1; std::string s; bool str = false;
  bool truth() const { return str ? !(s.empty() || s == "0" || s == "false") : f[0] != 0; }
  vec3 v3() const { return n == 1 ? vec3{f[0], f[0], f[0]} : vec3{f[0], f[1], f[2]}; }
  static Value num(float x) { Value v; v.f[0] = x; return v; }
  static Value vec(float x, float y, float z) { Value v; v.f[0] = x; v.f[1] = y; v.f[2] = z; v.n = 3; return v; }
  static Value text(const std::string& t) { Value v; v.str = true; v.s = t; return v; }
  static Value from(const Json& j, const Value& like);
};

struct Anim {
  struct Key { float frame, value; bool fe, be; float fx, fy, bx, by; };
  std::vector<Key> c[4]; int nc = 0; float fps = 30, length = 60; int mode = 0; bool relative = false, wrap = false;
  bool playing = true; double t = 0; float rate = 1; std::string name;
  float eval(int ch) const;
};

struct Prop {
  Value base, cur; std::string user, cond; bool hasCond = false;
  std::shared_ptr<Anim> anim; int script = -1; Json scriptJson;
  void parse(const Json& j, const Value& def);
  bool dynamic() const { return anim || script >= 0; }
  void setBase(const Value& v) { base = v; if (!anim) cur = v; }
};

struct Fbo { GLuint fbo = 0, tex = 0, depth = 0; int w = 0, h = 0; GLenum fmt = 0; int mips = 1; bool create(int w, int h, GLenum fmt, bool depth = false, bool mips = false); void destroy(); ~Fbo() { destroy(); } };
using FboPtr = std::shared_ptr<Fbo>;

struct TexRef { GLuint id = 0; int w = 1, h = 1, iw = 1, ih = 1; int fmt = 0, mips = 1; };

struct MatPass {
  std::string shader, blending = "normal", cull, depthtest, depthwrite;
  Combos combos; std::vector<std::string> textures; std::map<std::string, Prop> constants; std::map<std::string, std::string> userTextures;
  ProgramPtr prog; Combos builtCombos; bool built = false; std::vector<Prop*> slot[2];
};
struct EffectPass { int kind = 0; MatPass mat; std::string target, source; std::map<int, std::string> bind; };  // kind 0 draw, 1 copy, 2 swap
struct Effect { std::string name, file; int id = 0; Prop visible; std::vector<EffectPass> passes; struct FboDef { std::string name; float scale = 1; int fit = 0; std::string format; }; std::vector<FboDef> fbos; std::map<std::string, FboPtr> live; };

struct Vertex { float p[3], uv[2]; };
struct Mesh {
  GLuint vao = 0, vbo = 0, ibo = 0; int count = 0; GLenum type = GL_UNSIGNED_SHORT; uint32_t fmt = 0;
  std::vector<std::string> materials; std::vector<std::vector<MatPass>> mats;
  ~Mesh();
};
struct Bone { int parent = -1; mat4 local, bind, invBind; std::string name; };
struct BoneAnim { int id = 0; std::string name, mode; float fps = 30; int frames = 0; struct Key { float p[3], r[3], s[3]; }; std::vector<std::vector<Key>> tracks; };
struct Model { std::vector<std::unique_ptr<Mesh>> meshes; std::vector<Bone> bones; std::vector<BoneAnim> anims; float uvMax[2] = {1, 1}; };
struct AnimLayer { int id = 0, animation = 0; std::string name; Prop blend, rate, visible; bool additive = false; double t = 0; bool playing = true; };

struct ParticleSystem;
struct SoundPlayer;
struct Scene;
enum class Kind { Group, Image, Text, Particle, Sound, Light, Model, Shape };

struct Layer {
  Scene* scene = nullptr; int id = 0, parent = 0; std::string name; Kind kind = Kind::Group;
  std::map<std::string, Prop> props;   // everything scripts and settings may change
  Prop& p(const std::string& n) { return props[n]; }
  bool has(const std::string& n) const { return props.count(n); }
  Layer* par = nullptr; int attachment = -1; mat4 world; bool worldVisible = true;
  // cached hot values
  Prop *origin, *scale, *angles, *visible, *alpha, *color, *brightness, *parallax;
  // image, text, shape
  std::vector<MatPass> material; std::string alignment = "center"; vec2 size{0, 0}; bool sized = false;
  bool fullscreen = false, passthrough = false, solid = false, projectLayer = false, copyBackground = false, perspective = false; int blendMode = 0;
  std::vector<std::unique_ptr<Effect>> effects; FboPtr comp[2]; int compResult = -1; uint64_t compFrame = 0; bool referenced = false;
  TexturePtr tex0; double animStart = 0; float texRate = 1; bool texPlaying = true; int texFrame = -1;
  std::shared_ptr<Model> model; std::vector<AnimLayer> animLayers; std::vector<mat4> bones, boneWorld;
  // text
  std::string textKey; vec3 textColor; TexturePtr textTex; Json raw;
  std::unique_ptr<ParticleSystem> particles; std::unique_ptr<SoundPlayer> sound;
  bool hover = false; std::vector<int> scripts;
  Layer(); ~Layer();
};

struct AudioData { float l64[64] = {}, r64[64] = {}, l32[32] = {}, r32[32] = {}, l16[16] = {}, r16[16] = {}; };
class ScriptHost;

struct DrawCtx {
  mat4 model, viewProj, mvp; vec4 color{1, 1, 1, 1}; float brightness = 1; TexRef tex[16]; Layer* layer = nullptr;
  mat4 effectMvp, effectModel, effectTexProj; vec4 rv[4]; const std::vector<mat4>* bones = nullptr; vec2 texel{0, 0};
  vec4 spriteRot{1, 0, 0, 1}; vec2 spriteTrans{0, 0}; vec3 eye; vec3 orient[3]; vec3 viewRight{1, 0, 0}, viewUp{0, 1, 0}, viewFwd{0, 0, -1};
};

struct Scene {
  Vfs vfs; TextureCache textures{vfs}; ShaderCompiler shaders{vfs};
  Json project, root; std::string dir, workshopId; std::map<std::string, Json> user;
  std::vector<std::unique_ptr<Layer>> layers; std::unordered_map<int, Layer*> byId; int nextId = 1000000;
  std::unique_ptr<ScriptHost> scripts; AudioData audio; std::map<std::string, Prop> general;
  double time = 0; float dt = 0; uint64_t frame = 0; int outW = 0, outH = 0;
  vec2 mouse{0.5f, 0.5f}, mouseLast{0.5f, 0.5f}, parallaxPos{0.5f, 0.5f}; bool mouseDown = false, mouseWas = false, mouseInside = true;
  // The user's parallax choice (wec_parallax): 0 keeps the wallpaper's own, 1 turns it on, 2 turns it off.
  // Strength (wec_parallaxstrength) 1..100 sets the amount up to 1.0, 0 picks one by itself.
  int parallaxMode = 0; float parallaxStrength = 0;
  bool parallaxOn(); float parallaxAmount(); float parallaxInfluence();
  bool ortho = true; float sw = 1920, sh = 1080, visW = 1920, visH = 1080; vec3 camEye, camCenter, camUp{0, 1, 0}; float fov = 50, nearZ = 0.01f, farZ = 10000;
  struct CamKey { float t; vec3 eye, center, up; float zoom; }; struct CamPath { float duration; std::vector<CamKey> keys; }; std::vector<CamPath> paths; int pathIdx = 0; double pathT = 0;
  mat4 view, proj, viewProj, perspVP; vec3 perspEye; vec2 shake{0, 0}; bool hdr = false; float volume = 1; bool muted = false; std::string fit = "cover";
  Fbo sceneFb, copyFb, half4, half8, bloom, reflection; std::vector<FboPtr> hdrMips; bool copyDirty = true;
  int lightCounts[4] = {0, 0, 0, 0}; std::map<std::string, std::vector<vec4>> lightData;
  std::mt19937 rng{12345};

  Scene(); ~Scene();
  bool load(const std::string& path, const std::string& assets);
  void setUser(const std::string& key, const Json& v);
  void applyUser(bool notify);
  void setMouse(float x, float y, bool down) { mouse = {x, y}; mouseDown = down; }
  void step(double dt);
  void render(int w, int h, GLuint target, bool flip);

  Layer* addLayer(const Json& o, int index = -1);
  void removeLayer(int id);
  Layer* find(const std::string& name);
  bool loadMaterial(const std::string& path, std::vector<MatPass>& out);
  std::shared_ptr<Model> loadModel(const std::string& path);
  std::vector<Prop*> allProps(Layer& l);
  vec3 cursorWorld() const;
  bool hit(Layer& l, vec3 w) const;
  float rnd(float a, float b) { return a + (b - a) * std::uniform_real_distribution<float>(0, 1)(rng); }
  void initDynamic(Layer& l);

  // drawing
  struct Geometry { GLuint vao; int first = 0, count = 4; GLenum mode = GL_TRIANGLE_STRIP; bool indexed = false; GLenum type = GL_UNSIGNED_SHORT; };
  bool drawPass(MatPass& m, DrawCtx& c, const Geometry& g, const Combos& extra, const char* blendOverride = nullptr);
  void bindTarget(const Fbo& f);
  Geometry quad(float x0, float y0, float x1, float y1, float u1 = 1, float v1 = 1);
  TexRef sceneCopy(bool mips = false);
  TexRef refOf(const Texture& t, int image = 0) const;
  TexRef refOf(const Fbo& f) const { return {f.tex, f.w, f.h, f.w, f.h, 0, f.mips}; }
  bool prepareLayer(Layer& l, DrawCtx& base, Combos& extra, vec2& sz);
  void renderComposite(Layer& l);
  void drawLayer(Layer& l);
  void drawModel(Layer& l);
  void updateTransforms(); void updateLights(); void updateCamera(); void updateBones(Layer& l);
  void postprocess();
  TexturePtr renderText(Layer& l, vec2& sz);
  GLuint quadVao = 0, quadVbo = 0, sampler = 0; std::map<std::string, std::unique_ptr<std::vector<MatPass>>> util; MatPass* utilPass(const std::string& name);
  DrawCtx sceneCtx(const mat4& model, bool perspective = false);
  bool toComposite(const Layer& l) const;
  bool textureByName(const std::string& n, Layer* l, TexRef& out);
};
