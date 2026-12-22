#include "mods/level_colours.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

#include <rex/logging/log_category.h>

#include "fx/effect_library.h"
#include "gfx/renderer.h"
#include "mods/mod_settings.h"
#include "mods/ui_draw.h"

namespace nplus::mods {

namespace {

// The game's own tile and shadow colours (tileColorMultiplier).
constexpr float kGameTile[3] = {0.533f, 0.510f, 0.486f};
constexpr float kGameShadow[3] = {0.627f, 0.608f, 0.584f};

struct Rgb {
  float r, g, b;
};
Rgb Unpack(uint32_t c) { return {float((c >> 16) & 255) / 255.0f, float((c >> 8) & 255) / 255.0f, float(c & 255) / 255.0f}; }

double Seconds() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace

LevelColours& LevelColours::Get() {
  static LevelColours c;
  return c;
}

void LevelColours::Load() {
  const uint32_t v = uint32_t(std::strtoul(ModSetting("level_colours", "0").c_str(), nullptr, 10));
  scheme_ = v < kLevelSchemeCount ? v : 0;
  REXLOG_INFO("nplus mods: level colours {}", LevelSchemeAt(scheme_).name);
}

void LevelColours::SetTemporaryScheme(uint32_t index) {
  if (index >= kLevelSchemeCount) return;
  if (!temporary_) saved_scheme_ = scheme_, temporary_ = true;
  scheme_ = index;
}

void LevelColours::EndTemporaryScheme() {
  if (temporary_) scheme_ = saved_scheme_, temporary_ = false;
}

void LevelColours::SetScheme(uint32_t index) {
  if (index >= kLevelSchemeCount || index == scheme_) return;
  scheme_ = index;
  SetModSetting("level_colours", std::to_string(index));
  REXLOG_INFO("nplus mods: level colours set to {}", LevelSchemeAt(index).name);
}

void LevelColours::SetPatternSource(std::vector<uint8_t> png) {
  std::lock_guard lock(mutex_);
  png_ = std::move(png);
}

// Backgrounds are painted on a worker (up to most of a second each) and kept,
// a few at once (the press start screen shows several schemes side by side);
// the upload is here, on the render thread.
void LevelColours::CollectJob() {
  if (!job_.valid() || job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  Painted done = job_.get();
  auto& r = gfx::Renderer::Get();
  Cached c;
  c.texture = r.CreateTexture(done.size, done.size, uint32_t(done.mips.size()), plume::RenderFormat::R8G8B8A8_UNORM);
  uint32_t sz = done.size;
  for (uint32_t m = 0; m < done.mips.size(); ++m, sz = std::max(1u, sz / 2))
    r.UploadTexture(c.texture, m, done.mips[m].data(), sz * 4, sz);
  c.anchors = std::move(done.anchors);
  c.used = ++use_clock_;
  if (auto it = cache_.find(job_scheme_); it != cache_.end()) r.DestroyTexture(it->second.texture);
  cache_[job_scheme_] = std::move(c);
  while (cache_.size() > max_cached_) {  // the least recently used goes; never the one still on show
    auto oldest = cache_.end();
    for (auto it = cache_.begin(); it != cache_.end(); ++it)
      if (it->second.texture != last_ && (oldest == cache_.end() || it->second.used < oldest->second.used)) oldest = it;
    if (oldest == cache_.end()) break;
    r.DestroyTexture(oldest->second.texture);
    cache_.erase(oldest);
  }
  job_scheme_ = ~0u;
}

bool LevelColours::StartJob(uint32_t scheme) {
  if (job_.valid() || scheme == 0 || scheme >= kLevelSchemeCount) return false;
  const LevelScheme& s = LevelSchemeAt(scheme);
  if (luminance_.empty() && !png_.empty() && !decode_failed_) {
    uint32_t w = 0, h = 0;
    if (!DecodePng(png_, 1, luminance_, w, h) || w != h || w < 64 || (w & (w - 1))) {
      luminance_.clear();
      decode_failed_ = true;
      REXLOG_WARN("nplus mods: the level background pattern could not be read");
    } else {
      size_ = w;
    }
  }
  // The recoloured pattern needs the game's file; painted backdrops do not.
  if (s.backdrop == Backdrop::kCircuit && luminance_.empty()) return false;
  job_scheme_ = scheme;
  const uint32_t size = size_ ? size_ : 2048;
  job_ = std::async(std::launch::async, [&s, pattern = &luminance_, size] {
    PaintedBackdrop painted = PaintLevelBackground(s, *pattern, size);
    Painted out;
    out.size = size;
    out.anchors = std::move(painted.anchors);
    out.mips.push_back(std::move(painted.rgba));
    for (uint32_t sz = size; sz > 1; sz /= 2) {  // the mip chain, box filtered
      const std::vector<uint8_t>& level = out.mips.back();
      const uint32_t h = sz / 2;
      std::vector<uint8_t> next(size_t(h) * h * 4);
      for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < h; ++x)
          for (uint32_t ch = 0; ch < 4; ++ch) {
            const auto p = [&](uint32_t xx, uint32_t yy) { return uint32_t(level[(size_t(yy) * sz + xx) * 4 + ch]); };
            next[(size_t(y) * h + x) * 4 + ch] =
                uint8_t((p(2 * x, 2 * y) + p(2 * x + 1, 2 * y) + p(2 * x, 2 * y + 1) + p(2 * x + 1, 2 * y + 1) + 2) / 4);
          }
      out.mips.push_back(std::move(next));
    }
    return out;
  });
  return true;
}

void LevelColours::Prepare(uint32_t scheme) {
  std::lock_guard lock(mutex_);
  if (scheme == 0 || cache_.count(scheme) || job_scheme_ == scheme) return;
  if (std::find(queue_.begin(), queue_.end(), scheme) == queue_.end()) queue_.push_back(scheme);
}

void LevelColours::Pump() {
  std::lock_guard lock(mutex_);
  CollectJob();
  // The first one that can be painted (the circuit ones wait for the game's pattern).
  for (size_t i = 0; i < queue_.size() && !job_.valid();) {
    if (cache_.count(queue_[i])) { queue_.erase(queue_.begin() + i); continue; }
    if (StartJob(queue_[i])) { queue_.erase(queue_.begin() + i); break; }
    ++i;
  }
}

gfx::Texture* LevelColours::Background(uint32_t scheme) {
  std::lock_guard lock(mutex_);
  CollectJob();
  if (auto it = cache_.find(scheme); it != cache_.end()) {
    it->second.used = ++use_clock_;
    last_ = it->second.texture;
    return last_;
  }
  if (!job_.valid()) StartJob(scheme);
  else if (job_scheme_ != scheme && std::find(queue_.begin(), queue_.end(), scheme) == queue_.end())
    queue_.insert(queue_.begin(), scheme);
  // The last one until the new one is ready (kept from eviction meanwhile).
  for (auto& [k, c] : cache_)
    if (c.texture == last_) c.used = ++use_clock_;
  return last_;
}

void LevelColours::ApplyClear(float c[4]) const {
  const uint32_t scheme = scheme_;
  if (scheme == 0) return;
  for (int i = 0; i < 3; ++i)
    if (std::fabs(c[i] - kGameTile[i]) > 0.012f) return;
  // The level timer is drawn in dark digits over this margin: dark tile
  // colours are lifted toward white until it stays readable.
  Rgb tile = Unpack(LevelSchemeAt(scheme).tile);
  const float lum = 0.299f * tile.r + 0.587f * tile.g + 0.114f * tile.b;
  constexpr float kMinLum = 0.40f;
  if (lum < kMinLum) {
    const float k = (kMinLum - lum) / (1.0f - lum);
    tile = {tile.r + (1 - tile.r) * k, tile.g + (1 - tile.g) * k, tile.b + (1 - tile.b) * k};
  }
  c[0] = tile.r, c[1] = tile.g, c[2] = tile.b;
}

bool LevelColours::IsTilePass(const gfx::DrawCall& dc) {
  if (!dc.effect || !dc.constants || dc.effect->name != "levelShader") return false;
  const auto it = dc.effect->param_index.find("tileColorMultiplier");
  if (it == dc.effect->param_index.end()) return false;
  const uint32_t offset = dc.effect->params[it->second].offset;
  if (offset + 16 > dc.effect->cbuffer_size) return false;
  const float* m = reinterpret_cast<const float*>(dc.constants + offset);
  for (int i = 0; i < 3; ++i)
    if (std::fabs(m[i] - kGameTile[i]) > 0.02f) return false;
  return true;
}

void LevelColours::Apply(gfx::DrawCall& dc, std::vector<uint8_t>& constants) {
  const uint32_t scheme = scheme_;
  if (scheme == 0 || !dc.effect) return;
  const std::string& name = dc.effect->name;
  if (name == "levelShader") {
    const auto it = dc.effect->param_index.find("tileColorMultiplier");
    if (it == dc.effect->param_index.end() || !dc.constants) return;
    const uint32_t offset = dc.effect->params[it->second].offset;
    if (offset + 16 > dc.effect->cbuffer_size) return;
    constants.assign(dc.constants, dc.constants + dc.effect->cbuffer_size);
    float* m = reinterpret_cast<float*>(constants.data() + offset);
    // Where this multiplier sits between the game's tile (0) and shadow (1)
    // colours, by brightness; the same place between the scheme's.
    const float lum = (m[0] + m[1] + m[2]) / 3.0f;
    const float lt = (kGameTile[0] + kGameTile[1] + kGameTile[2]) / 3.0f;
    const float ls = (kGameShadow[0] + kGameShadow[1] + kGameShadow[2]) / 3.0f;
    const float f = std::clamp((lum - lt) / (ls - lt), -1.0f, 2.0f);
    const LevelScheme& s = LevelSchemeAt(scheme);
    const Rgb tile = Unpack(s.tile), shadow = Unpack(s.shadow);
    m[0] = std::clamp(tile.r + (shadow.r - tile.r) * f, 0.0f, 1.0f);
    m[1] = std::clamp(tile.g + (shadow.g - tile.g) * f, 0.0f, 1.0f);
    m[2] = std::clamp(tile.b + (shadow.b - tile.b) * f, 0.0f, 1.0f);
    dc.constants = constants.data();
  } else if (name == "BackgroundEffect") {
    const gfx::Texture* t = dc.textures[0];
    if (!t || t->width != 2048 || t->height != 2048) return;  // only the level pattern
    if (gfx::Texture* bg = Background(scheme)) dc.textures[0] = bg;
  }
}

void LevelColours::AfterDraw(const gfx::DrawCall& dc) {
  const uint32_t scheme = scheme_;
  if (scheme == 0 || !dc.effect || dc.effect->name != "BackgroundEffect") return;
  std::vector<BackdropAnchor> anchors;
  {
    std::lock_guard lock(mutex_);
    const auto it = cache_.find(scheme);
    if (it == cache_.end() || dc.textures[0] != it->second.texture) return;
    anchors = it->second.anchors;
  }
  const LevelScheme& s = LevelSchemeAt(scheme);
  if (s.life != Life::kNone) DrawLevelLife(s, dc, anchors, Seconds());
}

}  // namespace nplus::mods
