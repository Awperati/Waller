#include "shader.h"
#include <shaderc/shaderc.h>
#include <filesystem>
#include <unistd.h>
#include <fstream>
#include <regex>
#include <set>
#include "util.h"
std::string cacheDir();
static const char* kCacheVersion = "waller-1";

static const char* kPrelude = R"(
#define HLSL 1
#define SHADERVERSION 60
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define ivec3 int3
#define ivec4 int4
#define uvec2 uint2
#define uvec3 uint3
#define uvec4 uint4
#define bvec2 bool2
#define bvec3 bool3
#define bvec4 bool4
#define mat2 float2x2
#define mat3 float3x3
#define mat4 float4x4
#define mat3x3 float3x3
#define mat4x4 float4x4
#define mat4x3 float4x3
#define mat3x4 float3x4
#define mix lerp
#define fract frac
#define inversesqrt rsqrt
#define dFdx ddx
#define dFdy ddy
#define lowp
#define mediump
#define highp
#define CAST2(x) ((float2)(x))
#define CAST3(x) ((float3)(x))
#define CAST4(x) ((float4)(x))
#define CAST2X2(x) ((float2x2)(x))
#define CAST3X3(x) ((float3x3)(x))
#define CAST4X4(x) ((float4x4)(x))
#define CASTI(x) ((int)(x))
#define CASTU(x) ((uint)(x))
#define CASTF(x) ((float)(x))
#define texSample2D(s, uv) s.Sample(s##SamplerState, (uv).xy)
#define texture2D(s, uv) s.Sample(s##SamplerState, (uv).xy)
#define texture(s, uv) s.Sample(s##SamplerState, (uv).xy)
#define texSample2DLod(s, uv, l) s.SampleLevel(s##SamplerState, (uv).xy, l)
#define texture2DLod(s, uv, l) s.SampleLevel(s##SamplerState, (uv).xy, l)
#define textureLod(s, uv, l) s.SampleLevel(s##SamplerState, (uv).xy, l)
#define texSample2DBias(s, uv, l) s.SampleBias(s##SamplerState, (uv).xy, l)
#define texSample2DGrad(s, uv, dx, dy) s.SampleGrad(s##SamplerState, (uv).xy, dx, dy)
#define texSample2DCompare(s, uv, d) s.SampleCmpLevelZero(s##SamplerState, (uv).xy, d)
#define texLoad2D(s, p, l) s.Load(int3((p).xy, l))
#define texSample2DBackBuffer(s, uv) s.Sample(s##SamplerState, (uv).xy)
#define MAKE_SAMPLER2D_ARGUMENT(name) name, name##SamplerState
#define DECLARE_SAMPLER2D_PARAMETER(name) Texture2D name, SamplerState name##SamplerState
#define SAMPLER2D_PARAMETER(name) name, name##SamplerState
)";
// Functions GLSL has and HLSL lacks (or spells differently).
static const char* kHelpers = R"(
float mod(float a, float b) { return a - b * floor(a / b); }
float2 mod(float2 a, float2 b) { return a - b * floor(a / b); }
float3 mod(float3 a, float3 b) { return a - b * floor(a / b); }
float4 mod(float4 a, float4 b) { return a - b * floor(a / b); }
float2 mod(float2 a, float b) { return a - b * floor(a / b); }
float3 mod(float3 a, float b) { return a - b * floor(a / b); }
float4 mod(float4 a, float b) { return a - b * floor(a / b); }
float atan(float y, float x) { return atan2(y, x); }
float2 atan(float2 y, float2 x) { return atan2(y, x); }
static float4 gl_Position = float4(0, 0, 0, 1);
static float4 gl_FragColor = float4(0, 0, 0, 0);
static float4 gl_FragCoord = float4(0, 0, 0, 0);
static uint gl_VertexID = 0;
static uint gl_InstanceID = 0;
)";

