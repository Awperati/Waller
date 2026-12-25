#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
// Plays a scene's sound layer through the desktop sound server.
struct SoundPlayer {
  SoundPlayer(std::vector<std::string> files, std::string mode, float mn, float mx, bool autoplay); ~SoundPlayer();
  void setVolume(float v, bool visible); void play(); void pause(); void stop(); bool playing() const { return want_ && !paused_; }
  static std::atomic<bool> enabled;
 private:
  void run(); std::vector<std::string> files_; std::string mode_; float mn_, mx_; std::thread th_; std::atomic<bool> want_{false}, paused_{false}, quit_{false}, visible_{true}, restart_{false}; std::atomic<float> vol_{1}; bool auto_, begun_ = false;
};
// Listens to what the desktop is playing and turns it into 64 bands per side.
struct AudioTap {
  AudioTap(); ~AudioTap(); void read(float* l64, float* r64); static void selfTest();
 private:
  void run(); std::thread th_; std::atomic<bool> quit_{false}; std::mutex mu_; float l_[64] = {}, r_[64] = {};
};
void spectrum(const float* mono, int n, int rate, float* bands);
