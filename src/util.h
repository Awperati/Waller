#pragma once
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

void logf(int level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
extern int g_logLevel;
#define ERR(...) logf(0, __VA_ARGS__)
#define WARN(...) logf(1, __VA_ARGS__)
#define INFO(...) logf(2, __VA_ARGS__)
#define DBG(...) logf(3, __VA_ARGS__)

double nowSec();
constexpr float PI = 3.14159265358979f;

struct vec2 { float x = 0, y = 0; };
struct vec3 {
  float x = 0, y = 0, z = 0;
  vec3 operator+(vec3 b) const { return {x + b.x, y + b.y, z + b.z}; }
  vec3 operator-(vec3 b) const { return {x - b.x, y - b.y, z - b.z}; }
  vec3 operator*(float f) const { return {x * f, y * f, z * f}; }
  vec3 operator*(vec3 b) const { return {x * b.x, y * b.y, z * b.z}; }
  vec3& operator+=(vec3 b) { x += b.x; y += b.y; z += b.z; return *this; }
  float operator[](int i) const { return (&x)[i]; }
  float& operator[](int i) { return (&x)[i]; }
};
struct vec4 { float x = 0, y = 0, z = 0, w = 0; float& operator[](int i) { return (&x)[i]; } float operator[](int i) const { return (&x)[i]; } };
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline vec3 cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(vec3 a) { return sqrtf(dot(a, a)); }
inline vec3 normalize(vec3 a) { float l = length(a); return l > 1e-12f ? a * (1 / l) : vec3{}; }
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline vec3 lerp3(vec3 a, vec3 b, float t) { return a + (b - a) * t; }

// Column-major storage, column vectors: p' = M * p.
struct mat4 {
  float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  static mat4 translate(vec3 v) { mat4 r; r.m[12] = v.x; r.m[13] = v.y; r.m[14] = v.z; return r; }
  static mat4 scale(vec3 v) { mat4 r; r.m[0] = v.x; r.m[5] = v.y; r.m[10] = v.z; return r; }
  static mat4 rotX(float a) { mat4 r; float c = cosf(a), s = sinf(a); r.m[5] = c; r.m[6] = s; r.m[9] = -s; r.m[10] = c; return r; }
  static mat4 rotY(float a) { mat4 r; float c = cosf(a), s = sinf(a); r.m[0] = c; r.m[2] = -s; r.m[8] = s; r.m[10] = c; return r; }
  static mat4 rotZ(float a) { mat4 r; float c = cosf(a), s = sinf(a); r.m[0] = c; r.m[1] = s; r.m[4] = -s; r.m[5] = c; return r; }
  static mat4 euler(vec3 a) { return rotZ(a.z) * rotY(a.y) * rotX(a.x); }
  // Direct3D depth range 0..1
  static mat4 ortho(float l, float r, float b, float t, float n, float f) {
    mat4 o; o.m[0] = 2 / (r - l); o.m[5] = 2 / (t - b); o.m[10] = -1 / (f - n);
    o.m[12] = -(r + l) / (r - l); o.m[13] = -(t + b) / (t - b); o.m[14] = -n / (f - n); return o;
  }
  static mat4 perspective(float fovy, float aspect, float n, float f) {
    mat4 p; float t = 1 / tanf(fovy / 2);
    p.m[0] = t / aspect; p.m[5] = t; p.m[10] = f / (n - f); p.m[11] = -1; p.m[14] = n * f / (n - f); p.m[15] = 0; return p;
  }
  static mat4 lookAt(vec3 eye, vec3 at, vec3 up) {
    vec3 f = normalize(at - eye), s = normalize(cross(f, up)), u = cross(s, f);
    mat4 r; r.m[0] = s.x; r.m[4] = s.y; r.m[8] = s.z; r.m[1] = u.x; r.m[5] = u.y; r.m[9] = u.z;
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[12] = -dot(s, eye); r.m[13] = -dot(u, eye); r.m[14] = dot(f, eye); return r;
  }
  mat4 operator*(const mat4& b) const {
    mat4 r;
    for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) {
      float s = 0; for (int k = 0; k < 4; k++) s += m[k * 4 + i] * b.m[c * 4 + k];
      r.m[c * 4 + i] = s;
    }
    return r;
  }
  vec4 mul(vec4 v) const {
    vec4 r; for (int i = 0; i < 4; i++) r[i] = m[i] * v.x + m[4 + i] * v.y + m[8 + i] * v.z + m[12 + i] * v.w; return r;
  }
  vec3 point(vec3 v) const { vec4 r = mul({v.x, v.y, v.z, 1}); return {r.x, r.y, r.z}; }
  vec3 dir(vec3 v) const { vec4 r = mul({v.x, v.y, v.z, 0}); return {r.x, r.y, r.z}; }
  vec3 pos() const { return {m[12], m[13], m[14]}; }
  mat4 inverse() const;
};

std::string lower(std::string s);
std::string trim(const std::string& s);
bool startsWith(const std::string& s, const char* p);
bool endsWith(const std::string& s, const char* p);
int parseFloats(const std::string& s, float* out, int max);  // returns count found
uint64_t hash64(const std::string& s);
bool readFile(const std::string& path, std::string& out);
