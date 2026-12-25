#include "script.h"
#include <algorithm>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include "particles.h"
#include "sound.h"

// JavaScriptCore's stable C interface, loaded at run time so building needs no headers.
typedef struct OpaqueJSString* JSStr; typedef void* Val; typedef void* Ctx;
#define JS_FNS(X) X(Ctx, JSGlobalContextCreate, (void*)) X(void, JSGlobalContextRelease, (Ctx)) X(JSStr, JSStringCreateWithUTF8CString, (const char*)) X(void, JSStringRelease, (JSStr)) X(size_t, JSStringGetMaximumUTF8CStringSize, (JSStr)) X(size_t, JSStringGetUTF8CString, (JSStr, char*, size_t)) \
  X(Val, JSEvaluateScript, (Ctx, JSStr, Val, JSStr, int, Val*)) X(Val, JSContextGetGlobalObject, (Ctx)) X(Val, JSObjectMakeFunctionWithCallback, (Ctx, JSStr, void*)) X(void, JSObjectSetProperty, (Ctx, Val, JSStr, Val, unsigned, Val*)) X(Val, JSObjectGetProperty, (Ctx, Val, JSStr, Val*)) \
  X(Val, JSObjectCallAsFunction, (Ctx, Val, Val, size_t, const Val*, Val*)) X(int, JSValueGetType, (Ctx, Val)) X(double, JSValueToNumber, (Ctx, Val, Val*)) X(bool, JSValueToBoolean, (Ctx, Val)) X(JSStr, JSValueToStringCopy, (Ctx, Val, Val*)) X(Val, JSValueMakeNumber, (Ctx, double)) X(Val, JSValueMakeUndefined, (Ctx)) X(Val, JSValueMakeBoolean, (Ctx, bool)) X(Val, JSValueMakeString, (Ctx, JSStr)) \
  X(Val, JSObjectMakeArray, (Ctx, size_t, const Val*, Val*)) X(Val, JSObjectGetPropertyAtIndex, (Ctx, Val, unsigned, Val*)) X(void, JSValueProtect, (Ctx, Val)) X(bool, JSValueIsArray, (Ctx, Val))
#define DECL(r, n, a) static r(*n) a = nullptr;
JS_FNS(DECL)
static bool loadJsc() {
  static int st = 0; if (st) return st > 0; void* h = nullptr; for (auto n : {"libjavascriptcoregtk-4.1.so.0", "libjavascriptcoregtk-6.0.so.1", "libjavascriptcoregtk-4.0.so.18"}) if ((h = dlopen(n, RTLD_NOW | RTLD_LOCAL))) break;
  if (!h) { WARN("JavaScriptCore is missing, so scripts are off (package webkit2gtk4.1 or javascriptcoregtk4.1)"); st = -1; return false; }
  bool ok = true;
#define LOAD(r, n, a) if (!(*(void**)&n = dlsym(h, #n))) { ok = false; WARN("JavaScriptCore lacks %s", #n); }
  JS_FNS(LOAD) st = ok ? 1 : -1; return ok;
}
static ScriptHost* self = nullptr;
struct Str { JSStr s; explicit Str(const std::string& x) : s(JSStringCreateWithUTF8CString(x.c_str())) {} ~Str() { JSStringRelease(s); } };
static std::string toStr(Ctx c, Val v) { JSStr s = JSValueToStringCopy(c, v, nullptr); if (!s) return ""; std::string r(JSStringGetMaximumUTF8CStringSize(s), 0); size_t n = JSStringGetUTF8CString(s, r.data(), r.size()); r.resize(n ? n - 1 : 0); JSStringRelease(s); return r; }
static Val mk(Ctx c, double d) { return JSValueMakeNumber(c, d); }
static Val mk(Ctx c, const std::string& s) { Str t(s); return JSValueMakeString(c, t.s); }
static Val arr(Ctx c, const float* f, size_t n) { std::vector<Val> v; for (size_t i = 0; i < n; i++) v.push_back(mk(c, f[i])); return JSObjectMakeArray(c, n, v.data(), nullptr); }
static Val arrI(Ctx c, const std::vector<int>& f) { std::vector<Val> v; for (int i : f) v.push_back(mk(c, i)); return JSObjectMakeArray(c, v.size(), v.data(), nullptr); }
static Val fromValue(Ctx c, const Value& v) { return v.str ? mk(c, v.s) : v.n == 1 ? mk(c, v.f[0]) : arr(c, v.f, (size_t)v.n); }
static bool toValue(Ctx c, Val j, const Value& like, Value& o) {
  int t = JSValueGetType(c, j); if (t < 2 && !(like.str && t == 1)) return false; o = like;  // undefined, null
  if (like.str) { o.s = toStr(c, j); return true; }
  if (t == 5) { if (!JSValueIsArray(c, j)) return false; int n = (int)JSValueToNumber(c, JSObjectGetProperty(c, j, Str("length").s, nullptr), nullptr); n = std::clamp(n, 1, 4); for (int i = 0; i < n; i++) { double d = JSValueToNumber(c, JSObjectGetPropertyAtIndex(c, j, (unsigned)i, nullptr), nullptr); if (!std::isfinite(d)) return false; o.f[i] = (float)d; } if (like.n < n) o.n = n; return true; }
  double d = JSValueToNumber(c, j, nullptr); if (!std::isfinite(d)) return false; for (int i = 0; i < like.n; i++) o.f[i] = (float)d; return true;
}

