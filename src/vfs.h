// Finds files the way Wallpaper Engine does: package first, then the loose
// project folder, then the engine's shared assets, then our own additions.
#pragma once
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "json.h"

class Vfs {
 public:
  bool openPackage(const std::string& path);
  void addDir(const std::string& dir);
  void addMemory(const std::string& name, std::string data) { memory_[norm(name)] = std::move(data); }
  bool exists(const std::string& name);
  bool read(const std::string& name, std::string& out);
  std::string text(const std::string& name) { std::string s; read(name, s); return s; }
  Json json(const std::string& name);
  // Gives a real path on disk, extracting to a cache file when it is packed.
  std::string realPath(const std::string& name);
  std::vector<std::string> list() const;

 private:
  static std::string norm(std::string n);
  std::string findLoose(const std::string& name);
  struct Entry { size_t off, len; std::string orig; };
  std::string pkg_;
  std::unordered_map<std::string, Entry> entries_;
  std::unordered_map<std::string, std::string> memory_;
  std::vector<std::string> dirs_;
  std::map<std::string, std::string> looseCache_;
};
