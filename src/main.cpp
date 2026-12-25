// waller-scene: plays one scene or video wallpaper on one screen.
// Commands arrive as one JSON object per line on standard input.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <algorithm>
#include <filesystem>
#include "output.h"
#include "script.h"
#include "sound.h"

static volatile sig_atomic_t g_stop = 0;
struct Look { float brightness = 0, contrast = 0, saturation = 0, hue = 0; bool any() const { return brightness || contrast || saturation || hue; } };
// Colour settings that apply to every wallpaper, plus how the picture fits the screen.
struct Finish {
  GLuint prog = 0, vao = 0; Fbo tmp;
  void draw(const Fbo& src, GLuint dst, int w, int h, bool flip, const Look& k, float sx, float sy, float ox, float oy) {
    if (!prog) { const char* v = "#version 460 core\nlayout(location=0) uniform vec4 r; layout(location=1) uniform int flip; out vec2 uv; void main(){ vec2 q=vec2(gl_VertexID&1,gl_VertexID>>1); uv=q; vec2 p=vec2(q.x*2.0-1.0,1.0-q.y*2.0)*r.xy+r.zw; if(flip==1) p.y=-p.y; gl_Position=vec4(p,0,1); }";
      const char* f = "#version 460 core\nlayout(binding=0) uniform sampler2D t; layout(location=2) uniform vec4 k; in vec2 uv; out vec4 o; void main(){ vec3 c=texture(t,uv).rgb; c=c*(1.0+k.x); c=(c-0.5)*(1.0+k.y)+0.5; float l=dot(c,vec3(0.2126,0.7152,0.0722)); c=mix(vec3(l),c,1.0+k.z); float a=k.w*6.2831853,s=sin(a),q=cos(a); vec3 n=vec3(0.57735); c=c*q+cross(n,c)*s+n*dot(n,c)*(1.0-q); o=vec4(clamp(c,0.0,1.0),1); }";
      prog = glCreateProgram(); for (auto s : {std::pair{GL_VERTEX_SHADER, v}, {GL_FRAGMENT_SHADER, f}}) { GLuint x = glCreateShader((GLenum)s.first); glShaderSource(x, 1, &s.second, nullptr); glCompileShader(x); glAttachShader(prog, x); glDeleteShader(x); } glLinkProgram(prog); glCreateVertexArrays(1, &vao); }
    glBindFramebuffer(GL_FRAMEBUFFER, dst); glViewport(0, 0, w, h); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glColorMask(1, 1, 1, 1); float z[4] = {0, 0, 0, 1}; glClearBufferfv(GL_COLOR, 0, z);
    glUseProgram(prog); glProgramUniform4f(prog, 0, sx, sy, ox, oy); glProgramUniform1i(prog, 1, flip); glProgramUniform4f(prog, 2, k.brightness, k.contrast, k.saturation, k.hue); glBindTextureUnit(0, src.tex); glBindVertexArray(vao); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glBindVertexArray(0);
  }
};
static void say(const std::string& s) { std::string l = s + "\n"; (void)!write(1, l.data(), l.size()); }

