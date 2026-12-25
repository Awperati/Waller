// Materials: reads them, fills shader variables and issues draw calls.
#include <algorithm>
#include "scene.h"

enum B { bNone, MVP, MODEL, MODELINV, VP, NORMALMODEL, ALTMODEL, ALTNORMAL, ALTVP, EFFMVP, EFFMVPINV, EFFMODEL, EFFTEX, EFFTEXINV, MVPINV, TIME, DAYTIME, FRAMETIME, COLOR4, COLOR, ALPHA, USERALPHA, BRIGHT, TEXEL, TEXELHALF, SCREEN, EYE,
  PTR, PTRLAST, PTRSTATE, PRLX, A16L, A16R, A32L, A32R, A64L, A64R, TRES, TTEXEL, TMIP, SPROT, SPTRANS, BONES, BONESALPHA, RV0, RV1, RV2, RV3, ORIR, ORIU, ORIF, VIEWR, VIEWU, VIEWF, AMBIENT, SKYLIGHT, LIGHTARR, LPOS, LCOLR, LCOLP, PATHUV, PATHREV, FULLZERO };
static const std::unordered_map<std::string, int>& builtins() {
  static const std::unordered_map<std::string, int> m = {
    {"g_ModelViewProjectionMatrix", MVP}, {"g_ModelMatrix", MODEL}, {"g_ModelMatrixInverse", MODELINV}, {"g_ViewProjectionMatrix", VP}, {"g_NormalModelMatrix", NORMALMODEL}, {"g_AltModelMatrix", ALTMODEL}, {"g_AltNormalModelMatrix", ALTNORMAL}, {"g_AltViewProjectionMatrix", ALTVP},
    {"g_EffectModelViewProjectionMatrix", EFFMVP}, {"g_EffectModelViewProjectionMatrixInverse", EFFMVPINV}, {"g_EffectModelMatrix", EFFMODEL}, {"g_EffectTextureProjectionMatrix", EFFTEX}, {"g_EffectTextureProjectionMatrixInverse", EFFTEXINV}, {"g_ModelViewProjectionMatrixInverse", MVPINV},
    {"g_Time", TIME}, {"g_Daytime", DAYTIME}, {"g_DayTime", DAYTIME}, {"g_Frametime", FRAMETIME}, {"g_FrameTime", FRAMETIME}, {"g_Color4", COLOR4}, {"g_Color", COLOR}, {"g_Alpha", ALPHA}, {"g_UserAlpha", USERALPHA}, {"g_Brightness", BRIGHT}, {"g_TexelSize", TEXEL}, {"g_TexelSizeHalf", TEXELHALF}, {"g_Screen", SCREEN}, {"g_EyePosition", EYE},
    {"g_PointerPosition", PTR}, {"g_PointerPositionLast", PTRLAST}, {"g_PointerState", PTRSTATE}, {"g_ParallaxPosition", PRLX}, {"g_AudioSpectrum16Left", A16L}, {"g_AudioSpectrum16Right", A16R}, {"g_AudioSpectrum32Left", A32L}, {"g_AudioSpectrum32Right", A32R}, {"g_AudioSpectrum64Left", A64L}, {"g_AudioSpectrum64Right", A64R},
    {"g_Texture0Rotation", SPROT}, {"g_Texture0Translation", SPTRANS}, {"g_Bones", BONES}, {"g_BonesAlpha", BONESALPHA}, {"g_RenderVar0", RV0}, {"g_RenderVar1", RV1}, {"g_RenderVar2", RV2}, {"g_RenderVar3", RV3}, {"g_OrientationRight", ORIR}, {"g_OrientationUp", ORIU}, {"g_OrientationForward", ORIF}, {"g_ViewRight", VIEWR}, {"g_ViewUp", VIEWU}, {"g_ViewForward", VIEWF},
    {"g_LightAmbientColor", AMBIENT}, {"g_LightSkylightColor", SKYLIGHT}, {"g_LightsPosition", LPOS}, {"g_LightsColorRadius", LCOLR}, {"g_LightsColorPremultiplied", LCOLP}, {"g_PathDeformationUVScale", PATHUV}, {"g_PathDeformationReveal", PATHREV}};
  return m;
}
static int builtinOf(const std::string& n) {
  if (auto it = builtins().find(n); it != builtins().end()) return it->second;
  if (startsWith(n, "g_Texture") && n.size() > 10 && isdigit((unsigned char)n[9])) {
    int slot = atoi(n.c_str() + 9); if (slot > 15) return bNone;
    if (endsWith(n, "Resolution")) return 1000 + slot; if (endsWith(n, "MipMapInfo")) return 1040 + slot; if (endsWith(n, "Texel")) return 1020 + slot;
  }
  if (startsWith(n, "g_LPoint_") || startsWith(n, "g_LSpot_") || startsWith(n, "g_LTube_") || startsWith(n, "g_LDirectional_")) return LIGHTARR;
  return bNone;
}

