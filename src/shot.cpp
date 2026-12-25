// Draws a wallpaper without any window and saves a picture. Used for checking.
#include <png.h>
#include <algorithm>
#include <unistd.h>
#include "egl.h"
#include "scene.h"
#include "script.h"
#include "sound.h"
int main(int c, char** v) {
  std::string dir, out = "shot.png", assets = getenv("WALLER_ASSETS") ? getenv("WALLER_ASSETS") : ""; int w = 1280, h = 720; double at = 3; bool real = false, fakeAudio = false, circle = false, bench = false; float mx = 0.5f, my = 0.5f; std::vector<std::pair<std::string, std::string>> props; std::string solo, js; bool list = false;
  for (int i = 1; i < c; i++) { std::string a = v[i]; auto n = [&] { return i + 1 < c ? v[++i] : (char*)""; }; if (a == "-o") out = n(); else if (a == "-s") sscanf(n(), "%dx%d", &w, &h); else if (a == "-t") at = atof(n()); else if (a == "-a") assets = n(); else if (a == "-v") g_logLevel = 3; else if (a == "--audio") fakeAudio = true; else if (a == "--real") real = true; else if (a == "--bench") bench = true; else if (a == "-m") sscanf(n(), "%f,%f", &mx, &my); else if (a == "-p") { std::string p = n(); auto e = p.find('='); props.push_back({p.substr(0, e), p.substr(e + 1)}); } else if (a == "--solo") solo = n(); else if (a == "--circle") circle = true; else if (a == "--list") list = true; else if (a == "--js") js = n(); else dir = a; }
  EglCtx e; if (!eglInitOffscreen(e)) return 1; SoundPlayer::enabled = false;
  { Scene s; s.outW = w; s.outH = h; for (auto& p : props) s.setUser(p.first, Json::of(p.second)); double t0 = nowSec(); if (!s.load(dir, assets)) return 1; s.applyUser(true); s.outW = 0;
    if (!solo.empty()) for (auto& l : s.layers) if (l->name != solo && std::to_string(l->id) != solo) { Layer* t = s.find(solo); bool anc = false; for (Layer* q = t; q; q = q->par) anc |= q == l.get(); if (!anc) l->kind = Kind::Group; }
    Fbo f; f.create(w, h, GL_RGBA8); s.setMouse(mx, my, false); double load = nowSec() - t0, t1 = 0, worst = 0; int n = std::max(1, (int)(at * 30)); std::string r;
    for (int i = 0; i < n; i++) { if (fakeAudio) for (int k = 0; k < 64; k++) { float x = (0.5f + 0.5f * sinf(i * 0.3f + k * 0.4f)) * (1 - k / 90.f); s.audio.l64[k] = s.audio.r64[k] = x; s.audio.l32[k / 2] = s.audio.r32[k / 2] = x; s.audio.l16[k / 4] = s.audio.r16[k / 4] = x; } if (real) usleep(33000); if (circle) s.setMouse(0.5f + 0.26f * cosf(i * 0.1f), 0.5f + 0.28f * sinf(i * 0.1f), false); double a = nowSec(); s.step(1 / 30.0); if (bench || i == n - 1 || i < 2) { s.render(w, h, f.fbo, false); if (bench) glFinish(); } double d = nowSec() - a; if (i > 5) { t1 += d; worst = std::max(worst, d); } GLenum er; while ((er = glGetError())) { static int k = 0; if (k++ < 5) WARN("GL error 0x%x at frame %d", er, i); } }
    if (list) for (auto& l : s.layers) { vec3 p = l->world.pos(); printf("%d kind=%d vis=%d par=%d pos=%.0f,%.0f size=%.0fx%.0f alpha=%.2f fx=%zu blend=%d '%s'\n", l->id, (int)l->kind, l->worldVisible, l->parent, p.x, p.y, l->size.x, l->size.y, l->alpha->cur.f[0], l->effects.size(), l->blendMode, l->name.c_str()); }
    if (!js.empty()) printf("%s\n", s.scripts->eval(js).c_str());
    printf("load %.2fs, frame %.2f ms (worst %.2f), shaders built %d cached %d failed %d\n", load, n > 6 ? t1 / (n - 6) * 1000 : 0, worst * 1000, s.shaders.compiled, s.shaders.cached, s.shaders.failures);
    std::vector<uint8_t> px((size_t)w * h * 4); glGetTextureImage(f.tex, 0, GL_RGBA, GL_UNSIGNED_BYTE, (GLsizei)px.size(), px.data()); for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    png_image im{}; im.version = PNG_IMAGE_VERSION; im.width = (unsigned)w; im.height = (unsigned)h; im.format = PNG_FORMAT_RGBA; png_image_write_to_file(&im, out.c_str(), 0, px.data(), w * 4, nullptr); }
  return 0;
}
