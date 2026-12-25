// Compiles every shader reachable from the given folders and reports failures.
#include <filesystem>
#include <set>
#include "egl.h"
#include "shader.h"
#include "util.h"
namespace fs = std::filesystem;
int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: waller-shadertest ASSETS_DIR [DIR|scene.pkg]...\n"); return 2; }
  g_logLevel = 1; EglCtx c; if (!eglInitOffscreen(c)) { ERR("no graphics context"); return 1; }
  int total = 0, bad = 0;
  auto run = [&](Vfs& v, const std::set<std::string>& names, const std::string& where) {
    ShaderCompiler sc(v); int f = 0;
    for (auto& n : names) {
      auto& m = sc.meta(n); std::vector<std::string> none, all(16); for (int i = 0; i < 16; i++) if (m.samplers[i].present) all[i] = "x";
      for (auto* t : {&none, &all}) { total++; if (!sc.get(n, {}, *t)) { f++; bad++; printf("FAIL %s (%s)\n", n.c_str(), where.c_str()); } }
    }
    printf("%s: %zu shaders, %d failed builds\n", where.c_str(), names.size(), f); fflush(stdout);
  };
  auto collect = [](const fs::path& root) { std::set<std::string> r; std::error_code ec;
    for (auto& e : fs::recursive_directory_iterator(root / "shaders", ec)) if (e.path().extension() == ".frag" && fs::exists(fs::path(e.path()).replace_extension(".vert"))) { std::string s = fs::relative(e.path(), root / "shaders").replace_extension("").string(); if (!startsWith(s, "editor") && !startsWith(s, "HLSL")) r.insert(s); } return r; };
  std::string assets = argv[1];
  { Vfs v; v.addDir(assets); run(v, collect(assets), "assets"); }
  for (auto& e : fs::directory_iterator(fs::path(assets) / "effects")) if (fs::is_directory(e.path() / "shaders")) { Vfs v; v.addDir(e.path()); v.addDir(assets); run(v, collect(e.path()), "effect " + e.path().filename().string()); }
  for (int i = 2; i < argc; i++) {
    fs::path p = argv[i]; Vfs v; std::set<std::string> names;
    if (p.extension() == ".pkg") { v.openPackage(p); for (auto& n : v.list()) if (startsWith(n, "shaders/") && endsWith(n, ".frag")) names.insert(n.substr(8, n.size() - 13)); }
    else { v.addDir(p); names = collect(p); }
    v.addDir(assets); if (!names.empty()) run(v, names, p.parent_path().filename().string() + "/" + p.filename().string());
  }
  printf("total builds %d, failed %d\n", total, bad); return bad ? 1 : 0;
}