// Lighting is not in the shipped shader files: the original program generates it.
// This version follows the uniform layout the older shipped shaders declare.
static const char* kLighting = R"(
#ifndef LIGHTS_POINT
#define LIGHTS_POINT 0
#endif
#ifndef LIGHTS_SPOT
#define LIGHTS_SPOT 0
#endif
#ifndef LIGHTS_TUBE
#define LIGHTS_TUBE 0
#endif
#ifndef LIGHTS_DIRECTIONAL
#define LIGHTS_DIRECTIONAL 0
#endif
#if LIGHTS_POINT
uniform vec4 g_LPoint_Color[LIGHTS_POINT];
uniform vec4 g_LPoint_Origin[LIGHTS_POINT];
#endif
#if LIGHTS_SPOT
uniform vec4 g_LSpot_Color[LIGHTS_SPOT];
uniform vec4 g_LSpot_Origin[LIGHTS_SPOT];
uniform vec4 g_LSpot_Direction[LIGHTS_SPOT];
uniform vec4 g_LSpot_Extra[LIGHTS_SPOT];
#endif
#if LIGHTS_TUBE
uniform vec4 g_LTube_Color[LIGHTS_TUBE];
uniform vec4 g_LTube_OriginA[LIGHTS_TUBE];
uniform vec4 g_LTube_OriginB[LIGHTS_TUBE];
#endif
#if LIGHTS_DIRECTIONAL
uniform vec4 g_LDirectional_Color[LIGHTS_DIRECTIONAL];
uniform vec4 g_LDirectional_Direction[LIGHTS_DIRECTIONAL];
#endif
vec3 PerformLighting_V1(vec3 worldPos, vec3 albedo, vec3 normal, vec3 viewVector, vec3 specularTint, vec3 f0, float roughness, float metallic)
{
	vec3 light = vec3(0.0, 0.0, 0.0);
#if LIGHTS_POINT
	for (int lp = 0; lp < LIGHTS_POINT; ++lp)
		light += ComputePBRLightShadow(normal, g_LPoint_Origin[lp].xyz - worldPos, viewVector, albedo, g_LPoint_Color[lp].rgb, g_LPoint_Color[lp].w, g_LPoint_Origin[lp].w, specularTint, f0, roughness, metallic, 1.0);
#endif
#if LIGHTS_SPOT
	for (int ls = 0; ls < LIGHTS_SPOT; ++ls)
	{
		vec3 spotDelta = g_LSpot_Origin[ls].xyz - worldPos;
		float cone = smoothstep(g_LSpot_Direction[ls].w, g_LSpot_Extra[ls].x, -dot(normalize(spotDelta), g_LSpot_Direction[ls].xyz));
		light += ComputePBRLightShadow(normal, spotDelta, viewVector, albedo, g_LSpot_Color[ls].rgb * cone, g_LSpot_Color[ls].w, g_LSpot_Origin[ls].w, specularTint, f0, roughness, metallic, 1.0);
	}
#endif
#if LIGHTS_TUBE
	for (int lt = 0; lt < LIGHTS_TUBE; ++lt)
		light += ComputePBRLightShadow(normal, PointSegmentDelta(worldPos, g_LTube_OriginA[lt].xyz, g_LTube_OriginB[lt].xyz), viewVector, albedo, g_LTube_Color[lt].rgb, g_LTube_Color[lt].w, g_LTube_OriginA[lt].w, specularTint, f0, roughness, metallic, 1.0);
#endif
#if LIGHTS_DIRECTIONAL
	for (int ld = 0; ld < LIGHTS_DIRECTIONAL; ++ld)
		light += ComputePBRLightShadowInfinite(normal, g_LDirectional_Direction[ld].xyz, viewVector, albedo, g_LDirectional_Color[ld].rgb, specularTint, f0, roughness, metallic, 1.0);
#endif
	return light;
}
vec3 PerformLighting_V1(vec3 worldPos, vec3 shadowWorldPos, float shadowBias, vec3 albedo, vec3 normal, vec3 viewVector, vec3 specularTint, vec3 f0, float roughness, float metallic)
{
	return PerformLighting_V1(worldPos, albedo, normal, viewVector, specularTint, f0, roughness, metallic);
}
)";

Program::~Program() { if (id) glDeleteProgram(id); if (ubo[0]) glDeleteBuffers(2, ubo); }
ShaderCompiler::ShaderCompiler(Vfs& v) : vfs_(v), compiler_(shaderc_compiler_initialize()) {}
ShaderCompiler::~ShaderCompiler() { shaderc_compiler_release((shaderc_compiler_t)compiler_); }

