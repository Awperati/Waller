// Reads .mdl files: puppets (images bent by bones) and 3D models.
#include <algorithm>
#include "scene.h"

std::shared_ptr<Model> Scene::loadModel(const std::string& path) {
  std::string b; if (!vfs.read(path, b)) { WARN("model %s was not found", path.c_str()); return nullptr; }
  if (!startsWith(b, "MDLV")) return nullptr;
  auto md = std::make_shared<Model>(); size_t p = 0; bool bad = false;
  auto u32 = [&]() -> uint32_t { if (p + 4 > b.size()) { bad = true; return 0; } uint32_t v; memcpy(&v, &b[p], 4); p += 4; return v; };
  auto f32 = [&]() { uint32_t v = u32(); float f; memcpy(&f, &v, 4); return f; };
  auto str = [&]() -> std::string { size_t e = b.find('\0', p); if (e == std::string::npos) { bad = true; return ""; } std::string s = b.substr(p, e - p); p = e + 1; return s; };
  int ver = atoi(str().substr(4).c_str()); uint32_t flags = u32(), skins = u32(), parts = u32(); if (skins > 64 || parts > 4096) return nullptr;
  for (uint32_t i = 0; i < parts && !bad; i++) {
    if (i) { size_t q = b.find("materials/", p); if (q == std::string::npos) break; p = q; }  // skip per-part extras
    auto m = std::make_unique<Mesh>(); for (uint32_t s = 0; s < skins; s++) m->materials.push_back(str());
    u32(); uint32_t fmt = flags; if (ver >= 17) { for (int k = 0; k < 6; k++) f32(); fmt = u32(); }
    uint32_t vb = u32(); if (vb > b.size() - p) { bad = true; break; } size_t vat = p; p += vb; uint32_t ib = u32(); if (ib > b.size() - p) { bad = true; break; } size_t iat = p; p += ib;
    // Each bit adds one attribute, always in this order.
    struct A { uint32_t bit; int loc, n; bool in; int bytes; }; static const A as[] = {{1, 0, 3, false, 12}, {2, 2, 3, false, 12}, {4, 3, 4, false, 16}, {0x10, 4, 4, false, 16}, {0x800000, 5, 4, true, 16}, {0x1000000, 6, 4, false, 16}, {8, 1, 2, false, 8}, {0x20, 1, 4, false, 16}};
    int stride = 0; for (auto& a : as) if (fmt & a.bit) stride += a.bytes; if (!stride || vb % stride) { WARN("model %s has an unknown vertex layout 0x%x", path.c_str(), fmt); break; }
    glCreateVertexArrays(1, &m->vao); glCreateBuffers(1, &m->vbo); glCreateBuffers(1, &m->ibo); glNamedBufferData(m->vbo, vb, &b[vat], GL_STATIC_DRAW); glNamedBufferData(m->ibo, ib, &b[iat], GL_STATIC_DRAW);
    glVertexArrayVertexBuffer(m->vao, 0, m->vbo, 0, stride); glVertexArrayElementBuffer(m->vao, m->ibo); int off = 0;
    for (auto& a : as) if (fmt & a.bit) { glEnableVertexArrayAttrib(m->vao, a.loc); if (a.in) glVertexArrayAttribIFormat(m->vao, a.loc, a.n, GL_UNSIGNED_INT, off); else glVertexArrayAttribFormat(m->vao, a.loc, a.n, GL_FLOAT, GL_FALSE, off); glVertexArrayAttribBinding(m->vao, a.loc, 0); off += a.bytes; }
    size_t verts = vb / stride; bool wide = verts > 65535; m->type = wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT; m->count = (int)(ib / (wide ? 4 : 2)); m->fmt = fmt;
    if (fmt & 8) { float mx[2] = {0, 0}, lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}; for (size_t v = 0; v < verts; v++) { float uv[2], ps[3]; memcpy(uv, &b[vat + v * stride + stride - 8], 8); memcpy(ps, &b[vat + v * stride], 12); for (int k = 0; k < 2; k++) mx[k] = std::max(mx[k], uv[k]); for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], ps[k]); hi[k] = std::max(hi[k], ps[k]); } } DBG("%s part %u: %zu vertices, uv max %.3f %.3f, box %.0f %.0f .. %.0f %.0f", path.c_str(), i, verts, mx[0], mx[1], lo[0], lo[1], hi[0], hi[1]); }
    md->meshes.push_back(std::move(m));
  }
  if (size_t s = b.find("MDLS00"); s != std::string::npos) {
    p = s; bad = false; str(); u32(); uint32_t n = u32();
    for (uint32_t i = 0; i < n && !bad && n < 1000; i++) {
      Bone bn; bn.name = str(); u32(); bn.parent = (int)u32(); uint32_t sz = u32(); if (sz != 64 || p + 64 > b.size()) { bad = true; break; } memcpy(bn.local.m, &b[p], 64); p += 64; str();
      if (bn.parent >= (int)i) bn.parent = -1; bn.bind = bn.parent >= 0 ? md->bones[(size_t)bn.parent].bind * bn.local : bn.local; bn.invBind = bn.bind.inverse(); md->bones.push_back(bn);
    }
    if (bad) { WARN("model %s has a skeleton this version cannot read", path.c_str()); md->bones.clear(); }
  }
  if (size_t s = b.find("MDLA00"); s != std::string::npos && !md->bones.empty()) {
    p = s; bad = false; str(); size_t end = u32(); uint32_t n = u32(); end = std::min(end, b.size());
    // Records end with optional event data of varying size, so each start is searched for.
    auto header = [&](size_t q, BoneAnim& a, size_t& next, uint32_t& nb) {
      size_t save = p; p = q; bad = false; a.id = (int)u32(); uint32_t z = u32(); a.name = str(); a.mode = str(); a.fps = f32(); a.frames = (int)u32(); u32(); nb = u32(); next = p; p = save;
      bool ok = !bad && z == 0 && (a.mode == "loop" || a.mode == "mirror" || a.mode == "single") && a.fps > 0 && a.fps < 1000 && nb == md->bones.size() && a.name.size() < 256; bad = false; return ok;
    };
    for (uint32_t i = 0; i < n; i++) {
      BoneAnim a; size_t nx = 0; uint32_t nb = 0; bool ok = false; for (size_t q = p; q < end && q < p + 65536; q++) if (header(q, a, nx, nb)) { ok = true; break; } if (!ok) break; p = nx;
      for (uint32_t k = 0; k < nb && !bad; k++) { u32(); uint32_t sz = u32(); if (sz > b.size() - p) { bad = true; break; } std::vector<BoneAnim::Key> t(sz / 36); if (!t.empty()) memcpy(t.data(), &b[p], t.size() * 36); p += sz; a.tracks.push_back(std::move(t)); }
      if (!bad) md->anims.push_back(std::move(a)); else break;
    }
    DBG("%s: %zu bones, %zu of %u animations", path.c_str(), md->bones.size(), md->anims.size(), n);
  }
  return md;
}

