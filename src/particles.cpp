// Particle systems: emitters, starting values, forces and drawing.
#include "particles.h"
#include <algorithm>

constexpr float kSize = 0.5f;  // stored sizes are twice the drawn width
static vec3 jv3(const Json& j, vec3 d) { float f[3]; if (j.t == Json::Num) return {(float)j.n, (float)j.n, (float)j.n}; if (j.t == Json::Obj) return jv3(j["value"], d); if (j.t != Json::Str) return d; int n = parseFloats(j.s, f, 3); return n == 3 ? vec3{f[0], f[1], f[2]} : n == 2 ? vec3{f[0], f[1], 0} : n == 1 ? vec3{f[0], f[0], f[0]} : d; }
static float jf(const Json& j, const char* k, float d) { const Json& v = j[k]; return (float)(v.t == Json::Obj ? v["value"].num(d) : v.num(d)); }

// ---- smooth noise and its curl ----
static float grad(int h, float x, float y, float z) { h &= 15; float u = h < 8 ? x : y, v = h < 4 ? y : h == 12 || h == 14 ? x : z; return ((h & 1) ? -u : u) + ((h & 2) ? -v : v); }
static int perm(int i) { static int p[512]; static bool ok = false; if (!ok) { std::mt19937 r(7); for (int k = 0; k < 256; k++) p[k] = k; std::shuffle(p, p + 256, r); for (int k = 0; k < 256; k++) p[256 + k] = p[k]; ok = true; } return p[i & 511]; }
static float noise(float x, float y, float z) {
  float fx = floorf(x), fy = floorf(y), fz = floorf(z); int X = (int)fx & 255, Y = (int)fy & 255, Z = (int)fz & 255; x -= fx; y -= fy; z -= fz; auto f = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); }; float u = f(x), v = f(y), w = f(z);
  int A = perm(X) + Y, AA = perm(A) + Z, AB = perm(A + 1) + Z, B = perm(X + 1) + Y, BA = perm(B) + Z, BB = perm(B + 1) + Z;
  return lerpf(lerpf(lerpf(grad(perm(AA), x, y, z), grad(perm(BA), x - 1, y, z), u), lerpf(grad(perm(AB), x, y - 1, z), grad(perm(BB), x - 1, y - 1, z), u), v), lerpf(lerpf(grad(perm(AA + 1), x, y, z - 1), grad(perm(BA + 1), x - 1, y, z - 1), u), lerpf(grad(perm(AB + 1), x, y - 1, z - 1), grad(perm(BB + 1), x - 1, y - 1, z - 1), u), v), w);
}
static vec3 curl(vec3 p) {
  const float e = 1e-3f; auto n3 = [](vec3 q) { return vec3{noise(q.x, q.y, q.z), noise(q.y + 89.2f, q.z - 33.4f, q.x + 47.2f), noise(q.z + 74.2f, q.x - 124.5f, q.y + 99.4f)}; };
  vec3 x0 = n3({p.x - e, p.y, p.z}), x1 = n3({p.x + e, p.y, p.z}), y0 = n3({p.x, p.y - e, p.z}), y1 = n3({p.x, p.y + e, p.z}), z0 = n3({p.x, p.y, p.z - e}), z1 = n3({p.x, p.y, p.z + e});
  return normalize({y1.z - y0.z - z1.y + z0.y, z1.x - z0.x - x1.z + x0.z, x1.y - x0.y - y1.x + y0.x});
}