std::string ShaderCompiler::expand(const std::string& src, int depth) {
  std::string out; size_t p = 0;
  while (p <= src.size()) {
    size_t e = src.find('\n', p); if (e == std::string::npos) e = src.size();
    std::string line = src.substr(p, e - p); p = e + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    size_t h = line.find_first_not_of(" \t");
    if (h != std::string::npos && line[h] == '#') {
      std::string body = trim(line.substr(h + 1));
      if (startsWith(body, "include") && depth < 16) {
        size_t a = body.find_first_of("\"<"), b = a == std::string::npos ? a : body.find_first_of("\">", a + 1);
        if (b != std::string::npos) {
          std::string f = body.substr(a + 1, b - a - 1), s;
          if (vfs_.read("shaders/" + f, s)) {
            std::string g = "WALLER_INC_"; for (char c : f) g += isalnum((unsigned char)c) ? c : '_';
            out += "#ifndef " + g + "\n#define " + g + "\n" + expand(s, depth + 1) + "\n#endif";
          } else WARN("shader include %s was not found", f.c_str());
          out += '\n'; continue;
        }
      }
      if (startsWith(body, "require")) { if (body.find("LightingV1") != std::string::npos) out += kLighting; out += '\n'; continue; }
    }
    out += line; out += '\n';
  }
  return out;
}
std::string ShaderCompiler::source(const std::string& name, bool frag) {
  std::string s; if (!vfs_.read("shaders/" + name + (frag ? ".frag" : ".vert"), s)) return "";
  return expand(s, 0);
}

const ShaderCompiler::Meta& ShaderCompiler::meta(const std::string& name) {
  auto it = meta_.find(name); if (it != meta_.end()) return it->second;
  Meta m; std::string v = source(name, false), f = source(name, true);
  m.ok = !v.empty() && !f.empty();
  for (const std::string* s : {&v, &f}) {
    size_t p = 0;
    while (p < s->size()) {
      size_t e = s->find('\n', p); if (e == std::string::npos) e = s->size();
      std::string line = s->substr(p, e - p); p = e + 1;
      size_t c = line.find("// [COMBO] ");
      if (c != std::string::npos) { Json j = Json::parse(line.substr(c + 11)); if (j.has("combo")) m.defaults[j["combo"].str()] = (int)j["default"].num(0); continue; }
      std::string t = trim(line); if (!startsWith(t, "uniform")) continue;
      size_t semi = t.find(';'); if (semi == std::string::npos) continue;
      size_t cm = t.find("//", semi); Json j; if (cm != std::string::npos) { size_t br = t.find('{', cm); if (br != std::string::npos) j = Json::parse(t.substr(br)); }
      std::string decl = trim(t.substr(0, semi)); if (size_t b = decl.find('['); b != std::string::npos) decl = trim(decl.substr(0, b));
      std::string id = decl.substr(decl.find_last_of(" \t") + 1);
      if (decl.find("sampler") != std::string::npos) {
        if (startsWith(id, "g_Texture")) {
          int n = id.size() > 9 && isdigit((unsigned char)id[9]) ? atoi(id.c_str() + 9) : -1;
          if (n >= 0 && n < 16) { auto& si = m.samplers[n]; si.present = true; if (j) { si.def = j["default"].str(); si.combo = j["combo"].str(); si.material = j["material"].str(); si.meta = j; } }
        }
      } else if (j && j.has("material")) {
        UniformInfo& u = m.uniforms[id]; u.name = id; u.material = j["material"].str();
        const Json& d = j["default"]; if (d) { u.hasDef = true; float fl[16]; int n = parseFloats(d.str(), fl, 16); u.def.assign(fl, fl + n); }
      }
    }
  }
  return meta_[name] = m;
}

// ---- text rewriting -------------------------------------------------------
struct Decl { std::string type, name; int array = 0; };
static int evalSize(const std::string& s) {  // sizes are products or sums of literals after macros expand
  int total = 0, cur = 1; char op = '+'; size_t i = 0; bool any = false; int term = 0;
  while (i < s.size()) {
    if (isdigit((unsigned char)s[i])) { size_t q; int v = std::stoi(s.substr(i), &q); i += q; any = true;
      if (op == '*') term *= v; else if (op == '/') term = v ? term / v : 0; else { total += term; term = op == '-' ? -v : v; } }
    else { if (strchr("+-*/", s[i])) op = s[i]; i++; }
  }
  (void)cur; return any ? total + term : 1;
}
static bool isIdent(char c) { return isalnum((unsigned char)c) || c == '_'; }

