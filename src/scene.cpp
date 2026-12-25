// Loads a scene and draws its layers in order.
#include "scene.h"
#include <algorithm>
#include <ctime>
#include <filesystem>
#include "particles.h"
#include "script.h"
#include "sound.h"
namespace fs = std::filesystem;

Mesh::~Mesh() { if (vbo) glDeleteBuffers(1, &vbo); if (ibo) glDeleteBuffers(1, &ibo); if (vao) glDeleteVertexArrays(1, &vao); }
Layer::Layer() {
  auto def = [&](const char* n, Value v) { Prop& q = props[n]; q.base = q.cur = v; return &q; };
  origin = def("origin", Value::vec(0, 0, 0)); scale = def("scale", Value::vec(1, 1, 1)); angles = def("angles", Value::vec(0, 0, 0)); visible = def("visible", Value::num(1));
  alpha = def("alpha", Value::num(1)); color = def("color", Value::vec(1, 1, 1)); brightness = def("brightness", Value::num(1)); parallax = def("parallaxDepth", Value{{1, 1}, 2});
}
Layer::~Layer() = default;
Scene::Scene() = default;
Scene::~Scene() { scripts.reset(); layers.clear(); util.clear(); if (quadVbo) glDeleteBuffers(1, &quadVbo); if (quadVao) glDeleteVertexArrays(1, &quadVao); }

static vec3 v3(const Json& j, vec3 d) { float f[3]; return j.t == Json::Str && parseFloats(j.s, f, 3) == 3 ? vec3{f[0], f[1], f[2]} : d; }

bool Scene::load(const std::string& path, const std::string& assets) {
  dir = path; std::string pj = path;
  if (fs::is_directory(path)) pj = path + "/project.json"; else dir = fs::path(path).parent_path();
  std::string s; if (!readFile(pj, s)) { ERR("cannot read %s", pj.c_str()); return false; }
  project = Json::parse(s); workshopId = fs::path(dir).filename();
  std::string file = project["file"].str("scene.json");
  std::string pkg = dir + "/" + fs::path(file).replace_extension(".pkg").string();
  if (fs::exists(pkg)) { if (!vfs.openPackage(pkg)) return false; } else if (fs::exists(dir + "/scene.pkg")) vfs.openPackage(dir + "/scene.pkg");
  vfs.addDir(dir); vfs.addDir(assets);
  root = vfs.json(file); if (!root.has("objects")) { ERR("%s has no scene in it", dir.c_str()); return false; }
  for (auto& p : project["general"]["properties"].o) { Json m = p.second; auto u = user.find(p.first); if (u != user.end() && u->second["value"]) m.set("value", u->second["value"]); user[p.first] = m; }

  glCreateVertexArrays(1, &quadVao); glCreateBuffers(1, &quadVbo); glVertexArrayVertexBuffer(quadVao, 0, quadVbo, 0, sizeof(Vertex));
  glEnableVertexArrayAttrib(quadVao, 0); glVertexArrayAttribFormat(quadVao, 0, 3, GL_FLOAT, GL_FALSE, 0); glVertexArrayAttribBinding(quadVao, 0, 0);
  glEnableVertexArrayAttrib(quadVao, 1); glVertexArrayAttribFormat(quadVao, 1, 2, GL_FLOAT, GL_FALSE, 12); glVertexArrayAttribBinding(quadVao, 1, 0);

  const Json& g = root["general"]; bool ortho0 = g["orthogonalprojection"].t == Json::Obj;
  auto gp = [&](const char* n, Value d) { Prop& p = general[n]; p.parse(g[n], d); };
  gp("clearcolor", Value::vec(0.7f, 0.7f, 0.7f)); gp("ambientcolor", Value::vec(0.3f, 0.3f, 0.3f)); gp("skylightcolor", Value::vec(0.3f, 0.3f, 0.3f)); gp("zoom", Value::num(1));
  gp("bloom", Value::num(ortho0 ? 0 : 1)); gp("bloomstrength", Value::num(2)); gp("bloomthreshold", Value::num(0.65f)); gp("bloomtint", Value::vec(1, 1, 1));
  gp("bloomhdrstrength", Value::num(2)); gp("bloomhdrthreshold", Value::num(1)); gp("bloomhdrfeather", Value::num(0.1f)); gp("bloomhdrscatter", Value::num(1.619f)); gp("bloomhdriterations", Value::num(8));
  gp("cameraparallax", Value::num(0)); gp("cameraparallaxamount", Value::num(0.5f)); gp("cameraparallaxdelay", Value::num(0.1f)); gp("cameraparallaxmouseinfluence", Value::num(0.5f));
  gp("camerashake", Value::num(0)); gp("camerashakeamplitude", Value::num(0.5f)); gp("camerashakeroughness", Value::num(1)); gp("camerashakespeed", Value::num(3)); gp("fov", Value::num(50)); gp("perspectiveoverridefov", Value::num(0));
  hdr = g["hdr"].truth(); nearZ = (float)g["nearz"].num(0.01); farZ = (float)g["farz"].num(10000);
  const Json& op = g["orthogonalprojection"]; ortho = op.t == Json::Obj;
  if (ortho) { sw = (float)op["width"].num(0); sh = (float)op["height"].num(0); }
  camEye = v3(root["camera"]["eye"], {0, 0, 1}); camCenter = v3(root["camera"]["center"], {0, 0, 0}); camUp = v3(root["camera"]["up"], {0, 1, 0});
  for (auto& pf : root["camera"]["paths"].a) for (auto& p : vfs.json(pf.str())["paths"].a) {
    CamPath cp; cp.duration = (float)p["duration"].num(5);
    for (auto& t : p["transforms"].a) cp.keys.push_back({(float)t["timestamp"].num(), v3(t["eye"], camEye), v3(t["center"], camCenter), v3(t["up"], camUp), (float)t["zoom"].num(1)});
    if (!cp.keys.empty()) paths.push_back(cp);
  }
  scripts = std::make_unique<ScriptHost>(*this);
  // Settings must be in place before layers read them.
  for (auto& o : root["objects"].a) addLayer(o);
  if (ortho && (sw <= 0 || sh <= 0)) { sw = 1920; sh = 1080; for (auto& l : layers) if (l->kind == Kind::Image && l->sized) { sw = l->size.x; sh = l->size.y; break; } }
  for (auto& l : layers) for (auto& e : l->effects) for (auto& p : e->passes) for (auto& t : p.mat.textures) if (startsWith(t, "_rt_imageLayerComposite_")) { auto it = byId.find(atoi(t.c_str() + 24)); if (it != byId.end()) it->second->referenced = true; }
  applyUser(false);
  updateTransforms();
  std::vector<Layer*> ls; for (auto& l : layers) ls.push_back(l.get());
  for (auto& g : general) if (g.second.scriptJson) g.second.script = scripts->create(nullptr, nullptr, g.first, &g.second);
  for (auto* l : ls) initDynamic(*l);
  scripts->start();
  return true;
}

