// Small tolerant JSON reader. Wallpaper Engine files may hold comments, a BOM
// and trailing commas, so strict parsers reject some real wallpapers.
#pragma once
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

struct Json {
  enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<Json> a;
  std::vector<std::pair<std::string, Json>> o;

  static const Json& null() { static const Json j; return j; }
  explicit operator bool() const { return t != Null; }
  const Json& operator[](const char* k) const {
    if (t == Obj) for (auto& p : o) if (p.first == k) return p.second;
    return null();
  }
  const Json& operator[](const std::string& k) const { return (*this)[k.c_str()]; }
  const Json& operator[](size_t i) const { return t == Arr && i < a.size() ? a[i] : null(); }
  const Json& operator[](int i) const { return (*this)[(size_t)i]; }
  bool has(const char* k) const { return (bool)(*this)[k]; }
  size_t size() const { return t == Arr ? a.size() : t == Obj ? o.size() : 0; }
  double num(double d = 0) const {
    if (t == Num) return n;
    if (t == Bool) return b;
    if (t == Str) { char* e; double v = strtod(s.c_str(), &e); return e != s.c_str() ? v : d; }
    return d;
  }
  bool truth(bool d = false) const {
    if (t == Bool) return b;
    if (t == Num) return n != 0;
    if (t == Str) return !(s.empty() || s == "0" || s == "false");
    return d;
  }
  std::string str(const std::string& d = "") const {
    if (t == Str) return s;
    if (t == Bool) return b ? "1" : "0";
    if (t == Num) { char buf[40]; snprintf(buf, sizeof buf, "%.9g", n); return buf; }
    return d;
  }
  Json& set(const std::string& k, Json v) {
    t = Obj;
    for (auto& p : o) if (p.first == k) { p.second = std::move(v); return p.second; }
    o.emplace_back(k, std::move(v));
    return o.back().second;
  }
  static Json of(double v) { Json j; j.t = Num; j.n = v; return j; }
  static Json of(const std::string& v) { Json j; j.t = Str; j.s = v; return j; }
  static Json ofBool(bool v) { Json j; j.t = Bool; j.b = v; return j; }

  std::string dump() const {
    switch (t) {
      case Null: return "null";
      case Bool: return b ? "true" : "false";
      case Num: return str();
      case Str: return quote(s);
      case Arr: { std::string r = "["; for (size_t i = 0; i < a.size(); i++) r += (i ? "," : "") + a[i].dump(); return r + "]"; }
      case Obj: { std::string r = "{"; for (size_t i = 0; i < o.size(); i++) r += (i ? "," : "") + quote(o[i].first) + ":" + o[i].second.dump(); return r + "}"; }
    }
    return "null";
  }
  static std::string quote(const std::string& s) {
    std::string r = "\"";
    for (unsigned char c : s) {
      if (c == '"' || c == '\\') { r += '\\'; r += c; }
      else if (c == '\n') r += "\\n";
      else if (c < 32) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); r += b; }
      else r += c;
    }
    return r + "\"";
  }

  static Json parse(const std::string& src, bool* ok = nullptr) {
    P p{src.data(), src.data() + src.size()};
    if (src.size() >= 3 && !memcmp(src.data(), "\xEF\xBB\xBF", 3)) p.c += 3;
    Json j = p.value(0);
    if (ok) *ok = !p.bad;
    return j;
  }

 private:
  struct P {
    const char *c, *e;
    bool bad = false;
    void ws() {
      while (c < e) {
        if (*c == ' ' || *c == '\n' || *c == '\t' || *c == '\r') c++;
        else if (*c == '/' && c + 1 < e && c[1] == '/') { while (c < e && *c != '\n') c++; }
        else if (*c == '/' && c + 1 < e && c[1] == '*') { c += 2; while (c + 1 < e && !(c[0] == '*' && c[1] == '/')) c++; c = c + 2 > e ? e : c + 2; }
        else break;
      }
    }
    static void utf8(std::string& r, unsigned u) {
      if (u < 0x80) r += (char)u;
      else if (u < 0x800) { r += (char)(0xC0 | u >> 6); r += (char)(0x80 | (u & 63)); }
      else if (u < 0x10000) { r += (char)(0xE0 | u >> 12); r += (char)(0x80 | (u >> 6 & 63)); r += (char)(0x80 | (u & 63)); }
      else { r += (char)(0xF0 | u >> 18); r += (char)(0x80 | (u >> 12 & 63)); r += (char)(0x80 | (u >> 6 & 63)); r += (char)(0x80 | (u & 63)); }
    }
    unsigned hex4() { unsigned v = 0; for (int i = 0; i < 4 && c < e; i++, c++) { char h = *c; v = v * 16 + (h <= '9' ? h - '0' : (h | 32) - 'a' + 10); } return v; }
    std::string string() {
      std::string r; c++;
      while (c < e && *c != '"') {
        if (*c == '\\' && c + 1 < e) {
          c++; char k = *c++;
          switch (k) {
            case 'n': r += '\n'; break; case 't': r += '\t'; break; case 'r': r += '\r'; break;
            case 'b': r += '\b'; break; case 'f': r += '\f'; break;
            case 'u': { unsigned u = hex4(); if (u >= 0xD800 && u < 0xDC00 && c + 1 < e && c[0] == '\\' && c[1] == 'u') { c += 2; unsigned l = hex4(); u = 0x10000 + ((u - 0xD800) << 10) + (l - 0xDC00); } utf8(r, u); break; }
            default: r += k;
          }
        } else r += *c++;
      }
      if (c < e) c++; else bad = true;
      return r;
    }
    Json value(int depth) {
      Json j; ws();
      if (c >= e || depth > 200) { bad = true; return j; }
      if (*c == '{') {
        j.t = Obj; c++;
        for (;;) {
          ws(); if (c >= e) { bad = true; break; }
          if (*c == '}') { c++; break; }
          if (*c == ',') { c++; continue; }
          if (*c != '"') { bad = true; break; }
          std::string k = string(); ws();
          if (c < e && *c == ':') c++; else { bad = true; break; }
          j.o.emplace_back(std::move(k), value(depth + 1));
          if (bad) break;
        }
      } else if (*c == '[') {
        j.t = Arr; c++;
        for (;;) {
          ws(); if (c >= e) { bad = true; break; }
          if (*c == ']') { c++; break; }
          if (*c == ',') { c++; continue; }
          j.a.push_back(value(depth + 1));
          if (bad) break;
        }
      } else if (*c == '"') { j.t = Str; j.s = string(); }
      else if (e - c >= 4 && !memcmp(c, "true", 4)) { j.t = Bool; j.b = true; c += 4; }
      else if (e - c >= 5 && !memcmp(c, "false", 5)) { j.t = Bool; c += 5; }
      else if (e - c >= 4 && !memcmp(c, "null", 4)) c += 4;
      else { char* q; j.n = strtod(c, &q); if (q == c) { bad = true; return j; } j.t = Num; c = q; }
      return j;
    }
  };
};