Value Value::from(const Json& j, const Value& like) {
  Value v = like;
  if (j.t == Json::Str && !like.str) {
    if (j.s == "true" || j.s == "false") { v.f[0] = j.s == "true"; return v; }
    float f[4]; int n = parseFloats(j.s, f, 4); if (n) { v.n = n; for (int i = 0; i < 4; i++) v.f[i] = i < n ? f[i] : 0; if (n == 1 && like.n > 1) { v.n = like.n; for (int i = 0; i < 4; i++) v.f[i] = f[0]; } }
  } else if (j.t == Json::Str) v.s = j.s;
  else if (j.t == Json::Num || j.t == Json::Bool) { if (like.str) v.s = j.str(); else { float x = (float)j.num(); v.n = like.n; for (int i = 0; i < 4; i++) v.f[i] = i < like.n ? x : 0; } }
  return v;
}
float Anim::eval(int ch) const {
  auto& k = c[ch]; if (k.empty()) return 0;
  float f = (float)t * fps;
  if (length > 0) { if (mode == 0) f = fmodf(f, length); else if (mode == 1) { f = fmodf(f, length * 2); if (f > length) f = 2 * length - f; } else f = std::min(f, length); }
  if (f < 0) f = 0;
  if (f <= k.front().frame) return k.front().value;
  for (size_t i = 0; i + 1 < k.size() || (wrap && mode == 0 && i + 1 == k.size()); i++) {
    const Key& a = k[i]; Key b = i + 1 < k.size() ? k[i + 1] : k[0]; if (i + 1 >= k.size()) b.frame = length;
    if (f > b.frame) continue; float w = b.frame - a.frame; if (w <= 0) return b.value;
    if (!a.fe && !b.be) return lerpf(a.value, b.value, (f - a.frame) / w);
    // Handles are stored as seconds and value offsets from their key.
    float x1 = a.fe ? clampf(a.fx * fps, 0, w) : 0, y1 = a.fe ? a.fy : 0, x2 = w + (b.be ? clampf(b.bx * fps, -w, 0) : 0), y2 = b.be ? b.by : 0, x = f - a.frame, lo = 0, hi = 1;
    for (int it = 0; it < 24; it++) { float s = (lo + hi) / 2, r = 1 - s; float X = 3 * r * r * s * x1 + 3 * r * s * s * x2 + s * s * s * w; (X < x ? lo : hi) = s; }
    float s = (lo + hi) / 2, r = 1 - s;
    return r * r * r * a.value + 3 * r * r * s * (a.value + y1) + 3 * r * s * s * (b.value + y2) + s * s * s * b.value;
  }
  return k.back().value;
}
void Prop::parse(const Json& j, const Value& def) {
  base = def;
  if (j.t == Json::Obj) {
    if (j["value"]) base = Value::from(j["value"], def);
    if (j["user"].t == Json::Str) user = j["user"].s; else if (j["user"].t == Json::Obj) { user = j["user"]["name"].str(); if (j["user"].has("condition")) { hasCond = true; cond = j["user"]["condition"].str(); } }
    if (j["script"].t == Json::Str && !j["script"].s.empty()) scriptJson = j;
    const Json& a = j["animation"];
    if (a.t == Json::Obj && a.has("c0")) {
      anim = std::make_shared<Anim>();
      for (int i = 0; i < 4; i++) { const Json& c = a["c" + std::to_string(i)]; if (c.t != Json::Arr) break; anim->nc = i + 1;
        for (auto& k : c.a) anim->c[i].push_back({(float)k["frame"].num(), (float)k["value"].num(), k["front"]["enabled"].truth(), k["back"]["enabled"].truth(), (float)k["front"]["x"].num(), (float)k["front"]["y"].num(), (float)k["back"]["x"].num(), (float)k["back"]["y"].num()}); }
      const Json& o = a["options"]; anim->fps = (float)o["fps"].num(30); anim->length = (float)o["length"].num(60); std::string m = o["mode"].str("loop"); anim->mode = m == "mirror" ? 1 : m == "single" ? 2 : 0;
      anim->wrap = o["wraploop"].truth(); anim->relative = a["relative"].truth(o["relative"].truth()); anim->name = o["name"].str(a["name"].str()); if (o["startpaused"].truth()) anim->playing = false;
    }
  } else if (j) base = Value::from(j, def);
  cur = base;
}