std::vector<Prop*> Scene::allProps(Layer& l) {
  std::vector<Prop*> r; for (auto& p : l.props) r.push_back(&p.second);
  for (auto& m : l.material) for (auto& c : m.constants) r.push_back(&c.second);
  for (auto& e : l.effects) { r.push_back(&e->visible); for (auto& p : e->passes) for (auto& c : p.mat.constants) r.push_back(&c.second); }
  if (l.kind == Kind::Model && l.model) for (auto& m : l.model->meshes) for (auto& sk : m->mats) for (auto& mp : sk) for (auto& c : mp.constants) r.push_back(&c.second);
  if (l.particles) l.particles->materials(r);
  for (auto& a : l.animLayers) { r.push_back(&a.blend); r.push_back(&a.rate); r.push_back(&a.visible); }
  return r;
}
void Scene::initDynamic(Layer& l) {
  for (auto& p : l.props) if (p.second.scriptJson) p.second.script = scripts->create(&l, nullptr, p.first, &p.second);
  for (auto& e : l.effects) { if (e->visible.scriptJson) e->visible.script = scripts->create(&l, e.get(), "visible", &e->visible); for (auto& ps : e->passes) for (auto& c : ps.mat.constants) if (c.second.scriptJson) c.second.script = scripts->create(&l, e.get(), c.first, &c.second); }
  for (auto& a : l.animLayers) for (auto& q : {std::pair<const char*, Prop*>{"blend", &a.blend}, {"rate", &a.rate}, {"visible", &a.visible}}) if (q.second->scriptJson) q.second->script = scripts->create(&l, nullptr, q.first, q.second);
}
bool Scene::parallaxOn() { return parallaxMode == 1 || (parallaxMode != 2 && general["cameraparallax"].cur.truth()); }
float Scene::parallaxAmount() {
  float a = general["cameraparallaxamount"].cur.f[0]; if (parallaxMode != 1) return a;
  // Many wallpapers switch parallax on with an amount of 0, so "on" needs a working default.
  // Keep the movement small enough that the zoom in updateCamera can still hide the edges.
  a = parallaxStrength > 0 ? parallaxStrength / 100 : a > 0 ? a : 0.25f; return std::min(a, 0.5f / std::max(0.01f, parallaxInfluence()));
}
float Scene::parallaxInfluence() { float i = general["cameraparallaxmouseinfluence"].cur.f[0]; return parallaxMode == 1 && i <= 0 ? 0.5f : i; }
void Scene::setUser(const std::string& k, const Json& v) {
  if (k == "wec_parallax") { parallaxMode = (int)v.num(); return; }
  if (k == "wec_parallaxstrength") { parallaxStrength = std::clamp((float)v.num(), 0.f, 100.f); return; }
  Json& j = user[k]; if (j.t != Json::Obj) j = Json(), j.t = Json::Obj; j.set("value", v); }
void Scene::applyUser(bool notify) {
  auto apply = [&](Prop& p) {
    if (p.user.empty()) return; auto it = user.find(p.user); if (it == user.end()) return; const Json& v = it->second["value"]; if (!v) return;
    if (p.hasCond) p.setBase(Value::num(v.str() == p.cond || (v.t == Json::Bool && v.b == (p.cond == "1" || p.cond == "true")))); else p.setBase(Value::from(v, p.base));
  };
  for (auto& g : general) apply(g.second);
  for (auto& l : layers) for (Prop* p : allProps(*l)) apply(*p);
  if (notify && scripts) scripts->userChanged();
}

static void parseEffect(Scene& s, const Json& e, Effect& fx) {
  fx.file = e["file"].str(); fx.name = e["name"].str(); fx.id = (int)e["id"].num(); fx.visible.parse(e["visible"], Value::num(1));
  Json d = s.vfs.json(fx.file);
  if (!d.has("passes")) { WARN("effect %s was not found", fx.file.c_str()); return; }
  for (auto& f : d["fbos"].a) fx.fbos.push_back({f["name"].str(), (float)f["scale"].num(1), (int)f["fit"].num(0), f["format"].str("rgba8888")});
  size_t all = d["passes"].size(), draws = 0; for (auto& p : d["passes"].a) if (p.has("material")) draws++;
  const Json& ov = e["passes"]; bool byDraw = ov.size() < all && ov.size() <= draws; size_t di = 0, i = 0;
  for (auto& p : d["passes"].a) {
    EffectPass ep; ep.target = p["target"].str(); ep.source = p["source"].str(); std::string cmd = p["command"].str();
    const Json& o = ov[byDraw ? di : i]; i++;
    if (cmd == "copy") ep.kind = 1; else if (cmd == "swap") ep.kind = 2;
    else {
      di++; std::vector<MatPass> ms; if (!s.loadMaterial(p["material"].str(), ms)) continue; ep.mat = std::move(ms[0]);
      for (auto& b : p["bind"].a) ep.bind[(int)b["index"].num()] = b["name"].str();
      for (auto& c : o["combos"].o) ep.mat.combos[c.first] = (int)c.second.num();
      for (auto& c : o["constantshadervalues"].o) { std::string def; auto& u = s.shaders.meta(ep.mat.shader).uniforms; Value like = Value::num(0); for (auto& x : u) if (x.second.material == c.first) like.n = std::max<int>(1, (int)x.second.def.size()); Prop& q = ep.mat.constants[c.first]; q = Prop(); q.parse(c.second, like); }
      const Json& tx = o["textures"]; for (size_t k = 0; k < tx.size(); k++) if (tx[k] && !tx[k].str().empty()) { if (ep.mat.textures.size() <= k) ep.mat.textures.resize(k + 1); ep.mat.textures[k] = tx[k].str(); }
      const Json& ut = o["usertextures"]; for (size_t k = 0; k < ut.size(); k++) if (ut[k]) ep.mat.userTextures[std::to_string(k)] = ut[k].t == Json::Obj ? ut[k]["name"].str() : ut[k].str();
    }
    fx.passes.push_back(std::move(ep));
  }
}

