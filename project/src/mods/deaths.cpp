#include "mods/deaths.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

#include <rex/logging/log_category.h>

#include "fx/effect_library.h"
#include "gfx/renderer.h"
#include "mods/guest.h"
#include "mods/level_colours.h"
#include "mods/mod_settings.h"
#include "mods/replays.h"
#include "mods/trailer_mode.h"
#include "mods/trail_sprites.h"
#include "mods/trails.h"

namespace nplus::mods {

namespace {

using Rgba = Deaths::Rgba;
constexpr float kPi = 3.14159265f;

// Particle behaviours.
enum : uint16_t {
  kFlutter = 1 << 0,   // spins edge-on now and then (confetti, coins)
  kSway = 1 << 1,      // drifts side to side: aux0 amplitude, aux1 frequency
  kStretch = 1 << 2,   // drawn along its velocity (sparks, droplets)
  kGrow = 1 << 3,      // pops in from nothing
  kPop = 1 << 4,       // leaves a ring where it ends (bubbles)
  kTwinkle = 1 << 5,   // flickers
  kRocket = 1 << 6,    // trails sparks and bursts where it ends (hue in aux2)
  kSpiral = 1 << 7,    // falls into (aux0, aux1): vx is its radius, vy its angle
  kRock = 1 << 8,      // rocks about the angle in aux2 (feathers)
  kShrink = 1 << 9,    // shrinks away instead of fading
  kSwell = 1 << 10,    // grows by aux2 per second (smoke, bubbles)
  kRing = 1 << 11,     // a ring that widens quickly and fades
};

enum DecalKind : uint8_t { kDecalSplat, kDecalDrip, kDecalFlower, kDecalPuddle, kDecalFrost };

// Over the tiles: the level camera's z for "nearer than the tiles".
constexpr float kOverZ = -0.5f;
constexpr size_t kParticleMax = 1600, kDecalMax = 300;

Rgba Hsv(float h, float s, float v, float a = 1.0f) {
  h = h - std::floor(h);
  const float i = std::floor(h * 6), f = h * 6 - i, p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
  switch (int(i) % 6) {
    case 0: return {v, t, p, a};
    case 1: return {q, v, p, a};
    case 2: return {p, v, t, a};
    case 3: return {p, q, v, a};
    case 4: return {t, p, v, a};
    default: return {v, p, q, a};
  }
}
Rgba Lerp(Rgba x, Rgba y, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return {x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, x.a + (y.a - x.a) * t};
}
float Smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
uint32_t S(Sprite s) { return uint32_t(s); }

const Rgba kPaints[] = {{1.0f, 0.18f, 0.55f, 1}, {0.15f, 0.72f, 1.0f, 1}, {1.0f, 0.84f, 0.1f, 1}, {0.4f, 0.92f, 0.2f, 1},
                        {1.0f, 0.5f, 0.08f, 1},  {0.62f, 0.3f, 1.0f, 1},  {0.1f, 0.9f, 0.75f, 1}};
const Rgba kInk{0.04f, 0.04f, 0.1f, 1};
const Rgba kSlime{0.45f, 0.95f, 0.18f, 0.85f};
const Rgba kFlowerColours[] = {{1.0f, 0.55f, 0.75f, 1}, {1.0f, 0.95f, 0.9f, 1}, {0.75f, 0.6f, 1.0f, 1},
                               {1.0f, 0.3f, 0.3f, 1},   {0.55f, 0.8f, 1.0f, 1},  {1.0f, 0.75f, 0.3f, 1}};

// A sprite batch in level units, for RenderVisualEffectBatch.
struct Batch {
  std::vector<float>& alpha;
  std::vector<float>& add;
  float z = 0;