static void readMatPass(const Json& p, MatPass& m) {
  m.shader = p["shader"].str(); m.blending = p["blending"].str(m.blending); m.cull = p["cullmode"].str(m.cull); m.depthtest = p["depthtest"].str(m.depthtest); m.depthwrite = p["depthwrite"].str(m.depthwrite);
  for (auto& c : p["combos"].o) { std::string up = c.first; for (char& ch : up) ch = (char)toupper((unsigned char)ch); m.combos[up] = (int)c.second.num(); }
  for (auto& t : p["textures"].a) m.textures.push_back(t.str());
  // A material can let the user replace one of its textures, slot by slot, like an instance can.
  for (size_t k = 0; k < p["usertextures"].a.size(); k++) { const Json& t = p["usertextures"].a[k]; std::string n = t.t == Json::Obj ? t["name"].str() : t.str(); if (!n.empty()) m.userTextures[std::to_string(k)] = n; }
  for (auto& c : p["constantshadervalues"].o) m.constants[c.first].parse(c.second, Value::num(0));
}
bool Scene::loadMaterial(const std::string& path, std::vector<MatPass>& out) {
  Json j = vfs.json(path); if (!j.has("passes")) { WARN("material %s was not found", path.c_str()); return false; }
  for (auto& p : j["passes"].a) { MatPass m; readMatPass(p, m); for (auto& u : p["usershadervalues"].o) { Prop& c = m.constants[u.second.str()]; c.user = u.first; } out.push_back(std::move(m)); }
  return !out.empty();
}
MatPass* Scene::utilPass(const std::string& name) {
  auto& u = util[name]; if (!u) { u = std::make_unique<std::vector<MatPass>>(); loadMaterial("materials/util/" + name + ".json", *u); }
  return u->empty() ? nullptr : &(*u)[0];
}

bool Fbo::create(int nw, int nh, GLenum f, bool wantDepth, bool wantMips) {
  nw = std::max(1, nw); nh = std::max(1, nh); if (tex && nw == w && nh == h && f == fmt) return false;
  destroy(); w = nw; h = nh; fmt = f; mips = 1; if (wantMips) for (int a = std::max(w, h); a > 1; a /= 2) mips++;
  glCreateTextures(GL_TEXTURE_2D, 1, &tex); glTextureStorage2D(tex, mips, f, w, h);
  glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR); glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glCreateFramebuffers(1, &fbo); glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0, tex, 0);
  if (wantDepth) { glCreateRenderbuffers(1, &depth); glNamedRenderbufferStorage(depth, GL_DEPTH_COMPONENT32F, w, h); glNamedFramebufferRenderbuffer(fbo, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth); }
  if (glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) WARN("render target %dx%d is unusable", w, h);
  float z[4] = {0, 0, 0, 0}; glClearNamedFramebufferfv(fbo, GL_COLOR, 0, z); return true;
}
void Fbo::destroy() { if (fbo) glDeleteFramebuffers(1, &fbo); if (tex) glDeleteTextures(1, &tex); if (depth) glDeleteRenderbuffers(1, &depth); fbo = tex = depth = 0; w = h = 0; }
void Scene::bindTarget(const Fbo& f) { glBindFramebuffer(GL_FRAMEBUFFER, f.fbo); glViewport(0, 0, f.w, f.h); }