Layer* Scene::addLayer(const Json& o, int index) {
  auto up = std::make_unique<Layer>(); Layer& l = *up; l.scene = this; l.raw = o; l.id = o.has("id") ? (int)o["id"].num() : nextId++; l.name = o["name"].str(); l.parent = (int)o["parent"].num(0); l.animStart = time;
  l.origin->parse(o["origin"], Value::vec(0, 0, 0)); l.scale->parse(o["scale"], Value::vec(1, 1, 1)); l.angles->parse(o["angles"], Value::vec(0, 0, 0)); l.visible->parse(o["visible"], Value::num(1));
  l.alpha->parse(o["alpha"], Value::num(1)); l.color->parse(o["color"], Value::vec(1, 1, 1)); l.brightness->parse(o["brightness"], Value::num(1)); { Value d; d.n = 2; d.f[0] = d.f[1] = 1; l.parallax->parse(o["parallaxDepth"], d); }
  if (l.scale->cur.n == 1) l.scale->base = l.scale->cur = Value::vec(l.scale->cur.f[0], l.scale->cur.f[0], l.scale->cur.f[0]);
  auto prop = [&](const char* n, Value d) -> Prop& { Prop& p = l.props[n]; p.parse(o[n], d); return p; };
  l.blendMode = (int)o["colorBlendMode"].num(0); l.alignment = o["alignment"].str("center"); l.copyBackground = o["copybackground"].truth(); l.perspective = o["perspective"].truth();
  float sz[2]; if (parseFloats(o["size"].str(), sz, 2) == 2) { l.size = {sz[0], sz[1]}; l.sized = true; }

  if (o["particle"].t == Json::Str) { l.kind = Kind::Particle; l.particles = ParticleSystem::load(*this, l, o["particle"].s, o["instanceoverride"]); }
  else if (o["text"]) {
    l.kind = Kind::Text; prop("text", Value::text("")); prop("pointsize", Value::num(12)); prop("font", Value::text("")); prop("horizontalalign", Value::text("center")); prop("verticalalign", Value::text("center"));
    prop("maxwidth", Value::num(500)); prop("maxrows", Value::num(1)); prop("limitwidth", Value::num(0)); prop("limitrows", Value::num(0)); prop("limituseellipsis", Value::num(0)); Value two; two.n = 2; prop("spacing", two); prop("padding", two);
    prop("opaquebackground", Value::num(0)); prop("backgroundcolor", Value::vec(0, 0, 0)); prop("backgroundbrightness", Value::num(1)); prop("blockalign", Value::num(0));
    MatPass m; m.shader = "font"; m.blending = "translucent"; l.material.push_back(m);
  }
  else if (o["image"].t == Json::Str) {
    l.kind = Kind::Image; Json m = vfs.json(o["image"].s);
    l.fullscreen = m["fullscreen"].truth(); l.passthrough = m["passthrough"].truth() || o["config"]["passthrough"].truth(); l.solid = m["solidlayer"].truth(); l.projectLayer = m["projectlayer"].truth();
    if (!loadMaterial(m["material"].str(), l.material)) DBG("layer %s has no material", l.name.c_str());
    const Json& in = o["instance"]; if (in && !l.material.empty()) { for (auto& c : in["combos"].o) l.material[0].combos[c.first] = (int)c.second.num(); for (size_t k = 0; k < in["textures"].size(); k++) if (in["textures"][k]) { if (l.material[0].textures.size() <= k) l.material[0].textures.resize(k + 1); l.material[0].textures[k] = in["textures"][k].str(); }
      for (auto& c : in["constantshadervalues"].o) l.material[0].constants[c.first].parse(c.second, Value::num(0));
      for (size_t k = 0; k < in["usertextures"].size(); k++) if (in["usertextures"][k]) l.material[0].userTextures[std::to_string(k)] = in["usertextures"][k].t == Json::Obj ? in["usertextures"][k]["name"].str() : in["usertextures"][k].str(); }
    if (!l.material.empty() && !l.material[0].textures.empty() && !startsWith(l.material[0].textures[0], "_rt_") && !l.material[0].textures[0].empty()) l.tex0 = textures.get(l.material[0].textures[0]);
    if (m.has("width") && m.has("height") && !l.sized) { l.size = {(float)m["width"].num(), (float)m["height"].num()}; l.sized = true; }
    if (l.tex0 && (!l.sized || m["autosize"].truth())) { if (!l.tex0->frames.empty()) l.size = {(float)l.tex0->frameW, (float)l.tex0->frameH}; else if (!l.sized) l.size = {(float)l.tex0->iw, (float)l.tex0->ih}; l.sized = true; }
    if (m.has("puppet")) l.model = loadModel(m["puppet"].str());
    if (l.projectLayer && ortho) { l.size = {sw, sh}; l.sized = true; }
    for (auto& a : o["animationlayers"].a) { AnimLayer al; al.id = (int)a["id"].num(); al.animation = (int)a["animation"].num(); al.name = a["name"].str(); al.additive = a["additive"].truth(); al.blend.parse(a["blend"], Value::num(1)); al.rate.parse(a["rate"], Value::num(1)); al.visible.parse(a["visible"], Value::num(1)); l.animLayers.push_back(std::move(al)); }
  }
  else if (o["shape"].t == Json::Str) l.kind = Kind::Shape;
  else if (o["sound"]) { l.kind = Kind::Sound; prop("volume", Value::num(1)); std::vector<std::string> files; for (auto& f : o["sound"].a) files.push_back(vfs.realPath(f.str())); if (o["sound"].t == Json::Str) files.push_back(vfs.realPath(o["sound"].s));
    l.sound = std::make_unique<SoundPlayer>(files, o["playbackmode"].str("loop"), (float)o["mintime"].num(1), (float)o["maxtime"].num(5), !o["startsilent"].truth()); }
  else if (o["light"].t == Json::Str) { l.kind = Kind::Light; prop("intensity", Value::num(1)); prop("radius", Value::num(10)); prop("exponent", Value::num(2)); prop("innercone", Value::num(20)); prop("outercone", Value::num(30)); }
  else if (o["model"].t == Json::Str) { l.kind = Kind::Model; l.model = loadModel(o["model"].s); if (l.model) for (auto& m : l.model->meshes) for (auto& n : m->materials) { m->mats.emplace_back(); loadMaterial(n, m->mats.back()); } }
  for (auto& e : o["effects"].a) { auto fx = std::make_unique<Effect>(); parseEffect(*this, e, *fx); if (!fx->passes.empty()) l.effects.push_back(std::move(fx)); }
  Layer* r = up.get(); byId[l.id] = r;
  if (index < 0 || index > (int)layers.size()) layers.push_back(std::move(up)); else layers.insert(layers.begin() + index, std::move(up));
  return r;
}
void Scene::removeLayer(int id) { byId.erase(id); for (size_t i = 0; i < layers.size(); i++) if (layers[i]->id == id) { layers.erase(layers.begin() + (long)i); break; } for (auto& l : layers) l->par = nullptr; }
Layer* Scene::find(const std::string& n) { for (auto& l : layers) if (l->name == n) return l.get(); return nullptr; }

