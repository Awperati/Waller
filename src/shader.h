#pragma once
#include <epoxy/gl.h>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "json.h"
#include "vfs.h"

struct UniformInfo {
  std::string name;
  int offset = 0, cols = 1, rows = 1, array = 0, stride = 0, matStride = 0;  // cols>1 means matrix
  bool integer = false;
  int builtin = 0;                 // filled in by the renderer
  std::string material;            // key used by material files
  std::vector<float> def; bool hasDef = false;
};
struct SamplerInfo { std::string def, combo, material; bool present = false; Json meta; };

struct Program {
  GLuint id = 0;
  std::vector<UniformInfo> uniforms[2];
  int uboSize[2] = {0, 0};
  GLuint ubo[2] = {0, 0};
  std::vector<uint8_t> shadow[2];
  uint32_t samplerMask = 0;        // units the linked program really reads
  SamplerInfo samplers[16];
  bool usesFrameTime = false;
  ~Program();
};
using ProgramPtr = std::shared_ptr<Program>;
using Combos = std::map<std::string, int>;

// Turns Wallpaper Engine shader sources into native GPU programs. The sources are
// compiled with Direct3D language rules, because that is what authors test against.
class ShaderCompiler {
 public:
  explicit ShaderCompiler(Vfs& v);
  ~ShaderCompiler();
  // textureSet[i] says which slots the material fills, so texture-bound switches turn on.
  ProgramPtr get(const std::string& name, Combos combos, const std::vector<std::string>& textures);
  // Reads only the annotations: the default textures and switches of a shader.
  struct Meta { SamplerInfo samplers[16]; std::map<std::string, UniformInfo> uniforms; Combos defaults; bool ok = false; };
  const Meta& meta(const std::string& name);
  int failures = 0, compiled = 0, cached = 0;

 private:
  std::string expand(const std::string& name, int depth);
  std::string source(const std::string& name, bool frag);
  bool toSpirv(const std::string& hlsl, bool frag, const std::string& name, std::vector<uint32_t>& out, std::string& err);
  bool preprocess(const std::string& src, bool frag, const std::string& name, std::string& out, std::string& err);
  Vfs& vfs_;
  void* compiler_;
  std::unordered_map<std::string, Meta> meta_;
  std::unordered_map<std::string, ProgramPtr> programs_;
};
