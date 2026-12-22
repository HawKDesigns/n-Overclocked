#include "fx/effect_library.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

#include <rex/logging/log_category.h>

#include "fx/json.h"

namespace nplus::fx {

namespace fs = std::filesystem;
using namespace plume;

namespace {

std::string Lower(std::string s) {
  for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::vector<uint8_t> ReadBinary(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

std::string ReadText(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

RenderBlend MapBlend(const std::string& v) {
  static const std::map<std::string, RenderBlend> m = {
      {"zero", RenderBlend::ZERO},
      {"one", RenderBlend::ONE},
      {"srccolor", RenderBlend::SRC_COLOR},
      {"invsrccolor", RenderBlend::INV_SRC_COLOR},
      {"srcalpha", RenderBlend::SRC_ALPHA},
      {"invsrcalpha", RenderBlend::INV_SRC_ALPHA},
      {"destalpha", RenderBlend::DEST_ALPHA},
      {"invdestalpha", RenderBlend::INV_DEST_ALPHA},
      {"destcolor", RenderBlend::DEST_COLOR},
      {"invdestcolor", RenderBlend::INV_DEST_COLOR},
      {"srcalphasat", RenderBlend::SRC_ALPHA_SAT},
      {"blendfactor", RenderBlend::BLEND_FACTOR},
      {"invblendfactor", RenderBlend::INV_BLEND_FACTOR},
  };
  auto it = m.find(v);
  return it == m.end() ? RenderBlend::ONE : it->second;
}

RenderBlendOperation MapBlendOp(const std::string& v) {
  if (v == "subtract") return RenderBlendOperation::SUBTRACT;
  if (v == "revsubtract") return RenderBlendOperation::REV_SUBTRACT;
  if (v == "min") return RenderBlendOperation::MIN;
  if (v == "max") return RenderBlendOperation::MAX;
  return RenderBlendOperation::ADD;
}

RenderComparisonFunction MapCmp(const std::string& v) {
  if (v == "never") return RenderComparisonFunction::NEVER;
  if (v == "less") return RenderComparisonFunction::LESS;
  if (v == "equal") return RenderComparisonFunction::EQUAL;
  if (v == "lessequal") return RenderComparisonFunction::LESS_EQUAL;
  if (v == "greater") return RenderComparisonFunction::GREATER;
  if (v == "notequal") return RenderComparisonFunction::NOT_EQUAL;
  if (v == "greaterequal") return RenderComparisonFunction::GREATER_EQUAL;
  return RenderComparisonFunction::ALWAYS;
}

bool Truthy(const std::string& v) { return v == "true" || v == "1"; }

PassState MapStates(const json::Value& states) {
  PassState ps;
  for (auto& [k, val] : states.o) {
    std::string v = val.str();
    if (k == "alphablendenable") ps.blend = Truthy(v);
    else if (k == "srcblend") ps.src = MapBlend(v);
    else if (k == "destblend") ps.dst = MapBlend(v);
    else if (k == "blendop") ps.op = MapBlendOp(v);
    else if (k == "zenable") ps.depth_test = Truthy(v);
    else if (k == "zwriteenable") ps.depth_write = Truthy(v);
    else if (k == "zfunc") ps.depth_func = MapCmp(v);
    else if (k == "alphatestenable") ps.alpha_test = Truthy(v);
    else if (k == "colorwriteenable") ps.write_mask = uint8_t(std::strtoul(v.c_str(), nullptr, 0) & 0xF);
    else if (k == "cullmode") {
      // D3D9 CW culls clockwise faces = back faces with a clockwise front face.
      ps.cull = v == "cw" ? RenderCullMode::BACK : v == "ccw" ? RenderCullMode::FRONT : RenderCullMode::NONE;
    }
  }
  return ps;
}

void SplitSemantic(const std::string& sem, std::string& name, uint32_t& index) {
  size_t i = sem.size();
  while (i > 0 && std::isdigit(static_cast<unsigned char>(sem[i - 1]))) --i;
  name = sem.substr(0, i);
  index = i < sem.size() ? uint32_t(std::stoul(sem.substr(i))) : 0;
  for (auto& c : name) c = char(std::toupper(static_cast<unsigned char>(c)));
}

uint32_t ComponentsOf(const std::string& type) {
  if (!type.empty() && std::isdigit(static_cast<unsigned char>(type.back()))) return uint32_t(type.back() - '0');
  return 1;
}

}  // namespace

const Param* Effect::FindParam(const std::string& n) const {
  auto it = param_index.find(n);
  return it == param_index.end() ? nullptr : &params[it->second];
}

const Shader* Effect::FindShader(const std::string& entry, const std::string& stage) const {
  auto it = shaders.find(entry + "@" + stage);
  return it == shaders.end() ? nullptr : &it->second;
}

const Technique* Effect::FindTechnique(const std::string& n) const {
  for (auto& t : techniques)
    if (t.name == n) return &t;
  return nullptr;
}

uint64_t EffectLibrary::HashSource(const void* data, size_t size) {
  uint64_t h = 0xcbf29ce484222325ull;
  auto* p = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < size; ++i) {
    h ^= p[i];
    h *= 0x100000001b3ull;
  }
  return h;
}

bool EffectLibrary::Load(const fs::path& dir, RenderDevice* device, RenderShaderFormat format) {
  json::Value index;
  std::string err;
  if (!json::Parse(ReadText(dir / "index.json"), index, &err)) {
    REXLOG_ERROR("nplus: cannot read {}: {}", (dir / "index.json").string(), err);
    return false;
  }
  const bool dxil = format == RenderShaderFormat::DXIL;
  for (auto& entry : index["effects"].a) {
    std::string name = entry["name"].str();
    json::Value j;
    if (!json::Parse(ReadText(dir / (name + ".json")), j, &err)) {
      REXLOG_ERROR("nplus: effect {} has a bad description: {}", name, err);
      continue;
    }
    auto fx = std::make_unique<Effect>();
    fx->name = name;
    fx->source_hash = std::strtoull(j["source_hash"].str().c_str(), nullptr, 16);
    fx->cbuffer_size = uint32_t(std::max(16, j["cbuffer_size"].integer()));
    fx->defaults.assign((fx->cbuffer_size + 255) & ~255u, 0);
    for (auto& p : j["params"].a) {
      Param prm;
      prm.name = p["name"].str();
      prm.type = p["type"].str();
      std::string cls = p["class"].str();
      prm.cls = cls == "matrix" ? ParamClass::kMatrix : cls == "vector" ? ParamClass::kVector
              : cls == "struct" ? ParamClass::kStruct : ParamClass::kScalar;
      prm.rows = uint32_t(p["rows"].integer(1));
      prm.cols = uint32_t(p["cols"].integer(1));
      prm.elements = uint32_t(p["elements"].integer(0));
      prm.offset = uint32_t(p["offset"].integer());
      prm.size = uint32_t(p["size"].integer());
      prm.shared = p["shared"].boolean();
      // Defaults are laid out like the parameter: matrices row by row in 16 byte rows.
      auto& def = p["default"].a;
      for (size_t i = 0; i < def.size(); ++i) {
        uint32_t off;
        if (prm.cls == ParamClass::kMatrix) off = prm.offset + uint32_t(i / prm.cols) * 16 + uint32_t(i % prm.cols) * 4;
        else if (prm.elements > 0 && prm.cls != ParamClass::kStruct) off = prm.offset + uint32_t(i / prm.cols) * 16 + uint32_t(i % prm.cols) * 4;
        else off = prm.offset + uint32_t(i) * 4;
        if (off + 4 > fx->defaults.size()) break;
        if (prm.type == "int" || prm.type == "bool") {
          int32_t v = int32_t(def[i].num());
          std::memcpy(&fx->defaults[off], &v, 4);
        } else {
          float v = float(def[i].num());
          std::memcpy(&fx->defaults[off], &v, 4);
        }
      }
      fx->param_index[prm.name] = fx->params.size();
      fx->params.push_back(prm);
    }
    for (auto& s : j["samplers"].a) {
      Sampler smp;
      smp.name = s["name"].str();
      smp.texture_param = s["texture"].str();
      smp.dim = s["dim"].str("2D");
      smp.slot = uint32_t(s["slot"].integer());
      for (auto& [k, v] : s["states"].o) smp.states[k] = v.str();
      fx->samplers.push_back(smp);
    }
    for (auto& e : j["entries"].a) {
      Shader sh;
      sh.entry = e["name"].str();
      sh.stage = e["stage"].str();
      auto blob = ReadBinary(dir / (dxil ? e["dxil"].str() : e["spirv"].str()));
      if (blob.empty()) {
        REXLOG_ERROR("nplus: effect {} is missing the {} blob of {}", name, dxil ? "DXIL" : "SPIR-V", sh.entry);
        continue;
      }
      sh.shader = device->createShader(blob.data(), blob.size(), sh.entry.c_str(), format);
      for (auto& in : e["inputs"].a) {
        InputAttribute a;
        a.semantic = in["semantic"].str();
        SplitSemantic(a.semantic, a.semantic_name, a.semantic_index);
        a.location = uint32_t(in["location"].integer());
        a.components = ComponentsOf(in["type"].str());
        sh.inputs.push_back(a);
      }
      fx->shaders[sh.entry + "@" + sh.stage] = std::move(sh);
    }
    for (auto& t : j["techniques"].a) {
      Technique tech;
      tech.name = t["name"].str();
      for (auto& p : t["passes"].a) {
        Pass pass;
        pass.name = p["name"].str();
        pass.vs = p["vs"].str();
        pass.ps = p["ps"].str();
        pass.state = MapStates(p["states"]);
        tech.passes.push_back(std::move(pass));
      }
      fx->techniques.push_back(std::move(tech));
    }
    for (auto& w : j["warnings"].a) REXLOG_WARN("nplus: effect {}: {}", name, w.str());
    by_hash_[fx->source_hash] = fx.get();
    by_name_[Lower(name)] = fx.get();
    effects_.push_back(std::move(fx));
  }
  REXLOG_INFO("nplus: loaded {} converted effects from {}", effects_.size(), dir.string());
  return !effects_.empty();
}

const Effect* EffectLibrary::FindByHash(uint64_t h) const {
  auto it = by_hash_.find(h);
  return it == by_hash_.end() ? nullptr : it->second;
}

const Effect* EffectLibrary::FindByName(const std::string& name) const {
  std::string n = Lower(name);
  auto slash = n.find_last_of("/\\:");
  if (slash != std::string::npos) n = n.substr(slash + 1);
  auto dot = n.rfind('.');
  if (dot != std::string::npos) n = n.substr(0, dot);
  auto it = by_name_.find(n);
  return it == by_name_.end() ? nullptr : it->second;
}

}  // namespace nplus::fx
