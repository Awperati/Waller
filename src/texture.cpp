#include "texture.h"
#include <csetjmp>
#include <jpeglib.h>
#include <epoxy/egl.h>
#include <lz4.h>
#include <cmath>
#include <png.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <fcntl.h>
#include <sys/stat.h>
extern char** environ;
std::string cacheDir();

int spawnPipe(const std::vector<std::string>& args, int* outFd) {
  int fd[2]; if (pipe2(fd, O_CLOEXEC)) return -1;
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, fd[1], 1);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
  std::vector<char*> a; for (auto& s : args) a.push_back(const_cast<char*>(s.c_str())); a.push_back(nullptr);
  pid_t pid = -1; int r = posix_spawnp(&pid, a[0], &fa, nullptr, a.data(), environ);
  posix_spawn_file_actions_destroy(&fa); close(fd[1]);
  if (r) { close(fd[0]); return -1; }
  *outFd = fd[0]; return pid;
}
static bool readAll(int fd, uint8_t* p, size_t n) { while (n) { ssize_t r = read(fd, p, n); if (r <= 0) return false; p += r; n -= (size_t)r; } return true; }
std::string runCapture(const std::vector<std::string>& args) {
  int fd; int pid = spawnPipe(args, &fd); if (pid < 0) return "";
  std::string s; char b[4096]; ssize_t r; while ((r = read(fd, b, sizeof b)) > 0) s.append(b, (size_t)r);
  close(fd); waitpid(pid, nullptr, 0); return s;
}

// ---------- still images ----------
static bool decodePng(const std::string& d, Image& o) {
  png_image im{}; im.version = PNG_IMAGE_VERSION;
  if (!png_image_begin_read_from_memory(&im, d.data(), d.size())) return false;
  im.format = PNG_FORMAT_RGBA; o.w = (int)im.width; o.h = (int)im.height;
  if (o.w > 32768 || o.h > 32768) { png_image_free(&im); return false; }
  o.rgba.resize(PNG_IMAGE_SIZE(im));
  return png_image_finish_read(&im, nullptr, o.rgba.data(), 0, nullptr) != 0;
}
struct JErr { jpeg_error_mgr m; jmp_buf j; };
static bool decodeJpeg(const std::string& d, Image& o) {
  jpeg_decompress_struct c; JErr e; c.err = jpeg_std_error(&e.m);
  e.m.error_exit = [](j_common_ptr p) { longjmp(((JErr*)p->err)->j, 1); };
  e.m.output_message = [](j_common_ptr) {};
  if (setjmp(e.j)) { jpeg_destroy_decompress(&c); return false; }
  jpeg_create_decompress(&c); jpeg_mem_src(&c, (const unsigned char*)d.data(), d.size());
  jpeg_read_header(&c, TRUE); c.out_color_space = JCS_EXT_RGBA; jpeg_start_decompress(&c);
  o.w = (int)c.output_width; o.h = (int)c.output_height; o.rgba.resize((size_t)o.w * o.h * 4);
  while (c.output_scanline < c.output_height) { JSAMPROW r = &o.rgba[(size_t)c.output_scanline * o.w * 4]; jpeg_read_scanlines(&c, &r, 1); }
  jpeg_finish_decompress(&c); jpeg_destroy_decompress(&c); return true;
}
bool decodeImage(const std::string& d, Image& o) {
  if (d.size() < 8) return false;
  if (!memcmp(d.data(), "\x89PNG", 4)) return decodePng(d, o);
  if ((uint8_t)d[0] == 0xFF && (uint8_t)d[1] == 0xD8) return decodeJpeg(d, o);
  // Anything else (GIF, BMP, TGA, WebP): let ffmpeg turn the first frame into PNG.
  char tmp[] = "/tmp/waller-img-XXXXXX"; int fd = mkstemp(tmp); if (fd < 0) return false;
  bool wrote = write(fd, d.data(), d.size()) == (ssize_t)d.size(); close(fd);
  std::string png = wrote ? runCapture({"ffmpeg", "-v", "quiet", "-i", tmp, "-frames:v", "1", "-f", "image2pipe", "-c:v", "png", "-"}) : "";
  unlink(tmp); return png.size() > 8 && decodePng(png, o);
}

