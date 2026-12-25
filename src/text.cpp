// Text layers: shapes, wraps and paints text with system font fallback.
#include <algorithm>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb-ft.h>
#include "scene.h"

static FT_Library ftlib() { static FT_Library l = nullptr; if (!l) FT_Init_FreeType(&l); return l; }
struct Face { FT_Face f = nullptr; std::string data; hb_font_t* hb = nullptr; };
static std::map<std::string, std::unique_ptr<Face>> faces;
static Face* openFace(const std::string& key, const std::string& path, std::string data) {
  auto& e = faces[key]; if (e) return e->f ? e.get() : nullptr; e = std::make_unique<Face>(); e->data = std::move(data); if (e->data.empty() && !readFile(path, e->data)) return nullptr;
  if (FT_New_Memory_Face(ftlib(), (const FT_Byte*)e->data.data(), (FT_Long)e->data.size(), 0, &e->f)) { e->f = nullptr; return nullptr; } e->hb = hb_ft_font_create_referenced(e->f); return e.get();
}
static std::string fcFind(const std::string& family, uint32_t cp) {
  FcPattern* p = FcPatternCreate(); if (!family.empty()) FcPatternAddString(p, FC_FAMILY, (const FcChar8*)family.c_str()); if (cp) { FcCharSet* cs = FcCharSetCreate(); FcCharSetAddChar(cs, cp); FcPatternAddCharSet(p, FC_CHARSET, cs); FcCharSetDestroy(cs); }
  FcPatternAddBool(p, FC_SCALABLE, FcTrue); FcConfigSubstitute(nullptr, p, FcMatchPattern); FcDefaultSubstitute(p); FcResult r; FcPattern* m = FcFontMatch(nullptr, p, &r); std::string out; FcChar8* f; if (m && FcPatternGetString(m, FC_FILE, 0, &f) == FcResultMatch) out = (const char*)f; if (m) FcPatternDestroy(m); FcPatternDestroy(p); return out;
}
static std::vector<uint32_t> decode(const std::string& s) { std::vector<uint32_t> r; for (size_t i = 0; i < s.size();) { unsigned char c = s[i]; int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; uint32_t u = n == 1 ? c : c & (0xFF >> (n + 1)); for (int k = 1; k < n && i + k < s.size(); k++) u = u << 6 | (s[i + k] & 63); i += (size_t)n; if (u != '\r') r.push_back(u); } return r; }