// Splits "uniform vec4 a, b[3]" into declarations.
static std::vector<Decl> parseDecl(std::string s) {
  std::vector<Decl> r; std::vector<std::string> tok;
  if (size_t eq = s.find_first_of("=;"); eq != std::string::npos) s = s.substr(0, eq);
  static const std::set<std::string> skip = {"flat", "smooth", "centroid", "noperspective", "const", "in", "out", "nointerpolation", "uniform", "varying", "attribute"};
  s = trim(s); size_t p = 0; std::string type;
  while (p < s.size()) { size_t e = p; while (e < s.size() && isIdent(s[e])) e++; std::string w = s.substr(p, e - p); if (w.empty()) { p++; continue; } p = e; if (!skip.count(w)) { type = w; break; } }
  std::string rest = s.substr(p); size_t i = 0;
  while (i < rest.size()) {
    int depth = 0; size_t e = i; for (; e < rest.size(); e++) { if (rest[e] == '[') depth++; else if (rest[e] == ']') depth--; else if (rest[e] == ',' && !depth) break; }
    std::string d = trim(rest.substr(i, e - i)); i = e + 1; Decl x; x.type = type;
    if (size_t b = d.find('['); b != std::string::npos) { x.array = evalSize(d.substr(b + 1, d.rfind(']') - b - 1)); d = trim(d.substr(0, b)); }
    x.name = d; if (!d.empty()) r.push_back(x);
  }
  return r;
}

struct Stage { std::string body; std::vector<Decl> uniforms, attrs, varys, samplers; std::set<std::string> compare; bool fragCoord = false; };

// Pulls interface declarations out of preprocessed text and makes globals private.
static void splitStage(const std::string& in, Stage& st) {
  std::string out; int depth = 0, paren = 0; size_t i = 0; std::string stmt; std::set<std::string> seen;
  auto flush = [&](bool brace) {
    size_t a = stmt.find_first_not_of(" \t\r\n"); if (a == std::string::npos) { out += stmt; stmt.clear(); return; }
    std::string lead = stmt.substr(0, a), t = stmt.substr(a); size_t e = 0; while (e < t.size() && isIdent(t[e])) e++; std::string w = t.substr(0, e);
    if (!brace && (w == "uniform" || w == "varying" || w == "attribute")) {
      for (auto& d : parseDecl(t)) {
        if (!seen.insert(d.name).second) continue;
        if (startsWith(d.type, "sampler")) { if (d.type == "sampler2DComparison") st.compare.insert(d.name); st.samplers.push_back(d); }
        else (w == "uniform" ? st.uniforms : w == "varying" ? st.varys : st.attrs).push_back(d);
      }
      out += lead; stmt.clear(); return;
    }
    if (w == "precision" || (!brace && (w == "in" || w == "out"))) { stmt.clear(); return; }
    if (!brace && t.find('(') == std::string::npos ? true : (!brace && t.find('=') != std::string::npos && t.find('=') < t.find('('))) {
      if (w != "static" && w != "struct" && w != "typedef" && w != "cbuffer" && !w.empty() && t != ";" && !brace) { out += lead + "static " + t; stmt.clear(); return; }
    }
    out += stmt; stmt.clear();
  };
  bool lineStart = true;
  while (i < in.size()) {
    char c = in[i];
    if (lineStart) { size_t h = in.find_first_not_of(" \t", i); if (h != std::string::npos && in[h] == '#') { size_t e = in.find('\n', i); if (e == std::string::npos) e = in.size(); i = e; continue; } }
    lineStart = c == '\n';
    if (depth) { out += c; if (c == '{') depth++; else if (c == '}') depth--; i++; continue; }
    if (c == '(') paren++; if (c == ')') paren--;
    if (c == '{' && !paren) {
      // An initializer list belongs to its statement; anything else opens a body.
      size_t eq = stmt.find('='); bool init = eq != std::string::npos && stmt.find("==") == std::string::npos;
      if (init) { int d = 0; do { char k = in[i++]; stmt += k; if (k == '{') d++; else if (k == '}') d--; } while (d && i < in.size()); continue; }
      flush(true); out += c; depth = 1; i++; continue;
    }
    stmt += c; i++;
    if (c == ';' && !paren) flush(false);
  }
  out += stmt; st.body = out;
}
static int vecRows(const std::string& t) {  // interface slots a type fills
  if (t == "float2x2") return 2; if (t == "float3x3" || t == "float3x4") return 3; if (t == "float4x4" || t == "float4x3") return 4; return 0;
}
static int comps(const std::string& t) { char c = t.empty() ? 0 : t.back(); return c >= '2' && c <= '4' ? c - '0' : 1; }
static int attrLocation(const std::string& n) {
  static const std::map<std::string, int> m = {{"a_Position", 0}, {"a_PositionVec4", 0}, {"a_TexCoord", 1}, {"a_TexCoordVec4", 1}, {"a_Normal", 2}, {"a_Tangent4", 3}, {"a_Color", 4}, {"a_Color4u", 4},
    {"a_BlendIndices", 5}, {"a_BlendWeights", 6}, {"a_TexCoordVec4C1", 7}, {"a_TexCoordC1", 7}, {"a_TexCoordVec4C2", 8}, {"a_TexCoordC2", 8}, {"a_TexCoordVec3C2", 8}, {"a_TexCoordVec4C3", 9}, {"a_TexCoordC3", 9},
    {"a_PositionC1", 10}, {"a_Center", 11}, {"a_TexCoordC4", 12}, {"a_PuppetShadowData", 13}};
  auto it = m.find(n); return it == m.end() ? 14 : it->second;
}

