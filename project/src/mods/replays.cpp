#include "mods/replays.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <rex/logging/log_category.h>

#include "fx/effect_library.h"
#include "mods/guest.h"
#include "mods/trail_sprites.h"
#include "mods/trails.h"

namespace nplus::mods {

namespace {

constexpr float kTicksPerSecond = 60.0f;
constexpr uint32_t kSampleEvery = 2;        // ticks: 30 samples a second
constexpr float kQuant = 256.0f;            // positions in 1/256 units
constexpr size_t kMemoryCap = 160u << 20;   // recorded bytes kept for one level
constexpr float kOverZ = -0.5f;             // nearer than the tiles (see deaths.cpp)
constexpr uint16_t kButtonA = 0x1000, kButtonX = 0x4000, kButtonY = 0x8000;  // XINPUT_GAMEPAD
constexpr float kPopSeconds = 0.45f;
constexpr float kPi = 3.14159265f;

struct Rgba { float r, g, b, a; };

// A ghost: the body's colours, darkened and see-through, so ghosts read on
// light levels and dark ones and never compete with the winning run.
Rgba Ghost(float r, float g, float b) { return {r * 0.45f + 0.07f, g * 0.45f + 0.07f, b * 0.45f + 0.1f, 0.38f}; }

void Quad(std::vector<float>& out, Sprite s, float x, float y, float h, const Rgba& c) {
  const SpriteUv uv = UvOf(s);
  auto v = [&](float px, float py, float u, float w) { out.insert(out.end(), {x + px, y + py, kOverZ, 1, c.r, c.g, c.b, c.a, u, w, 0, 0}); };
  v(-h, h, uv.u0, uv.v0), v(h, h, uv.u1, uv.v0), v(h, -h, uv.u1, uv.v1);
  v(-h, h, uv.u0, uv.v0), v(h, -h, uv.u1, uv.v1), v(-h, -h, uv.u0, uv.v1);
}

}  // namespace

Replays& Replays::Get() {
  static Replays replays;
  return replays;
}

// ---------------------------------------------------------------- game thread

Replays::Attempt* Replays::OpenAttempt(uint32_t key) {
  for (Attempt& a : attempts_)
    if (a.key == key && a.end == End::kOpen) return &a;
  return nullptr;
}

void Replays::Close(Attempt& a, End end, float x, float y) {
  a.end = end, a.end_tick = a.ticks, a.end_x = x, a.end_y = y;
}

void Replays::OnNinjaUpdate(uint32_t key, float x, float y) {
  std::lock_guard lock(mutex_);
  const double now = Now();
  // A ninja moving after the prompt: the game's replay (after Y), or play
  // going on. Ghosts still finishing after a replay ended stop either way.
  if (prompt_ != Prompt::kNone && (!watching_ || ReplayOver())) {
    watching_ = false;
    if (y_pressed_) {
      // Y on the "level complete" or "ouch" prompt: the game replays the run
      // from the start, objects and all. After a clear the ghosts run with it;
      // either way it is not an attempt.
      watching_ = true, y_pressed_ = false;
      replay_tick_ = 0, replay_updated_ = -1, shown_tick_ = 0;
    } else {
      // Anything else (a retry, the next level): play on. After a clear the
      // attempts start over.
      if (prompt_ == Prompt::kCleared) ghosts_.clear();
      prompt_ = Prompt::kNone;
    }
  }
  if (watching_) {
    if (replay_updated_ >= 0) ++replay_tick_;  // (not on its first update)
    replay_updated_ = now;
    return;
  }
  Attempt* a = OpenAttempt(key);
  if (a && (std::fabs(x - a->x) > 3.0f || std::fabs(y - a->y) > 3.0f)) {  // back at the start: a restart
    Close(*a, End::kRestarted, a->x, a->y);
    a = nullptr;
  }
  if (!a) {
    attempts_.emplace_back();
    a = &attempts_.back();
    a->key = key;
  } else {
    ++a->ticks;
  }
  a->x = x, a->y = y, a->updated = now;
  // Attempts never seen on the playfield (the main menu's demo replays) go.
  for (auto it = attempts_.begin(); it != attempts_.end();) {
    const bool stale = !it->drawn && now - it->updated > 2.0;
    it = stale ? attempts_.erase(it) : std::next(it);
  }
}

void Replays::OnDeath(uint32_t key, float x, float y) {
  std::lock_guard lock(mutex_);
  if (watching_ && !ReplayOver()) {  // a replay of a death ends with it: back at the prompt
    watching_ = false, y_pressed_ = false;
    return;
  }
  Attempt* a = OpenAttempt(key);
  if (!a) return;
  Close(*a, End::kDied, x, y);
  if (a->drawn) prompt_ = Prompt::kLost, y_pressed_ = false;
}

void Replays::OnPadButtons(uint16_t buttons) {
  const uint16_t pressed = buttons & ~last_buttons_;
  last_buttons_ = buttons;
  if (!pressed || prompt_ == Prompt::kNone) return;  // (read without the lock: a hint)
  std::lock_guard lock(mutex_);
  if (prompt_ == Prompt::kNone || (watching_ && !ReplayOver())) return;
  if (pressed & kButtonY) y_pressed_ = true;
  if (pressed & (kButtonA | kButtonX)) y_pressed_ = false;
}

void Replays::OnLevelCleared() {
  std::lock_guard lock(mutex_);
  if (watching_) return;  // the game's replay reached the door (the ghosts run on)
  const double now = Now();
  // The winner: the one ninja on the playfield still going.
  int winner = -1, open = 0;
  for (size_t i = 0; i < attempts_.size(); ++i) {
    const Attempt& a = attempts_[i];
    if (a.end != End::kOpen || !a.drawn || now - a.updated > 1.0) continue;
    ++open, winner = int(i);
  }
  // Cleared again with nothing new played since (the game's replay ended
  // before its ninja moved): the ghosts stay.
  if (prompt_ == Prompt::kCleared && open == 0) return;
  ghosts_.clear(), ghosts_end_ = 0;
  y_pressed_ = false;
  if (open == 1) {  // single player: the other attempts are the ghosts
    for (size_t i = 0; i < attempts_.size(); ++i) {
      Attempt& a = attempts_[i];
      if (int(i) == winner || !a.drawn || a.samples.empty()) continue;
      if (a.end == End::kOpen) Close(a, End::kRestarted, a.x, a.y);
      // spawns): the ghosts set off with the replay's ninja.
      ghosts_end_ = std::max(ghosts_end_, a.end_tick);
      ghosts_.push_back(std::move(a));
    }
  }
  attempts_.clear(), bytes_ = 0;
  prompt_ = Prompt::kCleared;
  if (!ghosts_.empty()) REXLOG_INFO("nplus mods: level cleared; {} earlier attempt(s) will run in its replay (Y)", ghosts_.size());
}

void Replays::OnBody(const gfx::DrawCall& dc, const float* verts, uint32_t pos, int32_t col) {
  const float* m = reinterpret_cast<const float*>(dc.constants);
  if (watching_ || !m || std::fabs(m[0]) > 0.3f || std::fabs(m[0]) < 1e-4f || !dc.effect || !dc.pass || dc.vertex_count < 40) return;
  const uint32_t stride = dc.vertex_stride / 4;
  float mnx = 1e30f, mny = 1e30f, mxx = -1e30f, mxy = -1e30f;
  for (uint32_t v = 0; v < dc.vertex_count; ++v) {
    const float* p = verts + size_t(v) * stride + pos;
    mnx = std::min(mnx, p[0]), mxx = std::max(mxx, p[0]), mny = std::min(mny, p[1]), mxy = std::max(mxy, p[1]);
  }
  if (mxx - mnx > 3 || mxy - mny > 3) return;
  const float cx = (mnx + mxx) * 0.5f, cy = (mny + mxy) * 0.5f;
  std::lock_guard lock(mutex_);
  const double now = Now();
  Attempt* a = nullptr;
  for (Attempt& o : attempts_)
    if (o.end == End::kOpen && now - o.updated < 0.25 && std::fabs(cx - o.x) < 1.6f && std::fabs(cy - o.y) < 1.6f) a = &o;
  if (!a) return;
  a->drawn = true;
  a->z = verts[pos + 2];

  // How to draw bodies again (kept fresh: the costume may change).
  Template& t = template_;
  t.effect = dc.effect, t.pass = dc.pass, t.textures = dc.textures, t.samplers = dc.samplers, t.layout = dc.layout;
  t.topology = dc.topology, t.stride = stride, t.pos = pos, t.colour = col;
  t.filler.assign(verts, verts + stride);
  t.vertex_count = dc.vertex_count;
  t.indices16.clear(), t.indices32.clear();
  if (dc.indices16) t.indices16.assign(dc.indices16, dc.indices16 + dc.index_count);
  if (dc.indices32) t.indices32.assign(dc.indices32, dc.indices32 + dc.index_count);

  if (!a->samples.empty() && a->ticks < a->samples.back().tick + kSampleEvery) return;
  Sample s;
  s.tick = a->ticks;
  s.x = a->x, s.y = a->y;
  s.xy.resize(size_t(dc.vertex_count) * 2);
  for (uint32_t v = 0; v < dc.vertex_count; ++v) {
    const float* p = verts + size_t(v) * stride + pos;
    s.xy[v * 2] = int16_t(std::clamp(std::lround(p[0] * kQuant), -32767l, 32767l));
    s.xy[v * 2 + 1] = int16_t(std::clamp(std::lround(p[1] * kQuant), -32767l, 32767l));
  }
  std::vector<uint8_t> colours(size_t(dc.vertex_count) * 4, 255);
  if (col >= 0)
    for (uint32_t v = 0; v < dc.vertex_count; ++v) {
      const float* c = verts + size_t(v) * stride + uint32_t(col);
      for (int k = 0; k < 4; ++k) colours[v * 4 + k] = uint8_t(std::lround(std::clamp(c[k], 0.0f, 1.0f) * 255.0f));
    }
  if (a->colours.empty() || a->colours.back() != colours) {
    a->bytes += colours.size();
    a->colours.push_back(std::move(colours));
  }
  s.colours = uint32_t(a->colours.size() - 1);
  a->bytes += s.xy.size() * 2 + sizeof(Sample);
  bytes_ += s.xy.size() * 2 + sizeof(Sample);
  a->samples.push_back(std::move(s));
  if (bytes_ > kMemoryCap) TrimMemory();
}

// Over the cap (a very long session on one level): the oldest failed
// attempts go first.
void Replays::TrimMemory() {
  for (auto it = attempts_.begin(); it != attempts_.end() && bytes_ > kMemoryCap * 3 / 4;) {
    if (it->end == End::kOpen) {
      ++it;
      continue;
    }
    bytes_ -= std::min(bytes_, it->bytes);
    it = attempts_.erase(it);
  }
}

// ---------------------------------------------------------------- playback

void Replays::OnTiles(const gfx::DrawCall& dc) {
  const float* m = reinterpret_cast<const float*>(dc.constants);
  if (!m || !dc.effect || dc.effect->cbuffer_size < 64) return;
  std::lock_guard lock(mutex_);
  tiles_frame_ = frame_;
  std::memcpy(camera_, m, 64);  // the tiles are drawn in level units, in the level camera
  have_camera_ = true;
}

bool Replays::LevelCamera(float out[16]) {
  std::lock_guard lock(mutex_);
  if (!have_camera_) return false;
  std::memcpy(out, camera_, 64);
  return true;
}

bool Replays::OverlayDue() {
  std::lock_guard lock(mutex_);
  if (!watching_ || prompt_ != Prompt::kCleared || ghosts_.empty() || tiles_frame_ != frame_ || overlay_frame_ == frame_) return false;
  overlay_frame_ = frame_;
  return true;
}

void Replays::OnFrame(uint64_t level_hash) {
  std::lock_guard lock(mutex_);
  ++frame_;
  if (level_hash != level_hash_) {  // another level: start again
    level_hash_ = level_hash;
    attempts_.clear(), ghosts_.clear(), bytes_ = 0;
    prompt_ = Prompt::kNone, watching_ = y_pressed_ = false;
    have_camera_ = false;
  }
  // The game's replay stopped (skipped, or back to a menu).
  // The game's replay over (at the door, or skipped): once the last ghost has
  // died or finished, they are done.
  if (watching_ && ReplayOver() && GhostTick() > float(ghosts_end_) + kPopSeconds * kTicksPerSecond) watching_ = false;
}

// Where the ghosts are in their runs.
float Replays::GhostTick() {
  // Every run from its very first tick, idling at the start included (it may
  // have been timing its move), in step with the replay's ninja; on its own
  // clock once that replay is over.
  // Between the replay's ticks (and after it) the clock runs on, never back.
  if (replay_updated_ < 0) return 0;
  shown_tick_ = std::max(shown_tick_, float(replay_tick_) + float(Now() - replay_updated_) * kTicksPerSecond);
  return shown_tick_;
}

void Replays::DrawGhost(const Attempt& a, float tick, const uint8_t* constants) {
  const Template& t = template_;
  if (a.samples.empty() || !t.effect) return;
  float fade = 1.0f;
  if (tick > float(a.end_tick)) {
    if (a.end == End::kDied) return;  // popped (DrawPops)
    // A run that was restarted fades where it stopped.
    fade = 1.0f - (tick - float(a.end_tick)) / (kTicksPerSecond * 0.25f);
    if (fade <= 0) return;
    tick = float(a.end_tick);
  }
  // The samples either side of `tick`.
  auto it = std::upper_bound(a.samples.begin(), a.samples.end(), tick, [](float v, const Sample& s) { return v < float(s.tick); });
  const Sample& s1 = it == a.samples.begin() ? *it : *(it - 1);
  const Sample& s2 = it == a.samples.end() ? s1 : *it;
  const float f = s2.tick > s1.tick ? std::clamp((tick - float(s1.tick)) / float(s2.tick - s1.tick), 0.0f, 1.0f) : 0.0f;
  const bool blend = s1.xy.size() == s2.xy.size();
  const uint32_t vc = uint32_t(s1.xy.size() / 2);
  const bool indexed = !t.indices16.empty() || !t.indices32.empty();
  if (indexed && vc != t.vertex_count) return;
  const std::vector<uint8_t>& colours = a.colours[std::min<size_t>(s1.colours, a.colours.size() - 1)];

  verts_.resize(size_t(vc) * t.stride);
  for (uint32_t v = 0; v < vc; ++v) {
    float* out = &verts_[size_t(v) * t.stride];
    std::memcpy(out, t.filler.data(), t.stride * sizeof(float));
    float x = s1.xy[v * 2] / kQuant, y = s1.xy[v * 2 + 1] / kQuant;
    if (blend) x += (s2.xy[v * 2] / kQuant - x) * f, y += (s2.xy[v * 2 + 1] / kQuant - y) * f;
    out[t.pos] = x, out[t.pos + 1] = y;
    if (t.stride > t.pos + 2) out[t.pos + 2] = kOverZ;
    if (t.colour >= 0 && v * 4 + 3 < colours.size()) {
      float* c = out + t.colour;
      const float r = colours[v * 4] / 255.0f, g = colours[v * 4 + 1] / 255.0f, b = colours[v * 4 + 2] / 255.0f;
      const float al = colours[v * 4 + 3] / 255.0f;
      const Rgba gc = Ghost(r, g, b);
      c[0] = gc.r, c[1] = gc.g, c[2] = gc.b, c[3] = gc.a * al * fade;
    }
  }
  gfx::DrawCall dc;
  dc.effect = t.effect, dc.pass = t.pass, dc.textures = t.textures, dc.samplers = t.samplers, dc.layout = t.layout;
  dc.topology = t.topology, dc.constants = constants;
  dc.vertices = verts_.data(), dc.vertex_stride = t.stride * 4, dc.vertex_count = vc;
  if (!t.indices16.empty()) dc.indices16 = t.indices16.data(), dc.index_count = uint32_t(t.indices16.size());
  if (!t.indices32.empty()) dc.indices32 = t.indices32.data(), dc.index_count = uint32_t(t.indices32.size());
  gfx::Renderer::Get().Draw(dc);
}

// Where a ghost died: a ring and a few specks in its colour.
void Replays::DrawPops(const uint8_t* constants) {
  static const fx::Effect* effect = gfx::Renderer::Get().Effects().FindByName("RenderVisualEffectBatch");
  if (!effect) return;
  const fx::Technique* tech = effect->FindTechnique("AlphaBlended");
  if (!tech || tech->passes.empty()) return;
  sprite_verts_.clear();
  for (const Attempt& a : ghosts_) {
    if (a.end != End::kDied) continue;
    const float tick = GhostTick();
    const float age = (tick - float(a.end_tick)) / kTicksPerSecond;
    if (age < 0 || age > kPopSeconds) continue;
    const float k = age / kPopSeconds;
    Rgba c{0.15f, 0.15f, 0.2f, 0.5f};
    if (!a.colours.empty() && a.colours.back().size() >= 4) {
      // The body's average colour, as a ghost.
      float r = 0, g = 0, b = 0;
      const auto& cs = a.colours.back();
      for (size_t i = 0; i + 3 < cs.size(); i += 4) r += cs[i], g += cs[i + 1], b += cs[i + 2];
      const float n = float(cs.size() / 4) * 255.0f;
      c = Ghost(r / n, g / n, b / n);
      c.a = 0.6f;
    }
    const Rgba ring{c.r, c.g, c.b, c.a * (1 - k)};
    Quad(sprite_verts_, Sprite::kRing, a.end_x, a.end_y, 0.15f + 0.55f * k, ring);
    for (int i = 0; i < 8; ++i) {
      const float ang = i * kPi / 4 + float(a.key % 7), r = 0.1f + 0.9f * (1 - (1 - k) * (1 - k));
      Quad(sprite_verts_, Sprite::kDot, a.end_x + std::cos(ang) * r, a.end_y + std::sin(ang) * r - 0.3f * k * k, 0.07f * (1 - k),
           {c.r, c.g, c.b, c.a});
    }
  }
  if (sprite_verts_.empty()) return;
  gfx::DrawCall dc;
  dc.effect = effect;
  dc.pass = &tech->passes.front();
  dc.constants = constants;
  dc.textures[0] = Trails::Get().Atlas();
  dc.samplers[0].u = dc.samplers[0].v = plume::RenderTextureAddressMode::CLAMP;
  dc.samplers[0].anisotropic = false;
  dc.layout = {{"POSITION", 0, 0, 4}, {"COLOR", 0, 16, 4}, {"TEXCOORD", 0, 32, 4}};
  dc.vertices = sprite_verts_.data();
  dc.vertex_stride = 48;
  dc.vertex_count = uint32_t(sprite_verts_.size() / 12);
  dc.topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  gfx::Renderer::Get().Draw(dc);
}

void Replays::DrawOverlay() {
  std::lock_guard lock(mutex_);
  if (!watching_ || prompt_ != Prompt::kCleared || !have_camera_ || !template_.effect) return;
  std::vector<uint8_t> constants(std::max<size_t>(64, template_.effect->cbuffer_size), 0);
  std::memcpy(constants.data(), camera_, 64);
  for (const Attempt& a : ghosts_) DrawGhost(a, GhostTick(), constants.data());
  DrawPops(constants.data());
}

}  // namespace nplus::mods

// ---------------------------------------------------------------- hooks

REX_EXTERN(__imp__sub_82128CD8);

// The campaign overlay's level-end handler: the level is over, cleared when
// its result (overlay+76 -> +20) is 1. It shows the WinLevel prompt (X retry,
// A next level, Y watch replay); it comes again when the game's replay of
// the winning run reaches the door.
REX_HOOK_RAW(sub_82128CD8) {
  const uint32_t self = ctx.r3.u32;
  const uint32_t info = self ? nplus::mods::Ld32(base, self + 76) : 0;
  const bool cleared = info && nplus::mods::Ld32(base, info + 20) == 1;
  __imp__sub_82128CD8(ctx, base);
  if (cleared && nplus::gfx::Renderer::Get().IsReady()) nplus::mods::Replays::Get().OnLevelCleared();
}