static Val native(Ctx c, Val, Val, size_t n, const Val* a, Val*) {
  Scene& s = self->s; Val U = JSValueMakeUndefined(c); if (!n) return U; std::string op = toStr(c, a[0]);
  auto I = [&](size_t i) { return i < n ? (int)JSValueToNumber(c, a[i], nullptr) : 0; }; auto F = [&](size_t i) { return i < n ? JSValueToNumber(c, a[i], nullptr) : 0.0; }; auto T = [&](size_t i) { return i < n ? toStr(c, a[i]) : std::string(); };
  auto L = [&](size_t i) -> Layer* { auto it = s.byId.find(I(i)); return it == s.byId.end() ? nullptr : it->second; };
  auto constant = [&](Layer* l, int e, int p, const std::string& k, bool make) -> Prop* {
    if (!l) return nullptr; MatPass* m = nullptr; if (e >= 0) { if (e >= (int)l->effects.size()) return nullptr; auto& ps = l->effects[(size_t)e]->passes; int q = 0; for (auto& x : ps) if (!x.kind && q++ == p) m = &x.mat; } else if (p < (int)l->material.size()) m = &l->material[(size_t)p]; if (!m) return nullptr;
    if (auto it = m->constants.find(k); it != m->constants.end()) return &it->second; auto& meta = s.shaders.meta(m->shader); for (auto& u : meta.uniforms) if (u.second.material == k || u.first == k) { if (!make && !u.second.hasDef) return nullptr; Prop& q = m->constants[u.second.material.empty() ? k : u.second.material]; q.base.n = std::max<int>(1, (int)u.second.def.size()); for (size_t z = 0; z < u.second.def.size() && z < 4; z++) q.base.f[z] = u.second.def[z]; q.cur = q.base; m->built = false; return &q; } return nullptr; };
  auto prop = [&](Layer* l, int e, const std::string& k) -> Prop* { if (!l) return nullptr; if (e >= 0) { if (e >= (int)l->effects.size()) return nullptr; if (k == "visible") return &l->effects[(size_t)e]->visible; for (int p = 0; p < (int)l->effects[(size_t)e]->passes.size(); p++) if (Prop* q = constant(l, e, p, k, false)) return q; return nullptr; } auto it = l->props.find(k); return it == l->props.end() ? nullptr : &it->second; };
  if ((op == "pget" || op == "pset") && I(1) == 0) { auto it = s.general.find(T(3)); if (it == s.general.end()) return U; if (op == "pget") return fromValue(c, it->second.cur); Value v; if (n > 4 && toValue(c, a[4], it->second.cur, v)) it->second.base = it->second.cur = v; return U; }
  if (op == "get" || op == "pget") { Prop* p = prop(L(1), I(2), T(3)); return p ? fromValue(c, p->cur) : U; }
  if (op == "set" || op == "pset") { Layer* l = L(1); std::string k = T(3); Prop* p = prop(l, I(2), k); if (!p && l && startsWith(k, "instance.")) { p = &l->props[k]; p->base = p->cur = k.find("control") != std::string::npos || k == "instance.colorn" ? Value::vec(0, 0, 0) : Value::num(1); } if (!p) return U; Value v; if (n > 4 && toValue(c, a[4], p->cur, v)) { p->base = p->cur = v; } return U; }
  if (op == "getc") { Prop* p = constant(L(1), I(2), I(3), T(4), false); return p ? fromValue(c, p->cur) : U; }
  if (op == "setc") { Prop* p = constant(L(1), I(2), I(3), T(4), true); Value v; if (p && n > 5 && toValue(c, a[5], p->cur, v)) p->base = p->cur = v; return U; }
  if (op == "getg") { auto it = s.general.find(T(1)); return it == s.general.end() ? U : fromValue(c, it->second.cur); }
  if (op == "setg") { auto it = s.general.find(T(1)); Value v; if (it != s.general.end() && n > 2 && toValue(c, a[2], it->second.cur, v)) it->second.base = it->second.cur = v; return U; }
  if (op == "log") { int lv = I(1); std::string m = T(2); if (lv <= 1) WARN("%s", m.c_str()); else if (lv == 2) INFO("%s", m.c_str()); else DBG("script says: %s", m.c_str()); return U; }
  if (op == "name") { Layer* l = L(1); return mk(c, l ? l->name : std::string("scene")); }
  if (op == "setname") { if (Layer* l = L(1)) l->name = T(2); return U; }
  if (op == "find") { Layer* l = s.find(T(1)); return mk(c, l ? l->id : 0); }
  if (op == "has") return JSValueMakeBoolean(c, L(1));
  if (op == "layerat") { int i = I(1); return mk(c, i >= 0 && i < (int)s.layers.size() ? s.layers[(size_t)i]->id : 0); }
  if (op == "layers") { std::vector<int> v; for (auto& l : s.layers) v.push_back(l->id); return arrI(c, v); }
  if (op == "size") { Layer* l = L(1); float f[2] = {0, 0}; if (l) { f[0] = l->size.x; f[1] = l->size.y; } return arr(c, f, 2); }
  if (op == "setsize") { Layer* l = L(1); Value v, like; like.n = 2; if (l && n > 2 && toValue(c, a[2], like, v)) { l->size = {v.f[0], v.f[1]}; l->sized = true; } return U; }
  if (op == "effect") { Layer* l = L(1); if (!l) return mk(c, -1); int i = I(2); if (i >= 0) return mk(c, i < (int)l->effects.size() ? i : -1); std::string k = T(3); for (size_t q = 0; q < l->effects.size(); q++) if (l->effects[q]->name == k) return mk(c, (double)q); return mk(c, -1); }
  if (op == "effects") { Layer* l = L(1); return mk(c, l ? (double)l->effects.size() : 0); }
  if (op == "ename") { Layer* l = L(1); int i = I(2); return mk(c, l && i >= 0 && i < (int)l->effects.size() ? l->effects[(size_t)i]->name : std::string()); }
  if (op == "ecount") { Layer* l = L(1); int i = I(2), q = 0; if (l && i >= 0 && i < (int)l->effects.size()) for (auto& p : l->effects[(size_t)i]->passes) q += !p.kind; return mk(c, q); }
  if (op == "parent") { Layer* l = L(1); return mk(c, l && s.byId.count(l->parent) ? l->parent : 0); }
  if (op == "children") { std::vector<int> v; int id = I(1); for (auto& l : s.layers) if (l->parent == id) v.push_back(l->id); return arrI(c, v); }
  if (op == "setparent") { if (Layer* l = L(1)) l->parent = I(2); return U; }
  if (op == "sort") { int id = I(1), to = I(2); auto& v = s.layers; for (size_t i = 0; i < v.size(); i++) if (v[i]->id == id) { auto p = std::move(v[i]); v.erase(v.begin() + (long)i); to = std::clamp(to, 0, (int)v.size()); v.insert(v.begin() + to, std::move(p)); break; } return U; }
  if (op == "create") { Json j = Json::parse(T(1)); if (j.t != Json::Obj) return mk(c, 0); if (j.has("id")) for (auto& o : j.o) if (o.first == "id") o.second = Json::of(s.nextId++); Layer* l = s.addLayer(j); s.updateTransforms(); s.initDynamic(*l); return mk(c, l->id); }
  if (op == "destroy") { s.removeLayer(I(1)); return U; }
  if (op == "config") { Layer* l = L(1); return mk(c, l ? l->raw.dump() : std::string("{}")); }
  if (op == "camera") { float f[10] = {s.camEye.x, s.camEye.y, s.camEye.z, s.camCenter.x, s.camCenter.y, s.camCenter.z, s.camUp.x, s.camUp.y, s.camUp.z, s.general["zoom"].cur.f[0]}; return arr(c, f, 10); }
  if (op == "setcamera") { Value like = Value::vec(0, 0, 0), v; vec3* t[3] = {&s.camEye, &s.camCenter, &s.camUp}; for (size_t i = 0; i < 3; i++) if (n > i + 1 && toValue(c, a[i + 1], like, v)) *t[i] = v.v3(); if (n > 4 && JSValueGetType(c, a[4]) == 3) s.general["zoom"].base = s.general["zoom"].cur = Value::num((float)F(4)); return U; }
  if (op == "audio") { int r = I(1); std::vector<float> v; const float *l = r == 16 ? s.audio.l16 : r == 32 ? s.audio.l32 : s.audio.l64, *q = r == 16 ? s.audio.r16 : r == 32 ? s.audio.r32 : s.audio.r64; v.assign(l, l + r); v.insert(v.end(), q, q + r); return arr(c, v.data(), v.size()); }
  if (op == "workshop") return mk(c, s.workshopId);
  if (op == "load") { std::string t; readFile(self->storagePath, t); return mk(c, t); }
  if (op == "save") { std::error_code ec; std::filesystem::create_directories(std::filesystem::path(self->storagePath).parent_path(), ec); std::string tmp = self->storagePath + ".new"; { std::ofstream f(tmp); f << T(1); } std::filesystem::rename(tmp, self->storagePath, ec); return U; }
  if (op == "anim") {
    Layer* l = L(1); int e = I(2); std::string k = T(3), cmd = T(4); double v = F(5);
    if (e == -2) { if (!l) return U; int cnt = l->tex0 ? (int)l->tex0->frames.size() : 0; double tot = l->tex0 ? l->tex0->frameTotal : 0; if (cmd == "count") return mk(c, cnt); if (cmd == "duration") return mk(c, tot); if (cmd == "rate") return mk(c, l->texRate); if (cmd == "setrate") l->texRate = (float)v; if (cmd == "fps") return mk(c, tot > 0 ? cnt / tot : 0); if (cmd == "name") return mk(c, std::string());
      int cur = !cnt ? 0 : l->texFrame >= 0 ? l->texFrame : l->tex0->frameAt((s.time - l->animStart) * l->texRate); if (cmd == "frame") return mk(c, cur); if (cmd == "playing") return JSValueMakeBoolean(c, l->texPlaying); if (cmd == "pause") { l->texFrame = cur; l->texPlaying = false; } if (cmd == "stop") { l->texFrame = 0; l->texPlaying = false; } if (cmd == "setframe") { l->texFrame = std::max(0, (int)v); if (l->texPlaying) { l->animStart = s.time - (cnt ? tot * l->texFrame / cnt : 0) / std::max(1e-3f, l->texRate); l->texFrame = -1; } } if (cmd == "play" || cmd == "join") { if (l->texFrame >= 0) l->animStart = s.time - (cnt ? tot * l->texFrame / cnt : 0) / std::max(1e-3f, l->texRate); l->texFrame = -1; l->texPlaying = true; } return U; }
    Anim* an = nullptr; if (l) { if (startsWith(k, "c") && k.find(':') != std::string::npos) { Prop* p = constant(l, e, atoi(k.c_str() + 1), k.substr(k.find(':') + 1), false); if (p) an = p->anim.get(); } else { Prop* p = prop(l, e, k); if (p) an = p->anim.get(); if (!an) for (Prop* q : s.allProps(*l)) if (q->anim && (k.empty() || q->anim->name == k)) { an = q->anim.get(); break; } } } else for (auto& g : s.general) if (g.second.anim && g.second.anim->name == k) an = g.second.anim.get();
    if (!an) return cmd == "name" ? mk(c, std::string()) : mk(c, 0); if (cmd == "play") an->playing = true; else if (cmd == "pause") an->playing = false; else if (cmd == "stop") { an->playing = false; an->t = 0; } else if (cmd == "playing") return JSValueMakeBoolean(c, an->playing && !(an->mode == 2 && an->t * an->fps >= an->length)); else if (cmd == "frame") return mk(c, an->t * an->fps); else if (cmd == "setframe") an->t = v / an->fps; else if (cmd == "rate") return mk(c, an->rate); else if (cmd == "setrate") an->rate = (float)v; else if (cmd == "count") return mk(c, an->length); else if (cmd == "duration") return mk(c, an->length / an->fps); else if (cmd == "fps") return mk(c, an->fps); else if (cmd == "name") return mk(c, an->name); return U;
  }
  if (op == "video") { Layer* l = L(1); VideoSource* v = l && l->tex0 ? l->tex0->video.get() : nullptr; std::string cmd = T(2); if (!v) return mk(c, 0); if (cmd == "play") v->paused = false; else if (cmd == "pause" || cmd == "stop") v->paused = true; else if (cmd == "playing") return JSValueMakeBoolean(c, !v->paused); else if (cmd == "duration") return mk(c, v->duration); else if (cmd == "rate") return mk(c, v->rate); else if (cmd == "setrate") v->rate = F(3); return mk(c, 0); }
  if (op == "blayers") { Layer* l = L(1); return mk(c, l ? (double)l->animLayers.size() : 0); }
  if (op == "blayer") { Layer* l = L(1); int i = I(2); if (!l) return mk(c, -1); if (i >= 0) return mk(c, i < (int)l->animLayers.size() ? i : -1); std::string k = T(3); for (size_t q = 0; q < l->animLayers.size(); q++) if (l->animLayers[q].name == k) return mk(c, (double)q); return mk(c, -1); }
  if (op == "bsingle") { Layer* l = L(1); if (!l || !l->model) return mk(c, -1); std::string k = T(2); for (auto& x : l->model->anims) if (x.name == k || std::to_string(x.id) == k) { AnimLayer al; al.animation = x.id; al.name = k; al.blend.base = al.blend.cur = Value::num((float)F(3)); al.rate.base = al.rate.cur = Value::num((float)F(4)); al.visible.base = al.visible.cur = Value::num(1); l->animLayers.push_back(std::move(al)); return mk(c, (double)l->animLayers.size() - 1); } return mk(c, -1); }
  if (op == "bone") { Layer* l = L(1); size_t i = (size_t)I(2); if (!l || i >= l->animLayers.size()) return U; auto& al = l->animLayers[i]; const BoneAnim* an = nullptr; if (l->model) for (auto& x : l->model->anims) if (x.id == al.animation) an = &x; double fps = an ? an->fps : 30, cnt = an ? an->frames : 0, v = F(4); std::string cmd = T(3); auto st = [&](Prop& p) { p.base = p.cur = Value::num((float)v); };
    if (cmd == "play") al.playing = true; else if (cmd == "pause") al.playing = false; else if (cmd == "stop") { al.playing = false; al.t = 0; } else if (cmd == "playing") return JSValueMakeBoolean(c, al.playing && !(an && an->mode == "single" && al.t * fps >= cnt)); else if (cmd == "frame") return mk(c, al.t * fps); else if (cmd == "setframe") al.t = v / fps; else if (cmd == "rate") return mk(c, al.rate.cur.f[0]); else if (cmd == "setrate") st(al.rate); else if (cmd == "blend") return mk(c, al.blend.cur.f[0]); else if (cmd == "setblend") st(al.blend); else if (cmd == "visible") return mk(c, al.visible.cur.f[0]); else if (cmd == "setvisible") st(al.visible); else if (cmd == "name") return mk(c, al.name); else if (cmd == "count") return mk(c, cnt); else if (cmd == "duration") return mk(c, cnt / fps); else if (cmd == "fps") return mk(c, fps); return U; }
  if (op == "bones") { Layer* l = L(1); return mk(c, l && l->model ? (double)l->model->bones.size() : 0); }
  if (op == "boneindex") { Layer* l = L(1); std::string k = T(2); if (l && l->model) for (size_t i = 0; i < l->model->bones.size(); i++) if (l->model->bones[i].name == k) return mk(c, (double)i); return mk(c, -1); }
  if (op == "bonemat") { Layer* l = L(1); int i = I(2); mat4 m; if (l && i >= 0 && i < (int)l->boneWorld.size()) m = l->world * l->boneWorld[(size_t)i]; return arr(c, m.m, 16); }
  if (op == "world") { Layer* l = L(1); mat4 m; if (l) m = l->world; return arr(c, m.m, 16); }
  if (op == "play") { Layer* l = L(1); std::string k = T(2); if (!l) return U; if (l->sound) { if (k == "play") l->sound->play(); else if (k == "pause") l->sound->pause(); else if (k == "stop") l->sound->stop(); else return JSValueMakeBoolean(c, l->sound->playing()); } else if (l->particles) { if (k == "play") l->particles->emitting = true; else if (k != "playing") { l->particles->emitting = false; if (k == "stop") l->particles->root.ps.clear(); } else return JSValueMakeBoolean(c, l->particles->emitting); } return U; }
  if (op == "emit") { Layer* l = L(1); if (l && l->particles) l->particles->burst(I(2)); return U; }
  return U;
}