static std::string assemble(Stage& s, const std::vector<Decl>& io, bool frag) {
  std::string o = "cbuffer Globals : register(b" + std::string(frag ? "1" : "0") + ")\n{\n";
  if (s.uniforms.empty()) o += "float4 waller_unused;\n";
  for (auto& u : s.uniforms) o += u.type + " " + u.name + (u.array ? "[" + std::to_string(u.array) + "]" : "") + ";\n";
  o += "};\n"; int extra = 10;
  for (auto& t : s.samplers) {
    int n = startsWith(t.name, "g_Texture") && t.name.size() > 9 && isdigit((unsigned char)t.name[9]) ? atoi(t.name.c_str() + 9) : extra++;
    std::string r = std::to_string(n); bool cmp = s.compare.count(t.name);
    o += "Texture2D " + t.name + " : register(t" + r + ");\n" + (cmp ? "SamplerComparisonState " : "SamplerState ") + t.name + "SamplerState : register(s" + r + ");\n";
  }
  o += kHelpers;
  for (auto& a : s.attrs) o += "static " + a.type + " " + a.name + ";\n";
  for (auto& v : io) o += "static " + v.type + " " + v.name + (v.array ? "[" + std::to_string(v.array) + "]" : "") + ";\n";
  o += std::regex_replace(s.body, std::regex("\\bmain\\b"), "waller_main");
  std::string st, cp; int loc = 0;
  for (auto& v : io) {
    int rows = vecRows(v.type), n = v.array ? v.array : 1; std::string bt = rows ? (v.type.back() == '2' ? "float2" : v.type.back() == '3' ? "float3" : "float4") : v.type;
    for (int i = 0; i < n; i++) for (int k = 0; k < (rows ? rows : 1); k++) {
      std::string f = "w_" + std::to_string(loc), src = v.name + (v.array ? "[" + std::to_string(i) + "]" : "") + (rows ? "[" + std::to_string(k) + "]" : "");
      st += "[[vk::location(" + std::to_string(loc) + ")]] " + bt + " " + f + " : TEXCOORD" + std::to_string(loc) + ";\n";
      cp += frag ? src + " = i." + f + ";\n" : "o." + f + " = " + src + ";\n"; loc++;
    }
  }
  if (frag) {
    o += "\nstruct WallerIn {\n" + st + "float4 pos : SV_Position;\n};\n[[vk::location(0)]] float4 main(WallerIn i) : SV_Target0 {\n" + cp + "gl_FragCoord = i.pos;\nwaller_main();\nreturn gl_FragColor;\n}\n";
  } else {
    std::string ai, ac;
    for (auto& a : s.attrs) { ai += "[[vk::location(" + std::to_string(attrLocation(a.name)) + ")]] " + a.type + " " + a.name + " : ATTR" + std::to_string(attrLocation(a.name)) + ";\n"; ac += a.name + " = i." + a.name + ";\n"; }
    o += "\nstruct WallerIn {\n" + ai + "uint waller_vid : SV_VertexID;\n};\nstruct WallerOut {\n" + st + "float4 pos : SV_Position;\n};\nWallerOut main(WallerIn i) {\n" + ac + "gl_VertexID = i.waller_vid;\nwaller_main();\nWallerOut o;\n" + cp + "o.pos = gl_Position;\nreturn o;\n}\n";
  }
  return o;
}

static shaderc_compile_options_t options() {
  shaderc_compile_options_t o = shaderc_compile_options_initialize();
  shaderc_compile_options_set_source_language(o, shaderc_source_language_hlsl);
  shaderc_compile_options_set_target_env(o, shaderc_target_env_opengl, shaderc_env_version_opengl_4_5);
  shaderc_compile_options_set_suppress_warnings(o);
  shaderc_compile_options_set_generate_debug_info(o);
  shaderc_compile_options_set_hlsl_offsets(o, true);
  return o;
}
bool ShaderCompiler::preprocess(const std::string& src, bool frag, const std::string& name, std::string& out, std::string& err) {
  auto o = options();
  auto r = shaderc_compile_into_preprocessed_text((shaderc_compiler_t)compiler_, src.data(), src.size(), frag ? shaderc_fragment_shader : shaderc_vertex_shader, name.c_str(), "main", o);
  bool ok = shaderc_result_get_compilation_status(r) == shaderc_compilation_status_success;
  if (ok) out.assign(shaderc_result_get_bytes(r), shaderc_result_get_length(r)); else err = shaderc_result_get_error_message(r);
  shaderc_result_release(r); shaderc_compile_options_release(o); return ok;
}