ParticleSystem::~ParticleSystem() { GLuint b[3] = {vbo, ibo, rvbo}, a[2] = {vao, rvao}; glDeleteBuffers(3, b); glDeleteVertexArrays(2, a); }
std::unique_ptr<PDef> ParticleSystem::read(const std::string& path, int depth) {
  Json j = s.vfs.json(path); if (!j.has("material") && !j.has("emitter")) { WARN("particle %s was not found", path.c_str()); return nullptr; }
  auto d = std::make_unique<PDef>(); d->j = j; d->flags = (int)j["flags"].num(0); d->maxcount = (int)j["maxcount"].num(1000); d->seqMul = (float)j["sequencemultiplier"].num(1); std::string am = j["animationmode"].str("sequence"); d->animMode = am == "randomframe" ? 1 : am == "once" ? 2 : 0;
  s.loadMaterial(j["material"].str(), d->mats);
  if (!d->mats.empty() && !d->mats[0].textures.empty()) d->tex = s.textures.get(d->mats[0].textures[0]);
  if (d->tex && !d->tex->frames.empty()) { auto& t = *d->tex; d->frames = (int)t.frames.size(); auto& f = t.frames[0]; d->fw = f.ax ? fabsf(f.ax) : 1; d->fh = f.by ? fabsf(f.by) : 1; d->ratio = t.frameW ? (float)t.frameH / t.frameW : 1; }
  for (auto& c : j["controlpoint"].a) { int i = (int)c["id"].num(); if (i < 0 || i > 7) continue; d->cp[i] = {jv3(c["offset"], {}), (int)c["flags"].num(0), c["locktopointer"].truth()}; if (d->cp[i].flags & 1) d->cp[i].pointer = true; }
  if (depth < 4) for (auto& c : j["children"].a) { PDef::Kid k; k.def = read(c["name"].str(), depth + 1); if (!k.def) continue; std::string t = c["type"].str("static"); k.type = t == "eventfollow" ? 1 : t == "eventspawn" ? 2 : t == "eventdeath" ? 3 : 0; k.origin = jv3(c["origin"], {}); k.scale = jv3(c["scale"], {1, 1, 1}); k.angles = jv3(c["angles"], {}); k.prob = (float)c["probability"].num(1); k.maxcount = (int)c["maxcount"].num(20); d->kids.push_back(std::move(k)); }
  return d;
}
std::unique_ptr<ParticleSystem> ParticleSystem::load(Scene& s, Layer& l, const std::string& path, const Json& over) {
  auto r = std::make_unique<ParticleSystem>(s, l); r->over = over; r->def = r->read(path, 0); if (!r->def) return nullptr; r->root.def = r->def.get();
  for (auto k : {"alpha", "brightness", "count", "rate", "size", "speed", "lifetime"}) if (over.has(k)) l.props[std::string("instance.") + k].parse(over[k], Value::num(1));
  if (over.has("colorn")) l.props["instance.colorn"].parse(over["colorn"], Value::vec(1, 1, 1));
  for (int i = 0; i < 8; i++) { std::string k = "controlpoint" + std::to_string(i); if (over.has(k.c_str())) l.props["instance." + k].parse(over[k], Value::vec(0, 0, 0)); }
  r->warm = std::min(60.f, (float)r->def->j["starttime"].num(0)); return r;
}
void ParticleSystem::materials(std::vector<Prop*>& out) { std::function<void(PDef&)> go = [&](PDef& d) { for (auto& m : d.mats) for (auto& c : m.constants) out.push_back(&c.second); for (auto& k : d.kids) go(*k.def); }; go(*def); }
float ParticleSystem::ov(const char* k) const { auto it = l.props.find(std::string("instance.") + k); return it == l.props.end() ? 1 : it->second.cur.f[0]; }
vec3 ParticleSystem::cpPos(const PSim& m, int i) const {
  if (i < 0 || i > 7) i = 0; auto& c = m.def->cp[i]; vec3 r = c.off; auto it = l.props.find("instance.controlpoint" + std::to_string(i)); if (it != l.props.end() && m.def == def.get()) r = it->second.cur.v3();
  bool world = m.def->flags & 1; if (c.pointer) { vec3 w = s.cursorWorld(); r = (world ? w : l.world.inverse().point(w)) + c.off; return r; }
  if (m.anchored) return r + m.anchor; return world ? l.world.point(r) : r;
}
float ParticleSystem::audio(const Json& o) const {
  int m = (int)o["audioprocessingmode"].num(0); if (!m) return 1; int a = (int)jf(o, "audioprocessingfrequencystart", 0), b = (int)jf(o, "audioprocessingfrequencyend", 15); a = std::clamp(a, 0, 15); b = std::clamp(b, a, 15); float v = 0;
  for (int i = a; i <= b; i++) v += m == 1 ? s.audio.l16[i] : m == 2 ? s.audio.r16[i] : (s.audio.l16[i] + s.audio.r16[i]) / 2; v /= (float)(b - a + 1); float bd[2] = {0, 1}; parseFloats(o["audioprocessingbounds"].str(), bd, 2); float t = clampf((v - bd[0]) / std::max(1e-4f, bd[1] - bd[0]), 0, 1); return powf(t * t * (3 - 2 * t), jf(o, "audioprocessingexponent", 1));
}