static Val callv(Ctx c, Val f, std::initializer_list<Val> a, const char* what) { if (!f) return nullptr; std::vector<Val> v(a); Val ex = nullptr; Val r = JSObjectCallAsFunction(c, f, nullptr, v.size(), v.data(), &ex); if (ex) { WARN("%s: %s", what, toStr(c, ex).c_str()); return nullptr; } return r; }
static Val fnOf(Ctx c, const char* n) { Val f = JSObjectGetProperty(c, JSContextGetGlobalObject(c), Str(n).s, nullptr); if (f && JSValueGetType(c, f) == 5) { JSValueProtect(c, f); return f; } return nullptr; }

ScriptHost::ScriptHost(Scene& sc) : s(sc) {
  if (s.vfs.text("scripts/jsclasses/baseclasses.js").empty() || !loadJsc()) return; self = this; ctx_ = JSGlobalContextCreate(nullptr); const char* xd = getenv("XDG_DATA_HOME"); const char* wd = getenv("WALLER_DATA"); storagePath = wd ? std::string(wd) + "/storage/" + s.workshopId + ".json" : std::string(xd && *xd ? xd : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share") + "/waller/storage/" + s.workshopId + ".json";
  Str nm("__native"); JSObjectSetProperty(ctx_, JSContextGetGlobalObject(ctx_), nm.s, JSObjectMakeFunctionWithCallback(ctx_, nm.s, (void*)native), 0, nullptr);
  std::string base = s.vfs.text("scripts/jsclasses/baseclasses.js"); eval(base + "\n;Object.assign(this,{" "Vec2,Vec3});if(typeof Vec4!=='undefined')this.Vec4=Vec4;if(typeof Mat3!=='undefined')this.Mat3=Mat3;if(typeof Mat4!=='undefined')this.Mat4=Mat4;");
  // Library modules become plain objects.
  std::string m = "this.__modules={};"; for (auto n : {"WEMath", "WEColor", "WEVector", "QuickEffects"}) { std::string t = s.vfs.text("scripts/jsmodules/" + lower(n) + ".js"); if (t.empty()) continue; m += std::string("(function(M){const src=") + Json::quote(t) + ";const names=[];const code=src.replace(/^\\s*import\\s+\\*\\s+as\\s+(\\w+)\\s+from\\s*['\"](\\w+)['\"];?/gm,(m,a,b)=>`const ${a}=__modules[${JSON.stringify(b)}];`).replace(/export\\s+(function|const|let|var|class)\\s+(\\w+)/g,(m,k,n)=>{names.push(n);return k+' '+n;});__modules[M]=new Function(code+';return {'+names.join(',')+'};')();})(" + Json::quote(n) + ");"; }
  static const char* prelude =
#include "prelude.js.inc"
      ;
  eval(m); eval(prelude);
}
ScriptHost::~ScriptHost() { if (ctx_) JSGlobalContextRelease(ctx_); if (self == this) self = nullptr; }
std::string ScriptHost::eval(const std::string& js) { if (!ctx_) return ""; Str t(js); Val ex = nullptr; Val r = JSEvaluateScript(ctx_, t.s, nullptr, nullptr, 1, &ex); if (ex) { WARN("script: %s", toStr(ctx_, ex).c_str()); return ""; } return r ? toStr(ctx_, r) : ""; }
static std::string userJson(Scene& s) { std::string j = "{"; for (auto& u : s.user) { if (!u.second["value"]) continue; if (j.size() > 1) j += ","; j += Json::quote(u.first) + ":{\"type\":" + Json::quote(u.second["type"].str()) + ",\"value\":" + u.second["value"].dump() + "}"; } return j + "}"; }
int ScriptHost::create(Layer* l, Effect* e, const std::string& prop, Prop* p) {
  if (!ctx_) return -1; int ei = -1; if (e) for (size_t i = 0; i < l->effects.size(); i++) if (l->effects[i].get() == e) ei = (int)i;
  static bool ready = false; (void)ready; if (inst_.empty()) callv(ctx_, fnOf(ctx_, "__setUser"), {mk(ctx_, userJson(s))}, "settings");
  Json sp; sp.t = Json::Obj; for (auto& q : p->scriptJson["scriptproperties"].o) { const Json* v = &q.second; Json t; if (v->t == Json::Obj) { std::string un = (*v)["user"].t == Json::Obj ? (*v)["user"]["name"].str() : (*v)["user"].str(); t = (*v)["value"]; if (auto it = s.user.find(un); !un.empty() && it != s.user.end() && it->second["value"]) { if ((*v)["user"].has("condition")) t = Json::ofBool(it->second["value"].str() == (*v)["user"]["condition"].str()); else t = it->second["value"]; } v = &t; } sp.set(q.first, *v); }
  Val r = callv(ctx_, fnOf(ctx_, "__create"), {mk(ctx_, l ? l->id : 0), mk(ctx_, ei), mk(ctx_, prop), mk(ctx_, p->scriptJson["script"].str()), mk(ctx_, sp.dump())}, "script"); if (!r) return -1; int id = (int)JSValueToNumber(ctx_, r, nullptr);
  if ((int)inst_.size() <= id) inst_.resize((size_t)id + 1); inst_[(size_t)id].layer = l ? l->id : 0; if (started) callv(ctx_, fnOf(ctx_, "__init"), {}, "init"); return id;
}
void ScriptHost::start() { if (!ctx_) return; tick_ = fnOf(ctx_, "__frame"); event_ = fnOf(ctx_, "__update"); started = true; callv(ctx_, fnOf(ctx_, "__init"), {}, "init"); }
void ScriptHost::frame(float dt) {
  if (!ctx_ || !tick_) return; self = this; vec3 w = s.cursorWorld(); std::vector<int> hits; if (s.mouseInside) for (auto& l : s.layers) if (l->worldVisible && s.hit(*l, w)) hits.push_back(l->id);
  callv(ctx_, tick_, {mk(ctx_, dt), mk(ctx_, s.sw), mk(ctx_, s.sh), mk(ctx_, s.outW), mk(ctx_, s.outH), mk(ctx_, w.x), mk(ctx_, w.y), mk(ctx_, s.mouse.x * s.outW), mk(ctx_, s.mouse.y * s.outH), JSValueMakeBoolean(ctx_, s.mouseDown), arrI(ctx_, hits)}, "frame");
}
bool ScriptHost::update(int id, Value& v) { if (!ctx_ || !event_ || id >= (int)inst_.size()) return false; Val r = callv(ctx_, event_, {mk(ctx_, id), fromValue(ctx_, v)}, "update"); Value o; if (!r || !toValue(ctx_, r, v, o)) return false; v = o; return true; }
void ScriptHost::userChanged() { if (ctx_ && started) callv(ctx_, fnOf(ctx_, "__userChanged"), {mk(ctx_, userJson(s))}, "settings"); }
void ScriptHost::media(const MediaState& m, bool p, bool pb, bool th, bool tl) {
  if (!ctx_) return; auto v = [&](vec3 a) { char b[96]; snprintf(b, sizeof b, "[%g,%g,%g]", a.x, a.y, a.z); return std::string(b); };
  std::string j = "{\"enabled\":" + std::string(m.enabled ? "true" : "false") + ",\"state\":" + std::to_string(m.state) + ",\"title\":" + Json::quote(m.title) + ",\"artist\":" + Json::quote(m.artist) + ",\"album\":" + Json::quote(m.album) + ",\"albumArtist\":" + Json::quote(m.albumArtist) + ",\"genres\":" + Json::quote(m.genres) + ",\"position\":" + std::to_string(m.position) + ",\"duration\":" + std::to_string(m.duration) + ",\"thumb\":" + (m.hasThumb ? "true" : "false") + ",\"c\":[" + v(m.col[0]) + "," + v(m.col[1]) + "," + v(m.col[2]) + "," + v(m.col[3]) + "," + v(m.col[4]) + "]}";
  callv(ctx_, fnOf(ctx_, "__sendMedia"), {mk(ctx_, j), mk(ctx_, p + pb * 2 + th * 4 + tl * 8)}, "media");
}