// ---------- per-frame state ----------
void Scene::updateTransforms() {
  for (auto& l : layers) { auto it = l->parent ? byId.find(l->parent) : byId.end(); l->par = it == byId.end() || it->second == l.get() ? nullptr : it->second; l->attachment = -2; }
  std::function<void(Layer&, int)> go = [&](Layer& l, int d) {
    if (l.attachment != -2 || d > 64) return; l.attachment = -1;
    vec3 o = l.origin->cur.v3(), s = l.scale->cur.v3(), a = l.angles->cur.v3(); if (l.scale->cur.n == 2) s.z = 1;
    mat4 local = mat4::translate(o) * mat4::euler(a) * mat4::scale(s); bool vis = l.visible->cur.truth();
    if (l.par) {
      go(*l.par, d + 1); mat4 pw = l.par->world; std::string at = l.raw["attachment"].str();
      if (!at.empty() && l.par->model) for (size_t i = 0; i < l.par->model->bones.size() && i < l.par->boneWorld.size(); i++) if (l.par->model->bones[i].name == at) pw = pw * l.par->boneWorld[i];
      l.world = pw * local; l.worldVisible = vis && l.par->worldVisible;
    } else { l.world = local; l.worldVisible = vis; }
  };
  for (auto& l : layers) go(*l, 0);
}
static mat4 parallaxed(Scene& s, Layer& l) {
  mat4 w = l.world; if (!s.ortho || !s.parallaxOn()) return w;
  Layer* r = &l; while (r->par) r = r->par;
  float amt = s.parallaxAmount(), inf = s.parallaxInfluence(); vec3 p = r->world.pos();
  float mx = (0.5f - s.parallaxPos.x) * s.sw * inf, my = (s.parallaxPos.y - 0.5f) * s.sh * inf;
  Value d = r->parallax->cur; float dx = d.f[0], dy = d.n > 1 ? d.f[1] : d.f[0];
  w.m[12] += (p.x - s.sw / 2 + mx) * dx * amt; w.m[13] += (p.y - s.sh / 2 + my) * dy * amt; return w;
}
void Scene::updateCamera() {
  // The scene fills the screen like a cover photo unless asked otherwise.
  float zoom = std::max(0.01f, general["zoom"].cur.f[0]); shake = {0, 0};
  if (general["camerashake"].cur.truth()) {
    float sp = general["camerashakespeed"].cur.f[0], ro = general["camerashakeroughness"].cur.f[0], am = general["camerashakeamplitude"].cur.f[0]; double t = time * sp;
    shake.x = (float)(sin(t * 0.73) + ro * 0.5 * sin(t * 2.1 + 1)) * am; shake.y = (float)(cos(t * 0.91) + ro * 0.5 * cos(t * 2.7 + 2)) * am;
  }
  float asp = (float)outW / std::max(1, outH);
  if (ortho) {
    // A wallpaper made without parallax has no spare edges, so when the user turns it on, zoom in just enough to hide them.
    if (parallaxMode == 1) zoom /= 1 - std::min(0.5f, parallaxAmount() * parallaxInfluence());
    float kx = outW / sw, ky = outH / sh, k = fit == "contain" ? std::min(kx, ky) : std::max(kx, ky); visW = outW / k / zoom; visH = outH / k / zoom; if (fit == "stretch") { visW = sw / zoom; visH = sh / zoom; }
    float unit = sh / 1080 * 10, cx = sw / 2 + shake.x * unit, cy = sh / 2 + shake.y * unit;
    view = mat4::translate({-cx, -cy, 0}); proj = mat4::ortho(-visW / 2, visW / 2, -visH / 2, visH / 2, -5000, 5000); viewProj = proj * view;
    float f = general["perspectiveoverridefov"].cur.f[0]; if (f <= 0) f = general["fov"].cur.f[0]; f = clampf(f, 1, 170) * PI / 180; float d = visH / 2 / tanf(f / 2);
    perspEye = {cx, cy, d}; perspVP = mat4::perspective(f, visW / visH, std::max(1.f, d / 1000), d * 20 + 10000) * mat4::translate({-cx, -cy, -d}); camEye = {cx, cy, 1000};
  } else {
    vec3 e = camEye, c = camCenter, u = camUp; float z = zoom;
    if (!paths.empty()) {
      CamPath& p = paths[(size_t)pathIdx % paths.size()]; pathT += dt; if (pathT > p.duration) { pathT = 0; pathIdx = (pathIdx + 1) % (int)paths.size(); }
      CamPath& q = paths[(size_t)pathIdx % paths.size()]; auto& k = q.keys; size_t i = 0; while (i + 1 < k.size() && k[i + 1].t <= pathT) i++;
      if (i + 1 < k.size()) { float t = clampf((float)(pathT - k[i].t) / std::max(1e-4f, k[i + 1].t - k[i].t), 0, 1); t = t * t * (3 - 2 * t); e = lerp3(k[i].eye, k[i + 1].eye, t); c = lerp3(k[i].center, k[i + 1].center, t); u = lerp3(k[i].up, k[i + 1].up, t); z *= lerpf(k[i].zoom, k[i + 1].zoom, t); } else { e = k[i].eye; c = k[i].center; u = k[i].up; z *= k[i].zoom; }
    }
    vec3 f = normalize(c - e), r = normalize(cross(f, u)), up = cross(r, f); float am = 0;
    if (parallaxOn()) am = parallaxAmount() * parallaxInfluence() * 0.1f; vec3 off = r * ((parallaxPos.x - 0.5f) * am + shake.x * 0.01f) + up * ((0.5f - parallaxPos.y) * am + shake.y * 0.01f); e += off;
    view = mat4::lookAt(e, c, u); proj = mat4::perspective(general["fov"].cur.f[0] * PI / 180 / std::max(0.01f, z), asp, std::max(0.001f, nearZ), std::max(1.f, farZ)); viewProj = proj * view; perspVP = viewProj; perspEye = e; visW = visH = 0;
    general["_eye"].cur = Value::vec(e.x, e.y, e.z);
  }
}
vec3 Scene::cursorWorld() const { return {sw / 2 + (mouse.x - 0.5f) * visW, sh / 2 + (0.5f - mouse.y) * visH, 0}; }
bool Scene::hit(Layer& l, vec3 w) const {
  if (l.kind != Kind::Image && l.kind != Kind::Text) return false; vec3 p = parallaxed(const_cast<Scene&>(*this), l).inverse().point(w); float hw = l.size.x / 2, hh = l.size.y / 2, cx = 0, cy = 0;
  std::string a = l.kind == Kind::Text ? "" : l.alignment; if (l.kind == Kind::Text) { auto& h = l.props.at("horizontalalign").cur.s; auto& v = l.props.at("verticalalign").cur.s; a = v + h; }
  if (a.find("left") != std::string::npos) cx = hw; if (a.find("right") != std::string::npos) cx = -hw; if (a.find("top") != std::string::npos) cy = -hh; if (a.find("bottom") != std::string::npos) cy = hh;
  return fabsf(p.x - cx) <= hw && fabsf(p.y - cy) <= hh;
}
void Scene::updateLights() {
  lightData.clear(); int n[4] = {0, 0, 0, 0};
  for (auto& lp : layers) {
    Layer& l = *lp; if (l.kind != Kind::Light || !l.worldVisible) continue; std::string t = l.raw["light"].str(); vec3 c = l.color->cur.v3() * l.p("intensity").cur.f[0], o = l.world.pos(); float r = l.p("radius").cur.f[0], ex = l.p("exponent").cur.f[0]; vec3 fw = normalize(l.world.dir({0, 0, 1}));
    vec4 col{c.x, c.y, c.z, r}, org{o.x, o.y, o.z, ex};
    if (t == "lspot" || t == "spot") { lightData["g_LSpot_Color"].push_back(col); lightData["g_LSpot_Origin"].push_back(org); lightData["g_LSpot_Direction"].push_back({fw.x, fw.y, fw.z, cosf(l.p("outercone").cur.f[0] * PI / 180)}); lightData["g_LSpot_Extra"].push_back({cosf(l.p("innercone").cur.f[0] * PI / 180), 0, 0, 0}); n[1]++; }
    else if (t == "ltube" || t == "tube") { vec3 h = l.world.dir({0.5f, 0, 0}); vec3 a = o - h, b = o + h; lightData["g_LTube_Color"].push_back(col); lightData["g_LTube_OriginA"].push_back({a.x, a.y, a.z, ex}); lightData["g_LTube_OriginB"].push_back({b.x, b.y, b.z, 0}); n[2]++; }
    else if (t == "ldirectional" || t == "directional") { lightData["g_LDirectional_Color"].push_back(col); lightData["g_LDirectional_Direction"].push_back({-fw.x, -fw.y, -fw.z, 0}); n[3]++; }
    else { lightData["g_LPoint_Color"].push_back(col); lightData["g_LPoint_Origin"].push_back(org); lightData["g_LightsPosition"].push_back({o.x, o.y, o.z, 0}); lightData["g_LightsColorRadius"].push_back(col); lightData["g_LightsColorPremultiplied"].push_back({c.x * r * r, c.y * r * r, c.z * r * r, 0}); n[0]++; }
  }
  for (auto k : {"g_LightsPosition", "g_LightsColorRadius", "g_LightsColorPremultiplied"}) lightData[k].resize(4);
  memcpy(lightCounts, n, sizeof n);
}