void ParticleSystem::spawn(PSim& m, const Json& em, vec3 org, float) {
  const PDef& d = *m.def; auto rnd = [&](float a, float b) { return s.rnd(a, b); }; float spd = ov("speed"); Particle p; p.serial = serial++; p.order = (int)p.serial; for (float& f : p.seed) f = rnd(0, 1);
  vec3 dir = jv3(em["directions"], {1, 1, em["name"].str() == "boxrandom" ? 0.f : 0.f}), o = jv3(em["origin"], {}); std::string n = em["name"].str();
  if (n == "boxrandom") { vec3 mx = jv3(em["distancemax"], {256, 256, 0}), mn = jv3(em["distancemin"], {0, 0, 0}); for (int k = 0; k < 3; k++) { float v = rnd(mn[k], mx[k]); p.p[k] = (rnd(0, 1) < 0.5f ? -v : v) * dir[k]; } vec3 u = normalize(p.p); p.v = u * rnd(jf(em, "speedmin", 0), jf(em, "speedmax", 0)); }
  else {
    float a = rnd(0, 2 * PI), z = rnd(-1, 1), r = sqrtf(1 - z * z); vec3 u{r * cosf(a), r * sinf(a), z}; if (dir.z == 0) u = {cosf(a), sinf(a), 0}; vec3 sg = jv3(em["sign"], {0, 0, 0}); for (int k = 0; k < 3; k++) if (sg[k] != 0) u[k] = fabsf(u[k]) * (sg[k] > 0 ? 1 : -1);
    float mn = jf(em, "distancemin", 0), mx = jf(em, "distancemax", 256); vec3 du = u * dir; p.p = du * rnd(mn, mx); p.v = normalize(du) * rnd(jf(em, "speedmin", 0), jf(em, "speedmax", 0));
  }
  p.p += o + org; const Json& in = d.j["initializer"]; size_t idx = m.ps.size();
  for (auto& i : in.a) {
    const std::string& k = i["name"].s; float ex = jf(i, "exponent", 1); auto pick = [&](float a, float b) { return a + (b - a) * (ex == 1 ? rnd(0, 1) : powf(rnd(0, 1), ex)); };
    if (k == "lifetimerandom") p.life = pick(jf(i, "min", 0), jf(i, "max", 1));
    else if (k == "sizerandom") p.size = pick(jf(i, "min", 0), jf(i, "max", 20));
    else if (k == "alpharandom") p.alpha = pick(jf(i, "min", 0.05f), jf(i, "max", 1));
    else if (k == "colorrandom") p.color = lerp3(jv3(i["min"], {0, 0, 0}), jv3(i["max"], {255, 255, 255}), rnd(0, 1)) * (1 / 255.f);
    else if (k == "colorlist") { auto& c = i["colors"].a; if (!c.empty()) p.color = jv3(c[(size_t)rnd(0, (float)c.size() - 0.001f)], {1, 1, 1}); }
    else if (k == "hsvcolorrandom") { float h = rnd(jf(i, "huemin", 0), jf(i, "huemax", 360)), sa = rnd(jf(i, "saturationmin", 1), jf(i, "saturationmax", 1)), v = rnd(jf(i, "valuemin", 1), jf(i, "valuemax", 1)); int st = (int)jf(i, "huesteps", 0); if (st > 1) h = roundf(h / 360 * st) / st * 360; auto f = [&](float q) { float t = fmodf(q + h / 60, 6); return v - v * sa * std::max(0.f, std::min({t, 4 - t, 1.f})); }; p.color = {f(5), f(3), f(1)}; }
    else if (k == "velocityrandom") { vec3 a = jv3(i["min"], {-32, -32, 0}), b = jv3(i["max"], {32, 32, 0}); p.v += {pick(a.x, b.x), pick(a.y, b.y), pick(a.z, b.z)}; }
    else if (k == "rotationrandom") { vec3 a = jv3(i["min"], {0, 0, 0}), b = jv3(i["max"], {0, 0, 2 * PI}); p.rot = {pick(a.x, b.x), pick(a.y, b.y), pick(a.z, b.z)}; }
    else if (k == "angularvelocityrandom") { vec3 a = jv3(i["min"], {0, 0, -5}), b = jv3(i["max"], {0, 0, 5}); p.av = {pick(a.x, b.x), pick(a.y, b.y), pick(a.z, b.z)}; }
    else if (k == "turbulentvelocityrandom") {
      float sp = rnd(jf(i, "speedmin", 100), jf(i, "speedmax", 250)) * audio(i), ts = jf(i, "timescale", 1), sc = jf(i, "scale", 1) / 2, of = jf(i, "offset", 0); vec3 fw = normalize(jv3(i["forward"], {0, 1, 0})), rt = jv3(i["right"], {0, 0, 1});
      float t = (float)m.t * ts * 0.2f + rnd(jf(i, "phasemin", 0), jf(i, "phasemax", 0.1f)) * 10 + rnd(0, 0.3f); vec3 r = curl({t, 17.3f, t * 0.37f}); r.z *= dir.z; r = normalize(r); if (length(r) < 0.1f) r = fw;
      float c = clampf(dot(r, fw), -1, 1), an = acosf(c); float na = an * sc; vec3 ax = normalize(cross(fw, r)); if (length(ax) < 0.1f) ax = rt; vec3 q = fw * cosf(na) + cross(ax, fw) * sinf(na); if (of) { float co = cosf(of), si = sinf(of); q = q * co + cross(rt, q) * si + rt * (dot(rt, q) * (1 - co)); } p.v += q * sp;
    }
    else if (k == "positionoffsetrandom") { float ds = jf(i, "distance", 0); vec3 u = normalize({rnd(-1, 1), rnd(-1, 1), 0}); p.p += u * rnd(0, ds); }
    else if (k == "mapsequencebetweencontrolpoints") { int c = std::max(1, (int)jf(i, "count", 1)), q = (int)(idx % (size_t)c); vec3 a = cpPos(m, (int)jf(i, "controlpointstart", 0)), b = cpPos(m, (int)jf(i, "controlpointend", 1)); float t = c > 1 ? (float)q / (c - 1) : 0; p.p = lerp3(a, b, t); float arc = jf(i, "arcamount", 0); if (arc) { vec3 ad = jv3(i["arcdirection"], {0, 1, 0}); p.p += ad * (arc * length(b - a) * 4 * t * (1 - t)); } }
    else if (k == "mapsequencearoundcontrolpoint") { int c = std::max(1, (int)jf(i, "count", 1)); vec3 ax = normalize(jv3(i["axis"], {0, 0, 1})); float a = 2 * PI * (float)(idx % (size_t)c) / c; vec3 ct = cpPos(m, (int)jf(i, "controlpoint", 0)), r = p.p - ct; p.p = ct + r * cosf(a) + cross(ax, r) * sinf(a) + ax * (dot(ax, r) * (1 - cosf(a))); }
    else if (k == "inheritcontrolpointvelocity") {}
    else if (k == "remapinitialvalue") { float t = rnd(0, 1); float v = lerpf(jf(i, "outputrangemin", 0), jf(i, "outputrangemax", 1), t); std::string out = i["output"].str(); bool mul = i["operation"].str() == "multiply"; if (out == "size") p.size = mul ? p.size * v : v; else if (out == "opacity" || out == "alpha") p.alpha = mul ? p.alpha * v : v; }
  }
  p.size *= ov("size"); p.life *= ov("lifetime"); p.alpha *= ov("alpha"); p.v = p.v * spd; p.av = p.av * spd; if (p.life <= 0) p.life = 1e-3f;
  auto cn = l.props.find("instance.colorn"); if (cn != l.props.end()) p.color = p.color * cn->second.cur.v3(); p.color = p.color * ov("brightness");
  if (d.frames > 1) p.frame = floorf(rnd(0, (float)d.frames - 0.001f));
  if ((d.flags & 1) && !m.anchored) { p.p = l.world.point(p.p); p.v = l.world.dir(p.v); vec3 sx = l.world.dir({1, 0, 0}); p.size *= length(sx); }
  m.ps.push_back(std::move(p));
}