int main(int c, char** v) {
  std::string dir, assets, mode = "window", out, props = "{}", fit = "cover", name = "waller"; int w = 1280, h = 720, fps = 60, seconds = 0; float volume = 1; bool muted = false, reactive = true, follow = false;
  for (int i = 1; i < c; i++) { std::string a = v[i]; auto n = [&]() -> std::string { return i + 1 < c ? v[++i] : ""; }; if (a == "--assets") assets = n(); else if (a == "--mode") mode = n(); else if (a == "--output") out = n(); else if (a == "--props") props = n(); else if (a == "--fit") fit = n(); else if (a == "--name") name = n(); else if (a == "--size") sscanf(n().c_str(), "%dx%d", &w, &h); else if (a == "--fps") fps = std::clamp(atoi(n().c_str()), 1, 500); else if (a == "--volume") volume = (float)atof(n().c_str()); else if (a == "--muted") muted = true; else if (a == "--no-audio-reaction") reactive = false; else if (a == "--seconds") seconds = atoi(n().c_str()); else if (a == "--follow") follow = true; else if (a == "-v") g_logLevel = 3; else if (a[0] != '-') dir = a; else { ERR("unknown option %s", a.c_str()); return 2; } }
  struct sigaction sa{}; sa.sa_handler = [](int) { g_stop = 1; }; sigaction(SIGINT, &sa, nullptr); sigaction(SIGTERM, &sa, nullptr); signal(SIGPIPE, SIG_IGN); fcntl(0, F_SETFL, O_NONBLOCK);
  if (mode == "audio") { AudioTap tap; float l[64], r[64]; while (!g_stop) { usleep(33000); tap.read(l, r); std::string s = "["; char b[16]; for (int i = 0; i < 128; i++) { snprintf(b, sizeof b, "%s%.3f", i ? "," : "", i < 64 ? l[i] : r[i - 64]); s += b; } s += "]\n"; if (write(1, s.data(), s.size()) < 0) break; } return 0; }
  if (mode == "version") { say("0.1.0"); return 0; }
  if (mode == "outputs-x11") { say(listX11()); return 0; }
  if (mode == "outputs") { std::string l = listOutputs(); say(l == "[]" ? listX11() : l); return 0; }
  if (dir.empty()) { ERR("usage: waller-scene [options] WALLPAPER_FOLDER"); return 2; }
  auto o = mode == "stream" ? makeStream(name, w, h, fps) : mode == "x11" ? makeX11(out) : makeWayland(mode == "layer", out, w, h); if (!o) return 1;
  std::string pj; readFile(dir + "/project.json", pj); Json project = Json::parse(pj); std::string type = lower(project["type"].str("scene")), file = dir + "/" + project["file"].str();
  Look look; std::unique_ptr<Scene> scene; std::unique_ptr<VideoSource> video; std::unique_ptr<SoundPlayer> sound; Fbo vfb, frame; Finish fin; int loops = 0; std::unique_ptr<AudioTap> tap; float align = 0.5f; (void)align;
  auto setProp = [&](const std::string& k, const Json& val) { float x = (float)val.num(); if (k == "wec_brs") look.brightness = x / 100; else if (k == "wec_con") look.contrast = x / 100; else if (k == "wec_sa") look.saturation = x / 100; else if (k == "wec_hue") look.hue = x / 100; else if (k == "rate" && video) video->rate = std::max(0.05f, x / 100); else if (scene) scene->setUser(k, val); };
  Json pr = Json::parse(props);
  if (type == "video") { video = std::make_unique<VideoSource>(file, o->w, o->h); if (!video->ok()) return 1; vfb.create(video->w, video->h, GL_RGBA8); if (video->hasAudio) sound = std::make_unique<SoundPlayer>(std::vector<std::string>{file}, "loop", 0, 0, true); }
  else { scene = std::make_unique<Scene>(); scene->outW = o->w; scene->outH = o->h; scene->fit = fit == "fill" ? "cover" : fit; scene->muted = muted; scene->volume = volume; }
  for (auto& p : pr.o) setProp(p.first, p.second);
  if (scene) { if (!scene->load(dir, assets)) return 1; std::string all = scene->root.dump(); if (reactive && (project["general"]["supportsaudioprocessing"].truth() || all.find("registerAudioBuffers") != std::string::npos || all.find("audioprocessing") != std::string::npos || all.find("AUDIOPROCESSING") != std::string::npos || scene->root["general"]["supportsaudioprocessing"].truth())) tap = std::make_unique<AudioTap>(); }
  o->onMouse = [&](float x, float y, bool d, bool in) { if (scene) { scene->setMouse(x, y, d); scene->mouseInside = in; } };
  if (o->nodeId()) say("{\"node\":" + std::to_string(o->nodeId()) + "}");
  std::string inbuf; bool paused = false; double last = nowSec(), next = last, begin = last, stat = last; int frames = 0; double busy = 0; MediaState media; bool eof = false; int covered = 0;
  auto command = [&](const std::string& line) {
    Json j = Json::parse(line); if (j.t != Json::Obj) return;
    if (j["mouse"].t == Json::Arr && scene) { auto& m = j["mouse"]; float x = (float)m[0].num(), y = (float)m[1].num(); scene->mouseInside = x >= 0 && y >= 0 && x <= 1 && y <= 1; scene->setMouse(x, y, m[2].truth()); }
    if (j["set"].t == Json::Obj) { for (auto& p : j["set"].o) setProp(p.first, p.second); if (scene) scene->applyUser(true); }
    if (j.has("pause")) { paused = j["pause"].truth(); if (video) video->paused = paused; if (scene) { if (paused) for (auto& l : scene->layers) if (l->sound) l->sound->setVolume(0, false); } }
    if (j.has("volume")) volume = (float)j["volume"].num(1); if (j.has("muted")) muted = j["muted"].truth(); if (scene) { scene->volume = volume; scene->muted = muted; }
    if (j.has("fps")) fps = std::clamp((int)j["fps"].num(60), 1, 500); if (j.has("fit")) { fit = j["fit"].str(); if (scene) scene->fit = fit; }
    if (j["media"].t == Json::Obj && scene) {
      auto& m = j["media"]; bool pp = m["title"].str() != media.title || m["artist"].str() != media.artist || m["album"].str() != media.album, pb = (int)m["state"].num() != media.state, th = m["thumb"].str() != scene->user["$mediaThumbnail"]["value"].str(), tl = m["position"].num() != media.position; media.enabled = true; media.title = m["title"].str(); media.artist = m["artist"].str(); media.album = m["album"].str(); media.albumArtist = m["albumArtist"].str(media.artist); media.genres = m["genres"].str(); media.state = (int)m["state"].num(); media.position = m["position"].num(); media.duration = m["duration"].num(); media.hasThumb = !m["thumb"].str().empty();
      for (size_t i = 0; i < 5 && i < m["colors"].size(); i++) media.col[i] = {(float)m["colors"][i][0].num(), (float)m["colors"][i][1].num(), (float)m["colors"][i][2].num()}; if (th) scene->setUser("$mediaThumbnail", Json::of(m["thumb"].str())); scene->scripts->media(media, pp, pb, th, tl);
    }
    if (j.has("quit")) g_stop = 1;
  };
  while (!g_stop && !o->closed) {
    o->dispatch(); char b[65536]; ssize_t n; while (!eof && (n = read(0, b, sizeof b)) >= 0) { if (!n) { eof = true; if (follow) g_stop = 1; break; } inbuf.append(b, (size_t)n); } size_t e; while ((e = inbuf.find('\n')) != std::string::npos) { std::string l = inbuf.substr(0, e); inbuf.erase(0, e + 1); command(l); }
    if (int k = o->covered(); k != covered) { covered = k; say("{\"covered\":" + std::to_string(k) + "}"); }
    double now = nowSec(); if (seconds && now - begin > seconds) break; bool idle = paused || !o->wants(); if (sound) sound->setVolume(muted ? 0 : volume, !paused);
    if (idle || now < next) { double wait = idle ? 0.02 : next - now; if (idle) next = now; pollfd p[2] = {{o->fd(), POLLIN, 0}, {eof ? -1 : 0, POLLIN, 0}}; timespec ts{0, (long)(std::min(wait, 0.05) * 1e9)}; ppoll(p, 2, &ts, nullptr); if (idle && now - last > 0.5) last = now; continue; }
    next = std::max(next + 1.0 / fps, now - 0.1); double dt = std::min(now - last, 0.1); last = now;
    if (scene) { if (tap) { tap->read(scene->audio.l64, scene->audio.r64); auto& a = scene->audio; for (int i = 0; i < 32; i++) { a.l32[i] = std::max(a.l64[i * 2], a.l64[i * 2 + 1]); a.r32[i] = std::max(a.r64[i * 2], a.r64[i * 2 + 1]); } for (int i = 0; i < 16; i++) { a.l16[i] = std::max(a.l32[i * 2], a.l32[i * 2 + 1]); a.r16[i] = std::max(a.r32[i * 2], a.r32[i * 2 + 1]); } } scene->step(dt); }
    else { video->upload(vfb.tex); if (video->loops != loops) { loops = video->loops; if (sound) { sound->stop(); sound->play(); } } }
    o->present([&](GLuint fbo, int ow, int oh, bool flip) {
      if (scene) { if (look.any()) { frame.create(ow, oh, GL_RGBA8); scene->render(ow, oh, frame.fbo, false); fin.draw(frame, fbo, ow, oh, flip, look, 1, 1, 0, 0); } else scene->render(ow, oh, fbo, flip); return; }
      float a = (float)vfb.w / vfb.h, s = (float)ow / oh, sx = 1, sy = 1; if (fit == "contain" ? a > s : fit == "stretch" ? false : a < s) sy = s / a; else if (fit != "stretch") sx = a / s; fin.draw(vfb, fbo, ow, oh, flip, look, sx, sy, 0, 0);
    });
    frames++; busy += nowSec() - now; if (g_logLevel >= 3 && now - stat > 5) { DBG("%.1f pictures per second, %.2f ms each", frames / (now - stat), busy / frames * 1000); stat = now; frames = 0; busy = 0; }
  }
  sound.reset(); video.reset(); scene.reset(); return 0;
}