// ---------- video ----------
// Some distributions ship ffmpeg without H.264 and H.265. Flatpak runtimes carry the
// full version, so borrow that one when the system copy cannot do the job.
std::vector<std::string> ffmpegCommand(bool h26x, const std::string& file) {
  if (!h26x) return {"ffmpeg"};
  static std::mutex mu; static std::vector<std::string> best; std::lock_guard<std::mutex> g(mu);
  if (best.empty()) {
    if (runCapture({"ffmpeg", "-hide_banner", "-decoders"}).find(" h264 ") != std::string::npos) best = {"ffmpeg"};
    else {
      std::string l = runCapture({"flatpak", "list", "--runtime", "--columns=application,arch,branch"}), ref;
      for (const char* app : {"org.freedesktop.Platform\t", "org.kde.Platform\t", "org.freedesktop.Sdk\t"}) for (size_t p = 0; ref.empty() && (p = l.find(app, p)) != std::string::npos; p++) {
        if (p && l[p - 1] != '\n') continue; std::string line = l.substr(p, l.find('\n', p) - p); size_t t1 = line.find('\t'), t2 = line.find('\t', t1 + 1); if (t2 == std::string::npos) continue;
        std::string r = line.substr(0, t1) + "/" + line.substr(t1 + 1, t2 - t1 - 1) + "/" + line.substr(t2 + 1);
        if (runCapture({"flatpak", "run", "--command=ffmpeg", r, "-hide_banner", "-decoders"}).find(" h264 ") != std::string::npos) ref = r;
      }
      if (!ref.empty()) { best = {"flatpak", "run", "--die-with-parent", "--unshare=network", "--device=dri", "--command=ffmpeg", "", ref}; INFO("videos use the decoder from %s", ref.c_str()); }
      else { best = {"ffmpeg"}; WARN("no full H.264 decoder was found, so large videos may stutter or fail"); }
    }
  }
  auto c = best; if (c[0] == "flatpak") { size_t s = file.rfind('/'); c[6] = "--filesystem=" + (s == std::string::npos ? std::string("host") : file.substr(0, s)) + ":ro"; }
  return c;
}
static std::string renderNode() {  // the card this program draws with also decodes
  static std::string n; static bool done = false; if (done) return n; done = true; if (const char* e = getenv("WALLER_DECODE_DEVICE")) return n = e;
  std::string want; if (epoxy_has_egl_extension(eglGetCurrentDisplay(), "EGL_EXT_device_query") || true) { EGLAttrib d = 0; if (eglGetCurrentDisplay() != EGL_NO_DISPLAY && eglQueryDisplayAttribEXT(eglGetCurrentDisplay(), EGL_DEVICE_EXT, &d) && d) if (const char* f = eglQueryDeviceStringEXT((EGLDeviceEXT)d, 0x3377 /* render node */)) want = f; }
  return n = want.empty() ? "/dev/dri/renderD128" : want;
}
VideoSource::VideoSource(const std::string& path, int maxW, int maxH) : path_(path) {
  std::string s = runCapture({"ffprobe", "-v", "quiet", "-show_entries", "stream=codec_type,codec_name,width,height,r_frame_rate,color_space,color_range:format=duration", "-of", "default=nw=1", path});
  auto val = [&](const char* k, size_t from = 0) { size_t p = s.find(k, from); return p == std::string::npos ? std::string() : s.substr(p + strlen(k), s.find('\n', p) - p - strlen(k)); };
  size_t vs = s.find("codec_type=video"); if (vs == std::string::npos) vs = 0; size_t nm = s.rfind("codec_name=", vs); if (nm == std::string::npos) nm = 0; std::string codec = val("codec_name=", nm); h26x_ = codec == "h264" || codec == "hevc"; hasAudio = s.find("codec_type=audio") != std::string::npos;
  srcW_ = w = atoi(val("width=", vs).c_str()); srcH_ = h = atoi(val("height=", vs).c_str()); duration = atof(val("duration=").c_str()); std::string cs = val("color_space=", vs); full_ = val("color_range=", vs) == "pc"; bt601_ = cs == "smpte170m" || cs == "bt470bg" || (cs != "bt709" && h < 700);
  double n = 30, d = 1; if (sscanf(val("r_frame_rate=", vs).c_str(), "%lf/%lf", &n, &d) == 2 && d > 0 && n > 0) fps = n / d; if (fps > 240) fps = 30;
  if (w <= 0 || h <= 0) { WARN("ffmpeg cannot read video %s", path.c_str()); w = h = 0; return; }
  double k = std::min(1.0, std::max((double)maxW / w, (double)maxH / h)); w = (int)(w * k + 0.5) & ~1; h = (int)(h * k + 0.5) & ~1;
  renderNode(); th_ = std::thread([this] { run(); });
}
VideoSource::~VideoSource() { stop_ = true; if (pid_ > 0) kill(pid_, SIGKILL); if (th_.joinable()) th_.join(); if (y_) { GLuint t[2] = {y_, uv_}; glDeleteTextures(2, t); glDeleteFramebuffers(1, &fbo_); } }
void VideoSource::run() {
  int fails = 0; std::string sz = std::to_string(w) + ":" + std::to_string(h); bool hw = !getenv("WALLER_SOFT_VIDEO"); int64_t shown = 0, perLoop = duration > 0 ? (int64_t)llround(duration * fps) : 0;
  while (!stop_ && fails < 4) {
    auto cmd = ffmpegCommand(h26x_, path_); auto add = [&](std::initializer_list<std::string> l) { cmd.insert(cmd.end(), l); }; add({"-nostdin", "-v", "quiet"});
    bool gpu = hw && fails == 0; if (gpu) add({"-hwaccel", "vaapi", "-hwaccel_output_format", "vaapi", "-hwaccel_device", renderNode()}); else add({"-threads", "6"});
    add({"-stream_loop", "-1", "-i", path_, "-an", "-vf", gpu ? "scale_vaapi=w=" + std::to_string(w) + ":h=" + std::to_string(h) + ":format=nv12,hwdownload,format=nv12" : "scale=" + sz + ":flags=bilinear,format=nv12", "-fps_mode", "passthrough", "-f", "rawvideo", "-"});
    int fd; pid_ = spawnPipe(cmd, &fd); if (pid_ < 0) return; fcntl(fd, F_SETPIPE_SZ, 1 << 20);
    size_t bytes = (size_t)w * h * 3 / 2; std::vector<uint8_t> buf(bytes); double next = nowSec(); int64_t got = 0; shown = 0;
    while (!stop_ && readAll(fd, buf.data(), buf.size())) {
      got++; if (got == 1) next = nowSec(); { std::lock_guard<std::mutex> l(mu_); frame_.swap(buf); fresh_ = true; } buf.resize(bytes);
      if (perLoop && ++shown >= perLoop) { shown = 0; loops++; }
      next += 1.0 / (fps * std::max(0.05, rate.load())); double wait = next - nowSec(); if (wait < -0.5) next = nowSec(); if (wait > 0) usleep((useconds_t)(wait * 1e6));
      while (paused && !stop_) { usleep(20000); next = nowSec(); }
    }
    close(fd); int p = pid_.exchange(-1); if (p > 0) { kill(p, SIGKILL); waitpid(p, nullptr, 0); }
    if (!stop_) { if (got > 60) fails = gpu ? 0 : 1; else { fails++; if (fails == 1) DBG("the graphics card cannot decode %s, using the processor", path_.c_str()); } }
  }
  if (!stop_) WARN("video %s cannot be played", path_.c_str());
}
static GLuint yuvProgram() {
  static GLuint p = 0; if (p) return p; const char* v = "#version 460 core\nout vec2 uv; void main(){ vec2 q=vec2(gl_VertexID&1,gl_VertexID>>1); uv=q; gl_Position=vec4(q.x*2.0-1.0,1.0-q.y*2.0,0,1); }";
  const char* f = "#version 460 core\nlayout(binding=0) uniform sampler2D Y; layout(binding=1) uniform sampler2D C; layout(location=0) uniform ivec2 mode; in vec2 uv; out vec4 o; void main(){ float y=texture(Y,uv).r; vec2 c=texture(C,uv).rg-0.50196; if(mode.y==0){ y=(y-0.062745)*1.164384; c*=1.138393; } vec3 r=mode.x==0?vec3(y+1.5748*c.y,y-0.187324*c.x-0.468124*c.y,y+1.8556*c.x):vec3(y+1.402*c.y,y-0.344136*c.x-0.714136*c.y,y+1.772*c.x); o=vec4(clamp(r,0.0,1.0),1); }";
  p = glCreateProgram(); for (auto s : {std::pair{GL_VERTEX_SHADER, v}, {GL_FRAGMENT_SHADER, f}}) { GLuint h = glCreateShader((GLenum)s.first); glShaderSource(h, 1, &s.second, nullptr); glCompileShader(h); glAttachShader(p, h); glDeleteShader(h); } glLinkProgram(p); return p;
}
bool VideoSource::upload(GLuint tex) {
  { std::lock_guard<std::mutex> l(mu_); if (!fresh_) return false; fresh_ = false;
    if (!y_) { GLuint t[2]; glCreateTextures(GL_TEXTURE_2D, 2, t); y_ = t[0]; uv_ = t[1]; glTextureStorage2D(y_, 1, GL_R8, w, h); glTextureStorage2D(uv_, 1, GL_RG8, w / 2, h / 2); for (GLuint x : t) { glTextureParameteri(x, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTextureParameteri(x, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); glTextureParameteri(x, GL_TEXTURE_MIN_FILTER, GL_LINEAR); } glCreateFramebuffers(1, &fbo_); }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glTextureSubImage2D(y_, 0, 0, 0, w, h, GL_RED, GL_UNSIGNED_BYTE, frame_.data()); glTextureSubImage2D(uv_, 0, 0, 0, w / 2, h / 2, GL_RG, GL_UNSIGNED_BYTE, frame_.data() + (size_t)w * h); glPixelStorei(GL_UNPACK_ALIGNMENT, 4); }
  static GLuint vao = 0; if (!vao) glCreateVertexArrays(1, &vao); GLuint p = yuvProgram();
  glNamedFramebufferTexture(fbo_, GL_COLOR_ATTACHMENT0, tex, 0); glBindFramebuffer(GL_FRAMEBUFFER, fbo_); glViewport(0, 0, w, h); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glColorMask(1, 1, 1, 1);
  glUseProgram(p); glProgramUniform2i(p, 0, bt601_, full_); glBindTextureUnit(0, y_); glBindTextureUnit(1, uv_); glBindVertexArray(vao); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glBindVertexArray(0); return true;
}

// ---------- .tex ----------
Texture::~Texture() { video.reset(); if (!ids.empty()) glDeleteTextures((GLsizei)ids.size(), ids.data()); }
int Texture::frameAt(double t) const {
  if (frames.size() < 2 || frameTotal <= 0) return 0;
  float x = (float)fmod(t, frameTotal);
  for (size_t i = 0; i < frames.size(); i++) { if (x < frames[i].time) return (int)i; x -= frames[i].time; }
  return (int)frames.size() - 1;
}
static void setParams(GLuint id, bool clamp, bool nearest, int mips) {
  GLint wrap = clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT;
  glTextureParameteri(id, GL_TEXTURE_WRAP_S, wrap); glTextureParameteri(id, GL_TEXTURE_WRAP_T, wrap);
  glTextureParameteri(id, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
  glTextureParameteri(id, GL_TEXTURE_MIN_FILTER, nearest ? GL_NEAREST : mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
}
static int mipCount(int w, int h) { int n = 1; while (w > 1 || h > 1) { w = std::max(1, w / 2); h = std::max(1, h / 2); n++; } return n; }

TexturePtr TextureCache::fromImage(const Image& img, bool clamp, bool mips) {
  auto t = std::make_shared<Texture>(); GLuint id; glCreateTextures(GL_TEXTURE_2D, 1, &id);
  int n = mips ? mipCount(img.w, img.h) : 1;
  glTextureStorage2D(id, n, GL_RGBA8, img.w, img.h);
  glTextureSubImage2D(id, 0, 0, 0, img.w, img.h, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
  if (mips) glGenerateTextureMipmap(id);
  setParams(id, clamp, false, n); t->ids = {id}; t->w = t->iw = img.w; t->h = t->ih = img.h; t->clamp = clamp; t->mips = n; return t;
}

struct Fmt { GLenum internal, fmt, type; int block, bytes; };
static bool fmtOf(int f, Fmt& o) {
  switch (f) {
    case 0: o = {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 0, 4}; return true;
    case 4: o = {GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, 4, 16}; return true;
    case 6: o = {GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 0, 4, 16}; return true;
    case 7: o = {GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 0, 4, 8}; return true;
    case 8: o = {GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 0, 2}; return true;
    case 9: o = {GL_R8, GL_RED, GL_UNSIGNED_BYTE, 0, 1}; return true;
    case 10: o = {GL_RG16F, GL_RG, GL_HALF_FLOAT, 0, 4}; return true;
    case 11: o = {GL_R16F, GL_RED, GL_HALF_FLOAT, 0, 2}; return true;
    case 12: o = {GL_COMPRESSED_RGBA_BPTC_UNORM, 0, 0, 4, 16}; return true;
    case 13: o = {GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, 0, 4}; return true;
    case 14: o = {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 0, 8}; return true;
    case 15: o = {GL_RGB16F, GL_RGB, GL_HALF_FLOAT, 0, 6}; return true;
  }
  return false;
}

struct Rd {
  const std::string& b; size_t p = 0; bool bad = false;
  uint32_t u() { if (p + 4 > b.size()) { bad = true; return 0; } uint32_t v; memcpy(&v, &b[p], 4); p += 4; return v; }
  float f() { uint32_t v = u(); float x; memcpy(&x, &v, 4); return x; }
  std::string z() { size_t e = b.find('\0', p); if (e == std::string::npos) { bad = true; return ""; } std::string s = b.substr(p, e - p); p = e + 1; return s; }
};

TexturePtr TextureCache::load(const std::string& path) {
  std::string d; if (!vfs_.read(path, d)) return nullptr;
  if (!startsWith(d, "TEXV")) { Image im; return decodeImage(d, im) ? fromImage(im, false, true) : nullptr; }
  Rd r{d}; r.z(); r.z();
  auto t = std::make_shared<Texture>();
  t->format = (int)r.u(); uint32_t flags = r.u();
  int tw = (int)r.u(), th = (int)r.u(), iw = (int)r.u(), ih = (int)r.u(); r.u();
  // Newer files insert extra words here (a dominant colour); the image block starts at its tag.
  size_t tag = d.find("TEXB", r.p); if (tag == std::string::npos || tag > r.p + 256) return nullptr;
  r.p = tag; int ver = atoi(r.z().substr(4).c_str());
  uint32_t images = r.u(); int fif = -1; bool mp4 = false;
  if (ver >= 3) fif = (int)r.u();
  if (ver >= 4) mp4 = r.u() == 1;
  t->clamp = flags & 2; t->nearest = flags & 1;
  if (images > 512) return nullptr;
  Fmt fm; if (!fmtOf(t->format, fm)) { WARN("%s uses unknown texture format %d", path.c_str(), t->format); return nullptr; }
  for (uint32_t im = 0; im < images && !r.bad; im++) {
    uint32_t mips = r.u(); if (mips > 20 || !mips) return nullptr;
    GLuint id = 0; bool stop = false;
    for (uint32_t m = 0; m < mips && !r.bad; m++) {
      if (ver >= 4 && mp4) { r.u(); r.u(); r.z(); r.u(); }
      int w = (int)r.u(), h = (int)r.u(); bool lz = false; uint32_t raw = 0;
      if (ver >= 2) { lz = r.u() == 1; raw = r.u(); }
      uint32_t n = r.u();
      if (r.bad || n > d.size() - r.p || w <= 0 || h <= 0 || w > 32768 || h > 32768) { WARN("%s is damaged", path.c_str()); return nullptr; }
      size_t at = r.p; r.p += n; if (stop) continue;
      std::string data;
      if (lz) { if (raw > 1u << 30) return nullptr; data.resize(raw); if (LZ4_decompress_safe(&d[at], data.data(), (int)n, (int)raw) < 0) { WARN("%s fails to unpack", path.c_str()); return nullptr; } }
      else data.assign(d, at, n);
      bool video = mp4 || (data.size() > 12 && !memcmp(&data[4], "ftyp", 4));
      if (video && m == 0) {
        std::string dir = cacheDir() + "/media"; std::string f = dir + "/" + std::to_string(hash64(data.substr(0, 1 << 20) + std::to_string(data.size()))) + ".mp4";
        std::string have; if (access(f.c_str(), R_OK)) { mkdir(dir.c_str(), 0700); FILE* o = fopen(f.c_str(), "wb"); if (o) { fwrite(data.data(), 1, data.size(), o); fclose(o); } }
        t->video = std::make_unique<VideoSource>(f); if (!t->video->ok()) return nullptr;
        glCreateTextures(GL_TEXTURE_2D, 1, &id); glTextureStorage2D(id, 1, GL_RGBA8, t->video->w, t->video->h);
        glClearTexImage(id, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        setParams(id, true, false, 1); t->w = t->iw = t->video->w; t->h = t->ih = t->video->h; t->format = 0; stop = true; continue;
      }
      if (fif != -1 || (data.size() > 4 && ver >= 3 && fm.block == 0 && data.size() != (size_t)w * h * fm.bytes)) {
        Image img; if (!decodeImage(data, img)) { WARN("%s holds an image that cannot be read", path.c_str()); return nullptr; }
        // Embedded images carry their own size. Rebuild the smaller copies from the first.
        int c = mipCount(img.w, img.h); glCreateTextures(GL_TEXTURE_2D, 1, &id);
        GLenum in = t->format == 8 ? GL_RG8 : t->format == 9 ? GL_R8 : GL_RGBA8;
        if (t->format != 8 && t->format != 9) t->format = 0;
        glTextureStorage2D(id, c, in, img.w, img.h);
        glTextureSubImage2D(id, 0, 0, 0, img.w, img.h, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
        glGenerateTextureMipmap(id); t->mips = c; setParams(id, t->clamp, t->nearest, c);
        if (im == 0) { t->w = img.w; t->h = img.h; }
        stop = true; continue;
      }
      if (m == 0) {
        glCreateTextures(GL_TEXTURE_2D, 1, &id); int lv = std::min<int>((int)mips, mipCount(w, h));
        glTextureStorage2D(id, lv, fm.internal, w, h); t->mips = lv; setParams(id, t->clamp, t->nearest, lv);
        glTextureParameteri(id, GL_TEXTURE_MAX_LEVEL, lv - 1);
        if (im == 0) { t->w = w; t->h = h; }
      }
      if ((int)m >= t->mips) continue;
      size_t need = fm.block ? (size_t)((w + 3) / 4) * ((h + 3) / 4) * fm.bytes : (size_t)w * h * fm.bytes;
      if (data.size() < need) { if (m == 0) return nullptr; glTextureParameteri(id, GL_TEXTURE_MAX_LEVEL, (int)m - 1); stop = true; continue; }
      if (fm.block) glCompressedTextureSubImage2D(id, (int)m, 0, 0, w, h, fm.internal, (GLsizei)need, data.data());
      else glTextureSubImage2D(id, (int)m, 0, 0, w, h, fm.fmt, fm.type, data.data());
    }
    if (id) t->ids.push_back(id);
  }
  if (t->ids.empty()) return nullptr;
  if (!t->video) {
    // The header gives the size before halving, so scale the visible part to match.
    float kx = tw > 0 ? (float)t->w / tw : 1, ky = th > 0 ? (float)t->h / th : 1;
    if (fif != -1) { t->iw = t->w; t->ih = t->h; }
    else { t->iw = std::min(t->w, (int)lroundf(iw * kx)); t->ih = std::min(t->h, (int)lroundf(ih * ky)); }
  }
  if (flags & 4) {
    size_t s = d.find("TEXS", r.p);
    if (s != std::string::npos) {
      r.p = s; int sv = atoi(r.z().substr(4).c_str()); uint32_t n = r.u();
      if (sv >= 3) { t->frameW = (int)r.u(); t->frameH = (int)r.u(); }
      for (uint32_t i = 0; i < n && !r.bad && n < 100000; i++) {
        SpriteFrame f; f.image = (int)r.u(); f.time = r.f();
        float v[6];
        if (sv == 1) for (float& x : v) x = (float)(int)r.u(); else for (float& x : v) x = r.f();
        // x, y, width, unused, unused, height; the middle pair rotates a frame packed sideways
        float sx = (tw ? (float)t->w / tw : 1) / t->w, sy = (th ? (float)t->h / th : 1) / t->h;
        if (fif != -1) { sx = 1.f / t->w; sy = 1.f / t->h; }
        f.u = v[0] * sx; f.v = v[1] * sy; f.ax = v[2] * sx; f.ay = v[3] * sy; f.bx = v[4] * sx; f.by = v[5] * sy;
        if (!t->frameW) { t->frameW = (int)std::max(fabsf(v[2]), fabsf(v[4])); t->frameH = (int)std::max(fabsf(v[3]), fabsf(v[5])); }
        if (f.image < 0 || f.image >= (int)t->ids.size()) f.image = 0;
        t->frameTotal += f.time; t->frames.push_back(f);
      }
    }
  }
  return t;
}
TexturePtr TextureCache::loadFile(const std::string& path) {
  auto it = map_.find(path); if (it != map_.end()) return it->second; std::string d; Image im; TexturePtr t; if (readFile(path, d) && decodeImage(d, im)) t = fromImage(im, true, true); else WARN("picture %s cannot be read", path.c_str()); return map_[path] = t;
}
TexturePtr TextureCache::get(const std::string& name) {
  auto it = map_.find(name); if (it != map_.end()) return it->second;
  TexturePtr t;
  for (const char* ext : {".tex", ".png", ".jpg", ""}) {
    std::string p = "materials/" + name + ext; if (vfs_.exists(p) && (t = load(p))) break;
    if (vfs_.exists(name + ext) && (t = load(name + ext))) break;
  }
  if (!t) WARN("texture %s was not found", name.c_str());
  return map_[name] = t;
}
void TextureCache::updateVideos() { for (auto& p : map_) if (p.second && p.second->video) p.second->video->upload(p.second->id()); }