struct Glyph { Face* f; uint32_t id; float x, y; };
struct Line { std::vector<Glyph> g; float w = 0; };
TexturePtr Scene::renderText(Layer& l, vec2& sz) {
  auto S = [&](const char* k) -> Value& { return l.p(k).cur; }; vec3 col = l.color->cur.v3(); float px = S("pointsize").f[0] * 300 / 72; px = clampf(px, 1, 2000); std::string text = S("text").s;
  char key[512]; snprintf(key, sizeof key, "|%g|%g %g|%g %g|%g %g %g %g %g|%s%s|%g %g", px, S("spacing").f[0], S("spacing").f[1], S("padding").f[0], S("padding").f[1], S("limitwidth").f[0], S("maxwidth").f[0], S("limitrows").f[0], S("maxrows").f[0], S("limituseellipsis").f[0], S("horizontalalign").s.c_str(), S("verticalalign").s.c_str(), S("opaquebackground").f[0], S("backgroundcolor").f[0]);
  std::string k = text + key + S("font").s; if (k == l.textKey && l.textTex && (l.textTex->format || !memcmp(&l.textColor, &col, 12))) { sz = l.size; return l.textTex; }
  std::string font = S("font").s; Face* main = nullptr;
  if (startsWith(font, "systemfont_")) { std::string fam = font.substr(11); std::replace(fam.begin(), fam.end(), '_', ' '); std::string p = fcFind(fam, 0); main = openFace(p, p, ""); }
  else if (!font.empty()) { std::string d; if (vfs.read(font, d)) main = openFace(dir + ":" + font, "", d); else WARN("font %s was not found", font.c_str()); }
  if (!main) { std::string p = fcFind("sans-serif", 0); main = openFace(p, p, ""); } if (!main) return nullptr;
  auto setSize = [&](Face* f) { if (FT_IS_SCALABLE(f->f)) FT_Set_Pixel_Sizes(f->f, 0, (FT_UInt)std::max(1.f, roundf(px))); else if (f->f->num_fixed_sizes) FT_Select_Size(f->f, 0); hb_ft_font_changed(f->hb); }; setSize(main);
  auto pick = [&](uint32_t c) -> Face* { if (c < 32 || FT_Get_Char_Index(main->f, c)) return main; static std::map<uint32_t, std::string> fb; auto it = fb.find(c); if (it == fb.end()) it = fb.emplace(c, fcFind("", c)).first; Face* f = openFace(it->second, it->second, ""); if (f && FT_Get_Char_Index(f->f, c)) { setSize(f); return f; } return main; };
  float ls = S("spacing").f[0];
  auto shape = [&](const std::vector<uint32_t>& t) { Line ln; size_t i = 0; float x = 0; while (i < t.size()) { Face* f = pick(t[i]); size_t j = i + 1; while (j < t.size() && pick(t[j]) == f) j++; hb_buffer_t* b = hb_buffer_create(); hb_buffer_add_codepoints(b, t.data() + i, (int)(j - i), 0, (int)(j - i)); hb_buffer_guess_segment_properties(b); hb_shape(f->hb, b, nullptr, 0); unsigned n; auto* gi = hb_buffer_get_glyph_infos(b, &n); auto* gp = hb_buffer_get_glyph_positions(b, &n); float sc = FT_IS_SCALABLE(f->f) ? 1 : px / std::max(1, (int)f->f->size->metrics.y_ppem); for (unsigned q = 0; q < n; q++) { ln.g.push_back({f, gi[q].codepoint, x + gp[q].x_offset / 64.f * sc, gp[q].y_offset / 64.f * sc}); x += gp[q].x_advance / 64.f * sc + ls; } hb_buffer_destroy(b); i = j; } ln.w = std::max(0.f, x - (t.empty() ? 0 : ls)); return ln; };
  std::vector<Line> lines; std::vector<uint32_t> cur; float maxW = S("limitwidth").truth() ? S("maxwidth").f[0] : 0; size_t maxR = S("limitrows").truth() ? (size_t)std::max(1.f, S("maxrows").f[0]) : 0; bool cut = false;
  auto flush = [&](std::vector<uint32_t> t) {
    if (maxW <= 0) { lines.push_back(shape(t)); return; }
    while (true) { Line a = shape(t); if (a.w <= maxW || t.size() < 2) { lines.push_back(a); return; } size_t lo = 1, hi = t.size(); while (lo < hi) { size_t mid = (lo + hi + 1) / 2; if (shape({t.begin(), t.begin() + (long)mid}).w <= maxW) lo = mid; else hi = mid - 1; } size_t br = lo; for (size_t q = lo; q > 0; q--) if (t[q] == ' ' || t[q - 1] == ' ' || t[q - 1] == '-') { br = q; break; } if (maxR && lines.size() + 1 >= maxR) br = lo;
      if (maxR && lines.size() + 1 >= maxR && S("limituseellipsis").truth()) { std::vector<uint32_t> h(t.begin(), t.begin() + (long)br); do { auto e = h; e.push_back(0x2026); a = shape(e); if (h.empty() || a.w <= maxW) break; h.pop_back(); } while (true); lines.push_back(a); cut = true; return; }
      std::vector<uint32_t> h(t.begin(), t.begin() + (long)br); while (!h.empty() && h.back() == ' ') h.pop_back(); lines.push_back(shape(h)); t.erase(t.begin(), t.begin() + (long)br); while (!t.empty() && t[0] == ' ') t.erase(t.begin()); if (t.empty()) return; if (maxR && lines.size() >= maxR) { cut = true; return; } } };
  for (uint32_t c : decode(text)) if (c == '\n') { flush(cur); cur.clear(); } else cur.push_back(c); flush(cur); if (maxR && lines.size() > maxR) lines.resize(maxR); (void)cut;
  auto& mt = main->f->size->metrics; float asc = mt.ascender / 64.f, desc = -mt.descender / 64.f, lh = std::max(mt.height / 64.f, asc + desc) + S("spacing").f[1]; float w = 1; for (auto& a : lines) w = std::max(w, a.w); if (S("blockalign").truth() && maxW > 0) w = std::max(w, maxW);
  float h = asc + desc + lh * (float)(lines.size() - 1), pX = S("padding").f[0], pY = S("padding").n > 1 ? S("padding").f[1] : pX; int W = (int)clampf(ceilf(w) + 2 * pX, 1, 8192), H = (int)clampf(ceilf(h) + 2 * pY, 1, 8192);
  Image im; im.w = W; im.h = H; im.rgba.assign((size_t)W * H * 4, 0); bool colour = false; std::string ha = S("horizontalalign").s;
  bool bg = S("opaquebackground").truth(); vec3 bc = S("backgroundcolor").v3() * S("backgroundbrightness").f[0];
  for (size_t i = 0; i < lines.size(); i++) {
    float ox = pX + (ha == "left" ? 0 : ha == "right" ? w - lines[i].w : (w - lines[i].w) / 2), by = pY + asc + lh * (float)i;
    for (auto& g : lines[i].g) {
      if (FT_Load_Glyph(g.f->f, g.id, FT_LOAD_RENDER | FT_LOAD_COLOR | FT_LOAD_NO_HINTING)) continue; auto* sl = g.f->f->glyph; auto& bm = sl->bitmap; bool c = bm.pixel_mode == FT_PIXEL_MODE_BGRA; float sc = FT_IS_SCALABLE(g.f->f) ? 1 : px / std::max(1, (int)g.f->f->size->metrics.y_ppem);
      if (c && !colour) { colour = true; for (size_t q = 0; q < im.rgba.size(); q += 4) { uint8_t a = im.rgba[q]; im.rgba[q] = (uint8_t)(clampf(col.x, 0, 1) * 255); im.rgba[q + 1] = (uint8_t)(clampf(col.y, 0, 1) * 255); im.rgba[q + 2] = (uint8_t)(clampf(col.z, 0, 1) * 255); im.rgba[q + 3] = a; } }
      int gw = (int)(bm.width * sc), gh = (int)(bm.rows * sc), x0 = (int)roundf(ox + g.x + sl->bitmap_left * sc), y0 = (int)roundf(by - g.y - sl->bitmap_top * sc);
      for (int y = 0; y < gh; y++) for (int x = 0; x < gw; x++) { int X = x0 + x, Y = y0 + y; if (X < 0 || Y < 0 || X >= W || Y >= H) continue; const uint8_t* s0 = bm.buffer + (int)(y / sc) * bm.pitch; int sx = (int)(x / sc); uint8_t* d = &im.rgba[((size_t)Y * W + X) * 4]; if (c) { const uint8_t* q = s0 + sx * 4; if (!q[3]) continue; d[0] = q[2]; d[1] = q[1]; d[2] = q[0]; d[3] = q[3]; } else { uint8_t a = bm.pixel_mode == FT_PIXEL_MODE_MONO ? ((s0[sx >> 3] >> (7 - (sx & 7))) & 1 ? 255 : 0) : s0[sx]; if (colour) d[3] = std::max(d[3], a); else d[0] = d[1] = d[2] = d[3] = std::max(d[0], a); } }
    }
  }
  if (bg) { if (!colour) { colour = true; for (size_t q = 0; q < im.rgba.size(); q += 4) { float a = im.rgba[q] / 255.f; for (int z = 0; z < 3; z++) im.rgba[q + (size_t)z] = (uint8_t)(clampf(lerpf(bc[z], col[z], a), 0, 1) * 255); im.rgba[q + 3] = 255; } } }
  auto t = TextureCache::fromImage(im); t->format = colour ? 0 : 9; l.textKey = k; l.textColor = col; l.textTex = t; sz = {(float)W, (float)H}; l.size = sz; l.sized = true; return t;
}