void Scene::step(double d) {
  dt = (float)clampf((float)d, 0, 0.2f); time += dt; frame++;
  float delay = general["cameraparallaxdelay"].cur.f[0], k = delay <= 0.001f ? 1 : 1 - expf(-dt / delay * 3); vec2 m = mouse; parallaxPos.x += (m.x - parallaxPos.x) * k; parallaxPos.y += (m.y - parallaxPos.y) * k;
  scripts->frame(dt);
  auto run = [&](Prop& p) {
    if (p.anim) { if (p.anim->playing) p.anim->t += dt * p.anim->rate; Value v = p.base; for (int i = 0; i < p.anim->nc; i++) { float x = p.anim->eval(i); v.f[i] = p.anim->relative ? p.base.f[i] + x : x; } v.n = std::max(v.n, p.anim->nc); p.cur = v; }
    if (p.script >= 0) { Value v = p.anim ? p.cur : p.base; if (scripts->update(p.script, v)) { p.cur = v; if (!p.anim) p.base = v; } }
  };
  for (auto& g : general) if (g.second.dynamic()) run(g.second);
  std::vector<Layer*> ls; for (auto& l : layers) ls.push_back(l.get());
  for (auto* l : ls) if (byId.count(l->id)) for (Prop* p : allProps(*l)) if (p->dynamic()) run(*p);
  updateTransforms(); updateCamera(); updateLights();
  for (auto& l : layers) { if (l->model && !l->model->bones.empty()) updateBones(*l); if (l->particles) l->particles->update(dt); if (l->sound) l->sound->setVolume(muted ? 0 : volume * l->p("volume").cur.f[0], l->worldVisible); }
  textures.updateVideos(); mouseLast = mouse; mouseWas = mouseDown;
}

