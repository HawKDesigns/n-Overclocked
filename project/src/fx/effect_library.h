// Loads the effects that fxconv converted from the game's .fx files and keeps
// their parameters, techniques and host shaders.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "plume_render_interface.h"

namespace nplus::fx {

enum class ParamClass { kScalar, kVector, kMatrix, kStruct };

struct Param {
  std::string name;
  std::string type;  // float, int, bool, or a struct name
  ParamClass cls = ParamClass::kScalar;
  uint32_t rows = 1, cols = 1, elements = 0;
  uint32_t offset = 0, size = 0;  // in the constant buffer
  bool shared = false;
};

struct Sampler {
  std::string name;
  std::string texture_param;  // effect parameter that feeds it
  std::string dim;            // 1D, 2D, 3D, CUBE
  uint32_t slot = 0;
  std::map<std::string, std::string> states;  // minfilter, addressu, ...
};

// Render states from a technique pass, already mapped to host terms.
struct PassState {
  bool blend = false;
  plume::RenderBlend src = plume::RenderBlend::ONE, dst = plume::RenderBlend::ZERO;
  plume::RenderBlendOperation op = plume::RenderBlendOperation::ADD;
  bool depth_test = false, depth_write = false;
  plume::RenderComparisonFunction depth_func = plume::RenderComparisonFunction::LESS_EQUAL;
  plume::RenderCullMode cull = plume::RenderCullMode::NONE;
  bool alpha_test = false;  // emulated in no shader: logged once if a pass asks for it
  uint8_t write_mask = 0xF;
};

struct Pass {
  std::string name;
  std::string vs, ps;
  PassState state;
};

struct Technique {
  std::string name;
  std::vector<Pass> passes;
};

struct InputAttribute {
  std::string semantic;  // POSITION, COLOR0, TEXCOORD1 ...
  std::string semantic_name;
  uint32_t semantic_index = 0;
  uint32_t location = 0;
  uint32_t components = 4;
};

struct Shader {
  std::string entry;
  std::string stage;
  std::unique_ptr<plume::RenderShader> shader;
  std::vector<InputAttribute> inputs;  // vertex shaders only
};

struct Effect {
  std::string name;
  uint64_t source_hash = 0;
  uint32_t cbuffer_size = 0;
  std::vector<uint8_t> defaults;  // initial constant buffer contents
  std::vector<Param> params;
  std::unordered_map<std::string, size_t> param_index;
  std::vector<Sampler> samplers;
  std::vector<Technique> techniques;
  std::map<std::string, Shader> shaders;  // key: entry + "@" + stage

  const Param* FindParam(const std::string& name) const;
  const Shader* FindShader(const std::string& entry, const std::string& stage) const;
  const Technique* FindTechnique(const std::string& name) const;
};

class EffectLibrary {
 public:
  // Loads every effect listed in <dir>/index.json. Shader blobs are created on
  // the given device in the format it wants (DXIL or SPIR-V).
  bool Load(const std::filesystem::path& dir, plume::RenderDevice* device, plume::RenderShaderFormat format);
  // Releases every shader (before the device goes away).
  void Unload() { effects_.clear(); }

  const Effect* FindByHash(uint64_t source_hash) const;
  const Effect* FindByName(const std::string& name) const;  // case-insensitive, no extension
  size_t size() const { return effects_.size(); }

  // FNV-1a 64 over raw effect source, the hash fxconv records.
  static uint64_t HashSource(const void* data, size_t size);

 private:
  std::vector<std::unique_ptr<Effect>> effects_;
  std::unordered_map<uint64_t, Effect*> by_hash_;
  std::unordered_map<std::string, Effect*> by_name_;
};

}  // namespace nplus::fx