Scene::Geometry Scene::quad(float x0, float y0, float x1, float y1, float u1, float v1) {
  // y0 is the bottom edge; pictures are stored top row first.
  Vertex v[4] = {{{x0, y0, 0}, {0, v1}}, {{x1, y0, 0}, {u1, v1}}, {{x0, y1, 0}, {0, 0}}, {{x1, y1, 0}, {u1, 0}}};
  glNamedBufferData(quadVbo, sizeof v, v, GL_STREAM_DRAW); return {quadVao};
}
TexRef Scene::refOf(const Texture& t, int image) const { TexRef r; r.id = t.ids[(size_t)image < t.ids.size() ? image : 0]; r.w = t.w; r.h = t.h; r.iw = t.iw; r.ih = t.ih; r.fmt = t.format; r.mips = t.mips; return r; }

static void setBlend(const std::string& b, int& prep) {
  glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD); prep = 0;
  if (b == "translucent") glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  else if (b == "additive") glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);
  else if (b == "alphatocoverage") { glDisable(GL_BLEND); prep = 2; }
  else if (b == "screen") { glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR); prep = 3; }
  else if (b == "multiply") { glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA); prep = 3; }
  else if (b == "subtractive") { glBlendEquation(GL_FUNC_REVERSE_SUBTRACT); glBlendFunc(GL_ONE, GL_ONE); prep = 3; }
  else if (b == "exclusion") { glBlendFunc(GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_SRC_COLOR); prep = 3; }
  else if (b == "lighten") { glBlendEquation(GL_MAX); glBlendFunc(GL_ONE, GL_ONE); prep = 3; }
  else if (b == "darken") { glBlendEquation(GL_MIN); glBlendFunc(GL_ONE, GL_ONE); }
  else if (b == "modulate2x") { glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); prep = 4; }
  else if (b == "inversemultiply" || b == "negativetint") { glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR); prep = 3; }
  else if (b == "modulatedadditive") { glBlendFunc(GL_DST_COLOR, GL_ONE); prep = 3; }
  else glDisable(GL_BLEND);
}

bool Scene::textureByName(const std::string& n, Layer* l, TexRef& out) {
  if (n.empty()) return false;
  if (n == "_rt_FullFrameBuffer") { out = sceneCopy(); return true; }
  if (n == "_rt_MipMappedFrameBuffer") { out = sceneCopy(true); return true; }
  if (n == "_rt_4FrameBuffer") { out = refOf(half4); return half4.tex; }
  if (n == "_rt_8FrameBuffer") { out = refOf(half8); return half8.tex; }
  if (n == "_rt_Reflection") { out = refOf(reflection); return reflection.tex; }
  if (n == "_rt_Bloom") { out = refOf(bloom); return bloom.tex; }
  if (startsWith(n, "_rt_imageLayerComposite_")) {
    int id = atoi(n.c_str() + 24); auto it = byId.find(id); if (it == byId.end()) return false; Layer& o = *it->second;
    if (&o != l) { if (o.compFrame != frame) renderComposite(o); }
    if (o.compResult < 0 || !o.comp[o.compResult]) return false; out = refOf(*o.comp[o.compResult]); return true;
  }
  if (startsWith(n, "_rt_") || startsWith(n, "_alias_")) return false;
  TexturePtr t = n[0] == '/' ? textures.loadFile(n) : textures.get(n); if (!t) return false;
  out = refOf(*t, t->frames.empty() ? 0 : t->frames[t->frameAt(time)].image); return true;
}