void ParticleSystem::op(PSim& m, const Json& o, float dt) {
  // Each setting is looked up once per call instead of once per particle.
  struct Seen { const char* k; float v; } seen[32]; int ns = 0;
  auto jf = [&](const Json& j, const char* key, float d) { for (int i = 0; i < ns; i++) if (seen[i].k == key) return seen[i].v; float v = ::jf(j, key, d); if (ns < 32) seen[ns++] = {key, v}; return v; };
  const std::string& k = o["name"].s; float t = (float)m.t; float au = audio(o);
  auto rng = [&](Particle& p, int i, const char* a, const char* b, float da, float db) { return lerpf(jf(o, a, da), jf(o, b, db), p.seed[i]); };
  auto osc = [&](Particle& p, float lo, float hi) { float w = 2 * PI * rng(p, 0, "frequencymin", "frequencymax", 0, 10), ph = lerpf(jf(o, "phasemin", 0), jf(o, "phasemax", 0) + 2 * PI, p.seed[1]); return lerpf(lo, hi, (cosf(w * p.age + ph) + 1) / 2); };
  auto ramp = [&](Particle& p) { float a = jf(o, "starttime", 0), b = jf(o, "endtime", 1), f = p.age / p.life; return b <= a ? (f >= b ? 1.f : 0.f) : clampf((f - a) / (b - a), 0, 1); };
  if (k == "movement") { float dr = jf(o, "drag", 0); vec3 g = jv3(o["gravity"], {}); float sp = ov("speed"); float f = std::max(0.f, 1 - dr * dt); for (auto& p : m.ps) { p.v = p.v * f + g * (dt * sp); p.p += p.v * dt; } }
  else if (k == "angularmovement") { float dr = jf(o, "drag", 0); vec3 g = jv3(o["force"], {}); float f = std::max(0.f, 1 - dr * dt); for (auto& p : m.ps) { p.av = p.av * f + g * dt; p.rot += p.av * dt; } }
  else if (k == "alphafade") { float a = jf(o, "fadeintime", 0.5f), b = jf(o, "fadeouttime", 0.5f); for (auto& p : m.ps) { float f = p.age / p.life; if (a > 0 && f < a) p.dAlpha *= f / a; else if (f > b && b < 1) p.dAlpha *= 1 - (f - b) / (1 - b); } }
  else if (k == "sizechange") { float a = jf(o, "startvalue", 1), b = jf(o, "endvalue", 0); for (auto& p : m.ps) p.dSize *= lerpf(a, b, ramp(p)); }
  else if (k == "alphachange") { float a = jf(o, "startvalue", 1), b = jf(o, "endvalue", 0); for (auto& p : m.ps) p.dAlpha *= lerpf(a, b, ramp(p)); }
  else if (k == "colorchange") { vec3 a = jv3(o["startvalue"], {1, 1, 1}), b = jv3(o["endvalue"], {1, 1, 1}); for (auto& p : m.ps) p.dColor = p.dColor * lerp3(a, b, ramp(p)); }
  else if (k == "oscillatealpha") { float a = jf(o, "scalemin", 0), b = jf(o, "scalemax", 1); for (auto& p : m.ps) p.dAlpha *= osc(p, a, b); }
  else if (k == "oscillatesize") { float a = jf(o, "scalemin", 0.8f), b = jf(o, "scalemax", 1.2f); for (auto& p : m.ps) p.dSize *= osc(p, a, b); }
  else if (k == "oscillateposition") { vec3 mk = jv3(o["mask"], {1, 1, 0}); for (auto& p : m.ps) for (int i = 0; i < 3; i++) if (mk[i]) { float w = 2 * PI * lerpf(jf(o, "frequencymin", 0), jf(o, "frequencymax", 5), p.seed[i]), ph = lerpf(jf(o, "phasemin", 0), jf(o, "phasemax", 0) + 2 * PI, p.seed[(i + 1) & 3]), sc = lerpf(jf(o, "scalemin", 0), jf(o, "scalemax", 10), p.seed[(i + 2) & 3]); p.p[i] -= mk[i] * sc * w * sinf(w * p.age + ph) * dt; } }
  else if (k == "turbulence") { vec3 mk = jv3(o["mask"], {1, 1, 0}); float sc = jf(o, "scale", 0.005f), ts = jf(o, "timescale", 20), of = jf(o, "offset", 0); for (auto& p : m.ps) { float sp = rng(p, 2, "speedmin", "speedmax", 500, 1000) * au, ph = rng(p, 3, "phasemin", "phasemax", 0, 0); vec3 q = p.p; q.x += ph + of + ts * t; p.v += curl(q * (sc * 2)) * mk * (sp * dt); } }
  else if (k == "vortex" || k == "vortex_v2") {
    vec3 c = cpPos(m, (int)jf(o, "controlpoint", 0)) + jv3(o["offset"], {}), ax = normalize(jv3(o["axis"], {0, 0, 1})); float di = jf(o, "distanceinner", 500), dou = jf(o, "distanceouter", 650), si = jf(o, "speedinner", 2500) * au, so = jf(o, "speedouter", 0) * au; bool plane = (int)jf(o, "flags", 0) & 1; bool rot = (int)jf(o, "flags", 0) & 2;
    for (auto& p : m.ps) { vec3 r = p.p - c; if (plane || k == "vortex_v2") r = r - ax * dot(r, ax); float L = length(r), sp = L < di ? si : L > dou ? so : lerpf(si, so, (L - di) / std::max(1e-4f, dou - di)); vec3 tn = normalize(cross(ax, r)); if (rot) { float a = L > 0 ? sp * dt / L : 0; vec3 r2 = r * cosf(a) + cross(ax, r) * sinf(a); p.p += r2 - r; } else p.v += tn * (sp * dt); }
  }
  else if (k == "controlpointattract") { vec3 c = cpPos(m, (int)jf(o, "controlpoint", 0)) + jv3(o["origin"], {}); float sc = jf(o, "scale", 512) * au, th = jf(o, "threshold", 512); for (auto& p : m.ps) { vec3 r = c - p.p; if (length(r) < th) p.v += normalize(r) * (sc * dt); } }
  else if (k == "capvelocity") { float mx = jf(o, "maxspeed", 1000); for (auto& p : m.ps) { float L = length(p.v); if (L > mx) p.v = p.v * (mx / L); } }
  else if (k == "reducemovementnearcontrolpoint") { vec3 c = cpPos(m, (int)jf(o, "controlpoint", 0)); float a = jf(o, "distanceinner", 0), b = jf(o, "distanceouter", 500), r = jf(o, "reductioninner", 100); for (auto& p : m.ps) { float L = length(p.p - c); if (L < b) { float q = r * (1 - clampf((L - a) / std::max(1e-4f, b - a), 0, 1)); p.v = p.v * std::max(0.f, 1 - q * dt); } } }
  else if (k == "maintaindistancetocontrolpoint") { vec3 c = cpPos(m, (int)jf(o, "controlpoint", 0)); float ds = jf(o, "distance", 200), st = jf(o, "variablestrength", 1); for (auto& p : m.ps) { vec3 r = p.p - c; float L = length(r); if (L > 1e-4f) p.p += r * ((ds / L - 1) * clampf(st, 0, 1)); } }
  else if (k == "maintaindistancebetweencontrolpoints") { vec3 a = cpPos(m, (int)jf(o, "controlpointstart", 0)), b = cpPos(m, (int)jf(o, "controlpointend", 1)); size_t n = m.ps.size(); for (size_t i = 0; i < n; i++) if (n > 1) { vec3 q = lerp3(a, b, (float)i / (n - 1)); m.ps[i].p += (q - m.ps[i].p) * clampf(dt * 5, 0, 1); } }
  else if (k == "boids") { float ns = jf(o, "neighborthreshold", 100), sp = jf(o, "separationthreshold", 30), fs = jf(o, "separationfactor", 1), fa = jf(o, "alignmentfactor", 1), fc = jf(o, "cohesionfactor", 1), mx = jf(o, "maxspeed", 500); size_t n = std::min<size_t>(m.ps.size(), 600); for (size_t i = 0; i < n; i++) { vec3 se, al, co; int c = 0; for (size_t q = 0; q < n; q++) if (q != i) { vec3 r = m.ps[i].p - m.ps[q].p; float L = length(r); if (L > ns) continue; c++; al += m.ps[q].v; co += m.ps[q].p; if (L < sp) se += r; } if (c) { vec3 a = se * fs + (al * (1.f / c) - m.ps[i].v) * fa + (co * (1.f / c) - m.ps[i].p) * fc; m.ps[i].v += a * dt; float L = length(m.ps[i].v); if (L > mx) m.ps[i].v = m.ps[i].v * (mx / L); } } }
  else if (startsWith(k, "collision")) {
    float b = jf(o, "restitution", jf(o, "bounce", 0.5f)); if (k == "collisionplane") { float pl[4] = {0, 1, 0, 0}; parseFloats(o["plane"].str(), pl, 4); vec3 n = normalize({pl[0], pl[1], pl[2]}), c = cpPos(m, (int)jf(o, "controlpoint", 0)) + n * jf(o, "distance", pl[3]); for (auto& p : m.ps) { float d = dot(p.p - c, n); if (d < 0) { p.p += n * -d; float vn = dot(p.v, n); if (vn < 0) p.v += n * (-(1 + b) * vn); } } }
    else if (k == "collisionsphere") { vec3 c = cpPos(m, (int)jf(o, "controlpoint", 0)) + jv3(o["origin"], {}); float R = jf(o, "radius", 100); for (auto& p : m.ps) { vec3 r = p.p - c; float L = length(r); if (L < R && L > 1e-4f) { vec3 n = r * (1 / L); p.p = c + n * R; float vn = dot(p.v, n); if (vn < 0) p.v += n * (-(1 + b) * vn); } } }
    else if (k == "collisionbounds" && s.ortho) { vec3 lo{0, 0, 0}, hi{s.sw, s.sh, 0}; if (!(m.def->flags & 1)) { mat4 iv = l.world.inverse(); vec3 a = iv.point(lo), c = iv.point(hi); lo = {std::min(a.x, c.x), std::min(a.y, c.y), 0}; hi = {std::max(a.x, c.x), std::max(a.y, c.y), 0}; } for (auto& p : m.ps) for (int i = 0; i < 2; i++) { if (p.p[i] < lo[i]) { p.p[i] = lo[i]; p.v[i] = fabsf(p.v[i]) * b; } if (p.p[i] > hi[i]) { p.p[i] = hi[i]; p.v[i] = -fabsf(p.v[i]) * b; } } }
  }
  else if (k == "remapvalue") {
    std::string in = o["input"].str("particlelifetime"), out = o["output"].str("opacity"), fn = o["transformfunction"].str(); float i0 = jf(o, "inputrangemin", 0), i1 = jf(o, "inputrangemax", 1); vec3 o0 = jv3(o["outputrangemin"], {0, 0, 0}), o1 = jv3(o["outputrangemax"], {1, 1, 1}); float ts = jf(o, "transforminputscale", 1); bool mul = o["operation"].str("multiply") != "set";
    for (auto& p : m.ps) { float v = in == "distancetocontrolpoint" ? length(p.p - cpPos(m, (int)jf(o, "inputcontrolpoint0", 0))) : in == "speed" ? length(p.v) : in == "time" || in == "runtime" ? t : in == "random" ? p.seed[3] : in == "layertime" ? t : p.age / p.life; float f = i1 != i0 ? clampf((v - i0) / (i1 - i0), 0, 1) : 0; if (fn == "sine") f = (sinf((in == "time" ? v : f) * ts * 2 * PI) + 1) / 2; else if (fn == "smoothstep") f = f * f * (3 - 2 * f); else if (fn.find("noise") != std::string::npos) f = clampf(noise(v * ts, p.seed[0] * 100, 0) * 0.7f + 0.5f, 0, 1); vec3 q = lerp3(o0, o1, f);
      if (out == "size") p.dSize = mul ? p.dSize * q.x : q.x / std::max(1e-4f, p.size); else if (out == "opacity" || out == "alpha") p.dAlpha = mul ? p.dAlpha * q.x : q.x; else if (out == "color") p.dColor = mul ? p.dColor * q : q; else if (out == "velocity") p.v = mul ? p.v * q : q; else if (out == "rotation") p.rot = q; }
  }
}