// ---------- drawing ----------
TexRef Scene::sceneCopy(bool mips) {
  copyFb.create(sceneFb.w, sceneFb.h, sceneFb.fmt, false, true);
  if (copyDirty) { glBlitNamedFramebuffer(sceneFb.fbo, copyFb.fbo, 0, 0, sceneFb.w, sceneFb.h, 0, 0, copyFb.w, copyFb.h, GL_COLOR_BUFFER_BIT, GL_NEAREST); copyDirty = false; glTextureParameteri(copyFb.tex, GL_TEXTURE_MAX_LEVEL, 0); }
  if (mips) { glTextureParameteri(copyFb.tex, GL_TEXTURE_MAX_LEVEL, copyFb.mips - 1); glGenerateTextureMipmap(copyFb.tex); }
  return refOf(copyFb);
}
DrawCtx Scene::sceneCtx(const mat4& model, bool persp) {
  DrawCtx c; c.model = model; c.viewProj = persp && ortho ? perspVP : viewProj; c.mvp = c.viewProj * model; c.effectMvp = c.mvp; c.effectModel = model; c.texel = {1.f / std::max(1, outW), 1.f / std::max(1, outH)}; c.eye = ortho ? (persp ? perspEye : camEye) : perspEye;
  c.viewRight = {view.m[0], view.m[4], view.m[8]}; c.viewUp = {view.m[1], view.m[5], view.m[9]}; c.viewFwd = {-view.m[2], -view.m[6], -view.m[10]}; c.orient[0] = c.viewRight; c.orient[1] = c.viewUp; c.orient[2] = c.viewFwd * -1; return c;
}
bool Scene::toComposite(const Layer& l) const {
  if (l.blendMode || l.passthrough || l.referenced) return true;
  for (auto& e : l.effects) if (e->visible.cur.truth()) return true; return false;
}
static void align(const Layer& l, vec2 sz, float& x0, float& y0) {
  std::string a = l.alignment; if (l.kind == Kind::Text) a = l.props.at("verticalalign").cur.s + l.props.at("horizontalalign").cur.s;
  x0 = -sz.x / 2; y0 = -sz.y / 2; auto has = [&](const char* k) { return a.find(k) != std::string::npos; };
  if (has("left")) x0 = 0; else if (has("right")) x0 = -sz.x; if (has("top")) y0 = -sz.y; else if (has("bottom")) y0 = 0;
}
// Fills in the base picture, colour and switches of a layer.
bool Scene::prepareLayer(Layer& l, DrawCtx& c, Combos& ex, vec2& sz) {
  c.layer = &l; vec3 col = l.color->cur.v3(); c.color = {col.x, col.y, col.z, l.alpha->cur.f[0]}; c.brightness = l.brightness->cur.f[0]; sz = l.size;
  if (l.kind == Kind::Text) { l.textTex = renderText(l, sz); if (!l.textTex) return false; l.size = sz; c.tex[0] = refOf(*l.textTex); if (l.textTex->format == 0) ex["COLORFONT"] = 1; return true; }
  if (l.material.empty()) return false;
  MatPass& m = l.material[0];
  auto ut = m.userTextures.find("0"); if (ut != m.userTextures.end()) { auto u = user.find(ut->second); if (u != user.end() && !u->second["value"].str().empty()) { std::string f = u->second["value"].str(); if (auto t = f[0] == '/' ? textures.loadFile(f) : vfs.exists(f) ? textures.load(f) : textures.get(f)) l.tex0 = t; } }
  if (l.tex0) {
    Texture& t = *l.tex0; int fr = 0;
    if (!t.frames.empty()) {
      fr = l.texFrame >= 0 ? std::min(l.texFrame, (int)t.frames.size() - 1) : t.frameAt((time - l.animStart) * l.texRate); auto& f = t.frames[(size_t)fr]; ex["SPRITESHEET"] = 1;
      c.spriteRot = {f.ax, f.ay, f.bx, f.by}; c.spriteTrans = {f.u, f.v}; c.tex[0] = refOf(t, f.image);
    } else c.tex[0] = refOf(t);
  }
  if (!l.sized) { if (l.fullscreen || !ortho) sz = {(float)outW, (float)outH}; else if (l.tex0) sz = {(float)l.tex0->iw, (float)l.tex0->ih}; else sz = {100, 100}; l.size = sz; }
  if (m.combos.count("LIGHTING")) for (int i = 0; i < 4; i++) { static const char* n[] = {"LIGHTS_POINT", "LIGHTS_SPOT", "LIGHTS_TUBE", "LIGHTS_DIRECTIONAL"}; if (lightCounts[i]) ex[n[i]] = lightCounts[i]; }
  return true;
}
static GLenum rtFormat(const std::string& f, bool hdr) {
  if (f == "r16f") return GL_R16F; if (f == "rg1616f") return GL_RG16F; if (f == "r8") return GL_R8; if (f == "rg88") return GL_RG8; if (f == "rgba16161616f") return GL_RGBA16F; if (f == "r32f") return GL_R32F;
  return f == "rgba_backbuffer" && hdr ? GL_RGBA16F : GL_RGBA8;
}
void Scene::renderComposite(Layer& l) {
  if (l.compFrame == frame) return; l.compFrame = frame; l.compResult = -1;
  mat4 world = parallaxed(*this, l); DrawCtx base = sceneCtx(world, l.perspective); Combos ex; vec2 sz; if (!prepareLayer(l, base, ex, sz)) return;
  if (l.fullscreen) { sz = {(float)outW, (float)outH}; base.mvp = base.effectMvp = mat4(); }
  // Layers bigger than the screen gain nothing from extra pixels past 4096.
  float k = std::min(1.f, 4096.f / std::max(sz.x, sz.y)); int w = std::max(1, (int)lroundf(sz.x * k)), h = std::max(1, (int)lroundf(sz.y * k)); GLenum f = hdr ? GL_RGBA16F : GL_RGBA8;
  if (l.passthrough && !l.fullscreen) { TexRef s = sceneCopy(); (void)s; }
  for (auto& p : l.comp) { if (!p) p = std::make_shared<Fbo>(); p->create(w, h, f); }
  float x0, y0; align(l, sz, x0, y0); mat4 flat = mat4::ortho(x0, x0 + sz.x, y0, y0 + sz.y, -1, 1); mat4 texProj = base.effectMvp * mat4::translate({x0 + sz.x / 2, y0 + sz.y / 2, 0}) * mat4::scale({sz.x / 2, sz.y / 2, 1}); if (l.fullscreen) texProj = mat4();
  mat4 sceneMvp = base.effectMvp; Geometry g; int cur = 0; float zero[4] = {0, 0, 0, 0};
  bindTarget(*l.comp[0]); glClearBufferfv(GL_COLOR, 0, zero);
  DrawCtx c = base; if (!(l.passthrough && !l.fullscreen)) c.mvp = flat; c.texel = {1.f / w, 1.f / h}; c.effectTexProj = texProj;
  bool spr = ex.count("SPRITESHEET"); float u1 = spr || !c.tex[0].id ? 1 : (float)c.tex[0].iw / c.tex[0].w, v1 = spr || !c.tex[0].id ? 1 : (float)c.tex[0].ih / c.tex[0].h;
  if (l.fullscreen) g = quad(-1, -1, 1, 1, u1, v1); else g = quad(x0, y0, x0 + sz.x, y0 + sz.y, u1, v1);
  if (!l.solid || l.effects.empty() || l.alpha->cur.f[0] > 0 || true) drawPass(l.material[0], c, g, ex, "normal");
  for (auto& e : l.effects) {
    if (!e->visible.cur.truth() || e->passes.empty()) continue;
    for (auto& d : e->fbos) { auto& p = e->live[d.name]; if (!p) p = std::make_shared<Fbo>(); int fw, fh; if (d.fit > 0) { float r = (float)d.fit / std::max(w, h); fw = (int)(w * std::min(1.f, r)); fh = (int)(h * std::min(1.f, r)); } else { fw = (int)(w / std::max(0.01f, d.scale)); fh = (int)(h / std::max(0.01f, d.scale)); } p->create(fw, fh, rtFormat(d.format, hdr)); }
    auto lookup = [&](const std::string& n) -> FboPtr { if (n == "previous") return l.comp[cur]; auto it = e->live.find(n); return it == e->live.end() ? nullptr : it->second; };
    for (auto& p : e->passes) {
      if (p.kind) { FboPtr a = lookup(p.source), b = lookup(p.target); if (!a || !b) continue; if (p.kind == 2) std::swap(e->live[p.source], e->live[p.target]); else glBlitNamedFramebuffer(a->fbo, b->fbo, 0, 0, a->w, a->h, 0, 0, b->w, b->h, GL_COLOR_BUFFER_BIT, GL_LINEAR); continue; }
      FboPtr dst = p.target.empty() ? l.comp[1 - cur] : lookup(p.target); if (!dst) continue;
      DrawCtx ec = sceneCtx(world); ec.layer = &l; ec.mvp = mat4(); ec.model = world; ec.effectMvp = sceneMvp; ec.effectModel = world; ec.effectTexProj = texProj; ec.color = {1, 1, 1, 1}; ec.texel = {1.f / dst->w, 1.f / dst->h};
      if (!p.bind.count(0) && (p.mat.textures.empty() || p.mat.textures[0].empty())) ec.tex[0] = refOf(*l.comp[cur]);
      for (auto& b : p.bind) if (FboPtr s = lookup(b.second); s && b.first < 16) ec.tex[b.first] = refOf(*s);
      // Names of this effect's own buffers may also appear as plain textures.
      for (size_t i = 0; i < p.mat.textures.size() && i < 16; i++) if (!ec.tex[i].id && startsWith(p.mat.textures[i], "_rt_")) if (FboPtr s = lookup(p.mat.textures[i])) ec.tex[i] = refOf(*s);
      Geometry eg = quad(-1, -1, 1, 1);  // effects work in screen units; some skip the matrix
      bindTarget(*dst); if (!drawPass(p.mat, ec, eg, {}, p.mat.blending == "normal" ? nullptr : p.target.empty() ? "normal" : nullptr)) continue;
      if (getenv("WALLER_TRACE")) { std::vector<float> px((size_t)dst->w * dst->h * 4); glGetTextureImage(dst->tex, 0, GL_RGBA, GL_FLOAT, (GLsizei)px.size() * 4, px.data()); double m[4] = {}, d = 0; for (size_t q = 0; q < px.size(); q++) m[q & 3] += px[q]; for (size_t q = 4; q < px.size(); q += 4) d += fabs(px[q] - px[q - 4]); size_t n = px.size() / 4; INFO("  %s / %s -> %s %dx%d mean %.3f %.3f %.3f %.3f detail %.4f", e->name.c_str(), p.mat.shader.c_str(), p.target.c_str(), dst->w, dst->h, m[0] / n, m[1] / n, m[2] / n, m[3] / n, d / n); }
      if (p.target.empty()) cur = 1 - cur;
    }
  }
  l.compResult = cur; bindTarget(sceneFb);
}
void Scene::drawLayer(Layer& l) {
  if (l.kind == Kind::Particle) { if (l.particles) { l.particles->draw(); copyDirty = true; } return; }
  if (l.kind == Kind::Model) { drawModel(l); copyDirty = true; return; }
  if (l.kind == Kind::Shape) {
    // A shape has no picture of its own: its effect paints straight into the scene.
    for (auto& e : l.effects) if (e->visible.cur.truth()) for (auto& p : e->passes) {
      DrawCtx c = sceneCtx(parallaxed(*this, l)); c.layer = &l; vec2 lo{0, 0}, hi{1, 1};
      for (auto n : {"point0", "point1", "point2", "point3"}) { auto it = p.mat.constants.find(n); if (it == p.mat.constants.end()) continue; float* f = it->second.cur.f; lo.x = std::min(lo.x, f[0]); lo.y = std::min(lo.y, f[1]); hi.x = std::max(hi.x, f[0]); hi.y = std::max(hi.y, f[1]); }
      float s = l.sized ? l.size.x : sh, t = l.sized ? l.size.y : sh; Vertex v[4]; float u[4][2] = {{lo.x, hi.y}, {hi.x, hi.y}, {lo.x, lo.y}, {hi.x, lo.y}};
      for (int i = 0; i < 4; i++) v[i] = {{(u[i][0] - 0.5f) * s, (0.5f - u[i][1]) * t, 0}, {u[i][0], u[i][1]}};
      glNamedBufferData(quadVbo, sizeof v, v, GL_STREAM_DRAW); drawPass(p.mat, c, {quadVao}, {}, p.mat.blending == "normal" ? "additive" : nullptr); copyDirty = true;
    }
    return;
  }
  if (l.kind != Kind::Image && l.kind != Kind::Text) return;
  if (l.alpha->cur.f[0] <= 0 && !l.passthrough && l.effects.empty()) return;
  mat4 world = parallaxed(*this, l); bool puppet = l.model && !l.model->meshes.empty();
  if (!toComposite(l)) {
    DrawCtx c = sceneCtx(world, l.perspective); Combos ex; vec2 sz; if (!prepareLayer(l, c, ex, sz)) return;
    if (puppet) { Mesh& m = *l.model->meshes[0]; if (!l.bones.empty()) { ex["SKINNING"] = 1; ex["BONECOUNT"] = (int)l.bones.size(); c.bones = &l.bones; } drawPass(l.material[0], c, {m.vao, 0, m.count, GL_TRIANGLES, true, m.type}, ex); copyDirty = true; return; }
    float x0, y0; align(l, sz, x0, y0); bool spr = ex.count("SPRITESHEET"); float u1 = spr || !c.tex[0].id ? 1 : (float)c.tex[0].iw / c.tex[0].w, v1 = spr || !c.tex[0].id ? 1 : (float)c.tex[0].ih / c.tex[0].h; Geometry g;
    if (l.fullscreen) { c.mvp = mat4(); g = quad(-1, -1, 1, 1, u1, v1); } else g = quad(x0, y0, x0 + sz.x, y0 + sz.y, u1, v1);
    for (size_t i = 0; i < l.material.size(); i++) drawPass(l.material[i], c, g, ex); copyDirty = true; return;
  }
  renderComposite(l); if (l.compResult < 0) return;
  static MatPass fin; if (fin.shader.empty()) { fin.shader = "passthroughblend"; }
  static std::map<std::string, MatPass> fins; std::string blend = l.material[0].blending; if (l.blendMode) blend = "normal"; else if (blend == "normal" && (l.passthrough || !l.effects.empty())) blend = "translucent";
  MatPass& m = fins[blend + (l.blendMode ? std::to_string(l.blendMode) : "") + (puppet ? "p" + std::to_string(l.bones.size()) : "")]; if (m.shader.empty()) { m.shader = "passthroughblend"; m.blending = blend; }
  DrawCtx c = sceneCtx(world, l.perspective); c.layer = &l; c.tex[0] = refOf(*l.comp[l.compResult]); Combos ex{{"TRANSFORM", 1}, {"BLENDMODE", l.blendMode}};
  if (l.blendMode) c.tex[1] = sceneCopy(); bindTarget(sceneFb);
  if (puppet) { Mesh& pm = *l.model->meshes[0]; if (!l.bones.empty()) { ex["SKINNING"] = 1; ex["BONECOUNT"] = (int)l.bones.size(); c.bones = &l.bones; } drawPass(m, c, {pm.vao, 0, pm.count, GL_TRIANGLES, true, pm.type}, ex); }
  else { float x0, y0; align(l, l.size, x0, y0); Geometry g; if (l.fullscreen) { c.mvp = mat4(); g = quad(-1, -1, 1, 1); } else g = quad(x0, y0, x0 + l.size.x, y0 + l.size.y); drawPass(m, c, g, ex); }
  copyDirty = true;
}
void Scene::drawModel(Layer& l) {
  if (!l.model) return; mat4 world = parallaxed(*this, l); size_t skin = l.has("skin") ? (size_t)l.p("skin").cur.f[0] : (size_t)l.raw["skin"].num(0);
  for (auto& m : l.model->meshes) {
    if (m->mats.empty()) continue;
    for (auto& mp : m->mats[skin < m->mats.size() ? skin : 0]) {
      DrawCtx c = sceneCtx(world); c.layer = &l; vec3 col = l.color->cur.v3(); c.color = {col.x, col.y, col.z, l.alpha->cur.f[0]}; c.brightness = l.brightness->cur.f[0]; Combos ex; static const char* n[] = {"LIGHTS_POINT", "LIGHTS_SPOT", "LIGHTS_TUBE", "LIGHTS_DIRECTIONAL"}; for (int i = 0; i < 4; i++) if (lightCounts[i]) ex[n[i]] = lightCounts[i];
      if (!l.bones.empty()) { ex["SKINNING"] = 1; ex["BONECOUNT"] = (int)l.bones.size(); c.bones = &l.bones; }
      drawPass(mp, c, {m->vao, 0, m->count, GL_TRIANGLES, true, m->type}, ex);
    }
  }
}