bool Scene::drawPass(MatPass& m, DrawCtx& c, const Geometry& g, const Combos& extra, const char* blendOverride) {
  std::string blend = blendOverride ? blendOverride : m.blending; int prep;
  // Settle which switches this material needs; rebuild only when they change.
  Combos combos = m.combos; for (auto& e : extra) combos[e.first] = e.second;
  auto& meta = shaders.meta(m.shader);
  std::vector<std::string> bound(16);
  for (size_t i = 0; i < 16; i++) {
    std::string n = i < m.textures.size() ? m.textures[i] : ""; auto ut = m.userTextures.find(std::to_string(i)); if (ut != m.userTextures.end()) { auto u = user.find(ut->second); if (u != user.end() && !u->second["value"].str().empty()) n = u->second["value"].str(); }
    if (!c.tex[i].id && !n.empty()) { if (!textureByName(n, c.layer, c.tex[i])) n.clear(); }
    if (c.tex[i].id) bound[i] = n.empty() ? "bound" : n;
  }
  for (int i = 0; i < 16; i++) if (!c.tex[i].id && !meta.samplers[i].def.empty()) textureByName(meta.samplers[i].def, c.layer, c.tex[i]);
  for (int i = 0; i < 9; i++) { combos["TEX" + std::to_string(i) + "FORMAT"] = c.tex[i].fmt; }
  setBlend(blend, prep); if (prep) combos["NATIVEBLENDPREP"] = prep; if (hdr) combos["HDR"] = 1; if (ortho) combos["SCENE_ORTHO"] = 1;
  if (!m.built || combos != m.builtCombos) {
    m.prog = shaders.get(m.shader, combos, bound); m.built = true; m.builtCombos = combos;
    if (m.prog) for (int s = 0; s < 2; s++) { m.slot[s].clear(); for (auto& u : m.prog->uniforms[s]) { u.builtin = builtinOf(u.name); Prop* p = nullptr; auto it = u.material.empty() ? m.constants.end() : m.constants.find(u.material); if (it == m.constants.end()) it = m.constants.find(u.name); if (it != m.constants.end()) p = &it->second; m.slot[s].push_back(p); } }
  }
  if (!m.prog) return false; Program& P = *m.prog;
  if (blend == "darken") { /* transparent parts must not darken */ }

  std::vector<float> tmp;
  for (int s = 0; s < 2; s++) {
    auto& buf = P.shadow[s];
    for (size_t ui = 0; ui < P.uniforms[s].size(); ui++) {
      auto& u = P.uniforms[s][ui]; int rows = u.rows; const float* src = nullptr; int have = 0; float v[16];
      auto put = [&](std::initializer_list<float> l) { have = 0; for (float x : l) v[have++] = x; src = v; };
      if (u.cols > 1) {  // matrices: one 16-byte register per output component
        mat4 M; bool ok = true;
        switch (u.builtin) {
          case MVP: M = c.mvp; break; case MODEL: case ALTMODEL: M = c.model; break; case MODELINV: M = c.model.inverse(); break; case VP: case ALTVP: M = c.viewProj; break; case MVPINV: M = c.mvp.inverse(); break;
          case EFFMVP: M = c.effectMvp; break; case EFFMVPINV: M = c.effectMvp.inverse(); break; case EFFMODEL: M = c.effectModel; break; case EFFTEX: M = c.effectTexProj; break; case EFFTEXINV: M = c.effectTexProj.inverse(); break;
          case NORMALMODEL: case ALTNORMAL: { M = c.model; for (int k = 0; k < 3; k++) { float l = sqrtf(M.m[k*4]*M.m[k*4] + M.m[k*4+1]*M.m[k*4+1] + M.m[k*4+2]*M.m[k*4+2]); if (l > 0) for (int q = 0; q < 3; q++) M.m[k*4+q] /= l; } break; }
          case BONES: {
            int n = std::max(1, u.array);
            for (int b = 0; b < n; b++) { mat4 bm; if (c.bones && b < (int)c.bones->size()) bm = (*c.bones)[b]; for (int r = 0; r < u.rows; r++) { size_t at = u.offset + b * (u.stride ? u.stride : 48) + r * 16; if (at + 16 > buf.size()) break; float row[4] = {bm.m[r], bm.m[4+r], bm.m[8+r], bm.m[12+r]}; memcpy(&buf[at], row, 16); } }
            ok = false; break;
          }
          default: ok = false; 
        }
        if (ok) for (int r = 0; r < u.rows; r++) { float row[4] = {M.m[r], M.m[4+r], M.m[8+r], M.m[12+r]}; size_t at = u.offset + r * 16; if (at + u.cols * 4 <= buf.size()) memcpy(&buf[at], row, u.cols * 4); }
        continue;
      }
      if (Prop* p = m.slot[s][ui]) { have = p->cur.n; src = p->cur.f; if (have == 1 && rows > 1) { for (int i = 0; i < rows; i++) v[i] = p->cur.f[0]; src = v; have = rows; } }
      else if (!u.material.empty() && u.hasDef) { have = (int)u.def.size(); src = u.def.data(); if (have == 1 && rows > 1) { for (int i = 0; i < rows; i++) v[i] = u.def[0]; src = v; have = rows; } }
      if (!src) switch (u.builtin) {
        case TIME: put({(float)time}); break; case FRAMETIME: put({dt}); break;
        case DAYTIME: { time_t t0 = ::time(nullptr); tm lt; localtime_r(&t0, &lt); put({(lt.tm_hour * 3600 + lt.tm_min * 60 + lt.tm_sec) / 86400.f}); break; }
        case COLOR4: put({c.color.x * c.brightness, c.color.y * c.brightness, c.color.z * c.brightness, c.color.w}); break;
        case COLOR: put({c.color.x * c.brightness, c.color.y * c.brightness, c.color.z * c.brightness}); break;
        case ALPHA: case USERALPHA: put({c.color.w}); break; case BRIGHT: put({c.brightness}); break;
        case TEXEL: put({c.texel.x, c.texel.y}); break; case TEXELHALF: put({c.texel.x / 2, c.texel.y / 2}); break;
        case SCREEN: put({(float)outW, (float)outH, outH ? (float)outW / outH : 1}); break; case EYE: put({c.eye.x, c.eye.y, c.eye.z}); break;
        case PTR: put({mouse.x, mouse.y}); break; case PTRLAST: put({mouseLast.x, mouseLast.y}); break; case PTRSTATE: put({0, 0, mouseDown ? 1.f : 0.f, 0}); break; case PRLX: put({parallaxPos.x, 1 - parallaxPos.y}); break;
        case A16L: src = audio.l16; have = 16; break; case A16R: src = audio.r16; have = 16; break; case A32L: src = audio.l32; have = 32; break; case A32R: src = audio.r32; have = 32; break; case A64L: src = audio.l64; have = 64; break; case A64R: src = audio.r64; have = 64; break;
        case SPROT: put({c.spriteRot.x, c.spriteRot.y, c.spriteRot.z, c.spriteRot.w}); break; case SPTRANS: put({c.spriteTrans.x, c.spriteTrans.y}); break;
        case BONESALPHA: tmp.assign((size_t)std::max(1, u.array), 1.f); src = tmp.data(); have = (int)tmp.size(); break;
        case RV0: case RV1: case RV2: case RV3: src = &c.rv[u.builtin - RV0].x; have = 4; break;
        case ORIR: put({c.orient[0].x, c.orient[0].y, c.orient[0].z}); break; case ORIU: put({c.orient[1].x, c.orient[1].y, c.orient[1].z}); break; case ORIF: put({c.orient[2].x, c.orient[2].y, c.orient[2].z}); break;
        case VIEWR: put({c.viewRight.x, c.viewRight.y, c.viewRight.z}); break; case VIEWU: put({c.viewUp.x, c.viewUp.y, c.viewUp.z}); break; case VIEWF: put({c.viewFwd.x, c.viewFwd.y, c.viewFwd.z}); break;
        case AMBIENT: { vec3 a = general["ambientcolor"].cur.v3(); put({a.x, a.y, a.z}); break; } case SKYLIGHT: { vec3 a = general["skylightcolor"].cur.v3(); put({a.x, a.y, a.z}); break; }
        case PATHUV: put({1, 1}); break; case PATHREV: put({-1, 0}); break;
        case LIGHTARR: case LPOS: case LCOLR: case LCOLP: { auto it = lightData.find(u.name); if (it != lightData.end() && !it->second.empty()) { src = &it->second[0].x; have = (int)it->second.size() * 4; } break; }
        default:
          if (u.builtin >= 1000) { int k = (u.builtin - 1000) % 20; auto& t = c.tex[k < 16 ? k : 0];
            if (u.builtin >= 1040) put({(float)std::max(0, t.mips - 1)}); else if (u.builtin >= 1020) put({1.f / t.w, 1.f / t.h, (float)t.w, (float)t.h}); else put({(float)t.w, (float)t.h, (float)t.iw, (float)t.ih}); }
      }
      if (!src) { static const float zero[64] = {}; src = zero; have = rows; }
      int n = u.array ? u.array : 1;
      for (int i = 0; i < n; i++) {
        size_t at = u.offset + (size_t)i * (u.array ? u.stride : 0); if (at + rows * 4 > buf.size()) break;
        for (int r = 0; r < rows; r++) { int k = i * rows + r; float x = k < have ? src[k] : 0; if (u.integer) { int iv = (int)x; memcpy(&buf[at + r * 4], &iv, 4); } else memcpy(&buf[at + r * 4], &x, 4); }
      }
    }
    glNamedBufferSubData(P.ubo[s], 0, (GLsizeiptr)buf.size(), buf.data()); glBindBufferBase(GL_UNIFORM_BUFFER, (GLuint)s, P.ubo[s]);
  }
  glUseProgram(P.id);
  static GLuint black = 0; if (!black) { glCreateTextures(GL_TEXTURE_2D, 1, &black); glTextureStorage2D(black, 1, GL_RGBA8, 1, 1); uint8_t px[4] = {0, 0, 0, 0}; glTextureSubImage2D(black, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px); }
  for (int i = 0; i < 16; i++) if (P.samplerMask & (1u << i)) glBindTextureUnit((GLuint)i, c.tex[i].id ? c.tex[i].id : black);
  // Files may leave these out: 3D models then expect depth checks and hidden back faces.
  bool solid = c.layer && c.layer->kind == Kind::Model, deep = solid || (!ortho && c.layer && c.layer->kind == Kind::Particle);
  bool dt = m.depthtest.empty() ? deep : m.depthtest == "enabled", dw = blend != "additive" && blend != "translucent" && (m.depthwrite.empty() ? solid : m.depthwrite == "enabled"); bool nocull = m.cull.empty() ? !solid : m.cull == "nocull";
  if (nocull) glDisable(GL_CULL_FACE); else { glEnable(GL_CULL_FACE); glFrontFace(GL_CCW); glCullFace(GL_BACK); }
  if (dt) { glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); } else if (dw) { glEnable(GL_DEPTH_TEST); glDepthFunc(GL_ALWAYS); } else glDisable(GL_DEPTH_TEST);
  glDepthMask(dw);
  glBindVertexArray(g.vao);
  if (g.indexed) glDrawElements(g.mode, g.count, g.type, (void*)(intptr_t)g.first); else glDrawArrays(g.mode, g.first, g.count);
  glDepthMask(GL_TRUE); return true;
}