// ---- SPIR-V rewriting -----------------------------------------------------
// OpenGL wants each texture joined with its sampler; the Direct3D front end keeps
// them apart. This joins them, and reads the uniform layout along the way.
struct Reflect { std::vector<UniformInfo> uniforms; int size = 0; uint32_t samplers = 0; };
static std::string spvStr(const uint32_t* w, size_t n) { return std::string((const char*)w, strnlen((const char*)w, n * 4)); }
static bool joinSamplers(std::vector<uint32_t>& code, int uboBinding, Reflect& rf) {
  if (code.size() < 5) return false;
  struct Ty { int op; std::vector<uint32_t> w; };
  std::map<uint32_t, Ty> types; std::map<uint32_t, std::string> names; std::map<std::pair<uint32_t, uint32_t>, std::string> mnames;
  std::map<std::pair<uint32_t, uint32_t>, int> moff, mstride; std::map<uint32_t, int> astride; std::map<uint32_t, uint32_t> consts, binding;
  std::map<uint32_t, uint32_t> imgVar, sampVar, bufVar;  // var -> image type / struct type
  auto each = [&](const std::vector<uint32_t>& c, auto fn) { for (size_t i = 5; i < c.size();) { uint32_t n = c[i] >> 16, op = c[i] & 0xffff; if (!n || i + n > c.size()) return; fn(op, &c[i], n); i += n; } };
  each(code, [&](uint32_t op, const uint32_t* w, uint32_t n) {
    if (op == 5) names[w[1]] = spvStr(w + 2, n - 2);
    else if (op == 6) mnames[{w[1], w[2]}] = spvStr(w + 3, n - 3);
    else if (op == 71) { if (w[2] == 33) binding[w[1]] = w[3]; if (w[2] == 6) astride[w[1]] = (int)w[3]; }
    else if (op == 72) { if (w[3] == 35) moff[{w[1], w[2]}] = (int)w[4]; if (w[3] == 7) mstride[{w[1], w[2]}] = (int)w[4]; }
    else if (op >= 19 && op <= 33) types[w[1]] = {(int)op, std::vector<uint32_t>(w + 2, w + n)};
    else if (op == 43) consts[w[2]] = w[3];
    else if (op == 59) {
      auto& p = types[w[1]]; if (p.op != 32) return; uint32_t to = p.w[1]; int k = types[to].op;
      if (k == 25) imgVar[w[2]] = to; else if (k == 26) sampVar[w[2]] = to; else if (k == 30 && w[3] == 2) bufVar[w[2]] = to;
    }
  });
  for (auto& [var, st] : bufVar) {
    auto& t = types[st];
    for (size_t i = 0; i < t.w.size(); i++) {
      UniformInfo u; u.name = mnames[{st, (uint32_t)i}]; u.offset = moff[{st, (uint32_t)i}]; u.matStride = mstride[{st, (uint32_t)i}];
      uint32_t ty = t.w[i]; if (types[ty].op == 28) { u.array = (int)consts[types[ty].w[1]]; u.stride = astride[ty]; ty = types[ty].w[0]; }
      auto* x = &types[ty];
      if (x->op == 24) { u.cols = (int)x->w[1]; x = &types[x->w[0]]; }   // Direct3D rows
      if (x->op == 23) { u.rows = (int)x->w[1]; x = &types[x->w[0]]; }
      u.integer = x->op == 21 || x->op == 20;
      int sz = u.cols > 1 ? u.rows * 16 : u.rows * 4; if (u.array) sz = u.stride * u.array;
      rf.size = std::max(rf.size, u.offset + sz); if (u.name != "waller_unused") rf.uniforms.push_back(u);
    }
  }
  rf.size = (rf.size + 31) & ~15;
  uint32_t bound = code[3]; std::map<uint32_t, uint32_t> joined, joinedPtr;  // image type -> new ids
  std::set<uint32_t> dropped, sampLoads; std::map<uint32_t, uint32_t> imgLoad;
  std::map<uint32_t, uint32_t> oldJoined;
  for (auto& [id, t] : types) if (t.op == 27) oldJoined[t.w[0]] = id;
  std::vector<uint32_t> o(code.begin(), code.begin() + 5); bool bad = false;
  auto emit = [&](std::initializer_list<uint32_t> w) { uint32_t op = *w.begin(); o.push_back((uint32_t)w.size() << 16 | op); o.insert(o.end(), w.begin() + 1, w.end()); };
  auto copy = [&](const uint32_t* w, uint32_t n) { o.insert(o.end(), w, w + n); };
  each(code, [&](uint32_t op, const uint32_t* w, uint32_t n) {
    switch (op) {
      case 3: case 4: case 7: case 8: case 317: case 330: return;  // source text and line notes
      case 5: if (sampVar.count(w[1])) return; break;
      case 71:
        if (sampVar.count(w[1])) return;
        if (imgVar.count(w[1]) && w[2] == 33) { rf.samplers |= 1u << w[3]; }
        if (bufVar.count(w[1]) && w[2] == 33) { emit({71, w[1], 33, (uint32_t)uboBinding}); return; }
        break;
      case 25: {
        copy(w, n); uint32_t id = oldJoined.count(w[1]) ? oldJoined[w[1]] : bound++; uint32_t ptr = bound++;
        joined[w[1]] = id; joinedPtr[w[1]] = ptr; emit({27, id, w[1]}); emit({32, ptr, 0, id}); return;
      }
      case 27: return;
      case 59:
        if (sampVar.count(w[2])) return;
        if (auto it = imgVar.find(w[2]); it != imgVar.end()) { emit({59, joinedPtr[it->second], w[2], 0}); return; }
        break;
      case 61:
        if (sampVar.count(w[3])) { sampLoads.insert(w[2]); return; }
        if (auto it = imgVar.find(w[3]); it != imgVar.end()) { uint32_t s = bound++; emit({61, joined[it->second], s, w[3]}); emit({100, w[1], w[2], s}); imgLoad[w[2]] = s; return; }
        break;
      case 86:
        if (auto it = imgLoad.find(w[3]); it != imgLoad.end()) { emit({83, w[1], w[2], it->second}); return; }
        bad = true; break;
      case 57: for (uint32_t k = 4; k < n; k++) if (imgVar.count(w[k]) || sampVar.count(w[k])) bad = true; break;
    }
    copy(w, n);
  });
  o[3] = bound; code.swap(o); return !bad;
}