void ParticleSystem::step(PSim& m, float dt, int depth) {
  const PDef& d = *m.def; auto& em = d.j["emitter"].a; if (m.emitAcc.size() != em.size()) { m.emitAcc.assign(em.size(), 0); m.emitAge.assign(em.size(), 0); m.burst.assign(em.size(), false); } if (m.kids.size() != d.kids.size()) m.kids.resize(d.kids.size());
  m.t += dt; int cap = std::max(1, (int)(d.maxcount * (depth ? 1 : ov("count")))); float rate = ov("rate"); std::vector<uint32_t> born; size_t before = m.ps.size();
  if (!m.stopped && emitting) for (size_t i = 0; i < em.size(); i++) {
    const Json& e = em[i]; m.emitAge[i] += dt; float delay = jf(e, "delay", 0), dur = jf(e, "duration", 0); if (m.emitAge[i] < delay || (dur > 0 && m.emitAge[i] > delay + dur)) continue;
    vec3 org = cpPos(m, (int)jf(e, "controlpoint", 0)); if ((d.flags & 1) && !m.anchored && !d.cp[0].pointer) org = d.cp[0].off; else if ((d.flags & 1) && d.cp[0].pointer) org = l.world.inverse().point(org);
    if (!m.burst[i]) { m.burst[i] = true; int n = (int)jf(e, "instantaneous", 0); for (int k = 0; k < n && (int)m.ps.size() < cap; k++) spawn(m, e, org, 0); }
    m.emitAcc[i] += dt * jf(e, "rate", 5) * rate * audio(e); int n = (int)m.emitAcc[i]; m.emitAcc[i] -= (float)n; int one = (int)jf(e, "flags", 0) & 2; if (one) n = std::min(n, 1); for (int k = 0; k < n && (int)m.ps.size() < cap; k++) spawn(m, e, org, (float)k / n);
    if (!depth && i == 0) while (pendingBurst > 0 && (int)m.ps.size() < cap) { pendingBurst--; spawn(m, e, org, 0); }
  }
  auto kidStart = [&](int type, const Particle& p) { for (size_t k = 0; k < d.kids.size(); k++) { auto& kd = d.kids[k]; if (kd.type != type || (int)m.kids[k].size() >= kd.maxcount || s.rnd(0, 1) > kd.prob) continue; auto c = std::make_unique<PSim>(); c->def = kd.def.get(); c->anchored = true; c->anchor = p.p + kd.origin; c->follow = type == 1 ? p.serial : 0; m.kids[k].push_back(std::move(c)); } };
  if (!d.kids.empty()) for (size_t i = before; i < m.ps.size(); i++) { kidStart(1, m.ps[i]); kidStart(2, m.ps[i]); }
  for (auto& p : m.ps) { p.age += dt; p.dSize = p.dAlpha = 1; p.dColor = {1, 1, 1}; }
  bool ordered = false; for (auto& r : d.j["renderer"].a) if (r["name"].str() == "rope") ordered = true;
  for (size_t i = 0; i < m.ps.size();) if (m.ps[i].age >= m.ps[i].life) { if (!d.kids.empty()) kidStart(3, m.ps[i]); if (ordered) m.ps.erase(m.ps.begin() + (long)i); else { m.ps[i] = std::move(m.ps.back()); m.ps.pop_back(); } } else i++;
  for (auto& o : d.j["operator"].a) op(m, o, dt);
  for (auto& r : d.j["renderer"].a) if (r["name"].str() == "ropetrail") { float len = jf(r, "length", 0.05f); int seg = std::clamp((int)jf(r, "segments", 8), 2, 64); float st = len / seg; for (auto& p : m.ps) { p.trailT += dt; if (p.trail.empty()) p.trail.push_back(p.p); while (p.trailT >= st) { p.trailT -= st; p.trail.insert(p.trail.begin(), p.p); if ((int)p.trail.size() > seg) p.trail.pop_back(); } } }
  for (size_t k = 0; k < d.kids.size(); k++) {
    auto& kd = d.kids[k]; auto& v = m.kids[k]; if (kd.type == 0 && v.empty()) { auto c = std::make_unique<PSim>(); c->def = kd.def.get(); v.push_back(std::move(c)); }
    for (size_t i = 0; i < v.size();) {
      auto& c = *v[i]; if (kd.type == 0) { if (m.anchored || length(kd.origin) > 0) { c.anchored = true; c.anchor = (m.anchored ? m.anchor : (kd.def->flags & 1) ? l.world.pos() : vec3{}) + kd.origin; } } else if (kd.type == 1) { bool alive = false; for (auto& p : m.ps) if (p.serial == c.follow) { c.anchor = p.p + kd.origin; alive = true; break; } c.stopped = !alive; }
      step(c, dt, depth + 1); bool done = kd.type && c.ps.empty() && (c.stopped || c.t > 1); if (kd.type > 1 && !done && c.t > 0.05f) { bool cont = false; for (auto& e : kd.def->j["emitter"].a) if (jf(e, "rate", 5) > 0 && jf(e, "duration", 0) == 0) cont = true; if (cont && c.t > 10) c.stopped = true; }
      if (done) { v[i] = std::move(v.back()); v.pop_back(); } else i++;
    }
  }
}
void ParticleSystem::update(float dt) {
  if (!l.worldVisible) return; if (!started) { started = true; for (float t = 0; t < warm; t += 1 / 30.f) step(root, 1 / 30.f, 0); }
  step(root, dt, 0);
}
void ParticleSystem::collect(PSim& m, const PDef* d, std::vector<PSim*>& out) { if (m.def == d) out.push_back(&m); for (auto& k : m.kids) for (auto& c : k) collect(*c, d, out); }