  void Vert(std::vector<float>& out, float x, float y, const Rgba& c, float u, float v) const {
    out.insert(out.end(), {x, y, z, 1.0f, c.r, c.g, c.b, c.a, u, v, 0.0f, 0.0f});
  }
  // Centre, half width/height, rotation. Local +y is the sprite's top.
  void Quad(bool additive, uint32_t s, float x, float y, float hx, float hy, float angle, const Rgba& c) const {
    if (c.a <= 0.002f) return;
    std::vector<float>& out = additive ? add : alpha;
    const SpriteUv uv = UvOf(Sprite(s));
    const float ca = std::cos(angle), sa = std::sin(angle);
    auto corner = [&](float px, float py, float u, float v) { Vert(out, x + px * ca - py * sa, y + px * sa + py * ca, c, u, v); };
    corner(-hx, hy, uv.u0, uv.v0), corner(hx, hy, uv.u1, uv.v0), corner(hx, -hy, uv.u1, uv.v1);
    corner(-hx, hy, uv.u0, uv.v0), corner(hx, -hy, uv.u1, uv.v1), corner(-hx, -hy, uv.u0, uv.v1);
  }
  // A glowing point that reads on light levels as well as dark ones: a soft
  // coloured halo, the coloured sprite, and a small additive highlight.
  void Glow(uint32_t core, float x, float y, float hx, float hy, float angle, const Rgba& c) const {
    Quad(false, S(Sprite::kGlow), x, y, hx * 2.4f, hy * 2.4f, angle, {c.r, c.g, c.b, c.a * 0.35f});
    Quad(false, core, x, y, hx, hy, angle, c);
    Quad(true, core, x, y, hx * 0.55f, hy * 0.55f, angle, {0.6f + c.r * 0.4f, 0.6f + c.g * 0.4f, 0.6f + c.b * 0.4f, c.a * 0.6f});
  }
  // A stroke from (x0, y0) to (x1, y1), `w` thick.
  void Line(bool additive, uint32_t s, float x0, float y0, float x1, float y1, float w, const Rgba& c) const {
    const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    Quad(additive, s, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, len * 0.5f + w, w, std::atan2(dy, dx), c);
  }
};

}  // namespace

const char* DeathStyleName(DeathStyle style) {
  switch (style) {
    case DeathStyle::kClassic: return "CLASSIC";
    case DeathStyle::kConfetti: return "CONFETTI";
    case DeathStyle::kPaint: return "PAINT SPLAT";
    case DeathStyle::kInk: return "INK BLOT";
    case DeathStyle::kSlime: return "SLIME";
    case DeathStyle::kWormhole: return "WORMHOLE";
    case DeathStyle::kFireworks: return "FIREWORKS";
    case DeathStyle::kPixels: return "PIXELATE";
    case DeathStyle::kIce: return "FREEZE";
    case DeathStyle::kGold: return "GOLD RUSH";
    case DeathStyle::kBubbles: return "BUBBLES";
    case DeathStyle::kFeathers: return "PILLOW FIGHT";
    case DeathStyle::kSmokeBomb: return "SMOKE BOMB";
    case DeathStyle::kElectric: return "ELECTROCUTE";
    case DeathStyle::kFlowers: return "FLOWER POWER";
    case DeathStyle::kStardust: return "STARDUST";
    case DeathStyle::kMelt: return "MELT";
    case DeathStyle::kTeleport: return "BEAM UP";
    case DeathStyle::kSpirit: return "GHOST";
    case DeathStyle::kHearts: return "HEARTBREAK";
    case DeathStyle::kCandy: return "PINATA";
    case DeathStyle::kRandom: return "RANDOM";
  }
  return "CLASSIC";
}

Deaths& Deaths::Get() {
  static Deaths deaths;
  return deaths;
}

void Deaths::Load() {
  const uint32_t v = uint32_t(std::strtoul(ModSetting("death", "0").c_str(), nullptr, 10));
  if (v < kDeathStyleCount) style_ = DeathStyle(v);
  REXLOG_INFO("nplus mods: death style {}", DeathStyleName(style_));
}

void Deaths::SetStyle(DeathStyle style) {
  if (style == style_) return;
  {
    std::lock_guard lock(mutex_);
    style_ = style;
  }
  SetModSetting("death", std::to_string(uint32_t(style)));
  REXLOG_INFO("nplus mods: death style set to {}", DeathStyleName(style));
}

void Deaths::SetTemporaryStyle(DeathStyle style) {
  std::lock_guard lock(mutex_);
  if (!temporary_) saved_style_ = style_, temporary_ = true;
  style_ = style;
}

bool Deaths::OnPlayfield(uint32_t key) {
  std::lock_guard lock(mutex_);
  const auto it = alive_.find(key);
  return it != alive_.end() && Now() - it->second.drawn <= 0.5;
}

void Deaths::ClearEffects() {
  std::lock_guard lock(mutex_);
  deaths_.clear(), particles_.clear(), decals_.clear();
}

void Deaths::EndTemporaryStyle() {
  std::lock_guard lock(mutex_);
  if (temporary_) style_ = saved_style_, temporary_ = false;
}

float Deaths::Rand() {
  rng_ ^= rng_ << 13, rng_ ^= rng_ >> 17, rng_ ^= rng_ << 5;
  return float(rng_ & 0xFFFFFF) / float(0xFFFFFF);
}

// ---------------------------------------------------------------- game thread

void Deaths::OnNinjaUpdate(uint32_t key, float x, float y) {
  std::lock_guard lock(mutex_);
  Alive& a = alive_[key];
  a.x = x, a.y = y, a.updated = Now();
  // Alive again (a restart): its death is over.
  for (auto it = deaths_.begin(); it != deaths_.end();) it = it->key == key ? deaths_.erase(it) : std::next(it);
}

void Deaths::OnDeath(uint32_t key, float x, float y, uint32_t kind) {
  std::lock_guard lock(mutex_);
  if (style_ == DeathStyle::kClassic) return;
  const double now = Now();
  const auto ai = alive_.find(key);
  // Only ninjas on the playfield (not the main menu's demo replays).
  if (ai == alive_.end() || now - ai->second.drawn > 0.5) return;
  for (const Death& d : deaths_)
    if (d.key == key && now - d.t0 < 1.0) return;  // already dying
  Death d;
  d.key = key, d.kind = kind, d.x = x, d.y = y, d.cx = x, d.cy = y, d.t0 = now;
  d.style = style_;
  if (d.style == DeathStyle::kRandom) d.style = DeathStyle(1 + std::min<uint32_t>(uint32_t(Rand() * 20), 19));
  const Alive& a = ai->second;
  d.vertex_count = a.vertex_count;
  d.minx = x - 0.4f, d.maxx = x + 0.4f, d.miny = y - 0.4f, d.maxy = y + 0.4f;
  switch (d.style) {
    case DeathStyle::kPaint: d.colour = kPaints[std::min<size_t>(size_t(Rand() * std::size(kPaints)), std::size(kPaints) - 1)]; break;
    case DeathStyle::kInk: d.colour = kInk; break;
    case DeathStyle::kSlime: d.colour = kSlime; break;
    case DeathStyle::kSpirit:
      d.ghost = a.pose, d.ghost_stride = a.stride, d.ghost_pos = a.pos_off, d.ghost_colour = a.colour_off;
      break;
    default: break;
  }
  if (!d.ghost.empty()) {
    float mnx = 1e30f, mxx = -1e30f, mny = 1e30f, mxy = -1e30f;
    for (size_t v = 0; v + d.ghost_stride <= d.ghost.size(); v += d.ghost_stride) {
      const float* p = &d.ghost[v + d.ghost_pos];
      mnx = std::min(mnx, p[0]), mxx = std::max(mxx, p[0]), mny = std::min(mny, p[1]), mxy = std::max(mxy, p[1]);
    }
    d.ghost_cx = (mnx + mxx) * 0.5f, d.ghost_cy = (mny + mxy) * 0.5f;
  }
  REXLOG_INFO("nplus mods: death ({}) at {:.1f},{:.1f}: {}", kind, x, y, DeathStyleName(d.style));
  deaths_.push_back(std::move(d));
  while (deaths_.size() > 8) deaths_.pop_front();
}

Deaths::EffectAction Deaths::OnEffect(EffectKind kind, float x, float y, float angle, float k) {
  if (kind == EffectKind::kOther) return EffectAction::kKeep;
  std::lock_guard lock(mutex_);
  if (style_ == DeathStyle::kClassic) return EffectAction::kKeep;
  const double now = Now();
  if (kind == EffectKind::kRagdollHit) {
    Death* best = nullptr;
    float best_d = 15.0f;
    for (Death& d : deaths_) {
      const float dd = std::hypot(x - d.cx, y - d.cy);
      if (dd < best_d && now - d.t0 < 60) best = &d, best_d = dd;
    }
    if (!best) return EffectAction::kKeep;  // a death this module is not dressing (a demo)
    if (best->pending.size() < 64) best->pending.push_back({x, y, angle, k});
    return EffectAction::kDropVisual;
  }
  // The explosion or laser that kills a ninja on the playfield.
  for (const auto& [key, a] : alive_)
    if (now - a.drawn < 0.5 && now - a.updated < 0.5 && std::hypot(x - a.x, y - a.y) < 2.5f)
      return kind == EffectKind::kExplosion ? EffectAction::kNoBloodExplosion : EffectAction::kNoBloodLaser;
  return EffectAction::kKeep;
}

// ---------------------------------------------------------------- simulation

Deaths::Particle& Deaths::Spawn(float x, float y, float vx, float vy, float life, float size, uint32_t sprite, Rgba c) {
  if (particles_.size() >= kParticleMax) particles_.erase(particles_.begin(), particles_.begin() + 64);
  Particle p{};
  p.x = x, p.y = y, p.vx = vx, p.vy = vy, p.life = life, p.size = size, p.sprite = sprite, p.c = c;
  p.seed = Rand(), p.angle = Rand() * 6.28f, p.drag = 0.6f, p.gravity = 6.0f;
  p.layer = 1;
  particles_.push_back(p);
  return particles_.back();
}

void Deaths::AddDecal(uint8_t kind, float x, float y, float angle, float size, Rgba c, float merge) {
  // Hits land in the same places over and over: grow what is there instead.
  const size_t from = decals_.size() > 80 ? decals_.size() - 80 : 0;
  for (size_t i = decals_.size(); i-- > from;) {
    Decal& o = decals_[i];
    if (o.kind == kind && std::hypot(o.x - x, o.y - y) < merge) {
      if (kind == kDecalSplat || kind == kDecalFrost) o.size = std::min(o.size * 1.06f, size * 1.6f);
      return;
    }
  }
  decals_.push_back({x, y, angle, size, 0, Rand(), c, kind});
  while (decals_.size() > kDecalMax) decals_.pop_front();
}

void Deaths::HandleImpact(Death& d, const Impact& im, float t) {
  const float nx = -std::sin(im.angle), ny = std::cos(im.angle);  // the surface's normal
  const float k = std::clamp(im.k, 0.0f, 1.0f);
  const bool rate_ok = t - d.last_impact > 0.08f;
  auto burst = [&](int n, float speed, float spread, float life, float size, uint32_t sprite, Rgba c, uint8_t blend,
                   uint16_t flags, float gravity, uint8_t hit = kHitNone) {
    for (int i = 0; i < n; ++i) {
      const float a = std::atan2(ny, nx) + Range(-spread, spread), s = speed * Range(0.4f, 1.0f);
      Particle& p = Spawn(im.x + nx * 0.05f, im.y + ny * 0.05f, std::cos(a) * s, std::sin(a) * s, Range(life * 0.6f, life),
                          size * Range(0.6f, 1.0f), sprite, c);
      p.blend = blend, p.flags = flags, p.gravity = gravity, p.layer = 0, p.hit = hit;
    }
  };
  switch (d.style) {
    case DeathStyle::kPaint:
    case DeathStyle::kInk:
    case DeathStyle::kSlime: {
      if (k < 0.1f) break;
      Rgba c = d.colour;
      if (d.style == DeathStyle::kPaint) {  // a touch of variation in the same colour
        const float v = Range(0.9f, 1.08f);
        c = {std::min(1.0f, c.r * v), std::min(1.0f, c.g * v), std::min(1.0f, c.b * v), 0.96f};
      }
      AddDecal(kDecalSplat, im.x, im.y, im.angle, Range(0.3f, 0.46f) * (0.6f + 0.6f * k), c, 0.18f);
      // Walls and ceilings run.
      if (ny < 0.5f && Rand() < (d.style == DeathStyle::kPaint ? 0.35f : 0.7f))
        AddDecal(kDecalDrip, im.x - nx * 0.04f, im.y - ny * 0.04f, im.angle, Range(0.25f, 0.6f), c, 0.12f);
      if (rate_ok) burst(4, 3.0f * k + 1.0f, 0.9f, 0.7f, 0.06f, S(Sprite::kDot), c, 0, kStretch, 9.0f, kHitSplat);
      d.last_impact = t;
      break;
    }
    case DeathStyle::kConfetti:
      if (!rate_ok) break;
      for (int i = 0; i < 5; ++i) {
        Particle& p = Spawn(im.x, im.y, nx * Range(1, 3) + Range(-1.5f, 1.5f), ny * Range(1, 3) + Range(0, 2), Range(1.2f, 2.2f),
                            Range(0.05f, 0.08f), S(Sprite::kPixel), Hsv(Rand(), 0.75f, 1.0f));
        p.flags = kFlutter | kSway, p.gravity = 3.0f, p.drag = 1.5f, p.aux0 = 0.6f, p.aux1 = 5, p.hit = kHitRest;
      }
      d.last_impact = t;
      break;
    case DeathStyle::kFireworks:
    case DeathStyle::kElectric:
      if (!rate_ok) break;
      burst(5, 4.0f, 1.1f, 0.4f, 0.035f, S(Sprite::kDot),
            d.style == DeathStyle::kElectric ? Rgba{0.35f, 0.75f, 1.0f, 1} : Hsv(Rand(), 0.85f, 1.0f), 2, kStretch, 6.0f);
      d.last_impact = t;
      break;
    case DeathStyle::kIce:
      if (k < 0.15f) break;
      AddDecal(kDecalFrost, im.x, im.y, im.angle, Range(0.2f, 0.32f), {0.85f, 0.95f, 1.0f, 0.75f}, 0.3f);
      if (rate_ok) burst(3, 2.5f, 1.0f, 0.8f, 0.07f, S(Sprite::kShard), {0.8f, 0.95f, 1.0f, 0.9f}, 0, kFlutter, 7.0f, kHitBounce);
      d.last_impact = t;
      break;
    case DeathStyle::kGold:
      if (t - d.last_impact < 0.12f) break;
      burst(1, 3.0f, 0.7f, 1.6f, 0.09f, S(Sprite::kCoin), {1, 1, 1, 1}, 0, kFlutter, 9.0f, kHitBounce);
      d.last_impact = t;
      break;
    case DeathStyle::kFlowers:
      if (k < 0.1f || d.flowers >= 40) break;
      AddDecal(kDecalFlower, im.x, im.y, im.angle, Range(0.17f, 0.25f),
               kFlowerColours[std::min<size_t>(size_t(Rand() * std::size(kFlowerColours)), std::size(kFlowerColours) - 1)], 0.32f);
      ++d.flowers;
      break;
    case DeathStyle::kHearts:
    case DeathStyle::kCandy:
    case DeathStyle::kFeathers:
    case DeathStyle::kBubbles: {
      if (t - d.last_impact < 0.15f) break;
      d.last_impact = t;
      Particle& p = Spawn(im.x + nx * 0.1f, im.y + ny * 0.1f, nx * 1.5f + Range(-0.6f, 0.6f), ny * 1.5f + 1.0f, Range(1.2f, 2.0f),
                          0.1f, S(Sprite::kHeart), Hsv(Range(0.92f, 1.02f), 0.6f, 1.0f));
      if (d.style == DeathStyle::kHearts) p.gravity = -1.0f, p.flags = kSway, p.aux0 = 0.4f, p.aux1 = 3, p.angle = 0, p.hit = kHitPop;
      if (d.style == DeathStyle::kCandy)
        p.sprite = S(Sprite::kCandy), p.c = Hsv(Rand(), 0.6f, 1.0f), p.gravity = 9, p.spin = Range(-8, 8), p.hit = kHitBounce;
      if (d.style == DeathStyle::kFeathers)
        p.sprite = S(Sprite::kFeather), p.c = {1, 1, 0.97f, 1}, p.gravity = 0.8f, p.drag = 2.5f, p.flags = kSway | kRock,
        p.aux0 = 0.5f, p.aux1 = 2.2f, p.aux2 = Range(-0.4f, 0.4f), p.size = 0.14f, p.hit = kHitRest;
      if (d.style == DeathStyle::kBubbles)
        p.sprite = S(Sprite::kBubble), p.c = {0.85f, 0.95f, 1.0f, 0.85f}, p.gravity = -2.5f, p.drag = 1.0f,
        p.flags = kSway | kPop, p.aux0 = 0.3f, p.aux1 = 4, p.size = Range(0.05f, 0.1f), p.hit = kHitPop;
      break;
    }
    default: break;
  }
}

// What each style does over time. `t` is seconds since the death; d.done
// keeps the one-off steps.
void Deaths::Script(Death& d, float t, float dt) {
  auto once = [&](uint32_t bit, bool when) {
    if (!when || (d.done & (1u << bit))) return false;
    d.done |= 1u << bit;
    return true;
  };
  const float cx = d.cx, cy = d.cy;
  auto radial = [&](float smin, float smax, float up, float& vx, float& vy) {
    const float a = Rand() * 2 * kPi, s = Range(smin, smax);
    vx = std::cos(a) * s, vy = std::sin(a) * s + up;
  };
  auto samples_ok = [&] { return d.body_seen && !d.samples.empty(); };
  auto sample = [&]() -> const Sample& { return d.samples[std::min<size_t>(size_t(Rand() * d.samples.size()), d.samples.size() - 1)]; };
  // Continuous emission: `rate` a second while `on`.
  auto emit = [&](bool on, float rate, const auto& fn) {
    if (!on) return;
    d.emit += rate * dt;
    while (d.emit >= 1.0f) d.emit -= 1.0f, fn();
  };
  float vx, vy;
  switch (d.style) {
    case DeathStyle::kConfetti:
      for (int wave = 0; wave < 3; ++wave)
        if (once(wave, t >= wave * 0.22f)) {
          const int n = wave == 0 ? 130 : 45;
          for (int i = 0; i < n; ++i) {
            radial(2.5f, wave == 0 ? 9.0f : 6.0f, 3.5f, vx, vy);
            Particle& p = Spawn(cx, cy, vx, vy, Range(2.2f, 3.8f), Range(0.08f, 0.13f), S(Sprite::kPixel), Hsv(Rand(), 0.75f, 1.0f));
            p.flags = kFlutter | kSway, p.gravity = 3.5f, p.drag = 1.6f, p.aux0 = Range(0.3f, 0.8f), p.aux1 = Range(3, 6);
            p.spin = Range(-6, 6), p.hit = kHitRest;
            if (Rand() < 0.15f) p.sprite = S(Sprite::kStar), p.size *= 1.4f, p.flags = kTwinkle | kSway;
          }
        }
      break;

    case DeathStyle::kPaint:
    case DeathStyle::kInk:
    case DeathStyle::kSlime:
      if (once(0, true))
        for (int i = 0; i < 45; ++i) {
          radial(2.0f, 7.0f, 2.0f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(0.5f, 0.9f), Range(0.05f, 0.11f), S(Sprite::kDot), d.colour);
          p.flags = kStretch, p.gravity = 10.0f, p.drag = 0.4f, p.layer = 0, p.hit = kHitSplat;
        }
      if (d.style == DeathStyle::kSlime)
        emit(samples_ok() && t < 3.0f, 10, [&] {
          const Sample& s = sample();
          Particle& p = Spawn(s.x, s.y, Range(-0.2f, 0.2f), Range(0.3f, 0.8f), Range(0.8f, 1.6f), Range(0.03f, 0.06f),
                              S(Sprite::kBubble), {0.7f, 1.0f, 0.5f, 0.8f});
          p.gravity = -0.6f, p.flags = kPop | kSway, p.aux0 = 0.1f, p.aux1 = 5, p.hit = kHitPop;
        });
      break;

    case DeathStyle::kWormhole:
      if (once(0, true)) d.x = cx, d.y = cy + 0.1f;  // the vortex stays where it opened
      emit(t < 1.7f, 45, [&] {
        const float r = Range(1.6f, 2.6f), a = Rand() * 2 * kPi;
        Particle& p = Spawn(d.x + std::cos(a) * r, d.y + std::sin(a) * r, r, a, 3.0f, Range(0.03f, 0.06f), S(Sprite::kDot),
                            Hsv(Range(0.7f, 0.85f), 0.6f, 1.0f));
        p.flags = kSpiral, p.blend = 2, p.aux0 = d.x, p.aux1 = d.y;
      });
      if (once(1, t >= 2.1f))
        for (int i = 0; i < 40; ++i) {
          radial(2.0f, 6.0f, 0, vx, vy);
          Particle& p = Spawn(d.x, d.y, vx, vy, Range(0.4f, 0.9f), 0.04f, S(Sprite::kDot), Hsv(Range(0.55f, 0.85f), 0.5f, 1.0f));
          p.flags = kStretch, p.blend = 2, p.gravity = 0, p.drag = 3.0f;
        }
      break;

    case DeathStyle::kFireworks: {
      auto rocket = [&] {
        Particle& p = Spawn(cx + Range(-0.2f, 0.2f), cy, Range(-1.8f, 1.8f), Range(7.5f, 10.0f), Range(0.5f, 0.75f), 0.06f,
                            S(Sprite::kDot), {1.0f, 0.85f, 0.6f, 1});
        p.flags = kRocket, p.blend = 2, p.gravity = 6.0f, p.drag = 0.2f, p.aux2 = Rand();
      };
      if (once(0, true)) for (int i = 0; i < 3; ++i) rocket();
      if (once(1, t >= 0.5f)) for (int i = 0; i < 2; ++i) rocket();
      if (once(2, t >= 1.1f)) for (int i = 0; i < 3; ++i) rocket();
      break;
    }

    case DeathStyle::kPixels:
      if (once(0, samples_ok())) {
        // The body breaks into its own colours, on a coarse grid.
        constexpr float kGrid = 0.09f;
        std::vector<std::pair<int, int>> used;
        for (const Sample& s : d.samples) {
          const int gx = int(std::floor(s.x / kGrid)), gy = int(std::floor(s.y / kGrid));
          if (std::find(used.begin(), used.end(), std::make_pair(gx, gy)) != used.end()) continue;
          used.emplace_back(gx, gy);
          const float px = (gx + 0.5f) * kGrid, py = (gy + 0.5f) * kGrid;
          const float dx = px - cx, dy = py - cy, l = std::max(0.05f, std::hypot(dx, dy));
          const float sp = Range(1.5f, 4.0f);
          Particle& p = Spawn(px, py, dx / l * sp, dy / l * sp + Range(1.0f, 3.0f), Range(1.2f, 2.4f), kGrid * 0.5f,
                              S(Sprite::kPixel), {s.c.r, s.c.g, s.c.b, 1});
          // The body's colours, pushed toward 8-bit cyan, magenta and yellow so
          // they read on light levels and dark ones.
          static const float kHues[] = {0.5f, 0.83f, 0.14f};
          p.c = Lerp(p.c, Hsv(kHues[std::min(2, int(Rand() * 3))], 0.9f, 1.0f), 0.6f);
          p.gravity = 7.0f, p.drag = 0.5f, p.angle = 0, p.flags = kShrink, p.layer = 0, p.hit = kHitBounce;
        }
        // A few more around the body, so a small or scattered one still
        // breaks into a cloud of them.
        for (size_t i = used.size(); i < 48; ++i) {
          const Sample& s = sample();
          const float a = Rand() * 2 * kPi, sp = Range(1.0f, 3.5f);
          Particle& p = Spawn(s.x + Range(-0.15f, 0.15f), s.y + Range(-0.15f, 0.15f), std::cos(a) * sp, std::sin(a) * sp + 2.0f,
                              Range(1.0f, 2.0f), kGrid * 0.5f, S(Sprite::kPixel), Hsv(Rand() < 0.5f ? 0.5f : 0.83f, 0.85f, 1.0f));
          p.gravity = 7.0f, p.drag = 0.5f, p.angle = 0, p.flags = kShrink, p.layer = 0, p.hit = kHitBounce;
        }
        for (int i = 0; i < 24; ++i) {  // a blocky burst
          const float a = i * kPi / 12, sp = i % 2 ? 2.5f : 4.5f;
          Particle& p = Spawn(cx, cy, std::cos(a) * sp, std::sin(a) * sp, 0.6f, 0.07f, S(Sprite::kPixel), Hsv(i / 24.0f, 0.85f, 1.0f));
          p.gravity = 0, p.drag = 2, p.angle = 0, p.flags = kShrink;
        }
      }
      break;

    case DeathStyle::kIce:
      if (once(0, true)) {
        Particle& f = Spawn(cx, cy, 0, 0, 0.35f, 0.7f, S(Sprite::kGlow), {0.8f, 0.95f, 1.0f, 0.9f});
        f.blend = 1, f.gravity = 0, f.flags = kShrink;
        for (int i = 0; i < 16; ++i) {
          radial(1.0f, 3.0f, 1.0f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(1.0f, 2.0f), Range(0.04f, 0.07f), S(Sprite::kSnow), {0.9f, 0.97f, 1.0f, 0.9f});
          p.gravity = 1.0f, p.drag = 1.5f, p.spin = Range(-2, 2), p.flags = kSway, p.aux0 = 0.3f, p.aux1 = 3, p.hit = kHitRest;
        }
      }
      emit(samples_ok() && t < 1.4f, 14, [&] {
        const Sample& s = sample();
        Particle& p = Spawn(s.x, s.y, 0, 0, 0.5f, Range(0.07f, 0.11f), S(Sprite::kTwinkle), {0.55f, 0.85f, 1.0f, 1});
        p.gravity = 0, p.blend = 2, p.flags = kGrow | kShrink;
      });
      if (once(1, t >= 1.4f && samples_ok())) {  // ... and shatters
        for (int i = 0; i < 40; ++i) {
          const Sample& s = sample();
          const float dx = s.x - cx, dy = s.y - cy, l = std::max(0.05f, std::hypot(dx, dy));
          Particle& p = Spawn(s.x, s.y, dx / l * Range(1, 3.5f), dy / l * Range(1, 3.5f) + 1.5f, Range(1.0f, 1.8f),
                              Range(0.06f, 0.11f), S(Sprite::kShard), {0.78f, 0.92f, 1.0f, 0.95f});
          p.gravity = 9.0f, p.spin = Range(-9, 9), p.layer = 0, p.hit = kHitBounce;
        }
        Particle& f = Spawn(cx, cy, 0, 0, 0.3f, 0.9f, S(Sprite::kGlow), {0.85f, 0.95f, 1.0f, 0.8f});
        f.blend = 1, f.gravity = 0, f.flags = kShrink;
      }
      break;

    case DeathStyle::kGold:
      if (once(0, true))
        for (int i = 0; i < 34; ++i) {
          radial(2.0f, 6.0f, 4.0f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(1.4f, 2.4f), Range(0.08f, 0.11f), S(Sprite::kCoin), {1, 1, 1, 1});
          p.gravity = 10.0f, p.drag = 0.3f, p.flags = kFlutter, p.angle = 0, p.layer = 0, p.hit = kHitBounce;
        }
      emit(samples_ok(), 6, [&] {
        const Sample& s = sample();
        Particle& p = Spawn(s.x, s.y, 0, 0, 0.5f, Range(0.08f, 0.12f), S(Sprite::kTwinkle), {1.0f, 0.85f, 0.3f, 1});
        p.gravity = 0, p.blend = 2, p.flags = kGrow | kShrink, p.spin = 2;
      });
      break;

    case DeathStyle::kBubbles:
      if (once(0, true))
        for (int i = 0; i < 18; ++i) {
          radial(0.5f, 2.0f, 1.0f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(1.5f, 3.0f), Range(0.06f, 0.14f), S(Sprite::kBubble), {0.85f, 0.95f, 1.0f, 0.85f});
          p.gravity = -2.0f, p.drag = 1.2f, p.flags = kSway | kPop, p.aux0 = 0.3f, p.aux1 = Range(3, 5), p.hit = kHitPop;
        }
      emit(samples_ok() && t < 2.5f, 30, [&] {
        const Sample& s = sample();
        Particle& p = Spawn(s.x, s.y, Range(-0.3f, 0.3f), Range(0.2f, 0.8f), Range(1.2f, 2.6f), Range(0.03f, 0.08f),
                            S(Sprite::kBubble), {0.85f, 0.95f, 1.0f, 0.85f});
        p.gravity = -2.2f, p.drag = 0.8f, p.flags = kSway | kPop | kSwell, p.aux0 = 0.25f, p.aux1 = Range(3, 6), p.aux2 = 0.4f;
        p.hit = kHitPop;
      });
      break;

    case DeathStyle::kFeathers:
      if (once(0, true)) {
        Particle& f = Spawn(cx, cy, 0, 0, 0.4f, 0.6f, S(Sprite::kCloud), {1, 1, 1, 0.8f});
        f.gravity = 0, f.flags = kSwell, f.aux2 = 2.5f;
        for (int i = 0; i < 55; ++i) {
          radial(1.5f, 6.5f, 1.5f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(3.5f, 6.0f), Range(0.11f, 0.17f), S(Sprite::kFeather),
                              Rand() < 0.2f ? Rgba{1.0f, 0.92f, 0.85f, 1} : Rgba{1, 1, 0.98f, 1});
          p.gravity = 0.7f, p.drag = 2.2f, p.flags = kSway | kRock, p.aux0 = Range(0.3f, 0.7f), p.aux1 = Range(1.8f, 2.8f),
          p.aux2 = Range(-0.5f, 0.5f) + (Rand() < 0.5f ? kPi : 0), p.hit = kHitRest;
        }
      }
      break;

    case DeathStyle::kSmokeBomb:
      if (once(0, true)) {
        Particle& f = Spawn(cx, cy, 0, 0, 0.25f, 0.9f, S(Sprite::kGlow), {1, 1, 1, 0.9f});
        f.blend = 1, f.gravity = 0, f.flags = kShrink;
        for (int i = 0; i < 30; ++i) {
          radial(0.6f, 2.2f, 0.3f, vx, vy);
          const float g = Range(0.6f, 0.85f);
          Particle& p = Spawn(cx + vx * 0.08f, cy + vy * 0.08f, vx, vy, Range(1.6f, 2.6f), Range(0.25f, 0.4f), S(Sprite::kCloud),
                              {g, g, g + 0.03f, 0.92f});
          p.gravity = -0.25f, p.drag = 2.2f, p.flags = kSwell, p.aux2 = 0.5f, p.spin = Range(-0.5f, 0.5f);
        }
        for (int i = 0; i < 10; ++i) {  // the ninja's leaves
          Particle& p = Spawn(cx, cy, 0, 0, Range(1.4f, 2.2f), 0.07f, S(Sprite::kLeaf), Hsv(Range(0.22f, 0.32f), 0.7f, 0.75f));
          p.flags = kSpiral, p.aux0 = cx, p.aux1 = cy, p.vx = Range(0.1f, 0.3f), p.vy = Rand() * 2 * kPi;
          p.aux2 = 1;  // outward
        }
      }
      break;

    case DeathStyle::kElectric:
      emit(t < 1.5f, 25, [&] {
        if (!samples_ok()) return;
        const Sample& s = sample();
        radial(1.5f, 4.0f, 0.5f, vx, vy);
        Particle& p = Spawn(s.x, s.y, vx, vy, Range(0.2f, 0.4f), 0.03f, S(Sprite::kDot), {0.35f, 0.75f, 1.0f, 1});
        p.blend = 2, p.flags = kStretch, p.gravity = 4.0f, p.size = 0.045f;
      });
      emit(samples_ok() && t >= 1.5f && t < 4.0f, 8, [&] {
        const Sample& s = sample();
        Particle& p = Spawn(s.x, s.y, Range(-0.1f, 0.1f), Range(0.4f, 0.8f), Range(0.8f, 1.4f), Range(0.06f, 0.1f),
                            S(Sprite::kCloud), {0.3f, 0.3f, 0.32f, 0.5f});
        p.gravity = 0, p.flags = kSwell, p.aux2 = 1.0f;
      });
      break;

    case DeathStyle::kFlowers:
      if (once(0, true))
        for (int i = 0; i < 36; ++i) {
          radial(1.0f, 4.5f, 2.0f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(2.5f, 4.0f), Range(0.06f, 0.09f), S(Sprite::kPetal),
                              Hsv(Range(0.9f, 0.98f), Range(0.25f, 0.45f), 1.0f));
          p.gravity = 1.0f, p.drag = 2.0f, p.flags = kSway, p.aux0 = 0.5f, p.aux1 = 2.5f, p.spin = Range(-3, 3), p.hit = kHitRest;
        }
      break;

    case DeathStyle::kStardust:
      emit(samples_ok() && t < 1.8f, 110, [&] {
        const Sample& s = sample();
        Particle& p = Spawn(s.x, s.y, Range(-0.3f, 0.3f), Range(0.2f, 0.9f), Range(0.8f, 1.8f), Range(0.06f, 0.1f),
                            Rand() < 0.3f ? S(Sprite::kStar) : S(Sprite::kTwinkle), Hsv(Rand() < 0.5f ? 0.12f : Range(0.55f, 0.85f), 0.65f, 1.0f));
        p.gravity = -0.4f, p.drag = 1.0f, p.blend = 2, p.flags = kTwinkle | kGrow, p.spin = Range(-1, 1);
      });
      if (once(0, t >= 1.8f))
        for (int i = 0; i < 24; ++i) {
          radial(0.5f, 2.5f, 1.5f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(0.8f, 1.5f), 0.08f, S(Sprite::kStar), Hsv(Rand(), 0.6f, 1.0f));
          p.gravity = 0.5f, p.drag = 1.5f, p.blend = 2, p.flags = kTwinkle;
        }
      break;

    case DeathStyle::kMelt:
      if (once(0, t >= 0.25f && d.body_seen)) {
        // A darker, glossy pool of the body's colour (a black ninja's, just visible).
        Rgba c{d.body_colour.r * 0.6f, d.body_colour.g * 0.6f, d.body_colour.b * 0.62f, 0.95f};
        if (c.r + c.g + c.b < 0.3f) c = {0.12f, 0.12f, 0.14f, 0.95f};
        AddDecal(kDecalPuddle, cx, FloorBelow(cx, d.miny + 0.1f, 1.5f), 0, std::clamp((d.maxx - d.minx) * 0.8f, 0.6f, 0.9f), c, 0.0f);
      }
      emit(samples_ok() && t < 2.6f, 18, [&] {
        const Sample& s = sample();
        Rgba c{s.c.r * 0.6f, s.c.g * 0.6f, s.c.b * 0.62f, 1};
        if (c.r + c.g + c.b < 0.3f) c = {0.12f, 0.12f, 0.14f, 1};
        Particle& p = Spawn(s.x, s.y, 0, 0, Range(0.5f, 0.8f), Range(0.04f, 0.07f), S(Sprite::kDot), c);
        p.gravity = 6.0f, p.flags = kStretch, p.layer = 0, p.hit = kHitSplat;
      });
      break;

    case DeathStyle::kTeleport:
      if (once(0, t >= 0.3f)) {
        Particle& r = Spawn(cx, d.miny, 0, 0, 0.7f, 0.35f, S(Sprite::kRing), {0.25f, 0.8f, 1.0f, 1});
        r.gravity = 0, r.blend = 0, r.flags = kRing;
      }
      emit(t > 0.25f && t < 1.1f, 50, [&] {
        Particle& p = Spawn(cx + Range(-0.3f, 0.3f), d.miny + Range(0, 1.5f), 0, Range(4, 9), Range(0.4f, 0.8f), Range(0.03f, 0.06f),
                            S(Sprite::kTwinkle), {0.3f, 0.85f, 1.0f, 1});
        p.gravity = 0, p.blend = 2, p.flags = kTwinkle;
      });
      break;

    case DeathStyle::kSpirit:
      emit(t > 0.3f && t < 3.5f, 10, [&] {
        const float rise = (t - 0.3f) * 0.55f;
        Particle& p = Spawn(cx + Range(-0.25f, 0.25f), cy + rise + Range(-0.4f, 0.2f), 0, Range(0.2f, 0.5f),
                            Range(0.6f, 1.1f), Range(0.05f, 0.09f), S(Sprite::kGlow), {0.55f, 0.75f, 1.0f, 0.45f});
        p.gravity = 0;
      });
      break;

    case DeathStyle::kHearts:
      if (once(0, true)) {
        Particle& big = Spawn(cx, cy + 0.2f, 0, 0.6f, 1.6f, 0.35f, S(Sprite::kHeart), {1.0f, 0.3f, 0.45f, 1});
        big.gravity = -0.3f, big.angle = 0, big.flags = kGrow;
        for (int i = 0; i < 30; ++i) {
          radial(1.0f, 4.0f, 1.5f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(1.6f, 3.0f), Range(0.06f, 0.12f), S(Sprite::kHeart),
                              Hsv(Range(0.93f, 1.0f), Range(0.45f, 0.8f), 1.0f));
          p.gravity = -1.2f, p.drag = 2.0f, p.angle = Range(-0.3f, 0.3f), p.flags = kSway | kGrow, p.aux0 = 0.35f, p.aux1 = Range(2, 4);
          p.hit = kHitPop;
        }
      }
      break;

    case DeathStyle::kCandy:
      if (once(0, true)) {
        for (int i = 0; i < 40; ++i) {
          radial(2.5f, 7.0f, 3.5f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(1.6f, 2.6f), Range(0.08f, 0.12f), S(Sprite::kCandy), Hsv(Rand(), 0.65f, 1.0f));
          p.gravity = 10.0f, p.drag = 0.4f, p.spin = Range(-10, 10), p.layer = 0, p.hit = kHitBounce;
          if (Rand() < 0.25f) p.sprite = S(Sprite::kStar), p.size *= 0.9f;
        }
        for (int i = 0; i < 50; ++i) {  // streamers
          radial(2.0f, 6.0f, 3.0f, vx, vy);
          Particle& p = Spawn(cx, cy, vx, vy, Range(2.0f, 3.0f), Range(0.05f, 0.08f), S(Sprite::kPixel), Hsv(Rand(), 0.7f, 1.0f));
          p.flags = kFlutter | kSway, p.gravity = 3.5f, p.drag = 1.6f, p.aux0 = 0.5f, p.aux1 = 4, p.hit = kHitRest;
        }
      }
      break;

    default: break;
  }
}

void Deaths::Simulate(float dt) {
  std::vector<Particle> born;
  for (Particle& p : particles_) {
    p.age += dt;
    if (p.flags & kSpiral) {
      // vx: radius, vy: angle. aux2 = 1 spins outward and up (smoke bomb leaves).
      if (p.aux2 > 0) {
        p.vx += dt * 0.8f, p.vy += dt * 6.0f;
        p.aux1 += dt * 1.2f;
      } else {
        p.vy += dt * (2.0f + 2.5f / (p.vx + 0.2f));
        p.vx -= dt * (0.6f + 1.8f / (p.vx + 0.25f));
        if (p.vx < 0.06f) p.age = p.life;
      }
      p.x = p.aux0 + std::cos(p.vy) * p.vx, p.y = p.aux1 + std::sin(p.vy) * p.vx;
      p.angle = p.vy + kPi / 2;
      continue;
    }
    if (p.resting) continue;
    p.vy -= p.gravity * dt;  // the level's y points up
    const float drag = std::exp(-p.drag * dt);
    p.vx *= drag, p.vy *= drag;
    const float ox = p.x, oy = p.y;
    p.x += p.vx * dt, p.y += p.vy * dt;
    p.angle += p.spin * dt;
    if (p.hit != kHitNone && !solid_.cells.empty() && !solid_.At(ox, oy) && solid_.At(p.x, p.y)) {
      // Which way it met the tile, and the surface's normal (as an angle).
      const bool hit_y = !solid_.At(p.x, oy) || solid_.At(ox, p.y);
      const float angle = hit_y ? (p.vy < 0 ? 0.0f : kPi) : (p.vx > 0 ? kPi / 2 : -kPi / 2);
      switch (p.hit) {
        case kHitSplat:
          AddDecal(kDecalSplat, ox, oy, angle, p.size * Range(1.8f, 2.6f), {p.c.r, p.c.g, p.c.b, std::max(p.c.a, 0.9f)}, 0.08f);
          p.age = p.life;
          break;
        case kHitBounce:
          p.x = ox, p.y = oy;
          if (hit_y) p.vy = -p.vy * 0.45f, p.vx *= 0.7f;
          else p.vx = -p.vx * 0.45f;
          p.spin *= 0.6f;
          if (hit_y && std::fabs(p.vy) < 0.6f && p.vy >= 0) p.resting = true, p.life = std::max(p.life, p.age + 2.0f);
          break;
        case kHitPop:
          p.age = p.life;
          break;
        default:  // comes to rest where it landed, flat
          p.x = ox, p.y = oy;
          if (!hit_y) {  // slides down a wall
            p.vx = 0;
            break;
          }
          if (p.flags & kSway) p.x += std::sin(p.age * p.aux1 + p.seed * 6.28f) * p.aux0 * std::min(1.0f, p.age * 2);
          if (p.flags & kRock) p.angle = p.vy < 0 ? (std::cos(p.aux2) > 0 ? 0.0f : kPi) : p.angle;
          if (p.flags & kFlutter) p.angle = std::round(p.angle / kPi) * kPi;
          p.flags &= uint16_t(~(kSway | kRock | kFlutter));
          p.resting = true, p.life = std::max(p.life, p.age + 2.5f);
          break;
      }
    }
    if (p.flags & kRocket) {
      Particle s = p;
      s.vx = p.vx * 0.1f + Range(-0.4f, 0.4f), s.vy = -1.0f, s.age = 0, s.life = Range(0.2f, 0.4f), s.size = 0.03f;
      s.c = {1.0f, 0.6f, 0.2f, 1}, s.flags = kShrink, s.gravity = 2.0f, s.size = 0.045f;
      born.push_back(s);
      if (p.age >= p.life) {  // burst
        const float hue = p.aux2;
        const bool ring = Rand() < 0.4f;
        for (int i = 0; i < 56; ++i) {
          const float a = i * 2 * kPi / 56 + Range(-0.05f, 0.05f), sp = ring ? 4.2f : Range(1.2f, 4.8f);
          Particle b{};
          b.x = p.x, b.y = p.y, b.vx = std::cos(a) * sp, b.vy = std::sin(a) * sp;
          b.life = Range(1.0f, 1.6f), b.size = 0.06f, b.seed = Rand(), b.sprite = S(Sprite::kDot);
          b.c = Hsv(hue + Range(-0.04f, 0.04f), 0.85f, 1.0f), b.blend = 2, b.layer = 1, b.flags = kStretch | kTwinkle;
          b.gravity = 2.2f, b.drag = 1.6f;
          born.push_back(b);
        }
        Particle f{};
        f.x = p.x, f.y = p.y, f.life = 0.3f, f.size = 0.8f, f.sprite = S(Sprite::kGlow), f.c = Hsv(hue, 0.6f, 1.0f, 0.7f);
        f.blend = 0, f.layer = 1, f.flags = kShrink;
        born.push_back(f);
      }
    }
    if ((p.flags & kPop) && p.age >= p.life) {
      Particle r{};
      r.x = p.x, r.y = p.y, r.life = 0.18f, r.size = p.size, r.sprite = S(Sprite::kRing), r.c = {0.9f, 0.97f, 1.0f, 0.8f};
      r.blend = 0, r.layer = p.layer, r.flags = kRing;
      born.push_back(r);
    }
  }
  particles_.erase(std::remove_if(particles_.begin(), particles_.end(), [](const Particle& p) { return p.age >= p.life; }),
                   particles_.end());
  for (Particle& b : born)
    if (particles_.size() < kParticleMax) particles_.push_back(b);
  for (Decal& d : decals_) d.age += dt;
  decals_.erase(std::remove_if(decals_.begin(), decals_.end(), [](const Decal& d) { return d.kind == kDecalFrost && d.age > 8.0f; }),
                decals_.end());
}

void Deaths::BuildSolid() {
  solid_ = {};
  if (frame_tris_.size() < 6) return;
  float mnx = 1e30f, mny = 1e30f, mxx = -1e30f, mxy = -1e30f;
  for (size_t i = 0; i + 1 < frame_tris_.size(); i += 2)
    mnx = std::min(mnx, frame_tris_[i]), mxx = std::max(mxx, frame_tris_[i]), mny = std::min(mny, frame_tris_[i + 1]),
    mxy = std::max(mxy, frame_tris_[i + 1]);
  if (mxx - mnx > 200 || mxy - mny > 200) return;  // not a level
  Solid& g = solid_;
  g.x0 = std::floor(mnx), g.y0 = std::floor(mny);
  g.w = int(std::ceil((mxx - g.x0) / g.cell)) + 1, g.h = int(std::ceil((mxy - g.y0) / g.cell)) + 1;
  g.cells.assign(size_t(g.w) * size_t(g.h), 0);
  for (size_t t = 0; t + 5 < frame_tris_.size(); t += 6) {
    const float ax = frame_tris_[t], ay = frame_tris_[t + 1], bx = frame_tris_[t + 2], by = frame_tris_[t + 3];
    const float cx = frame_tris_[t + 4], cy = frame_tris_[t + 5];
    const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (std::fabs(area) < 1e-6f) continue;
    const int x0 = std::max(0, int((std::min({ax, bx, cx}) - g.x0) / g.cell));
    const int x1 = std::min(g.w - 1, int((std::max({ax, bx, cx}) - g.x0) / g.cell));
    const int y0 = std::max(0, int((std::min({ay, by, cy}) - g.y0) / g.cell));
    const int y1 = std::min(g.h - 1, int((std::max({ay, by, cy}) - g.y0) / g.cell));
    for (int yy = y0; yy <= y1; ++yy)
      for (int xx = x0; xx <= x1; ++xx) {
        const float px = g.x0 + (xx + 0.5f) * g.cell, py = g.y0 + (yy + 0.5f) * g.cell;
        const float w0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
        const float w1 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
        const float w2 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
        if ((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0)) g.cells[size_t(yy) * size_t(g.w) + size_t(xx)] = 1;
      }
  }
}

float Deaths::FloorBelow(float x, float y, float limit) const {
  if (solid_.cells.empty()) return y - limit;
  for (float d = 0; d < limit; d += solid_.cell * 0.5f)
    if (solid_.At(x, y - d)) return std::floor((y - d - solid_.y0) / solid_.cell + 1) * solid_.cell + solid_.y0;
  return y - limit;
}

void Deaths::OnFrame() {
  std::lock_guard lock(mutex_);
  // A new level: its decals go.
  if (tiles_frame_ == frame_ && tile_hash_ != level_hash_) {
    if (level_hash_ != 0) decals_.clear();
    level_hash_ = tile_hash_;
    BuildSolid();
  }
  frame_tris_.clear();
  ++frame_;
  const double now = Now();
  float dt = last_sim_ < 0 ? 0.0f : float(now - last_sim_);
  last_sim_ = now;
  dt = std::min(dt, 0.25f);
  // Fixed steps of at most 1/60 s, so emission rates and drag hold at any
  // frame rate.
  while (dt > 0) {
    const float step = std::min(dt, 1.0f / 60.0f);
    dt -= step;
    for (Death& d : deaths_) {
      const float t = float(now - d.t0);
      for (const Impact& im : d.pending) HandleImpact(d, im, t);
      d.pending.clear();
      Script(d, t, step);
    }
    Simulate(step);
  }
  // Deaths whose body has not been drawn for a while (the level was left).
  for (auto it = deaths_.begin(); it != deaths_.end();) {
    const bool gone = (it->body_seen && now - it->body_drawn > 3.0) || (!it->body_seen && now - it->t0 > 3.0);
    it = gone ? deaths_.erase(it) : std::next(it);
  }
  for (auto it = alive_.begin(); it != alive_.end();) it = now - it->second.updated > 10.0 ? alive_.erase(it) : std::next(it);
}

// ---------------------------------------------------------------- rendering

bool Deaths::BeforeAnyDraw(const gfx::DrawCall& dc) {
  std::lock_guard lock(mutex_);
  if (LevelColours::IsTilePass(dc)) {
    if (tiles_frame_ != frame_) tiles_frame_ = frame_, tile_hash_ = 1469598103934665603ull;
    // The tiles' geometry (level units, a triangle list): to tell one level
    // from the next, and for particles to land on.
    const float* v = static_cast<const float*>(dc.vertices);
    const uint32_t stride = dc.vertex_stride / 4;
    uint64_t h = tile_hash_ ^ dc.vertex_count;
    if (v && stride >= 2 && !dc.indices16 && !dc.indices32 && dc.topology == plume::RenderPrimitiveTopology::TRIANGLE_LIST)
      for (uint32_t i = 0; i < dc.vertex_count; ++i) {
        const float* p = v + size_t(i) * stride;
        uint32_t bits[2];
        std::memcpy(bits, p, 8);
        h = (h ^ bits[0]) * 1099511628211ull, h = (h ^ bits[1]) * 1099511628211ull;
        frame_tris_.push_back(p[0]), frame_tris_.push_back(p[1]);
      }
    tile_hash_ = h;
    return false;
  }
  if (tiles_frame_ != frame_ || overlay_frame_ == frame_) return false;
  overlay_frame_ = frame_;
  return camera_.size() >= 64 && (!particles_.empty() || !decals_.empty() || !deaths_.empty());
}

bool Deaths::BeforeBody(const gfx::DrawCall& dc, float* verts, uint32_t pos, int32_t col) {
  const float* m = reinterpret_cast<const float*>(dc.constants);
  // The level camera (the menus' is 9/16 by 1, the level's much smaller).
  if (!m || std::fabs(m[0]) > 0.3f || std::fabs(m[0]) < 1e-4f || !dc.effect || dc.vertex_count < 40) return true;
  std::lock_guard lock(mutex_);
  camera_.assign(dc.constants, dc.constants + dc.effect->cbuffer_size);
  const uint32_t stride = dc.vertex_stride / 4;
  float mnx = 1e30f, mny = 1e30f, mxx = -1e30f, mxy = -1e30f;
  for (uint32_t v = 0; v < dc.vertex_count; ++v) {
    if (col >= 0 && verts[size_t(v) * stride + uint32_t(col) + 3] <= 0.0f) continue;
    const float* p = verts + size_t(v) * stride + pos;
    mnx = std::min(mnx, p[0]), mxx = std::max(mxx, p[0]), mny = std::min(mny, p[1]), mxy = std::max(mxy, p[1]);
  }
  if (mnx > mxx) return true;
  const float cx = (mnx + mxx) * 0.5f, cy = (mny + mxy) * 0.5f;
  const double now = Now();

  // A living ninja's body: remember what it looks like.
  for (auto& [key, a] : alive_) {
    if (now - a.updated > 0.25 || std::fabs(cx - a.x) > 1.6f || std::fabs(cy - a.y) > 1.6f || mxx - mnx > 3 || mxy - mny > 3) continue;
    a.drawn = now, a.vertex_count = dc.vertex_count;
    if (style_ != DeathStyle::kClassic) {  // for GHOST
      a.pose.assign(verts, verts + size_t(dc.vertex_count) * stride);
      a.stride = stride, a.pos_off = pos, a.colour_off = col;
    }
    if (body_frame_ != frame_) body_frame_ = frame_, DrawParticles(0, dc.constants);
    return true;
  }

  // A dead one's ragdoll: the nearest death with the same body.
  Death* d = nullptr;
  float best = 14.0f;
  for (Death& o : deaths_) {
    if (o.vertex_count && o.vertex_count != dc.vertex_count) continue;
    const float dist = std::hypot(cx - (o.body_seen ? o.cx : o.x), cy - (o.body_seen ? o.cy : o.y));
    if (dist < best) best = dist, d = &o;
  }
  if (body_frame_ != frame_) body_frame_ = frame_, DrawParticles(0, dc.constants);
  if (!d) return true;
  d->body_seen = true, d->body_drawn = now, d->vertex_count = dc.vertex_count;
  d->cx = cx, d->cy = cy, d->minx = mnx, d->maxx = mxx, d->miny = mny, d->maxy = mxy;
  // Points on the body (with their colours) for the styles that spawn from it.
  d->samples.clear();
  Rgba sum{0, 0, 0, 0};
  const uint32_t step = std::max<uint32_t>(1, dc.vertex_count / 160);
  for (uint32_t v = 0; v < dc.vertex_count; v += step) {
    const float* p = verts + size_t(v) * stride + pos;
    Rgba c{0.1f, 0.1f, 0.1f, 1};
    if (col >= 0) {
      const float* cc = verts + size_t(v) * stride + uint32_t(col);
      if (cc[3] <= 0.0f) continue;
      c = {cc[0], cc[1], cc[2], cc[3]};
    }
    d->samples.push_back({p[0], p[1], c});
    sum.r += c.r, sum.g += c.g, sum.b += c.b, sum.a += 1;
  }
  if (sum.a > 0) d->body_colour = {sum.r / sum.a, sum.g / sum.a, sum.b / sum.a, 1};
  const float t = float(now - d->t0);
  if (d->style == DeathStyle::kSpirit) DrawGhost(*d, dc, t);
  bool draw = true;
  TransformBody(*d, dc, verts, pos, col, t, draw);
  return draw;
}

void Deaths::TransformBody(Death& d, const gfx::DrawCall& dc, float* verts, uint32_t pos, int32_t col, float t, bool& draw) {
  const uint32_t stride = dc.vertex_stride / 4;
  const float cx = d.cx, cy = d.cy;
  auto each = [&](const auto& fn) {
    for (uint32_t v = 0; v < dc.vertex_count; ++v) {
      float* p = verts + size_t(v) * stride + pos;
      float* c = col >= 0 ? verts + size_t(v) * stride + uint32_t(col) : nullptr;
      fn(p, c);
    }
  };
  auto tint = [](float* c, Rgba to, float k) {
    if (!c) return;
    k = std::clamp(k, 0.0f, 1.0f);
    c[0] += (to.r - c[0]) * k, c[1] += (to.g - c[1]) * k, c[2] += (to.b - c[2]) * k;
  };
  switch (d.style) {
    case DeathStyle::kPaint:
    case DeathStyle::kInk:
    case DeathStyle::kSlime: {
      const float k = 0.8f * std::min(1.0f, t / 0.1f);
      each([&](float*, float* c) {
        tint(c, d.colour, k);
        if (c && d.style == DeathStyle::kSlime) c[3] *= 0.85f;
      });
      break;
    }
    case DeathStyle::kWormhole: {
      if (t >= 1.5f) { draw = false; break; }
      const float s = Smooth(0.25f, 1.5f, t), fade = 1 - Smooth(1.2f, 1.5f, t);
      each([&](float* p, float* c) {
        const float dx = p[0] - d.x, dy = p[1] - d.y, r = std::hypot(dx, dy);
        const float a = std::atan2(dy, dx) + s * (4.0f + 2.0f / (r + 0.2f)), rr = r * (1 - s);
        p[0] = d.x + std::cos(a) * rr, p[1] = d.y + std::sin(a) * rr;
        tint(c, {0.55f, 0.3f, 1.0f, 1}, s * 0.7f);
        if (c) c[3] *= fade;
      });
      break;
    }
    case DeathStyle::kPixels:
      if (d.done & 1u) draw = false;
      break;
    case DeathStyle::kIce: {
      if (t >= 1.4f) { draw = false; break; }
      const float k = 0.75f * std::min(1.0f, t / 0.15f);
      each([&](float*, float* c) { tint(c, {0.72f, 0.9f, 1.0f, 1}, k); });
      break;
    }
    case DeathStyle::kGold: {
      const float k = 0.85f * std::min(1.0f, t / 0.25f);
      const float w = d.maxx - d.minx + 1.0f, sweep = d.minx - 0.5f + std::fmod(t * 1.5f, 2.0f) * w;
      each([&](float* p, float* c) {
        tint(c, {1.0f, 0.76f, 0.2f, 1}, k);
        if (c) {
          const float band = std::exp(-(p[0] - sweep) * (p[0] - sweep) / 0.03f) * k;
          c[0] = std::min(1.0f, c[0] + band), c[1] = std::min(1.0f, c[1] + band), c[2] = std::min(1.0f, c[2] + band * 0.8f);
        }
      });
      break;
    }
    case DeathStyle::kBubbles: {
      if (t >= 2.5f) { draw = false; break; }
      const float fade = 1 - Smooth(0.3f, 2.5f, t);
      each([&](float*, float* c) {
        tint(c, {0.6f, 0.95f, 1.0f, 1}, 0.35f);
        if (c) c[3] *= fade;
      });
      break;
    }
    case DeathStyle::kSmokeBomb:
      if (t >= 0.12f) draw = false;
      break;
    case DeathStyle::kElectric: {
      if (t < 1.5f) {
        const bool on = std::fmod(t * 14.0f, 1.0f) < 0.5f;
        uint32_t jit = uint32_t(t * 60) * 2654435761u;
        each([&](float* p, float* c) {
          tint(c, on ? Rgba{0.75f, 0.97f, 1.0f, 1} : Rgba{0.04f, 0.04f, 0.08f, 1}, 0.9f);
          jit ^= jit << 13, jit ^= jit >> 17, jit ^= jit << 5;
          p[0] += (float(jit & 255) / 255.0f - 0.5f) * 0.03f;
        });
      } else {
        each([&](float*, float* c) { tint(c, {0.12f, 0.11f, 0.1f, 1}, 0.75f); });
      }
      break;
    }
    case DeathStyle::kStardust: {
      if (t >= 1.8f) { draw = false; break; }
      const float s = Smooth(0.1f, 1.8f, t);
      each([&](float*, float* c) {
        tint(c, {1.0f, 0.95f, 0.75f, 1}, s * 0.8f);
        if (c) c[3] *= 1 - s;
      });
      break;
    }
    case DeathStyle::kMelt: {
      if (t >= 3.0f) { draw = false; break; }
      const float s = Smooth(0.15f, 2.6f, t), floor = d.miny;
      each([&](float* p, float* c) {
        p[0] = cx + (p[0] - cx) * (1 + 0.7f * s);
        p[1] = floor + (p[1] - floor) * (1 - 0.97f * s);
        if (c) c[0] *= 1 - 0.4f * s, c[1] *= 1 - 0.4f * s, c[2] *= 1 - 0.38f * s, c[3] *= 1 - Smooth(2.6f, 3.0f, t);
      });
      break;
    }
    case DeathStyle::kTeleport: {
      if (t >= 0.45f) { draw = false; break; }
      const float s = Smooth(0.0f, 0.45f, t);
      each([&](float* p, float* c) {
        p[0] = cx + (p[0] - cx) * (1 - 0.9f * s);
        p[1] = d.miny + (p[1] - d.miny) * (1 + 2.5f * s);
        tint(c, {0.6f, 1.0f, 1.0f, 1}, s);
        if (c) c[3] *= 1 - Smooth(0.3f, 0.45f, t);
      });
      break;
    }
    case DeathStyle::kSpirit:
      each([&](float*, float* c) {
        tint(c, {0.3f, 0.3f, 0.35f, 1}, 0.5f);
      });
      break;
    case DeathStyle::kHearts: {
      const float k = 0.4f * std::min(1.0f, t / 0.2f);
      each([&](float*, float* c) { tint(c, {1.0f, 0.45f, 0.65f, 1}, k); });
      break;
    }
    default: break;
  }
  (void)cy;
}

// GHOST: the ninja's last living pose rises out of the body, pale and fading.
void Deaths::DrawGhost(Death& d, const gfx::DrawCall& body, float t) {
  if (d.ghost.empty() || d.ghost_stride != body.vertex_stride / 4 || t < 0.2f || t > 4.0f) return;
  const float k = Smooth(0.2f, 0.6f, t) * (1 - Smooth(2.5f, 4.0f, t));
  const float rise = (t - 0.2f) * 0.55f, sway = 0.12f * std::sin(t * 2.2f), scale = 1.0f + 0.12f * (t - 0.2f);
  ghost_verts_ = d.ghost;
  const uint32_t stride = d.ghost_stride;
  for (size_t v = 0; v + stride <= ghost_verts_.size(); v += stride) {
    float* p = &ghost_verts_[v + d.ghost_pos];
    p[0] = d.cx + sway + (p[0] - d.ghost_cx) * scale;
    p[1] = d.cy + 0.2f + rise + (p[1] - d.ghost_cy) * scale;
    if (d.ghost_colour >= 0) {
      float* c = &ghost_verts_[v + uint32_t(d.ghost_colour)];
      c[0] = c[0] * 0.15f + 0.3f, c[1] = c[1] * 0.15f + 0.55f, c[2] = c[2] * 0.15f + 0.85f;
      c[3] *= 0.85f * k;
    }
  }
  gfx::DrawCall dc = body;
  dc.vertices = ghost_verts_.data();
  dc.vertex_count = uint32_t(ghost_verts_.size() / stride);
  gfx::Renderer::Get().Draw(dc);
}

void Deaths::DrawParticles(uint8_t layer, const uint8_t* constants) {
  static const fx::Effect* effect = gfx::Renderer::Get().Effects().FindByName("RenderVisualEffectBatch");
  if (!effect || effect->cbuffer_size < 64 || !constants) return;
  const fx::Technique* alpha_tech = effect->FindTechnique("AlphaBlended");
  const fx::Technique* add_tech = effect->FindTechnique("Additive");
  alpha_verts_.clear(), add_verts_.clear();
  Batch b{alpha_verts_, add_verts_, layer ? kOverZ : 0.0f};
  const double now = Now();

  if (layer == 1) {
    // Decals first, under everything else over the tiles.
    for (const Decal& dc : decals_) {
      const float grow = std::min(1.0f, dc.age / 0.12f);
      const float nx = -std::sin(dc.angle), ny = std::cos(dc.angle);
      switch (dc.kind) {
        case kDecalSplat: {
          const float s = dc.size * (0.6f + 0.4f * grow), flip = dc.seed < 0.5f ? -1.0f : 1.0f;
          b.Quad(false, S(Sprite::kSplat), dc.x - nx * s * 0.3f, dc.y - ny * s * 0.3f, s * flip, s * 0.62f, dc.angle, dc.c);
          break;
        }
        case kDecalFrost: {  // melts away
          const float s = dc.size * grow, melt = 1 - Smooth(5.0f, 8.0f, dc.age);
          b.Quad(false, S(Sprite::kSplat), dc.x - nx * s * 0.3f, dc.y - ny * s * 0.3f, s, s * 0.5f, dc.angle,
                 {dc.c.r, dc.c.g, dc.c.b, dc.c.a * 0.6f * melt});
          b.Quad(false, S(Sprite::kSnow), dc.x, dc.y, s * 0.45f, s * 0.45f, dc.seed * 6.0f, {0.75f, 0.88f, 1.0f, 0.8f * melt});
          break;
        }
        case kDecalDrip: {
          const float w = 0.035f + 0.02f * dc.seed;
          const float len = dc.size * std::pow(std::min(1.0f, dc.age / 2.0f), 0.7f);
          b.Line(false, S(Sprite::kDot), dc.x, dc.y, dc.x, dc.y - len, w, dc.c);
          b.Quad(false, S(Sprite::kDot), dc.x, dc.y - len, w * 1.6f, w * 1.9f, 0, dc.c);
          break;
        }
        case kDecalPuddle: {
          const float s = dc.size * std::sqrt(std::min(1.0f, dc.age / 2.5f));
          b.Quad(false, S(Sprite::kSplat), dc.x, dc.y, s, s * 0.32f, 0, dc.c);
          b.Quad(true, S(Sprite::kGlow), dc.x - s * 0.25f, dc.y + s * 0.05f, s * 0.3f, s * 0.05f, 0, {1, 1, 1, 0.3f});
          break;
        }
        case kDecalFlower: {
          // Grows out of the surface, with a little overshoot, and sways.
          const float g0 = std::min(1.0f, dc.age / 0.5f);
          const float g = g0 < 1 ? g0 * (1.0f + 0.25f * std::sin(g0 * kPi)) : 1.0f;
          const float h = dc.size * 1.7f * g, sway = 0.08f * std::sin(float(now) * 1.8f + dc.seed * 6.28f);
          const float tx = std::cos(dc.angle), ty = std::sin(dc.angle);  // along the surface
          const float hx = dc.x + nx * h + tx * sway * h, hy = dc.y + ny * h + ty * sway * h;
          const Rgba stem{0.3f, 0.7f, 0.25f, 1};
          b.Line(false, S(Sprite::kPixel), dc.x, dc.y, hx, hy, 0.014f, stem);
          b.Quad(false, S(Sprite::kLeaf), dc.x + nx * h * 0.4f + tx * 0.05f, dc.y + ny * h * 0.4f + ty * 0.05f, 0.05f * g,
                 0.05f * g, dc.angle - 0.9f, stem);
          b.Quad(false, S(Sprite::kFlower), hx, hy, dc.size * g, dc.size * g, dc.angle + sway + dc.seed, dc.c);
          break;
        }
        default: break;
      }
    }

    // Effects drawn fresh each frame.
    for (const Death& d : deaths_) {
      const float t = float(now - d.t0);
      if (d.style == DeathStyle::kWormhole && t < 2.4f) {
        const float R = t < 0.3f ? 1.7f * Smooth(0.0f, 0.3f, t) : t < 1.7f ? 1.7f : 1.7f * (1 - Smooth(1.7f, 2.1f, t));
        if (R > 0.01f) {
          b.Quad(false, S(Sprite::kGlow), d.x, d.y, R * 1.25f, R * 1.25f, 0, {0.06f, 0.0f, 0.12f, 0.92f});
          for (int i = 0; i < 3; ++i) {
            const float rr = R * (0.45f + 0.28f * i + 0.06f * std::sin(t * 5 + i));
            b.Quad(false, S(Sprite::kRing), d.x, d.y, rr, rr, 0, Hsv(0.72f + 0.06f * i, 0.75f, 0.95f, 0.55f));
          }
          for (int arm = 0; arm < 3; ++arm)
            for (int j = 0; j < 16; ++j) {
              const float f = float(j) / 16.0f, a = -t * 5.0f + arm * 2 * kPi / 3 + f * 3.2f;
              const float r = R * (1.05f - f * 0.9f);
              const float sz = 0.045f + 0.05f * (1 - f);
              b.Glow(S(Sprite::kDot), d.x + std::cos(a) * r, d.y + std::sin(a) * r, sz, sz, 0, Hsv(0.75f - 0.25f * f, 0.75f, 1.0f, 0.85f));
            }
        }
        if (t > 2.05f) {
          const float k = 1 - Smooth(2.05f, 2.4f, t);
          b.Quad(true, S(Sprite::kGlow), d.x, d.y, 1.6f * k, 1.6f * k, 0, {1, 0.9f, 1, k});
          b.Quad(false, S(Sprite::kRing), d.x, d.y, 2.5f * (1 - k) + 0.2f, 2.5f * (1 - k) + 0.2f, 0, {0.6f, 0.4f, 1, k});
        }
      }
      if (d.style == DeathStyle::kTeleport && t > 0.2f && t < 1.3f) {
        const float w = 0.45f * Smooth(0.2f, 0.4f, t) * (1 - Smooth(0.6f, 1.3f, t));
        b.Quad(false, S(Sprite::kGlow), d.cx, d.miny + 4.0f, w * 1.8f, 6.0f, 0, {0.2f, 0.75f, 1.0f, 0.55f});
        b.Quad(false, S(Sprite::kGlow), d.cx, d.miny + 4.0f, w * 0.7f, 6.0f, 0, {0.55f, 0.95f, 1.0f, 0.9f});
        b.Quad(true, S(Sprite::kGlow), d.cx, d.miny + 4.0f, w * 0.35f, 6.0f, 0, {1, 1, 1, 0.8f});
      }
      if (d.style == DeathStyle::kElectric && t < 1.5f && d.samples.size() > 2) {
        // Arcs between points on the body, new each frame.
        for (int arc = 0; arc < 3; ++arc) {
          auto pick = [&]() -> const Sample& {
            return d.samples[std::min<size_t>(size_t(Rand() * d.samples.size()), d.samples.size() - 1)];
          };
          const Sample& a = pick();
          const Sample* zp = &pick();
          for (int tries = 0; tries < 8 && std::hypot(zp->x - a.x, zp->y - a.y) > 0.9f; ++tries) zp = &pick();
          const Sample& z = *zp;
          float px = a.x, py = a.y;
          const float ex = z.x + Range(-0.3f, 0.3f), ey = z.y + Range(-0.3f, 0.3f);
          const float dx = ex - px, dy = ey - py, l = std::max(0.05f, std::hypot(dx, dy));
          for (int s = 1; s <= 6; ++s) {
            const float f = s / 6.0f, j = s < 6 ? Range(-0.12f, 0.12f) : 0.0f;
            const float qx = a.x + dx * f - dy / l * j, qy = a.y + dy * f + dx / l * j;
            b.Line(false, S(Sprite::kGlow), px, py, qx, qy, 0.13f, {0.3f, 0.6f, 1.0f, 0.4f});
            b.Line(false, S(Sprite::kDot), px, py, qx, qy, 0.045f, {0.25f, 0.6f, 1.0f, 1});
            b.Line(true, S(Sprite::kDot), px, py, qx, qy, 0.02f, {0.85f, 0.97f, 1.0f, 1});
            px = qx, py = qy;
          }
        }
      }
    }
  }

  for (const Particle& p : particles_) {
    if (p.layer != layer) continue;
    const float f = p.age / p.life;
    float a = p.c.a, size = p.size * 1.5f;  // a level fills the screen: a ninja is small
    if (p.flags & kShrink) size *= 1 - f;
    else a *= std::min(1.0f, (1 - f) / 0.3f);
    a *= std::min(1.0f, p.age / 0.04f + 0.2f);
    if (p.flags & kGrow) size *= std::min(1.0f, p.age / 0.2f);
    if (p.flags & kSwell) size *= 1 + p.age * p.aux2;
    if (p.flags & kTwinkle) a *= 0.55f + 0.45f * std::sin(p.age * 18 + p.seed * 30);
    float x = p.x, y = p.y, hx = size, hy = size, angle = p.angle;
    if (p.flags & kSway) x += std::sin(p.age * p.aux1 + p.seed * 6.28f) * p.aux0 * std::min(1.0f, p.age * 2);
    if (p.flags & kFlutter) hx *= 0.25f + 0.75f * std::fabs(std::cos(p.age * (7 + p.seed * 6) + p.seed * 9));
    if (p.flags & kRock) angle = p.aux2 + 0.7f * std::sin(p.age * p.aux1 + p.seed * 6.28f);
    if (p.flags & kStretch) {
      const float sp = std::hypot(p.vx, p.vy);
      angle = std::atan2(p.vy, p.vx);
      hx = size * (1 + sp * 0.12f), hy = size * 0.7f;
    }
    if (p.flags & kRing) {
      const float r = p.size * (1 + f * 2.5f);
      hx = hy = r, a = p.c.a * (1 - f);
    }
    const Rgba c{p.c.r, p.c.g, p.c.b, a};
    switch (p.blend) {
      case 1: b.Quad(true, p.sprite, x, y, hx, hy, angle, c); break;
      case 2: b.Glow(p.sprite, x, y, hx, hy, angle, c); break;
      default:
        // Pale sprites (feathers, frost, ghostly things) get a faint drop
        // shadow so they read on the light levels too.
        if (0.299f * c.r + 0.587f * c.g + 0.114f * c.b > 0.72f && !(p.flags & kRing))
          b.Quad(false, p.sprite, x + size * 0.18f, y - size * 0.18f, hx, hy, angle, {0.1f, 0.1f, 0.14f, c.a * 0.35f});
        b.Quad(false, p.sprite, x, y, hx, hy, angle, c);
        break;
    }
  }

  auto submit = [&](std::vector<float>& verts, const fx::Technique* tech) {
    if (verts.empty() || !tech || tech->passes.empty()) return;
    gfx::DrawCall dc;
    dc.effect = effect;
    dc.pass = &tech->passes.front();
    dc.constants = constants;
    dc.textures[0] = Trails::Get().Atlas();
    dc.samplers[0].u = dc.samplers[0].v = plume::RenderTextureAddressMode::CLAMP;
    dc.samplers[0].anisotropic = false;
    dc.layout = {{"POSITION", 0, 0, 4}, {"COLOR", 0, 16, 4}, {"TEXCOORD", 0, 32, 4}};
    dc.vertices = verts.data();
    dc.vertex_stride = 48;
    dc.vertex_count = uint32_t(verts.size() / 12);
    dc.topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    gfx::Renderer::Get().Draw(dc);
  };
  submit(alpha_verts_, alpha_tech);
  submit(add_verts_, add_tech);
}

void Deaths::DrawOverlay() {
  float cam[16];
  const bool level_cam = Replays::Get().LevelCamera(cam);
  std::lock_guard lock(mutex_);
  if (level_cam) {  // the level camera, from the tiles (also when no body is drawn)
    camera_.resize(64);
    std::memcpy(camera_.data(), cam, 64);
  }
  if (camera_.size() < 64) return;
  if (body_frame_ != frame_) body_frame_ = frame_, DrawParticles(0, camera_.data());
  DrawParticles(1, camera_.data());
}

}  // namespace nplus::mods

