#include "d3d/engine_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <rex/kernel/heap.h>
#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "d3d/guest_texture.h"
#include "d3d/hook_map.h"
#include "mods/achievements_page.h"
#include "mods/achievement_toast.h"
#include "mods/settings_pages.h"
#include "mods/costumes.h"
#include "mods/dangles.h"
#include "mods/deaths.h"
#include "mods/replays.h"
#include "mods/press_start.h"
#include "mods/trailer_mode.h"
#include "mods/level_colours.h"
#include "mods/trails.h"

namespace nplus::d3d {

namespace {

using plume::RenderPrimitiveTopology;

inline uint32_t Be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
inline uint16_t Be16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
inline float BeF(const uint8_t* p) {
  uint32_t v = Be32(p);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
float Half(uint16_t h) {
  uint32_t s = (h >> 15) & 1, e = (h >> 10) & 0x1F, m = h & 0x3FF, bits;
  if (e == 0) {
    if (m == 0) {
      bits = s << 31;
    } else {
      e = 113;
      while (!(m & 0x400)) m <<= 1, --e;
      bits = (s << 31) | (e << 23) | ((m & 0x3FF) << 13);
    }
  } else if (e == 31) {
    bits = (s << 31) | 0x7F800000 | (m << 13);
  } else {
    bits = (s << 31) | ((e + 112) << 23) | (m << 13);
  }
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

const char* UsageName(uint8_t usage) {
  static const char* names[] = {"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL",   "PSIZE",
                                "TEXCOORD", "TANGENT",     "BINORMAL",     "TESSFACTOR", "POSITIONT",
                                "COLOR",    "FOG",         "DEPTH",        "SAMPLE"};
  return usage < 14 ? names[usage] : "TEXCOORD";
}

// Decodes one vertex attribute of an Xbox 360 vertex declaration type.
// type: D3DDECLTYPE, whose low 6 bits are the Xenos vertex format, bit 8 =
// signed and bit 9 = integer (not normalized).
void DecodeAttribute(uint32_t type, const uint8_t* s, float o[4]) {
  o[0] = o[1] = o[2] = 0.0f;
  o[3] = 1.0f;
  const uint32_t fmt = type & 0x3F;
  const bool sgn = (type >> 8) & 1, integer = (type >> 9) & 1;
  switch (fmt) {
    case 0x24: o[0] = BeF(s); break;
    case 0x25: o[0] = BeF(s), o[1] = BeF(s + 4); break;
    case 0x39: o[0] = BeF(s), o[1] = BeF(s + 4), o[2] = BeF(s + 8); break;
    case 0x26: for (int i = 0; i < 4; ++i) o[i] = BeF(s + i * 4); break;
    case 0x06:  // 8_8_8_8
      if (type == 0x182886) {  // D3DCOLOR: ARGB in a big-endian dword
        uint32_t v = Be32(s);
        o[0] = ((v >> 16) & 0xFF) / 255.0f;
        o[1] = ((v >> 8) & 0xFF) / 255.0f;
        o[2] = (v & 0xFF) / 255.0f;
        o[3] = ((v >> 24) & 0xFF) / 255.0f;
      } else {
        for (int i = 0; i < 4; ++i) {
          float v = sgn ? float(int8_t(s[i])) : float(s[i]);
          o[i] = integer ? v : (sgn ? std::max(v / 127.0f, -1.0f) : v / 255.0f);
        }
      }
      break;
    case 0x19:  // 16_16
    case 0x1A: {  // 16_16_16_16
      int n = fmt == 0x19 ? 2 : 4;
      for (int i = 0; i < n; ++i) {
        uint16_t r = Be16(s + i * 2);
        float v = sgn ? float(int16_t(r)) : float(r);
        o[i] = integer ? v : (sgn ? std::max(v / 32767.0f, -1.0f) : v / 65535.0f);
      }
      break;
    }
    case 0x1F: o[0] = Half(Be16(s)), o[1] = Half(Be16(s + 2)); break;
    case 0x20: for (int i = 0; i < 4; ++i) o[i] = Half(Be16(s + i * 2)); break;
    case 0x21:
    case 0x22:
    case 0x23: {  // 32-bit integers, 1/2/4 components
      int n = fmt == 0x21 ? 1 : fmt == 0x22 ? 2 : 4;
      for (int i = 0; i < n; ++i) {
        uint32_t r = Be32(s + i * 4);
        double v = sgn ? double(int32_t(r)) : double(r);
        o[i] = float(integer ? v : v / (sgn ? 2147483647.0 : 4294967295.0));
      }
      break;
    }
    case 0x07: {  // 2_10_10_10 (DEC3)
      uint32_t v = Be32(s);
      for (int i = 0; i < 3; ++i) {
        int32_t c = int32_t((v >> (i * 10)) & 0x3FF);
        if (sgn && (c & 0x200)) c -= 0x400;
        o[i] = integer ? float(c) : float(c) / (sgn ? 511.0f : 1023.0f);
      }
      o[3] = float(v >> 30);
      break;
    }
    default: break;
  }
}

uint32_t DeclTypeBytes(uint32_t type) {
  switch (type & 0x3F) {
    case 0x24: case 0x06: case 0x19: case 0x1F: case 0x21: case 0x07: return 4;
    case 0x25: case 0x1A: case 0x20: case 0x22: return 8;
    case 0x39: return 12;
    case 0x26: case 0x23: return 16;
    default: return 4;
  }
}

}  // namespace

EngineBridge& EngineBridge::Get() {
  static EngineBridge bridge;
  return bridge;
}

void EngineBridge::Initialize(RenderMode mode, bool trace, uint8_t* guest_base) {
  mode_ = mode;
  trace_ = trace;
  if (guest_base) guest_base_ = guest_base;
  REXLOG_INFO("nplus: engine bridge in {} mode{}", mode == RenderMode::kNative ? "native" : "xenos",
              trace ? ", tracing engine calls" : "");
}

void EngineBridge::TraceCall(const char* name, uint32_t address, const uint64_t args[4]) {
  std::lock_guard lock(mutex_);
  uint32_t& n = trace_counts_[address];
  if (n++ >= 64) return;
  std::string strs;
  auto* ts = rex::kernel::ThreadState::Get();
  auto* space = ts ? ts->GetAddressSpace() : nullptr;
  for (int i = 0; i < 4 && space; ++i) {
    uint32_t a = uint32_t(args[i]);
    if (a < 0x10000) continue;
    std::string s;
    const char* page = nullptr;
    bool ok = true;
    for (uint32_t k = 0; k < 96; ++k) {
      uint32_t x = a + k;
      if (k == 0 || (x & 0xFFF) == 0) {
        page = space->TryTranslateVirtual<const char*>(x & ~0xFFFu);
        if (!page) { ok = false; break; }
      }
      unsigned char c = static_cast<unsigned char>(page[x & 0xFFF]);
      if (!c) break;
      if (c < 0x20 || c > 0x7E) { ok = false; break; }
      s += char(c);
    }
    if (ok && s.size() >= 3) strs += " r" + std::to_string(3 + i) + "=\"" + s + "\"";
  }
  REXLOG_INFO("nplus trace: {} ({:08X}) r3={:08X} r4={:08X} r5={:08X} r6={:08X}{}", name, address,
              uint32_t(args[0]), uint32_t(args[1]), uint32_t(args[2]), uint32_t(args[3]), strs);
}

// ---------------------------------------------------------------- guest memory

const uint8_t* EngineBridge::Virt(uint32_t addr) const { return guest_base_ + addr; }

const uint8_t* EngineBridge::Phys(uint32_t addr) const {
  static uint8_t* physical = nullptr;
  if (!physical) {
    auto* ts = rex::kernel::ThreadState::Get();
    if (ts && ts->GetAddressSpace()) physical = ts->GetAddressSpace()->GetPhysicalMembase();
  }
  if (!physical) return nullptr;
  // Addresses in the 0xE0000000 range (4 KB pages) sit 4 KB further along in
  // physical memory: the console's MmGetPhysicalAddress adds 0x1000 there,
  // and vertex fetch constants keep the full 32-bit address. Seen on the
  // level geometry's vertex buffer.
  const uint32_t offset = addr >= 0xE0000000u ? 0x1000u : 0u;
  return physical + (((addr & 0x1FFFFFFFu) + offset) & 0x1FFFFFFFu);
}

uint32_t EngineBridge::Load32(uint32_t addr) const { return addr ? Be32(Virt(addr)) : 0; }

// ---------------------------------------------------------------- FXL

// Port of FXL's GetParameterHandle (0x822F5AD8): searches the effect's local
// names, then the pool's shared names, and builds the handle the same way.
uint32_t EngineBridge::FxlHandle(uint32_t fxl, const std::string& name) const {
  using namespace hooks;
  for (uint32_t pool = 0; pool < 2; ++pool) {
    uint32_t entries = pool ? Load32(Load32(fxl + kFxlSharedEntriesPP)) : Load32(fxl + kFxlLocalEntries);
    uint32_t count = Load32(fxl + (pool ? kFxlSharedCount : kFxlLocalCount));
    uint32_t names = pool ? Load32(Load32(fxl + kFxlSharedNamesPP)) : Load32(fxl + kFxlLocalNames);
    if (!entries || !names || count > 4096) continue;
    const char* p = reinterpret_cast<const char*>(Virt(names));
    uint32_t found = UINT32_MAX;
    for (uint32_t i = 0; i < count; ++i) {
      size_t len = std::strlen(p);
      if (name == std::string_view(p, len)) {
        found = i;
        break;
      }
      p += len + 1;
    }
    if (found == UINT32_MAX) continue;
    uint32_t e = entries + 8;
    for (uint32_t k = 0; k < found; ++k) {
      uint32_t dw0 = Load32(e);
      uint32_t step = (dw0 & 3) == 0 ? 1 : Be16(Virt(e + 6));
      e += step * 8;
    }
    uint32_t r10 = (e - entries) >> 3;
    uint32_t cnt = 0;
    for (uint32_t j = 0, e2 = entries + 8; r10 > 1 && j < r10 - 1; ++j, e2 += 8)
      if ((Load32(e2) & 3) == 0) ++cnt;
    uint32_t h = (((r10 << 17) | cnt) << 1) | pool;
    if (h) return h;
  }
  return 0;
}

// Address computation of FXL's SetVector / SetMatrix.
const uint8_t* EngineBridge::FxlData(uint32_t fxl, uint32_t h) const {
  using namespace hooks;
  const bool shared = h & 1;
  uint32_t entries = shared ? Load32(Load32(fxl + kFxlSharedEntriesPP)) : Load32(fxl + kFxlLocalEntries);
  uint32_t data = shared ? Load32(Load32(fxl + kFxlSharedDataPP)) : Load32(fxl + kFxlLocalData);
  if (!entries || !data) return nullptr;
  uint32_t entry = entries + ((h >> 15) & 0x1FFF8u);
  uint32_t offset = (Load32(entry + 4) << 4) & 0xFFFF0u;
  return Virt(data + offset);
}

void EngineBridge::ReadConstants(const NativeEffect& e, std::vector<uint8_t>& out) const {
  out = e.effect->defaults;
  for (size_t i = 0; i < e.effect->params.size(); ++i) {
    const uint32_t h = e.param_handles[i];
    if (!h) continue;
    const fx::Param& p = e.effect->params[i];
    const uint8_t* d = FxlData(e.fxl, h);
    if (!d || p.offset + p.size > out.size()) continue;
    uint8_t* dst = out.data() + p.offset;
    auto put = [&](uint32_t off, float v) { std::memcpy(dst + off, &v, 4); };
    switch (p.cls) {
      case fx::ParamClass::kMatrix:
        if (p.elements == 0) {
          // FXL keeps matrices transposed (one column per register); the
          // converted shaders read rows (-Zpr).
          for (uint32_t r = 0; r < p.rows; ++r)
            for (uint32_t c = 0; c < p.cols; ++c) put(r * 16 + c * 4, BeF(d + c * 16 + r * 4));
        }
        break;
      case fx::ParamClass::kScalar:
      case fx::ParamClass::kVector: {
        const uint32_t n = std::max(1u, p.elements);
        for (uint32_t el = 0; el < n; ++el)
          for (uint32_t c = 0; c < p.cols; ++c) {
            float v = BeF(d + el * 16 + c * 4);
            if (p.type == "int" || p.type == "bool") {
              int32_t iv = int32_t(std::lround(v));
              std::memcpy(dst + el * 16 + c * 4, &iv, 4);
            } else {
              put(el * 16 + c * 4, v);
            }
          }
        break;
      }
      case fx::ParamClass::kStruct:
        break;  // the smoke impulse array keeps its defaults
    }
  }
}

// Effect::SetTexture (0x822F6570) stores the D3D texture in the data slot
// of the *sampler* parameter, which is read first. Samplers bound only by
// register (Font.fx) are set straight on the device; for those the bridge
// tracks what each fetch constant holds (see OnSetTexture).
void EngineBridge::ReadTextures(const NativeEffect& e, std::array<gfx::Texture*, 16>& out) {
  out.fill(nullptr);
  for (size_t i = 0; i < e.effect->samplers.size(); ++i) {
    const fx::Sampler& s = e.effect->samplers[i];
    if (s.slot >= 16) continue;
    uint32_t tex = 0;
    if (const uint32_t h = e.texture_handles[i])
      if (const uint8_t* d = FxlData(e.fxl, h)) tex = Be32(d);
    if (!tex) tex = fetch_textures_[s.slot];
    if (tex) out[s.slot] = TextureFromGuest(tex);
  }
}

// D3DDevice_SetTexture only rewrites the sampler's fetch constant when the
// texture is non-null; binding null clears the device pointer but the GPU
// keeps sampling the previous texture. FXL's Commit binds null for Font's
// register-only samplers right after the font renderer binds its glyph
// pages, so the same "sticky" behaviour is needed here.
void EngineBridge::OnSetTexture(uint32_t sampler, uint32_t texture) {
  if (sampler < fetch_textures_.size() && texture) fetch_textures_[sampler] = texture;
}

// ---------------------------------------------------------------- textures

// FNV-1a over up to 64 evenly spaced dwords of the base level.
uint64_t EngineBridge::SampleTexture(const uint32_t fetch[6]) const {
  const uint32_t base = fetch[1] & 0xFFFFF000u;
  const uint32_t w = (fetch[2] & 0x1FFF) + 1, h = ((fetch[2] >> 13) & 0x1FFF) + 1;
  const uint32_t bytes = std::min<uint32_t>(w * h * 4, 64u << 20);
  const uint8_t* p = Phys(base);
  if (!p || bytes < 4) return 0;
  uint64_t hash = 0xcbf29ce484222325ull;
  const uint32_t step = std::max<uint32_t>(4, (bytes / 64) & ~3u);
  for (uint32_t off = 0; off + 4 <= bytes; off += step) {
    uint32_t v;
    std::memcpy(&v, p + off, 4);
    hash = (hash ^ v) * 0x100000001b3ull;
  }
  return hash;
}

gfx::Texture* EngineBridge::TextureFromGuest(uint32_t tex) {
  if (tex < 0x10000) return nullptr;
  if (texture_fetch_offset_ < 0) {
    // Find the GPU fetch constant in the D3D texture header: dword0 of a
    // texture fetch has type 2 in its low bits; dword1 holds the format.
    static const int candidates[] = {hooks::kTextureFetchOffset, 0x20, 0x18, 0x24, 0x28, 0x2C, 0x30, 0x14};
    for (int off : candidates) {
      uint32_t d0 = Load32(tex + off), d1 = Load32(tex + off + 4), d2 = Load32(tex + off + 8);
      uint32_t w = (d2 & 0x1FFF) + 1, hgt = ((d2 >> 13) & 0x1FFF) + 1;
      if ((d0 & 3) == 2 && gfx::MapTextureFormat(d1 & 0x3F).format != plume::RenderFormat::UNKNOWN &&
          w <= 4096 && hgt <= 4096) {
        texture_fetch_offset_ = off;
        REXLOG_INFO("nplus: texture fetch constant at +{:#x} (first texture {}x{}, format {})", off, w, hgt, d1 & 0x3F);
        break;
      }
    }
    if (texture_fetch_offset_ < 0) {
      if (unsupported_logged_++ < 4) REXLOG_WARN("nplus: no texture fetch constant found in texture {:08X}", tex);
      return nullptr;
    }
  }
  uint32_t fetch[6];
  for (int i = 0; i < 6; ++i) fetch[i] = Load32(tex + uint32_t(texture_fetch_offset_) + i * 4);
  // Filled on the GPU by a Resolve: the native target holds the texels, the
  // guest copy is never written. Valid while the texture keeps its fetch.
  if (auto r = resolved_.find(tex); r != resolved_.end()) {
    if (std::memcmp(r->second.fetch, fetch, sizeof(fetch)) == 0) return r->second.rt;
    gfx::Renderer::Get().DestroyTexture(r->second.rt);
    resolved_.erase(r);
  }
  // The game recycles texture objects and memory (splash screens, loaded
  // images), so a cached copy is valid only while the whole fetch constant and
  // a sample of the texels match. The texels are re-sampled once per frame.
  auto it = textures_.find(tex);
  if (it != textures_.end() && std::memcmp(it->second.fetch, fetch, sizeof(fetch)) == 0) {
    CachedTexture& c = it->second;
    if (c.checked_frame == frames_) return c.texture;
    c.checked_frame = frames_;
    if (SampleTexture(fetch) == c.content) return c.texture;
  }
  if (it != textures_.end() && it->second.texture) gfx::Renderer::Get().DestroyTexture(it->second.texture);
  HostTextureData data = ReadGuestTexture(fetch, Phys(0));
  CachedTexture c;
  std::memcpy(c.fetch, fetch, sizeof(fetch));
  c.content = SampleTexture(fetch);
  c.checked_frame = frames_;
  if (data.ok) {
    auto& r = gfx::Renderer::Get();
    c.texture = r.CreateTexture(data.width, data.height, uint32_t(data.levels.size()), data.format.format);
    for (uint32_t i = 0; i < data.levels.size(); ++i)
      r.UploadTexture(c.texture, i, data.levels[i].data.data(), data.levels[i].row_pitch, data.levels[i].rows);
  } else if (unsupported_logged_++ < 16) {
    REXLOG_WARN("nplus: texture {:08X} not converted (format {}, dimension {})", tex, fetch[1] & 0x3F,
                (fetch[5] >> 9) & 3);
  }
  textures_[tex] = c;
  return c.texture;
}

// ---------------------------------------------------------------- effects and state

void EngineBridge::OnEffectLoaded(uint32_t engine_effect, const std::string& path) {
  const uint32_t fxl = Load32(engine_effect);
  if (!fxl) return;
  auto e = std::make_unique<NativeEffect>();
  e->fxl = fxl;
  e->path = path;
  e->effect = gfx::Renderer::Get().IsReady() ? gfx::Renderer::Get().Effects().FindByName(path) : nullptr;
  if (!e->effect) {
    if (mode_ == RenderMode::kNative) REXLOG_WARN("nplus: no converted effect for {}", path);
    std::lock_guard lock(mutex_);
    effects_[fxl] = std::move(e);
    return;
  }
  for (auto& p : e->effect->params) e->param_handles.push_back(FxlHandle(fxl, p.name));
  for (auto& s : e->effect->samplers) {
    uint32_t h = FxlHandle(fxl, s.name);
    e->texture_handles.push_back(h ? h : FxlHandle(fxl, s.texture_param));
  }
  for (auto& t : e->effect->techniques)
    for (auto& p : t.passes) e->passes.emplace_back(&t, &p);
  size_t found = std::count_if(e->param_handles.begin(), e->param_handles.end(), [](uint32_t h) { return h != 0; });
  REXLOG_INFO("nplus: effect {} -> {} (FXL {:08X}, {}/{} parameters, {} passes)", path, e->effect->name, fxl, found,
              e->param_handles.size(), e->passes.size());
  std::lock_guard lock(mutex_);
  effects_[fxl] = std::move(e);
}

void EngineBridge::OnBeginPass(uint32_t fxl, uint32_t pass_ptr) {
  Flush();
  cur_effect_ = nullptr;
  cur_pass_ = nullptr;
  std::lock_guard lock(mutex_);
  auto it = effects_.find(fxl);
  if (it == effects_.end() || !it->second->effect) return;
  const NativeEffect& e = *it->second;
  uint32_t passes = Load32(fxl + hooks::kFxlPasses);
  uint32_t index = (pass_ptr - passes) / hooks::kFxlPassStride;
  if (pass_ptr < passes || index >= e.passes.size()) {
    if (unsupported_logged_++ < 8) REXLOG_WARN("nplus: {} pass index {} out of range", e.path, index);
    return;
  }
  cur_effect_ = &e;
  cur_pass_ = e.passes[index].second;
}

void EngineBridge::OnEndPass(uint32_t) {
  Flush();
  cur_effect_ = nullptr;
  cur_pass_ = nullptr;
}

void EngineBridge::OnSetStreamSource(uint32_t stream, uint32_t vb, uint32_t offset, uint32_t stride) {
  Flush();
  if (stream != 0) return;
  vb_ = vb;
  vb_offset_ = offset;
  vb_stride_ = stride;
}

namespace {
// Render target formats by GPU texture format (low 6 bits of the D3DFORMAT).
plume::RenderFormat SurfaceFormat(uint32_t gpu_format, bool& image) {
  image = false;
  switch (gpu_format) {
    case 6: image = true; return plume::RenderFormat::R8G8B8A8_UNORM;          // 8_8_8_8
    case 26: return plume::RenderFormat::R16G16B16A16_UNORM;                     // 16_16_16_16
    case 31: return plume::RenderFormat::R16G16_FLOAT;                           // 16_16_FLOAT
    case 32: return plume::RenderFormat::R16G16B16A16_FLOAT;                     // 16_16_16_16_FLOAT
    case 36: return plume::RenderFormat::R32_FLOAT;                              // 32_FLOAT
    case 37: return plume::RenderFormat::R32G32_FLOAT;                           // 32_32_FLOAT
    case 38: return plume::RenderFormat::R32G32B32A32_FLOAT;                     // 32_32_32_32_FLOAT
    default: return plume::RenderFormat::UNKNOWN;
  }
}
}  // namespace

void EngineBridge::OnSetRenderTarget(uint32_t index, uint32_t surface, uint32_t call_site) {
  Flush();
  if (index != 0) return;
  if (call_site == hooks::kMainRenderTargetCallSite) main_surface_ = surface;
  target_is_main_ = !main_surface_ || surface == main_surface_;
  surface_ = target_is_main_ ? 0 : surface;
  target_ = nullptr;
  view_valid_ = false;
  if (!Native()) return;
  if (surface_) {
    const uint32_t size = Load32(surface + hooks::kSurfaceSize);
    const uint32_t w = ((size >> 18) & 0x3FFF) + 1, h = ((size >> 3) & 0x7FFF) + 1;
    const uint32_t fmt = Load32(surface + hooks::kSurfaceFormat) & 0x3F;
    bool image = false;
    const plume::RenderFormat format = SurfaceFormat(fmt, image);
    if (format == plume::RenderFormat::UNKNOWN || w > 4096 || h > 4096) {
      if (unsupported_logged_++ < 8)
        REXLOG_INFO("nplus: offscreen surface {:08X} ({}x{}, format {}) not supported: its draws are skipped",
                    surface, w, h, fmt);
      surface_ = 0;
    } else {
      Surface& s = surfaces_[surface];
      if (s.rt && (s.width != w || s.height != h || s.format != fmt)) {
        gfx::Renderer::Get().DestroyTexture(s.rt);
        s.rt = nullptr;
      }
      if (!s.rt) {
        s.rt = gfx::Renderer::Get().CreateRenderTarget(w, h, format, image);
        s.width = w, s.height = h, s.format = fmt;
        static uint32_t logged = 0;
        if (logged++ < 8) REXLOG_INFO("nplus: offscreen surface {:08X}: {}x{} format {}", surface, w, h, fmt);
      }
      target_ = s.rt;
    }
  }
  BindTarget();
}

void EngineBridge::BindTarget() {
  if (!Native() || !frame_open_) return;
  gfx::Renderer::Get().SetRenderTarget(target_);
}

void EngineBridge::OnResolve(uint32_t dest) {
  Flush();
  if (!Native() || !surface_ || !target_ || dest < 0x10000) return;
  if (texture_fetch_offset_ < 0) TextureFromGuest(dest);  // finds the fetch constant offset
  if (texture_fetch_offset_ < 0) return;
  // The texture takes over the target that holds the image; the surface gets
  // the texture's previous one (or a fresh one), so a surface that renders a
  // new image every frame reuses two targets instead of copying.
  Resolved& r = resolved_[dest];
  for (int i = 0; i < 6; ++i) r.fetch[i] = Load32(dest + uint32_t(texture_fetch_offset_) + i * 4);
  gfx::Texture* previous = r.rt;
  r.rt = target_;
  Surface& s = surfaces_[surface_];
  if (previous && previous != target_ && previous->game_width == s.width && previous->game_height == s.height &&
      previous->format == target_->format) {
    s.rt = previous;
  } else {
    if (previous && previous != target_) gfx::Renderer::Get().DestroyTexture(previous);
    s.rt = gfx::Renderer::Get().CreateRenderTarget(s.width, s.height, target_->format, target_->scaled);
  }
  target_ = s.rt;
  BindTarget();
}

EngineBridge::ViewState EngineBridge::CurrentView(uint32_t device) const {
  ViewState v;
  const uint8_t* p = Virt(device + hooks::kDeviceViewport);
  for (int i = 0; i < 6; ++i) v.viewport[i] = BeF(p + i * 4);
  const uint32_t tl = Load32(device + hooks::kDeviceWindowScissorTL);
  const uint32_t br = Load32(device + hooks::kDeviceWindowScissorBR);
  v.scissor = true;
  v.rect[0] = int32_t(tl & 0x7FFF);
  v.rect[1] = int32_t((tl >> 16) & 0x7FFF);
  v.rect[2] = int32_t(br & 0x7FFF);
  v.rect[3] = int32_t((br >> 16) & 0x7FFF);
  return v;
}

void EngineBridge::ApplyView(const ViewState& v) {
  if (view_valid_ && v == applied_view_) return;
  float mn = v.viewport[4], mx = v.viewport[5];
  if (!(mn >= 0.0f && mn <= 1.0f)) mn = 0.0f;
  if (!(mx >= 0.0f && mx <= 1.0f)) mx = 1.0f;
  if (!(v.viewport[2] > 0.0f && v.viewport[3] > 0.0f && v.viewport[2] <= 8192.0f && v.viewport[3] <= 8192.0f)) return;
  gfx::Renderer::Get().SetViewport(v.viewport[0], v.viewport[1], v.viewport[2], v.viewport[3], mn, mx,
                                   v.scissor ? v.rect : nullptr);
  applied_view_ = v;
  view_valid_ = true;
}

void EngineBridge::OnClear(uint32_t color_ptr, float z) {
  Flush();
  if (!Native() || !DrawsAllowed()) return;
  float c[4] = {0, 0, 0, 1};
  if (color_ptr)
    for (int i = 0; i < 4; ++i) c[i] = BeF(Virt(color_ptr + i * 4));
  // N+ clears with z = 0 through an engine-specific ClearF whose flag
  // layout differs from the stock D3D one, and no pass in the game writes
  // depth (all test LESS_EQUAL against the cleared value). On hardware the
  // draws pass, so the native buffer is cleared to the far plane.
  (void)z;
  mods::LevelColours::Get().ApplyClear(c);
  // The press start screen draws its own backdrop; the menu's demo panels
  // clear the whole screen each, which would wipe it (depth still clears).
  const bool colour = !(target_is_main_ && mods::PressStart::Get().Showing());
  gfx::Renderer::Get().Clear(c, colour, true, 1.0f);
}

void EngineBridge::OnClearPacked(uint32_t argb) {
  Flush();
  if (!Native() || !DrawsAllowed()) return;
  float c[4] = {float((argb >> 16) & 0xFF) / 255.0f, float((argb >> 8) & 0xFF) / 255.0f,
                float(argb & 0xFF) / 255.0f, float(argb >> 24) / 255.0f};
  mods::LevelColours::Get().ApplyClear(c);
  // The press start screen draws its own backdrop; the menu's demo panels
  // clear the whole screen each, which would wipe it (depth still clears).
  const bool colour = !(target_is_main_ && mods::PressStart::Get().Showing());
  gfx::Renderer::Get().Clear(c, colour, true, 1.0f);
}

std::vector<VertexElement> EngineBridge::CurrentDecl(uint32_t device) const {
  std::vector<VertexElement> out;
  uint32_t decl = Load32(device + hooks::kDeviceVertexDeclaration);
  if (!decl) return out;
  uint32_t count = Load32(decl + hooks::kDeclCount);
  if (count > 16) return out;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* e = Virt(decl + hooks::kDeclElements + i * 12);
    if (Be16(e) != 0) continue;  // stream 0 only
    VertexElement v;
    v.offset = Be16(e + 2);
    v.type = Be32(e + 4);
    v.usage = e[9];
    v.usage_index = e[10];
    out.push_back(v);
  }
  return out;
}

void EngineBridge::OnBeginVertices(uint32_t device, uint32_t prim, uint32_t count, uint32_t stride, uint32_t write_ptr) {
  Flush();
  if (!Native() || !frame_open_ || !write_ptr) return;
  if (!TargetDrawable()) { ++stats_.offscreen; return; }
  if (!cur_effect_ || !cur_pass_) { ++stats_.no_effect; return; }
  pending_.active = true;
  pending_.prim = prim;
  pending_.count = count;
  pending_.stride = stride;
  pending_.data = write_ptr;
  pending_.effect = cur_effect_;
  pending_.pass = cur_pass_;
  ReadConstants(*cur_effect_, pending_.constants);
  ReadTextures(*cur_effect_, pending_.textures);
  pending_.decl = CurrentDecl(device);
  pending_.view = CurrentView(device);
}

void EngineBridge::Flush() {
  if (!pending_.active) return;
  pending_.active = false;
  if (!Native() || !frame_open_) return;
  ApplyView(pending_.view);
  Submit(*pending_.effect, *pending_.pass, pending_.constants, pending_.textures, pending_.decl, pending_.prim,
         Virt(pending_.data), pending_.stride, pending_.count);
}

void EngineBridge::OnDrawVertices(uint32_t device, uint32_t prim, uint32_t start, uint32_t count) {
  Flush();
  if (!Native() || !frame_open_) return;
  if (!TargetDrawable()) { ++stats_.offscreen; return; }
  if (!cur_effect_ || !cur_pass_) { ++stats_.no_effect; return; }
  if (!vb_ || !vb_stride_) { ++stats_.unsupported; return; }
  uint32_t fetch0 = Load32(vb_ + hooks::kVertexBufferFetch);
  const uint8_t* base = Phys(fetch0 & ~3u);
  if (!base) return;
  std::vector<uint8_t> constants;
  std::array<gfx::Texture*, 16> textures{};
  ReadConstants(*cur_effect_, constants);
  ReadTextures(*cur_effect_, textures);
  ApplyView(CurrentView(device));
  Submit(*cur_effect_, *cur_pass_, constants, textures, CurrentDecl(device), prim,
         base + vb_offset_ + size_t(start) * vb_stride_, vb_stride_, count);
}

void EngineBridge::Submit(const NativeEffect& e, const fx::Pass& pass, const std::vector<uint8_t>& constants,
                          const std::array<gfx::Texture*, 16>& textures, const std::vector<VertexElement>& decl,
                          uint32_t prim, const uint8_t* vertices, uint32_t stride, uint32_t count) {
  if (decl.empty() || !vertices || count == 0 || count > 1u << 20) return;
  // Host vertices: 4 floats per attribute.
  const uint32_t attrs = uint32_t(decl.size());
  const uint32_t host_stride = attrs * 16;
  uint32_t out_count = count;
  index_scratch_.clear();
  RenderPrimitiveTopology topo;
  switch (prim) {
    case 1: topo = RenderPrimitiveTopology::POINT_LIST; break;
    case 2: topo = RenderPrimitiveTopology::LINE_LIST; break;
    case 3: topo = RenderPrimitiveTopology::LINE_STRIP; break;
    case 4: topo = RenderPrimitiveTopology::TRIANGLE_LIST; break;
    case 5: topo = RenderPrimitiveTopology::TRIANGLE_FAN; break;
    case 6: topo = RenderPrimitiveTopology::TRIANGLE_STRIP; break;
    case 8:   // rect list: 3 corners per rectangle, the 4th is synthesized below
    case 13:  // quad list
      topo = RenderPrimitiveTopology::TRIANGLE_LIST;
      break;
    default:
      ++stats_.unsupported;
      if (unsupported_logged_++ < 8) REXLOG_WARN("nplus: primitive type {} not supported", prim);
      return;
  }
  const bool rects = prim == 8;
  if (rects) out_count = count / 3 * 4;
  scratch_.assign(size_t(out_count) * attrs * 4, 0.0f);
  auto vtx = [&](uint32_t v) { return &scratch_[size_t(v) * attrs * 4]; };
  if (!rects) {
    for (uint32_t v = 0; v < count; ++v)
      for (uint32_t a = 0; a < attrs; ++a)
        DecodeAttribute(decl[a].type, vertices + size_t(v) * stride + decl[a].offset, vtx(v) + a * 4);
  } else {
    for (uint32_t r = 0; r < count / 3; ++r) {
      float* q[4] = {vtx(r * 4), vtx(r * 4 + 1), vtx(r * 4 + 2), vtx(r * 4 + 3)};
      for (uint32_t k = 0; k < 3; ++k)
        for (uint32_t a = 0; a < attrs; ++a)
          DecodeAttribute(decl[a].type, vertices + size_t(r * 3 + k) * stride + decl[a].offset, q[k] + a * 4);
      // The corner opposite the longest side is the right angle; the 4th
      // vertex mirrors it across the diagonal.
      auto d2 = [&](float* a, float* b) { float dx = a[0] - b[0], dy = a[1] - b[1]; return dx * dx + dy * dy; };
      float l01 = d2(q[0], q[1]), l02 = d2(q[0], q[2]), l12 = d2(q[1], q[2]);
      int c = l12 >= l01 && l12 >= l02 ? 0 : (l02 >= l01 ? 1 : 2);
      int a = (c + 1) % 3, b = (c + 2) % 3;
      for (uint32_t i = 0; i < attrs * 4; ++i) q[3][i] = q[a][i] + q[b][i] - q[c][i];
      index_scratch_.insert(index_scratch_.end(), {r * 4 + uint32_t(a), r * 4 + uint32_t(c), r * 4 + uint32_t(b),
                                                   r * 4 + uint32_t(a), r * 4 + uint32_t(b), r * 4 + 3});
    }
  }
  if (prim == 13)
    for (uint32_t q = 0; q + 3 < count; q += 4) index_scratch_.insert(index_scratch_.end(), {q, q + 1, q + 2, q, q + 2, q + 3});

  gfx::DrawCall dc;
  dc.effect = e.effect;
  dc.pass = &pass;
  dc.constants = constants.data();
  dc.textures = textures;
  for (auto& s : e.effect->samplers) {
    if (s.slot >= 16) continue;
    // Start from D3D's default sampler state (point, no mip blending, wrap);
    // the effect's sampler_state block overrides it. Font.fx declares bare
    // samplers, and linear filtering there bleeds neighbouring glyphs in.
    gfx::SamplerState st;
    st.min = st.mag = plume::RenderFilter::NEAREST;
    st.mip = plume::RenderMipmapMode::NEAREST;
    auto get = [&](const char* k) { auto it = s.states.find(k); return it == s.states.end() ? std::string() : it->second; };
    auto filt = [](const std::string& v) { return v == "point" ? plume::RenderFilter::NEAREST : plume::RenderFilter::LINEAR; };
    auto addr = [](const std::string& v) {
      if (v == "clamp") return plume::RenderTextureAddressMode::CLAMP;
      if (v == "mirror") return plume::RenderTextureAddressMode::MIRROR;
      if (v == "border") return plume::RenderTextureAddressMode::BORDER;
      return plume::RenderTextureAddressMode::WRAP;
    };
    if (!get("minfilter").empty()) st.min = filt(get("minfilter"));
    if (!get("magfilter").empty()) st.mag = filt(get("magfilter"));
    if (get("mipfilter") == "linear") st.mip = plume::RenderMipmapMode::LINEAR;
    if (!get("addressu").empty()) st.u = addr(get("addressu"));
    if (!get("addressv").empty()) st.v = addr(get("addressv"));
    st.anisotropic = st.min == plume::RenderFilter::LINEAR;
    dc.samplers[s.slot] = st;
  }
  for (uint32_t a = 0; a < attrs; ++a) dc.layout.push_back({UsageName(decl[a].usage), decl[a].usage_index, a * 16, 4});
  dc.vertices = scratch_.data();
  dc.vertex_stride = host_stride;
  dc.vertex_count = out_count;
  dc.topology = topo;
  if (!index_scratch_.empty()) {
    dc.indices32 = index_scratch_.data();
    dc.index_count = uint32_t(index_scratch_.size());
  }
  // The press start screen: only the menu's big demo panel, full screen.
  bool press_start = false;
  if (target_is_main_) {
    bool sc = false;
    int32_t sr[4] = {};
    const int f = mods::PressStart::Get().FilterDraw(dc, applied_view_.scissor, applied_view_.rect, sc, sr);
    if (f == mods::PressStart::kSkip) return;
    if (f >= mods::PressStart::kShow) {
      press_start = true;
      ViewState view = applied_view_;
      view.viewport[0] = view.viewport[1] = 0, view.viewport[2] = 1280, view.viewport[3] = 720;
      view.scissor = sc;
      std::memcpy(view.rect, sr, sizeof(sr));
      if (f == mods::PressStart::kShowBackdrop) {  // the whole screen, then the draw's own window
        ViewState whole = view;
        whole.scissor = false;
        ApplyView(whole);
        mods::PressStart::Get().DrawBackdrop();
      }
      ApplyView(view);
    }
  }
  if (trace_ && frames_ == kDumpFrame) {
    float mn[2] = {1e30f, 1e30f}, mx[2] = {-1e30f, -1e30f};
    for (uint32_t v = 0; v < out_count; ++v)
      for (int k = 0; k < 2; ++k) mn[k] = std::min(mn[k], vtx(v)[k]), mx[k] = std::max(mx[k], vtx(v)[k]);
    float m[4] = {};
    if (constants.size() >= 16) std::memcpy(m, constants.data(), 16);
    const auto& v = applied_view_;
    REXLOG_INFO("nplus frame dump #{}: {}/{} prim {} n {} pos [{:.1f},{:.1f}]-[{:.1f},{:.1f}] vp {:.0f},{:.0f} {:.0f}x{:.0f} "
                "sc {},{}-{},{} tex0 {} c0 {:.4f} {:.4f} {:.4f} {:.4f}",
                stats_.drawn, e.effect->name, pass.name, prim, count, mn[0], mn[1], mx[0], mx[1], v.viewport[0],
                v.viewport[1], v.viewport[2], v.viewport[3], v.rect[0], v.rect[1], v.rect[2], v.rect[3],
                textures[0] ? "yes" : "no", m[0], m[1], m[2], m[3]);
  }
  // Death styles draw their decals and particles right after the tiles
  // (seen here before the level colours recolour them), with the tiles' view.
  // Level replays too.
  if (target_is_main_) {
    const bool tiles = mods::LevelColours::IsTilePass(dc);
    if (tiles) tile_view_ = applied_view_, mods::Replays::Get().OnTiles(dc);
    const bool deaths = mods::Deaths::Get().BeforeAnyDraw(dc);
    const bool replay = !tiles && mods::Replays::Get().OverlayDue();
    if (deaths || replay) {
      const ViewState cur = applied_view_;
      ApplyView(tile_view_);
      if (replay) mods::Replays::Get().DrawOverlay();
      if (deaths) mods::Deaths::Get().DrawOverlay();
      ApplyView(cur);
    }
  }
  // Level colour schemes: the tiles, their shadow and the background.
  static std::vector<uint8_t> level_constants;  // render thread only
  mods::LevelColours::Get().Apply(dc, level_constants);
  ++stats_.drawn;
  // Animated costume parts, then trails, right before the ninja (mods/).
  if (e.effect->name == "RenderBatchEffect") {
    int32_t pos = -1, colour = -1;
    for (uint32_t a = 0; a < attrs; ++a) {
      if (decl[a].usage == 0 && pos < 0) pos = int32_t(a * 4);          // POSITION
      if (decl[a].usage == 10 && colour < 0) colour = int32_t(a * 4);   // COLOR
    }
    if (pos >= 0) {
      if (press_start) mods::PressStart::Get().Recolour(dc, scratch_.data(), uint32_t(pos), colour);
      mods::Costumes::Get().BeforeDraw(dc, scratch_.data(), uint32_t(pos), colour);
      // Trails only on the playfield: the main menu's demo replays draw into
      // small panels (a narrow viewport or scissor), so they go without.
      const ViewState& v = applied_view_;
      const bool playfield = target_is_main_ && v.viewport[2] >= 960.0f &&
                             (!v.scissor || v.rect[2] - v.rect[0] >= 960);
      if (playfield && mods::Trails::Get().Style() != mods::TrailStyle::kOff)
        mods::Trails::Get().BeforeDraw(dc, uint32_t(pos), colour);
      // Every attempt at a level is recorded for its replay.
      if (playfield && !press_start) mods::Replays::Get().OnBody(dc, scratch_.data(), uint32_t(pos), colour);
      // A dying ninja's body: its death style may change or hide it.
      if (playfield && !mods::Deaths::Get().BeforeBody(dc, scratch_.data(), uint32_t(pos), colour)) return;
      // Capes, fringe and the like on themed skins: behind the body now,
      // in front of it right after.
      mods::Dangles::Get().BeforeDraw(dc, scratch_.data(), uint32_t(pos), colour);
      gfx::Renderer::Get().Draw(dc);
      mods::Dangles::Get().AfterDraw(dc);
      return;
    }
  }
  gfx::Renderer::Get().Draw(dc);
  mods::LevelColours::Get().AfterDraw(dc);  // the scheme's animated layer, over the background
}

void EngineBridge::OnSwap() {
  Flush();
  ++frames_;
  if (!Native()) return;
  if (trace_ && frames_ == kDumpFrame) REXLOG_INFO("nplus frame dump: frame {} begins", frames_);
  if (frames_ == 600 || (trace_ && frames_ % 600 == 0)) {
    REXLOG_INFO("nplus: native draws over the last frames: {} drawn, {} outside an FXL pass, {} to unsupported offscreen targets, "
                "{} unsupported", stats_.drawn, stats_.no_effect, stats_.offscreen, stats_.unsupported);
    stats_ = {};
  }
  if (frame_open_) {  // the overlays, if nothing came after the tiles
    const bool deaths = mods::Deaths::Get().BeforeAnyDraw({});
    const bool replay = mods::Replays::Get().OverlayDue();
    if (deaths || replay) ApplyView(tile_view_);
    if (replay) mods::Replays::Get().DrawOverlay();
    if (deaths) mods::Deaths::Get().DrawOverlay();
  }
  mods::Trails::Get().OnFrame();
  mods::Deaths::Get().OnFrame();
  mods::Replays::Get().OnFrame(mods::Deaths::Get().LevelHash());
  mods::Dangles::Get().OnFrame();
  auto& r = gfx::Renderer::Get();
  if (frame_open_) {
    mods::AchievementsPage::Get().Draw();  // over the finished frame, when open
    mods::PressStart::Get().Draw();  // over the menu's demo, until start is pressed
    mods::TrailerMode::Get().Draw();  // what trailer mode switched to
    mods::SettingsPages::Get().Draw();
    mods::AchievementToast::Get().Draw();  // unlock pop-ups, over everything
    r.EndFrame();
    frame_open_ = false;
  }
  mods::PressStart::Get().OnFrame();
  mods::TrailerMode::Get().OnFrame();
  frame_open_ = r.BeginFrame();
  view_valid_ = false;
  if (frame_open_) {
    const float clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    r.Clear(clear, true, true, 1.0f);  // the frame starts on the scene
  }
  BindTarget();  // back onto an offscreen surface if one is still bound
}

}  // namespace nplus::d3d

// ======================================================================
// Guest hooks. Each one runs the original recompiled function, so the
// guest's own D3D state stays exactly as the game expects.

using nplus::d3d::EngineBridge;

#define NPLUS_TRACE_HOOK(SYMBOL, ADDR, NAME)                                         \
  REX_EXTERN(__imp__##SYMBOL);                                                       \
  REX_HOOK_RAW(SYMBOL) {                                                             \
    auto& bridge = EngineBridge::Get();                                              \
    bridge.NoteGuestBase(base);                                                      \
    if (bridge.Trace()) {                                                            \
      const uint64_t args[4] = {ctx.r3.u64, ctx.r4.u64, ctx.r5.u64, ctx.r6.u64};     \
      bridge.TraceCall(NAME, ADDR, args);                                            \
    }                                                                                \
    __imp__##SYMBOL(ctx, base);                                                      \
  }

NPLUS_TRACE_HOOK(sub_822D7BF8, 0x822D7BF8, "EffectsManager::LoadEffect")
NPLUS_TRACE_HOOK(sub_822D7FF0, 0x822D7FF0, "EffectsManager::GetTextureSampler")
NPLUS_TRACE_HOOK(sub_822E1B60, 0x822E1B60, "GraphicsEngine::BeginScene")
NPLUS_TRACE_HOOK(sub_822E2648, 0x822E2648, "GraphicsEngine::SetRenderCallback")
NPLUS_TRACE_HOOK(sub_822E3048, 0x822E3048, "GraphicsEngine::DoWorkItem")
NPLUS_TRACE_HOOK(sub_822D1308, 0x822D1308, "TextureManager::LoadTexture")
NPLUS_TRACE_HOOK(sub_822D1678, 0x822D1678, "TextureManager::CreateRenderTarget")
NPLUS_TRACE_HOOK(sub_822D1E38, 0x822D1E38, "TextureManager::LoadPTCTexture")

// Effect::LoadEffect(this, path, pool): FXL-compiles the .fx and stores the FXLEffect* at this+0.
REX_EXTERN(__imp__sub_822F6340);
REX_HOOK_RAW(sub_822F6340) {
  auto& bridge = EngineBridge::Get();
  bridge.NoteGuestBase(base);
  const uint32_t self = ctx.r3.u32;
  std::string path;
  if (ctx.r4.u32) path = reinterpret_cast<const char*>(base + ctx.r4.u32);
  __imp__sub_822F6340(ctx, base);
  bridge.OnEffectLoaded(self, path);
}

// FXL BeginPass internals (fxl, pass*): every pass of every effect comes through here.
REX_EXTERN(__imp__sub_822F5618);
REX_HOOK_RAW(sub_822F5618) {
  EngineBridge::Get().NoteGuestBase(base);
  EngineBridge::Get().OnBeginPass(ctx.r3.u32, ctx.r4.u32);
  __imp__sub_822F5618(ctx, base);
}

// FXL EndPass (fxl).
REX_EXTERN(__imp__sub_822F6050);
REX_HOOK_RAW(sub_822F6050) {
  EngineBridge::Get().NoteGuestBase(base);
  EngineBridge::Get().OnEndPass(ctx.r3.u32);
  __imp__sub_822F6050(ctx, base);
}

// D3DDevice SetStreamSource(device, stream, vb, offset, stride).
REX_EXTERN(__imp__sub_82270940);
REX_HOOK_RAW(sub_82270940) {
  EngineBridge::Get().NoteGuestBase(base);
  EngineBridge::Get().OnSetStreamSource(ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  __imp__sub_82270940(ctx, base);
}

// D3DDevice SetRenderTarget(device, index, surface).
REX_EXTERN(__imp__sub_82270BB8);
REX_HOOK_RAW(sub_82270BB8) {
  EngineBridge::Get().NoteGuestBase(base);
  EngineBridge::Get().OnSetRenderTarget(ctx.r4.u32, ctx.r5.u32, uint32_t(ctx.lr));
  __imp__sub_82270BB8(ctx, base);
}

// D3DDevice ClearF(device, ..., float4* color in r7, z in f1).
REX_EXTERN(__imp__sub_822918B0);
REX_HOOK_RAW(sub_822918B0) {
  EngineBridge::Get().NoteGuestBase(base);
  const uint32_t color = ctx.r7.u32;
  const float z = float(ctx.f1.f64);
  EngineBridge::Get().OnClear(color, z);
  __imp__sub_822918B0(ctx, base);
}

// D3DDevice BeginVertices(device, prim, count, stride) -> pointer the caller fills.
REX_EXTERN(__imp__sub_8226A110);
REX_HOOK_RAW(sub_8226A110) {
  EngineBridge::Get().NoteGuestBase(base);
  const uint32_t device = ctx.r3.u32, prim = ctx.r4.u32, count = ctx.r5.u32, stride = ctx.r6.u32;
  EngineBridge::Get().Flush();
  __imp__sub_8226A110(ctx, base);
  EngineBridge::Get().OnBeginVertices(device, prim, count, stride, ctx.r3.u32);
}

// D3DDevice DrawVertices(device, prim, start, count).
REX_EXTERN(__imp__sub_8226AB78);
REX_HOOK_RAW(sub_8226AB78) {
  EngineBridge::Get().NoteGuestBase(base);
  EngineBridge::Get().OnDrawVertices(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  __imp__sub_8226AB78(ctx, base);
}

// D3DDevice SetTexture(device, sampler, texture, dirty mask).
REX_EXTERN(__imp__sub_8227DDB0);
REX_HOOK_RAW(sub_8227DDB0) {
  EngineBridge::Get().NoteGuestBase(base);
  EngineBridge::Get().OnSetTexture(ctx.r4.u32, ctx.r5.u32);
  __imp__sub_8227DDB0(ctx, base);
}

// D3DDevice Clear with a packed colour (device, ..., D3DCOLOR in r7): the
// render-to-texture helper clears its surface with it.
REX_EXTERN(__imp__sub_82294B88);
REX_HOOK_RAW(sub_82294B88) {
  EngineBridge::Get().NoteGuestBase(base);
  EngineBridge::Get().OnClearPacked(ctx.r7.u32);
  __imp__sub_82294B88(ctx, base);
}

// D3DDevice Resolve (device, flags, rects, dest texture, ...): copies the
// bound surface into a texture (the level previews).
REX_EXTERN(__imp__sub_8228D3C0);
REX_HOOK_RAW(sub_8228D3C0) {
  EngineBridge::Get().NoteGuestBase(base);
  const uint32_t dest = ctx.r6.u32;
  __imp__sub_8228D3C0(ctx, base);
  EngineBridge::Get().OnResolve(dest);
}

// D3D device swap: one call per presented frame.
REX_EXTERN(__imp__sub_82285E68);
REX_HOOK_RAW(sub_82285E68) {
  auto& bridge = EngineBridge::Get();
  bridge.NoteGuestBase(base);
  if (bridge.Trace()) {
    const uint64_t args[4] = {ctx.r3.u64, ctx.r4.u64, ctx.r5.u64, ctx.r6.u64};
    bridge.TraceCall("D3DDevice_Swap", 0x82285E68, args);
  }
  bridge.OnSwap();
  __imp__sub_82285E68(ctx, base);
}