static vec3 catmull(vec3 a, vec3 b, vec3 c, vec3 d, float t) { float t2 = t * t, t3 = t2 * t; return (b * 2 + (c - a) * t + (a * 2 - b * 5 + c * 4 - d) * t2 + (b * 3 - a - c * 3 + d) * t3) * 0.5f; }
static const char* ropeVert = R"(
#include "common_fog.h"
uniform mat4 g_ModelViewProjectionMatrix;
uniform mat4 g_ModelMatrix;
uniform vec3 g_EyePosition;
uniform vec3 g_OrientationRight;
uniform vec3 g_OrientationUp;
attribute vec3 a_Position;
attribute vec2 a_TexCoord;
attribute vec4 a_Color;
varying vec2 v_TexCoord;
varying vec4 v_Color;
#if FOG_DIST || FOG_HEIGHT || LIGHTING
varying vec4 v_ViewDir;
#endif
#if REFRACT || SOFTBLENDING
varying vec4 v_ScreenCoord;
#endif
#if REFRACT && NORMALMAP
varying vec4 v_ScreenTangents;
#endif
#if LIGHTING
varying vec3 v_WorldPos;
varying vec3 v_WorldRight;
#endif
void main() {
	gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);
	v_TexCoord = a_TexCoord;
	v_Color = a_Color;
	vec3 world = mul(vec4(a_Position, 1.0), g_ModelMatrix).xyz;