void Scene::postprocess() {
  if (!general["bloom"].cur.truth()) return;
  auto setc = [](MatPass* m, const char* k, Value v) { Prop& p = m->constants[k]; if (!m->built || p.cur.n != v.n) { bool nw = m->constants.size() && !m->built; (void)nw; } p.base = p.cur = v; };
  auto full = [&](MatPass* m, Fbo& dst, std::vector<TexRef> in, vec4 rv, vec2 texel, const char* blend) { if (!m) return; DrawCtx c; for (size_t i = 0; i < in.size(); i++) c.tex[i] = in[i]; c.rv[0] = rv; c.texel = texel; bindTarget(dst); drawPass(*m, c, quad(-1, -1, 1, 1), {}, blend); };
  vec2 tx{1.f / sceneFb.w, 1.f / sceneFb.h};
  if (!hdr) {
    half4.create(sceneFb.w / 4, sceneFb.h / 4, GL_RGBA8); half8.create(sceneFb.w / 8, sceneFb.h / 8, GL_RGBA8); bloom.create(sceneFb.w / 8, sceneFb.h / 8, GL_RGBA8);
    MatPass* d = utilPass("downsample_quarter_bloom"); if (!d) return; setc(d, "bloomstrength", general["bloomstrength"].cur); setc(d, "bloomthreshold", general["bloomthreshold"].cur); setc(d, "bloomtint", general["bloomtint"].cur);
    full(d, half4, {sceneCopy()}, {}, tx, "normal"); full(utilPass("downsample_eighth_blur_v"), half8, {refOf(half4)}, {}, tx, "normal"); full(utilPass("blur_h_bloom"), bloom, {refOf(half8)}, {}, tx, "normal");
    full(utilPass("combine_ldr") ? utilPass("combine_ldr") : utilPass("combine"), sceneFb, {sceneCopy(), refOf(bloom)}, {}, tx, "normal"); copyDirty = true; return;
  }
  int it = (int)clampf(general["bloomhdriterations"].cur.f[0], 1, 10); hdrMips.resize((size_t)it); int w = sceneFb.w, h = sceneFb.h; MatPass* first = utilPass("hdr_downsample_bloom"); if (!first) return;
  float th = general["bloomhdrthreshold"].cur.f[0], fe = std::max(1e-4f, general["bloomhdrfeather"].cur.f[0]); setc(first, "bloomstrength", general["bloomhdrstrength"].cur); setc(first, "bloomtint", general["bloomtint"].cur); Value bl; bl.n = 4; bl.f[0] = th; bl.f[1] = th - fe; bl.f[2] = 2 * fe; bl.f[3] = 0.25f / fe; setc(first, "blend", bl);
  auto off = [](int a, int b, float s) { return vec4{s / a, s / b, -s / a, -s / b}; }; TexRef src = sceneCopy(); int n = 0;
  for (; n < it && w > 4 && h > 4; n++) { int pw = w, ph = h; w /= 2; h /= 2; auto& m = hdrMips[(size_t)n]; if (!m) m = std::make_shared<Fbo>(); m->create(w, h, GL_RGBA16F); full(n ? utilPass("hdr_downsample") : first, *m, {src}, off(pw, ph, 1), tx, "normal"); src = refOf(*m); }
  MatPass* up = utilPass("hdr_upsample"); if (up) setc(up, "scatter", general["bloomhdrscatter"].cur);
  for (int i = n - 1; i > 0; i--) full(up, *hdrMips[(size_t)i - 1], {refOf(*hdrMips[(size_t)i])}, off(hdrMips[(size_t)i]->w, hdrMips[(size_t)i]->h, 0.5f), tx, "additive");
  if (n) full(utilPass("combine_hdr_upsample_linear"), sceneFb, {sceneCopy(), refOf(*hdrMips[0])}, {1, 0, 0, 0}, {0.5f / hdrMips[0]->w, 0.5f / hdrMips[0]->h}, "normal"); copyDirty = true;
}

