#include "vfs.h"
#include <cstdint>
#include <filesystem>
#include <fstream>
#include "util.h"
namespace fs = std::filesystem;

std::string cacheDir();

std::string Vfs::norm(std::string n) {
  for (char& c : n) if (c == '\\') c = '/';
  while (startsWith(n, "./")) n = n.substr(2);
  while (!n.empty() && n[0] == '/') n = n.substr(1);
  return lower(n);
}

bool Vfs::openPackage(const std::string& path) {
  if (!readFile(path, pkg_)) return false;
  size_t p = 0;
  auto u32 = [&](uint32_t& v) { if (p + 4 > pkg_.size()) return false; memcpy(&v, &pkg_[p], 4); p += 4; return true; };
  auto str = [&](std::string& s) { uint32_t n; if (!u32(n) || n > pkg_.size() - p) return false; s = pkg_.substr(p, n); p += n; return true; };
  std::string ver; uint32_t count;
  if (!str(ver) || !startsWith(ver, "PKGV") || !u32(count)) { ERR("%s is not a scene package", path.c_str()); return false; }
  struct R { std::string n; uint32_t o, l; }; std::vector<R> rs;
  for (uint32_t i = 0; i < count; i++) { R r; if (!str(r.n) || !u32(r.o) || !u32(r.l)) return false; rs.push_back(r); }
  for (auto& r : rs) {
    size_t off = p + (size_t)r.o;
    if (off > pkg_.size() || r.l > pkg_.size() - off) { WARN("package entry %s is cut off", r.n.c_str()); continue; }
    entries_[norm(r.n)] = {off, r.l, r.n};
  }
  return true;
}
void Vfs::addDir(const std::string& d) { if (fs::is_directory(d)) dirs_.push_back(d); }

// Windows paths ignore letter case. Try the exact name, then match case-insensitively.
std::string Vfs::findLoose(const std::string& name) {
  std::string n = name; for (char& c : n) if (c == '\\') c = '/';
  while (!n.empty() && n[0] == '/') n = n.substr(1);
  auto it = looseCache_.find(n); if (it != looseCache_.end()) return it->second;
  std::string found;
  bool escapes = false;
  for (auto& part : fs::path(n)) if (part == "..") escapes = true;
  if (!escapes) for (auto& d : dirs_) {
    std::error_code ec; fs::path full = fs::path(d) / n;
    if (fs::is_regular_file(full, ec)) { found = full; break; }
    fs::path cur = d; bool ok = true;
    for (auto& part : fs::path(n)) {
      if (fs::exists(cur / part, ec)) { cur /= part; continue; }
      std::string want = lower(part.string()); bool hit = false;
      for (auto& e : fs::directory_iterator(cur, ec)) if (lower(e.path().filename().string()) == want) { cur = e.path(); hit = true; break; }
      if (!hit) { ok = false; break; }
    }
    if (ok && fs::is_regular_file(cur, ec)) { found = cur; break; }
  }
  return looseCache_[n] = found;
}
bool Vfs::exists(const std::string& name) { std::string n = norm(name); return entries_.count(n) || memory_.count(n) || !findLoose(name).empty(); }
bool Vfs::read(const std::string& name, std::string& out) {
  std::string n = norm(name);
  if (auto it = entries_.find(n); it != entries_.end()) { out.assign(pkg_, it->second.off, it->second.len); return true; }
  if (auto it = memory_.find(n); it != memory_.end()) { out = it->second; return true; }
  std::string f = findLoose(name);
  return !f.empty() && readFile(f, out);
}
Json Vfs::json(const std::string& name) {
  std::string s; if (!read(name, s)) { DBG("missing json %s", name.c_str()); return {}; }
  bool ok; Json j = Json::parse(s, &ok); if (!ok) WARN("%s has broken JSON", name.c_str());
  return j;
}
std::string Vfs::realPath(const std::string& name) {
  std::string n = norm(name);
  auto it = entries_.find(n);
  if (it == entries_.end()) return findLoose(name);
  char h[32]; snprintf(h, sizeof h, "%016llx", (unsigned long long)hash64(n + pkg_.substr(it->second.off, std::min<size_t>(it->second.len, 65536)) + std::to_string(it->second.len)));
  fs::path out = fs::path(cacheDir()) / "media" / (std::string(h) + fs::path(n).extension().string());
  std::error_code ec; fs::create_directories(out.parent_path(), ec);
  if (!fs::exists(out, ec) || fs::file_size(out, ec) != it->second.len) {
    std::ofstream f(out, std::ios::binary); f.write(pkg_.data() + it->second.off, (std::streamsize)it->second.len);
  }
  return out;
}
std::vector<std::string> Vfs::list() const { std::vector<std::string> r; for (auto& e : entries_) r.push_back(e.second.orig); return r; }
std::string cacheDir() {
  const char* x = getenv("XDG_CACHE_HOME"); const char* h = getenv("HOME");
  std::string d = (x && *x ? std::string(x) : std::string(h ? h : "/tmp") + "/.cache") + "/waller";
  std::error_code ec; fs::create_directories(d, ec); return d;
}