#if FOG_DIST || FOG_HEIGHT || LIGHTING
	v_ViewDir = vec4(g_EyePosition - world, world.y);
#endif
#if REFRACT || SOFTBLENDING
	v_ScreenCoord = gl_Position;
#endif
#if REFRACT && NORMALMAP
	v_ScreenTangents = vec4(1.0, 0.0, 0.0, 1.0);
#endif
#if LIGHTING
	v_WorldPos = world;
	v_WorldRight = g_OrientationRight;
#endif
}
)";
void ParticleSystem::drawDef(const PDef& d) {
  std::vector<PSim*> sims; collect(root, &d, sims); size_t total = 0; for (auto* m : sims) total += m->ps.size(); if (!total || d.mats.empty()) return;
  mat4 model; bool world = d.flags & 1; if (!world) model = l.world;
  if (s.ortho && s.general["cameraparallax"].cur.truth()) { Layer* r = &l; while (r->par) r = r->par; float a = s.general["cameraparallaxamount"].cur.f[0], in = s.general["cameraparallaxmouseinfluence"].cur.f[0]; vec3 p = r->world.pos(); auto& pd = r->parallax->cur; model.m[12] += (p.x - s.sw / 2 + (0.5f - s.parallaxPos.x) * s.sw * in) * pd.f[0] * a; model.m[13] += (p.y - s.sh / 2 + (s.parallaxPos.y - 0.5f) * s.sh * in) * (pd.n > 1 ? pd.f[1] : pd.f[0]) * a; }
  bool persp = (d.flags & 4) || l.perspective; Json none; none.t = Json::Obj; none.set("name", Json::of("sprite")); std::vector<Json> rs = d.j["renderer"].a; if (rs.empty()) rs.push_back(none);
  for (auto& r : rs) {
    std::string kind = r["name"].str("sprite"); DrawCtx c = s.sceneCtx(model, persp); c.layer = &l; MatPass& mat = const_cast<PDef&>(d).mats[0]; Combos ex; if (s.ortho && !persp) c.eye = {s.sw / 2, s.sh / 2, 1e6f};
    vec3 col = l.color->cur.v3(); if (d.tex) c.tex[0] = s.refOf(*d.tex);
    if (!s.ortho) { mat4 iv = model.inverse(); for (auto& o : c.orient) o = normalize(iv.dir(o)); }
    std::string ori = r["orientation"].str(); if (ori == "horizontal" || ori == "floor") { c.orient[0] = {1, 0, 0}; c.orient[1] = {0, 0, -1}; c.orient[2] = {0, 1, 0}; } else if (ori == "vertical") { vec3 up = normalize(jv3(r["axis"], {0, 1, 0})), rt = normalize(cross(up, c.orient[2])); c.orient[0] = rt; c.orient[1] = up; c.orient[2] = cross(rt, up); }
    if (kind == "rope" || kind == "ropetrail") {
      struct RV { vec3 p; float u, v; float c[4]; }; std::vector<RV> vb; std::vector<uint32_t> ib; int sub = std::clamp((int)jf(r, "subdivision", 3), 1, 32); float uvs = jf(r, "uvscale", 1); vec3 view = persp || !s.ortho ? vec3{} : vec3{0, 0, 1}; vec3 eyeL = model.inverse().point(c.eye);
      struct Pt { vec3 p; float size; float c[4]; }; std::vector<Pt> pts;
      auto emit = [&] {
        size_t n = pts.size(); if (n < 2) return; size_t base = vb.size(); size_t segs = (n - 1) * (size_t)sub; for (size_t i = 0; i <= segs; i++) { size_t k = std::min(i / sub, n - 2); float t = (float)(i - k * sub) / sub; auto& a = pts[k ? k - 1 : 0]; auto& b = pts[k]; auto& e = pts[k + 1]; auto& f = pts[std::min(k + 2, n - 1)]; vec3 p = catmull(a.p, b.p, e.p, f.p, t), q = catmull(a.p, b.p, e.p, f.p, t + 0.01f), tg = q - p; vec3 vd = length(view) ? view : normalize(eyeL - p); vec3 rt = normalize(cross(vd, tg)) * (lerpf(b.size, e.size, t) * kSize); RV v; float V = (float)i / segs; if (kind == "rope") V = 1 - V; V *= uvs; for (int z = 0; z < 4; z++) v.c[z] = lerpf(b.c[z], e.c[z], t); v.p = p - rt; v.u = 0; v.v = V; vb.push_back(v); v.p = p + rt; v.u = 1; vb.push_back(v); if (i) { uint32_t o = (uint32_t)(base + i * 2); for (uint32_t z : {o - 2, o - 1, o, o, o - 1, o + 1}) ib.push_back(z); } } };
      auto pt = [&](Particle& p, vec3 at, float fade) { Pt q; q.p = at; q.size = p.size * p.dSize; vec3 cc = p.color * p.dColor * col; q.c[0] = cc.x; q.c[1] = cc.y; q.c[2] = cc.z; q.c[3] = p.alpha * p.dAlpha * fade; pts.push_back(q); };
      bool fadeA = r["fadealpha"].truth();
      if (kind == "rope") for (auto* m : sims) { pts.clear(); for (auto& p : m->ps) pt(p, p.p, 1); emit(); }
      else for (auto* m : sims) for (auto& p : m->ps) { pts.clear(); pt(p, p.p, 1); size_t n = p.trail.size(); for (size_t i = 0; i < n; i++) { vec3 q = p.trail[i]; pt(p, q, fadeA ? 1 - (float)(i + 1) / n : 1); } emit(); }
      if (ib.empty()) continue;
      if (!rvao) { glCreateVertexArrays(1, &rvao); glCreateBuffers(1, &rvbo); glVertexArrayVertexBuffer(rvao, 0, rvbo, 0, sizeof(RV)); int loc[3] = {0, 1, 4}, n[3] = {3, 2, 4}, of[3] = {0, 12, 20}; for (int i = 0; i < 3; i++) { glEnableVertexArrayAttrib(rvao, (GLuint)loc[i]); glVertexArrayAttribFormat(rvao, (GLuint)loc[i], n[i], GL_FLOAT, GL_FALSE, (GLuint)of[i]); glVertexArrayAttribBinding(rvao, (GLuint)loc[i], 0); } }
      static GLuint rib = 0; if (!rib) glCreateBuffers(1, &rib); glVertexArrayElementBuffer(rvao, rib); glNamedBufferData(rvbo, (GLsizeiptr)(vb.size() * sizeof(RV)), vb.data(), GL_STREAM_DRAW); glNamedBufferData(rib, (GLsizeiptr)(ib.size() * 4), ib.data(), GL_STREAM_DRAW);
      // The ribbon is already built here, so it needs a much simpler vertex shader than the engine's.
      if (std::string fr; !s.vfs.exists("shaders/waller_rope.vert") && s.vfs.read("shaders/genericropeparticle.frag", fr)) { s.vfs.addMemory("shaders/waller_rope.frag", fr); s.vfs.addMemory("shaders/waller_rope.vert", ropeVert); }
      std::string keep = mat.shader; if (keep == "genericparticle" || keep == "genericropeparticle") mat.shader = "waller_rope"; s.drawPass(mat, c, {rvao, 0, (int)ib.size(), GL_TRIANGLES, true, GL_UNSIGNED_INT}, ex); mat.shader = keep; continue;
    }
    bool trail = kind == "spritetrail"; if (trail) { ex["TRAILRENDERER"] = 1; ex["THICKFORMAT"] = 1; c.rv[0] = {jf(r, "length", 0.05f), jf(r, "maxlength", 10), jf(r, "minlength", 0), 0}; }
    if (d.frames > 0) { ex["SPRITESHEET"] = 1; ex["THICKFORMAT"] = 1; if (!(d.flags & 2) && d.animMode != 1) ex["SPRITESHEETBLEND"] = 1; c.rv[1] = {d.fw, d.fh, (float)d.frames, d.ratio}; if (d.tex->iw != d.tex->w) ex["SPRITESHEETBLENDNPOT"] = 1; }
    struct SV { float p[3], t[4], c[4], x[4], r[2]; }; std::vector<SV> vb; vb.reserve(total * 4);
    for (auto* m : sims) for (auto& p : m->ps) {
      float a = p.alpha * p.dAlpha; vec3 cc = p.color * p.dColor * col; float f = p.age / p.life, lf = d.animMode == 1 ? (p.frame + 0.5f) / std::max(1, d.frames) : d.animMode == 2 ? std::min(f, 0.999f) : f * d.seqMul; lf = lf - floorf(lf); static const float q[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}}; vec3 v = p.v; if (trail && length(v) < 1e-3f) v = {0, 1e-3f, 0};
      for (auto& e : q) vb.push_back({{p.p.x, p.p.y, p.p.z}, {e[0], e[1], p.rot.z, p.size * p.dSize * kSize}, {cc.x, cc.y, cc.z, a}, {v.x, v.y, v.z, lf}, {p.rot.x, p.rot.y}});
    }
    if (!vao) { glCreateVertexArrays(1, &vao); glCreateBuffers(1, &vbo); glCreateBuffers(1, &ibo); glVertexArrayVertexBuffer(vao, 0, vbo, 0, sizeof(SV)); glVertexArrayElementBuffer(vao, ibo); int loc[5] = {0, 1, 4, 7, 8}, n[5] = {3, 4, 4, 4, 2}, of = 0; for (int i = 0; i < 5; i++) { glEnableVertexArrayAttrib(vao, (GLuint)loc[i]); glVertexArrayAttribFormat(vao, (GLuint)loc[i], n[i], GL_FLOAT, GL_FALSE, (GLuint)of); glVertexArrayAttribBinding(vao, (GLuint)loc[i], 0); of += n[i] * 4; } }
    if (total > quads) { quads = total * 2; std::vector<uint32_t> ib; ib.reserve(quads * 6); for (uint32_t i = 0; i < quads; i++) for (uint32_t z : {0u, 1u, 2u, 2u, 1u, 3u}) ib.push_back(i * 4 + z); glNamedBufferData(ibo, (GLsizeiptr)(ib.size() * 4), ib.data(), GL_STATIC_DRAW); }
    glNamedBufferData(vbo, (GLsizeiptr)(vb.size() * sizeof(SV)), vb.data(), GL_STREAM_DRAW); s.drawPass(mat, c, {vao, 0, (int)total * 6, GL_TRIANGLES, true, GL_UNSIGNED_INT}, ex);
  }
}
void ParticleSystem::draw() { std::function<void(const PDef&)> go = [&](const PDef& d) { drawDef(d); for (auto& k : d.kids) go(*k.def); }; go(*def); }