void Scene::render(int w, int h, GLuint target, bool flip) {
  if (w != outW || h != outH) { outW = w; outH = h; updateCamera(); }
  sceneFb.create(w, h, hdr ? GL_RGBA16F : GL_RGBA8, true); glColorMask(1, 1, 1, 1); glDepthMask(GL_TRUE); bindTarget(sceneFb); vec3 cc = general["clearcolor"].cur.v3(); float col[4] = {cc.x, cc.y, cc.z, 1}, dep = 1; glClearBufferfv(GL_COLOR, 0, col); glClearBufferfv(GL_DEPTH, 0, &dep); copyDirty = true;
  bool mirror = false; if (!ortho) for (auto& l : layers) mirror |= l->worldVisible && l->raw["reflected"].truth();
  if (mirror) {
    // Floors that shine sample a second view taken from below the ground plane.
    reflection.create(w / 2, h / 2, hdr ? GL_RGBA16F : GL_RGBA8, true); bindTarget(reflection); glClearBufferfv(GL_COLOR, 0, col); glClearBufferfv(GL_DEPTH, 0, &dep);
    mat4 keep = viewProj, flip = mat4::scale({1, -1, 1}); vec3 eye = perspEye; viewProj = flip * viewProj * flip; perspEye.y = -perspEye.y;
    for (auto& l : layers) if (l->worldVisible && l->kind == Kind::Model && l->raw["reflected"].truth()) drawModel(*l);
    viewProj = keep; perspEye = eye; bindTarget(sceneFb);
  }
  for (size_t i = 0; i < layers.size(); i++) { Layer& l = *layers[i]; if (l.worldVisible) { bindTarget(sceneFb); drawLayer(l); } }
  postprocess(); glUseProgram(0); glBindVertexArray(0); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
  // Select the target first: Mesa ignores copies to a window that is not selected.
  glBindFramebuffer(GL_READ_FRAMEBUFFER, sceneFb.fbo); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target);
  glBlitFramebuffer(0, 0, w, h, 0, flip ? h : 0, w, flip ? 0 : h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}
