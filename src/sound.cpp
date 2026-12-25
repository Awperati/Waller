#include "sound.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <pulse/error.h>
#include <pulse/simple.h>
#include <random>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include "util.h"
int spawnPipe(const std::vector<std::string>& args, int* outFd);  // returns the process id
std::atomic<bool> SoundPlayer::enabled{true};

SoundPlayer::SoundPlayer(std::vector<std::string> f, std::string m, float a, float b, bool ap) : files_(std::move(f)), mode_(std::move(m)), mn_(a), mx_(b), auto_(ap) { std::erase(files_, std::string()); }
SoundPlayer::~SoundPlayer() { quit_ = true; if (th_.joinable()) th_.join(); }
void SoundPlayer::play() { paused_ = false; want_ = true; if (!th_.joinable() && enabled && !files_.empty()) th_ = std::thread([this] { run(); }); }
void SoundPlayer::pause() { paused_ = true; }
void SoundPlayer::stop() { want_ = false; restart_ = true; }
void SoundPlayer::setVolume(float v, bool vis) { vol_ = clampf(v, 0, 1); visible_ = vis; if (auto_ && !begun_ && vis) { begun_ = true; play(); } }
void SoundPlayer::run() {
  pa_sample_spec ss{PA_SAMPLE_S16LE, 48000, 2}; std::mt19937 rng((unsigned)(nowSec() * 1000)); size_t idx = 0; pa_simple* pa = nullptr; auto nap = [&](double s) { for (double e = nowSec() + s; nowSec() < e && !quit_;) usleep(20000); };
  while (!quit_) {
    if (!want_ || paused_ || !visible_ || vol_ <= 0.0001f) { if (pa) { pa_simple_free(pa); pa = nullptr; } nap(0.05); continue; }
    if (mode_ == "random") idx = rng() % files_.size(); else idx %= files_.size(); restart_ = false; int fd = -1;
    int pid = spawnPipe({"ffmpeg", "-nostdin", "-v", "error", "-i", files_[idx], "-vn", "-f", "s16le", "-ac", "2", "-ar", "48000", "-"}, &fd); if (pid < 0) { WARN("ffmpeg could not start, sound is off"); return; }
    int16_t buf[2048]; size_t have = 0; bool any = false;
    while (!quit_ && !restart_) {
      if (paused_ || !visible_) { if (pa) { pa_simple_free(pa); pa = nullptr; } nap(0.05); continue; }
      ssize_t n = ::read(fd, (char*)buf + have, sizeof buf - have); if (n <= 0) break; have += (size_t)n; if (have < sizeof buf) continue; any = true;
      float v = vol_ * vol_; for (auto& s : buf) s = (int16_t)(s * v); int er; if (!pa) { pa_buffer_attr at{48000 / 5 * 4, 48000 / 10 * 4, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1}; pa = pa_simple_new(nullptr, "Waller", PA_STREAM_PLAYBACK, nullptr, "Wallpaper sound", &ss, nullptr, &at, &er); if (!pa) { WARN("no sound output: %s", pa_strerror(er)); nap(5); break; } } pa_simple_write(pa, buf, sizeof buf, &er); have = 0;
    }
    close(fd); kill(pid, SIGKILL); waitpid(pid, nullptr, 0); if (!any) { nap(1); }
    idx++; if (mode_ == "single" && !restart_) want_ = false; if (mode_ == "random") nap(mn_ + (mx_ - mn_) * (float)(rng() % 1000) / 1000);
  }
  if (pa) pa_simple_free(pa);
}

static void fft(std::vector<std::complex<float>>& a) { size_t n = a.size(); for (size_t i = 1, j = 0; i < n; i++) { size_t b = n >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) std::swap(a[i], a[j]); } for (size_t len = 2; len <= n; len <<= 1) { float an = -2 * PI / (float)len; std::complex<float> wl(cosf(an), sinf(an)); for (size_t i = 0; i < n; i += len) { std::complex<float> w(1); for (size_t k = 0; k < len / 2; k++) { auto u = a[i + k], v = a[i + k + len / 2] * w; a[i + k] = u + v; a[i + k + len / 2] = u - v; w *= wl; } } } }
void spectrum(const float* x, int n, int rate, float* out) {
  std::vector<std::complex<float>> a((size_t)n); for (int i = 0; i < n; i++) a[(size_t)i] = x[i] * (0.5f - 0.5f * cosf(2 * PI * i / (n - 1))); fft(a);
  // Bands grow wider with pitch, 30 Hz to 14 kHz, and quieter highs are lifted.
  float lo = 30, hi = 14000; for (int b = 0; b < 64; b++) { float f0 = lo * powf(hi / lo, b / 64.f), f1 = lo * powf(hi / lo, (b + 1) / 64.f); float p0 = f0 * n / rate, p1 = f1 * n / rate; float m = 0; if (p1 - p0 < 1) { float c = (p0 + p1) / 2; int i = (int)c; float t = c - i; m = lerpf(std::abs(a[(size_t)i]), std::abs(a[(size_t)i + 1]), t); } else for (int i = (int)p0; i <= (int)p1 && i < n / 2; i++) m = std::max(m, std::abs(a[(size_t)i])); m = m * 4 / n; float db = 20 * log10f(m + 1e-7f) + 12 * (float)b / 64; out[b] = clampf((db + 60) / 55, 0, 1.2f); out[b] *= out[b]; }
}
AudioTap::AudioTap() { th_ = std::thread([this] { run(); }); }
AudioTap::~AudioTap() { quit_ = true; if (th_.joinable()) th_.join(); }
void AudioTap::run() {
  constexpr int N = 2048, H = 512; pa_sample_spec ss{PA_SAMPLE_FLOAT32LE, 44100, 2}; std::vector<float> l(N), r(N); float buf[H * 2];
  while (!quit_) {
    int er; pa_buffer_attr at{(uint32_t)-1, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1, sizeof buf}; pa_simple* pa = pa_simple_new(nullptr, "Waller", PA_STREAM_RECORD, "@DEFAULT_MONITOR@", "Audio reaction", &ss, nullptr, &at, &er);
    if (!pa) { DBG("no audio to listen to: %s", pa_strerror(er)); for (int i = 0; i < 100 && !quit_; i++) usleep(50000); continue; }
    while (!quit_) { if (pa_simple_read(pa, buf, sizeof buf, &er) < 0) break; std::move(l.begin() + H, l.end(), l.begin()); std::move(r.begin() + H, r.end(), r.begin()); for (int i = 0; i < H; i++) { l[(size_t)(N - H + i)] = buf[i * 2]; r[(size_t)(N - H + i)] = buf[i * 2 + 1]; } float a[64], b[64]; spectrum(l.data(), N, 44100, a); spectrum(r.data(), N, 44100, b); std::lock_guard g(mu_); for (int i = 0; i < 64; i++) { auto f = [](float& o, float v) { o = v > o ? lerpf(o, v, 0.6f) : lerpf(o, v, 0.2f); }; f(l_[i], a[i]); f(r_[i], b[i]); } }
    pa_simple_free(pa);
  }
}
void AudioTap::read(float* l, float* r) { std::lock_guard g(mu_); memcpy(l, l_, sizeof l_); memcpy(r, r_, sizeof r_); }