// ---------------------------------------------------------------- hooks

namespace {
using namespace nplus::mods;

constexpr uint32_t kExplosionNoBlood = 0x82082154;  // "DATA:VisualEffects\InGame\ExplosionNoBlood.visfx"
constexpr uint32_t kLaserNoBlood = 0x820820E8;      // "...\NinjaDieLaserNoBlood.visfx"
}  // namespace

REX_EXTERN(__imp__sub_82190860);
REX_EXTERN(__imp__sub_8219A058);

// Effect dispatcher (manager, message). Message type 3 plays an effect:
// +16 a 2x2 rotation, +32/+36 the position, +40 the angle, +88 the .visfx
// path (0 for a sound only), +92 the name, +96 the strength.
REX_HOOK_RAW(sub_82190860) {
  const uint32_t msg = ctx.r4.u32;
  // Only with the native renderer: the Xenos fallback could not draw the
  // replacement, so the game's own blood stays.
  if (Deaths::Get().Style() == DeathStyle::kClassic || !nplus::gfx::Renderer::Get().IsReady() || !msg ||
      Ld32(base, msg) != 3) {
    __imp__sub_82190860(ctx, base);
    return;
  }
  const uint32_t path = Ld32(base, msg + 88), name = Ld32(base, msg + 92);
  const std::string n = LdStr(base, name, 32);
  Deaths::EffectKind kind = Deaths::EffectKind::kOther;
  if (n == "NinjaDieRagdollWet" || n == "NinjaDieRagdollDry") kind = Deaths::EffectKind::kRagdollHit;
  else if (n == "NinjaDieLaser") kind = Deaths::EffectKind::kLaser;
  else if (path && LdStr(base, path, 64) == "DATA:VisualEffects\\InGame\\Explosion.visfx") kind = Deaths::EffectKind::kExplosion;
  if (kind == Deaths::EffectKind::kOther) {
    __imp__sub_82190860(ctx, base);
    return;
  }
  const Deaths::EffectAction action =
      Deaths::Get().OnEffect(kind, LdF(base, msg + 32), LdF(base, msg + 36), LdF(base, msg + 40), LdF(base, msg + 96));
  uint32_t swap = path;
  switch (action) {
    case Deaths::EffectAction::kDropVisual: swap = 0; break;
    case Deaths::EffectAction::kNoBloodExplosion: swap = kExplosionNoBlood; break;
    case Deaths::EffectAction::kNoBloodLaser: swap = kLaserNoBlood; break;
    default: break;
  }
  if (swap != path) St32(base, msg + 88, swap);
  __imp__sub_82190860(ctx, base);
  if (swap != path) St32(base, msg + 88, path);
}

// Ragdoll setup on death (ninja state, character, ?): the death kind is at
// state+80, the position at state+4.
REX_HOOK_RAW(sub_8219A058) {
  const uint32_t state = ctx.r3.u32;
  __imp__sub_8219A058(ctx, base);
  Replays::Get().OnDeath(state, LdF(base, state + 4), LdF(base, state + 8));  // an attempt ends (replays.cpp)
  TrailerMode::Get().OnDeath(state);  // the next death style (trailer_mode.cpp)
  if (Deaths::Get().Style() == DeathStyle::kClassic || !nplus::gfx::Renderer::Get().IsReady()) return;
  Deaths::Get().OnDeath(state, LdF(base, state + 4), LdF(base, state + 8), Ld32(base, state + 80));
}