static mat4 poseMat(const float* p, const float* r, const float* s) { return mat4::translate({p[0], p[1], p[2]}) * mat4::euler({r[0], r[1], r[2]}) * mat4::scale({s[0], s[1], s[2]}); }
void Scene::updateBones(Layer& l) {
  auto& M = *l.model; size_t n = M.bones.size(); struct Pose { float p[3], r[3], s[3]; }; std::vector<Pose> pose(n);
  for (size_t i = 0; i < n; i++) { const float* m = M.bones[i].local.m; Pose& q = pose[i]; for (int k = 0; k < 3; k++) { q.p[k] = m[12 + k]; q.s[k] = sqrtf(m[k*4]*m[k*4] + m[k*4+1]*m[k*4+1] + m[k*4+2]*m[k*4+2]); } q.r[0] = q.r[1] = 0; q.r[2] = atan2f(m[1], m[0]); }
  const std::vector<Pose> rest = pose;
  if (l.animLayers.empty() && l.kind == Kind::Model && !M.anims.empty()) { AnimLayer a; a.animation = M.anims[0].id; a.blend.base = a.blend.cur = a.rate.base = a.rate.cur = a.visible.base = a.visible.cur = Value::num(1); l.animLayers.push_back(std::move(a)); }
  for (auto& al : l.animLayers) {
    if (!al.visible.cur.truth()) continue; const BoneAnim* a = nullptr; for (auto& x : M.anims) if (x.id == al.animation) a = &x; if (!a || a->frames < 1) continue;
    if (al.playing) al.t += dt * al.rate.cur.f[0]; double f = al.t * a->fps; double len = a->frames;
    if (a->mode == "mirror") { f = fmod(f, 2 * len); if (f < 0) f += 2 * len; if (f > len) f = 2 * len - f; } else if (a->mode == "single") f = std::min(std::max(f, 0.0), len); else { f = fmod(f, len); if (f < 0) f += len; }
    float w = al.blend.cur.f[0]; size_t f0 = (size_t)f; float t = (float)(f - f0);
    for (size_t i = 0; i < n && i < a->tracks.size(); i++) {
      auto& tr = a->tracks[i]; if (tr.empty()) continue; auto& x = tr[std::min(f0, tr.size() - 1)]; auto& y = tr[std::min(f0 + 1, tr.size() - 1)]; auto& z = tr[0];
      for (int k = 0; k < 3; k++) {
        float dr = y.r[k] - x.r[k]; if (dr > PI) dr -= 2 * PI; if (dr < -PI) dr += 2 * PI;
        float ps = lerpf(x.p[k], y.p[k], t), ro = x.r[k] + dr * t, sc = lerpf(x.s[k], y.s[k], t);
        if (al.additive) { pose[i].p[k] += (ps - z.p[k]) * w; pose[i].r[k] += (ro - z.r[k]) * w; pose[i].s[k] += (sc - z.s[k]) * w; }
        else { pose[i].p[k] = lerpf(pose[i].p[k], ps, w); pose[i].r[k] = lerpf(pose[i].r[k], ro, w); pose[i].s[k] = lerpf(pose[i].s[k], sc, w); }
      }
    }
  }
  l.bones.resize(n); l.boneWorld.resize(n);
  for (size_t i = 0; i < n; i++) { mat4 lm = poseMat(pose[i].p, pose[i].r, pose[i].s); int pa = M.bones[i].parent; l.boneWorld[i] = pa >= 0 ? l.boneWorld[(size_t)pa] * lm : lm; l.bones[i] = l.boneWorld[i] * M.bones[i].invBind; }
}