bool ShaderCompiler::toSpirv(const std::string& src, bool frag, const std::string& name, std::vector<uint32_t>& out, std::string& err) {
  for (int attempt = 0; attempt < 2; attempt++) {
    auto o = options(); shaderc_compile_options_set_optimization_level(o, attempt ? shaderc_optimization_level_performance : shaderc_optimization_level_zero);
    auto r = shaderc_compile_into_spv((shaderc_compiler_t)compiler_, src.data(), src.size(), frag ? shaderc_fragment_shader : shaderc_vertex_shader, name.c_str(), "main", o);
    bool ok = shaderc_result_get_compilation_status(r) == shaderc_compilation_status_success;
    if (ok) out.assign((const uint32_t*)shaderc_result_get_bytes(r), (const uint32_t*)(shaderc_result_get_bytes(r) + shaderc_result_get_length(r)));
    else err = shaderc_result_get_error_message(r);
    shaderc_result_release(r); shaderc_compile_options_release(o);
    if (!ok) return false;
    // Textures handed to functions need the optimiser to inline those calls first.
    std::vector<uint32_t> probe = out; Reflect rf; if (joinSamplers(probe, 0, rf)) return true;
  }
  err = "passes a texture in a way OpenGL cannot follow"; return false;
}

ProgramPtr ShaderCompiler::get(const std::string& name, Combos combos, const std::vector<std::string>& textures) {
  const Meta& m = meta(name);
  for (auto& d : m.defaults) combos.emplace(d.first, d.second);
  for (int i = 0; i < 16; i++) if (!m.samplers[i].combo.empty() && i < (int)textures.size() && !textures[i].empty()) combos[m.samplers[i].combo] = 1;
  std::string key = name; for (auto& c : combos) key += "|" + c.first + "=" + std::to_string(c.second);
  if (auto it = programs_.find(key); it != programs_.end()) return it->second;
  ProgramPtr& slot = programs_[key];
  if (!m.ok) { WARN("shader %s was not found", name.c_str()); failures++; return slot; }
  std::string head = kPrelude; for (auto& c : combos) head += "#define " + c.first + " " + std::to_string(c.second) + "\n";
  std::string raw[2] = {head + source(name, false), head + source(name, true)};

  std::vector<uint32_t> spv[2]; std::string cacheFile = cacheDir() + "/shaders/" + std::to_string(hash64(kCacheVersion + raw[0] + "\x01" + raw[1] + kHelpers)) + ".spv";
  std::string blob; bool hit = readFile(cacheFile, blob) && blob.size() > 8;
  if (hit) { uint32_t n; memcpy(&n, blob.data(), 4); size_t rest = blob.size() - 4; if ((size_t)n * 4 > rest) hit = false; else { spv[0].resize(n); memcpy(spv[0].data(), &blob[4], n * 4); spv[1].resize((rest - n * 4) / 4); memcpy(spv[1].data(), &blob[4 + n * 4], spv[1].size() * 4); } }
  if (!hit) {
    std::string err, text; Stage st[2];
    for (int i = 0; i < 2; i++) {
      if (!preprocess(raw[i], i, name, text, err)) { ERR("shader %s (%s): %s", name.c_str(), i ? "fragment" : "vertex", err.c_str()); failures++; return slot; }
      splitStage(text, st[i]);
    }
    // Both stages must agree on every shared value, so use the wider type of the two.
    std::vector<Decl> io = st[0].varys;
    for (auto& f : st[1].varys) { bool found = false; for (auto& v : io) if (v.name == f.name) { found = true; if (!vecRows(v.type) && comps(f.type) > comps(v.type)) v.type = f.type; v.array = std::max(v.array, f.array); } if (!found) io.push_back(f); }
    for (int i = 0; i < 2; i++) {
      std::string src = assemble(st[i], io, i);
      if (getenv("WALLER_DUMP_SHADERS")) { std::string n = name; for (char& c : n) if (c == '/') c = '_'; std::ofstream(std::string(getenv("WALLER_DUMP_SHADERS")) + "/" + n + (i ? ".frag" : ".vert") + ".hlsl") << src; }
      if (!toSpirv(src, i, name, spv[i], err)) { ERR("shader %s (%s): %s", name.c_str(), i ? "fragment" : "vertex", err.substr(0, 900).c_str()); failures++; return slot; }
    }
    std::error_code ec; std::filesystem::create_directories(cacheDir() + "/shaders", ec);
    std::string tmp = cacheFile + ".tmp" + std::to_string(getpid()); { std::ofstream f(tmp, std::ios::binary); uint32_t n = (uint32_t)spv[0].size(); f.write((char*)&n, 4); f.write((char*)spv[0].data(), n * 4); f.write((char*)spv[1].data(), (std::streamsize)spv[1].size() * 4); }
    std::filesystem::rename(tmp, cacheFile, ec); compiled++;
  } else cached++;

  auto p = std::make_shared<Program>(); p->id = glCreateProgram();
  for (int i = 0; i < 2; i++) {
    Reflect rf; joinSamplers(spv[i], i, rf); p->uniforms[i] = rf.uniforms; p->uboSize[i] = rf.size; p->samplerMask |= rf.samplers;
    for (auto& u : p->uniforms[i]) if (auto it = m.uniforms.find(u.name); it != m.uniforms.end()) { u.material = it->second.material; u.def = it->second.def; u.hasDef = it->second.hasDef; }
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
    glShaderBinary(1, &s, GL_SHADER_BINARY_FORMAT_SPIR_V, spv[i].data(), (GLsizei)(spv[i].size() * 4)); glSpecializeShader(s, "main", 0, nullptr, nullptr);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, nullptr, log); ERR("driver rejected %s: %s", name.c_str(), log); failures++; glDeleteShader(s); std::filesystem::remove(cacheFile); return slot; }
    glAttachShader(p->id, s); glDeleteShader(s);
  }
  glLinkProgram(p->id); GLint ok; glGetProgramiv(p->id, GL_LINK_STATUS, &ok);
  if (!ok) { char log[2048]; glGetProgramInfoLog(p->id, sizeof log, nullptr, log); ERR("driver could not link %s: %s", name.c_str(), log); failures++; std::filesystem::remove(cacheFile); return slot; }
  glCreateBuffers(2, p->ubo); for (int i = 0; i < 2; i++) { p->shadow[i].assign((size_t)std::max(16, p->uboSize[i]), 0); glNamedBufferData(p->ubo[i], (GLsizeiptr)p->shadow[i].size(), nullptr, GL_DYNAMIC_DRAW); }
  for (int i = 0; i < 16; i++) p->samplers[i] = m.samplers[i];
  return slot = p;
}
