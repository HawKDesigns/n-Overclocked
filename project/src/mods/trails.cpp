#include "mods/trails.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>

#include "fx/effect_library.h"
#include "gfx/renderer.h"
#include "mods/data_patch.h"
#include "mods/deaths.h"
#include "mods/replays.h"
#include "mods/trailer_mode.h"
#include "mods/guest.h"
#include "mods/mod_settings.h"
#include "mods/skins.h"
#include "mods/trail_sprites.h"

namespace nplus::mods {

namespace {

constexpr float kTick = 1.0f / 60.0f;
constexpr size_t kPathMax = 40;      // positions kept, in ticks
constexpr size_t kParticleMax = 220;
constexpr double kGhostHistory = 0.5;  // seconds of body snapshots kept
// The Settings screen's preview: how fast its ninja seems to run (level units
// a second, a brisk run) and how much larger its space is than a level's.
constexpr float kPreviewSpeed = 5.0f;
// The preview box around the ninja's centre, in screen pixels (the ninja sits
// at the right of it; data_patch.cpp lays it out).
constexpr float kPreviewLeft = 244, kPreviewRight = 60, kPreviewUp = 93, kPreviewDown = 93;


float Rand(uint32_t& s) {
  s ^= s << 13, s ^= s >> 17, s ^= s << 5;
  return float(s & 0xFFFFFF) / float(0xFFFFFF);
}
float Range(uint32_t& s, float a, float b) { return a + (b - a) * Rand(s); }

struct Rgba {
  float r, g, b, a;
};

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

enum class Blend : uint8_t { kAlpha, kAdditive, kGlow };

// How a particle style spawns and moves. Velocities in level units per
// second as seen on screen, y pointing down (positive gravity falls); the
// level's own y points up, so Emit and Simulate flip them. Drag is a
// per-tick multiplier.
struct Spec {
  float rate = 0, idle = 0;          // particles per tick when running / standing
  float life0 = 1, life1 = 1;
  float size0 = 0.1f, size1 = 0.1f;  // half size
  float jx = 0.2f, jy = 0.3f;        // spawn jitter around the ninja
  float inherit = 0;                 // times the ninja's velocity
  float rvx = 0, rvy = 0;            // random velocity (+-)
  float bvx = 0, bvy = 0;            // base velocity
  float gravity = 0, drag = 1;
  float spin = 0;                    // random spin (+-, rad/s)
  float sway = 0, sway_freq = 0;     // sideways drift
  float wander = 0;                  // random steering
  float grow = 1;                    // size at end of life / at start
  float aspect = 1;                  // quad height / width
  bool tumble = false;               // squash the width as it spins (paper, petals, coins)
  Blend blend = Blend::kAlpha;
  Sprite sprite = Sprite::kDot, alt = Sprite::kDot;
  float alt_chance = 0;
  float oy = 0;                      // spawn offset below the ninja's centre (feet ~0.35)
  uint8_t variants = 1;              // sprite .. sprite + variants - 1, picked at random
  bool align = false;                // turned along its velocity, stretched with speed
  float stretch = 0;
  bool flip = false;                 // mirrored to face the way it moves
  bool pop = false;                  // springs in at birth (bursts, runes)
  bool flap = false;                 // alternates sprite and sprite + 1 (wings)
};

// Each style has one or more emitters.
const std::vector<Spec>& SpecsFor(TrailStyle style) {
  static const auto table = [] {
    std::unordered_map<uint32_t, std::vector<Spec>> t;
    auto set = [&](TrailStyle s, Spec spec) { t[uint32_t(s)].push_back(spec); };
    Spec s;
    // Fire: glowing embers that rise and cool from yellow to red.
    s = {}; s.rate = 1.4f; s.life0 = 0.3f; s.life1 = 0.55f; s.size0 = 0.09f; s.size1 = 0.15f; s.inherit = -0.15f;
    s.rvx = 0.3f; s.bvy = -0.4f; s.gravity = -1.6f; s.drag = 0.96f; s.grow = 0.4f; s.blend = Blend::kGlow; s.sprite = Sprite::kGlow;
    set(TrailStyle::kFire, s);
    // Sparkle: gold glints that twinkle and drift down.
    s = {}; s.rate = 0.8f; s.life0 = 0.5f; s.life1 = 0.9f; s.size0 = 0.08f; s.size1 = 0.13f; s.rvx = 0.4f; s.rvy = 0.4f;
    s.gravity = 2.0f; s.drag = 0.97f; s.blend = Blend::kGlow; s.sprite = Sprite::kTwinkle;
    set(TrailStyle::kSparkle, s);
    // Smoke: grey puffs that swell and fade.
    s = {}; s.rate = 0.7f; s.life0 = 0.7f; s.life1 = 1.0f; s.size0 = 0.12f; s.size1 = 0.17f; s.inherit = -0.1f; s.rvx = 0.15f;
    s.rvy = 0.15f; s.gravity = -0.4f; s.drag = 0.94f; s.grow = 2.4f; s.sprite = Sprite::kDot;
    set(TrailStyle::kSmoke, s);
    // Electric: sparks thrown off the crackling ribbon.
    s = {}; s.rate = 0.6f; s.life0 = 0.15f; s.life1 = 0.3f; s.size0 = 0.05f; s.size1 = 0.09f; s.rvx = 1.5f; s.rvy = 1.5f;
    s.blend = Blend::kGlow; s.sprite = Sprite::kTwinkle;
    set(TrailStyle::kElectric, s);
    // Cash: banknotes (and the odd coin) thrown up, tumbling and fluttering down.
    s = {}; s.rate = 0.45f; s.life0 = 1.3f; s.life1 = 1.9f; s.size0 = 0.26f; s.size1 = 0.32f; s.inherit = -0.1f; s.rvx = 1.2f;
    s.rvy = 0.5f; s.bvy = -1.6f; s.gravity = 2.2f; s.drag = 0.975f; s.spin = 4; s.sway = 0.7f; s.sway_freq = 3;
    s.tumble = true; s.sprite = Sprite::kBill; s.alt = Sprite::kCoin; s.alt_chance = 0.25f;
    set(TrailStyle::kCash, s);
    // Shuriken: dropped stars that spin fast and fall.
    s = {}; s.rate = 0.3f; s.life0 = 0.8f; s.life1 = 1.1f; s.size0 = 0.12f; s.size1 = 0.15f; s.inherit = -0.2f; s.rvx = 0.8f;
    s.rvy = 0.3f; s.bvy = -0.8f; s.gravity = 6.0f; s.spin = 20; s.sprite = Sprite::kShuriken;
    set(TrailStyle::kShuriken, s);
    // Hearts: rise and sway, swelling a little.
    s = {}; s.rate = 0.45f; s.life0 = 1.0f; s.life1 = 1.4f; s.size0 = 0.09f; s.size1 = 0.14f; s.rvx = 0.3f; s.bvy = -0.9f;
    s.gravity = -0.2f; s.drag = 0.99f; s.sway = 0.5f; s.sway_freq = 4; s.grow = 1.3f; s.sprite = Sprite::kHeart;
    set(TrailStyle::kHearts, s);
    // Stars: burst out, spin and fall.
    s = {}; s.rate = 0.6f; s.life0 = 0.6f; s.life1 = 1.0f; s.size0 = 0.08f; s.size1 = 0.14f; s.rvx = 1.0f; s.rvy = 1.0f;
    s.gravity = 1.4f; s.drag = 0.97f; s.spin = 5; s.grow = 0.5f; s.sprite = Sprite::kStar;
    set(TrailStyle::kStars, s);
    // Confetti: paper flecks of every colour, flipping as they fall.
    s = {}; s.rate = 1.6f; s.life0 = 1.2f; s.life1 = 1.8f; s.size0 = 0.05f; s.size1 = 0.075f; s.rvx = 1.4f; s.rvy = 0.8f;
    s.bvy = -1.3f; s.gravity = 2.6f; s.drag = 0.97f; s.spin = 12; s.sway = 0.3f; s.sway_freq = 5; s.aspect = 0.55f;
    s.tumble = true; s.sprite = Sprite::kPixel;
    set(TrailStyle::kConfetti, s);
    // Bubbles: float up, wobble, pop.
    s = {}; s.rate = 0.45f; s.life0 = 1.2f; s.life1 = 2.0f; s.size0 = 0.06f; s.size1 = 0.13f; s.rvx = 0.3f; s.rvy = 0.2f;
    s.bvy = -0.6f; s.gravity = -0.5f; s.drag = 0.98f; s.sway = 0.3f; s.sway_freq = 3; s.sprite = Sprite::kBubble;
    set(TrailStyle::kBubbles, s);
    // Snow: drifts down slowly.
    s = {}; s.rate = 0.8f; s.idle = 0.05f; s.life0 = 1.5f; s.life1 = 2.2f; s.size0 = 0.06f; s.size1 = 0.11f; s.rvx = 0.3f;
    s.bvy = 0.3f; s.gravity = 0.4f; s.drag = 0.98f; s.spin = 1.2f; s.sway = 0.35f; s.sway_freq = 2; s.sprite = Sprite::kSnow;
    set(TrailStyle::kSnow, s);
    // Sakura: pink petals tumbling on the wind.
    s = {}; s.rate = 0.8f; s.life0 = 1.4f; s.life1 = 2.0f; s.size0 = 0.09f; s.size1 = 0.13f; s.inherit = -0.1f; s.rvx = 0.6f;
    s.rvy = 0.3f; s.gravity = 0.8f; s.drag = 0.97f; s.spin = 3; s.sway = 0.6f; s.sway_freq = 2.5f; s.tumble = true;
    s.sprite = Sprite::kPetal;
    set(TrailStyle::kSakura, s);
    // Leaves: autumn colours.
    s = {}; s.rate = 0.5f; s.life0 = 1.4f; s.life1 = 2.0f; s.size0 = 0.11f; s.size1 = 0.15f; s.inherit = -0.1f; s.rvx = 0.6f;
    s.rvy = 0.3f; s.gravity = 1.0f; s.drag = 0.97f; s.spin = 2.5f; s.sway = 0.7f; s.sway_freq = 2; s.tumble = true;
    s.sprite = Sprite::kLeaf;
    set(TrailStyle::kLeaves, s);
    // Music: notes float up, swaying.
    s = {}; s.rate = 0.4f; s.life0 = 1.2f; s.life1 = 1.6f; s.size0 = 0.14f; s.size1 = 0.18f; s.rvx = 0.3f; s.bvy = -0.8f;
    s.gravity = -0.2f; s.sway = 0.4f; s.sway_freq = 3; s.sprite = Sprite::kNote;
    set(TrailStyle::kMusic, s);
    // Matrix: green digits raining down, flickering between 0 and 1.
    s = {}; s.rate = 1.6f; s.idle = 0.1f; s.life0 = 0.6f; s.life1 = 1.0f; s.size0 = 0.09f; s.size1 = 0.1f; s.jx = 0.5f;
    s.jy = 0.6f; s.bvy = 1.6f; s.sprite = Sprite::kZero;
    set(TrailStyle::kMatrix, s);
    // Pixels: retro blocks snapped to a grid, shrinking away.
    s = {}; s.rate = 1.0f; s.life0 = 0.5f; s.life1 = 0.8f; s.size0 = 0.06f; s.size1 = 0.09f; s.rvx = 0.2f; s.rvy = 0.2f;
    s.grow = 0.0f; s.sprite = Sprite::kPixel;
    set(TrailStyle::kPixels, s);
    // Comet: sparks off the glowing tail.
    s = {}; s.rate = 0.7f; s.life0 = 0.25f; s.life1 = 0.45f; s.size0 = 0.05f; s.size1 = 0.08f; s.inherit = -0.2f; s.rvx = 0.6f;
    s.rvy = 0.6f; s.blend = Blend::kGlow; s.sprite = Sprite::kTwinkle;
    set(TrailStyle::kComet, s);
    // Fireflies: glowing motes that wander and blink, even while standing.
    s = {}; s.rate = 0.5f; s.idle = 0.06f; s.life0 = 1.5f; s.life1 = 2.5f; s.size0 = 0.08f; s.size1 = 0.12f; s.jx = 0.5f;
    s.jy = 0.5f; s.rvx = 0.4f; s.rvy = 0.4f; s.drag = 0.95f; s.wander = 4; s.blend = Blend::kGlow; s.sprite = Sprite::kGlow;
    set(TrailStyle::kFireflies, s);
    // ---- themed
    // Sandstorm: dusty puffs and blown grains.
    s = {}; s.rate = 0.7f; s.life0 = 0.6f; s.life1 = 1.0f; s.size0 = 0.1f; s.size1 = 0.16f; s.inherit = -0.2f; s.rvx = 0.3f;
    s.rvy = 0.2f; s.bvy = -0.15f; s.gravity = -0.1f; s.drag = 0.95f; s.grow = 2.6f; s.sprite = Sprite::kDot;
    set(TrailStyle::kSandstorm, s);
    s = {}; s.rate = 1.0f; s.life0 = 0.5f; s.life1 = 0.8f; s.size0 = 0.016f; s.size1 = 0.026f; s.inherit = -0.3f; s.rvx = 0.8f;
    s.rvy = 0.5f; s.gravity = 0.6f; s.drag = 0.97f; s.sprite = Sprite::kPixel;
    set(TrailStyle::kSandstorm, s);
    // Horseshoes: flipped up and spinning; dust kicked up at the feet.
    s = {}; s.rate = 0.22f; s.life0 = 0.9f; s.life1 = 1.2f; s.size0 = 0.11f; s.size1 = 0.14f; s.inherit = -0.15f; s.rvx = 0.6f;
    s.rvy = 0.3f; s.bvy = -1.4f; s.gravity = 5.0f; s.spin = 9; s.sprite = Sprite::kHorseshoe;
    set(TrailStyle::kHorseshoes, s);
    s = {}; s.rate = 0.5f; s.life0 = 0.5f; s.life1 = 0.8f; s.size0 = 0.08f; s.size1 = 0.12f; s.oy = 0.35f; s.jy = 0.05f;
    s.inherit = -0.1f; s.rvx = 0.4f; s.rvy = 0.1f; s.gravity = -0.3f; s.drag = 0.92f; s.grow = 2.2f; s.sprite = Sprite::kDot;
    set(TrailStyle::kHorseshoes, s);
    // Rocket: (flame ribbon) smoke and sparks.
    s = {}; s.rate = 0.8f; s.life0 = 0.8f; s.life1 = 1.2f; s.size0 = 0.1f; s.size1 = 0.15f; s.inherit = -0.2f; s.rvx = 0.2f;
    s.rvy = 0.2f; s.gravity = -0.5f; s.drag = 0.95f; s.grow = 3.0f; s.sprite = Sprite::kDot;
    set(TrailStyle::kRocket, s);
    s = {}; s.rate = 0.4f; s.life0 = 0.2f; s.life1 = 0.4f; s.size0 = 0.04f; s.size1 = 0.07f; s.rvx = 1.2f; s.rvy = 1.2f;
    s.gravity = 2.0f; s.blend = Blend::kGlow; s.sprite = Sprite::kTwinkle;
    set(TrailStyle::kRocket, s);
    // Doubloons: gold coins tumbling out, with glints.
    s = {}; s.rate = 0.4f; s.life0 = 1.2f; s.life1 = 1.6f; s.size0 = 0.09f; s.size1 = 0.12f; s.inherit = -0.1f; s.rvx = 1.0f;
    s.rvy = 0.4f; s.bvy = -1.6f; s.gravity = 3.2f; s.drag = 0.98f; s.spin = 6; s.tumble = true; s.sprite = Sprite::kDoubloon;
    set(TrailStyle::kDoubloons, s);
    s = {}; s.rate = 0.3f; s.life0 = 0.3f; s.life1 = 0.5f; s.size0 = 0.05f; s.size1 = 0.08f; s.rvx = 0.5f; s.rvy = 0.5f;
    s.gravity = 0.5f; s.blend = Blend::kGlow; s.sprite = Sprite::kTwinkle;
    set(TrailStyle::kDoubloons, s);
    // Forge sparks: streaks that arc and fall, a few floating embers.
    s = {}; s.rate = 1.6f; s.life0 = 0.3f; s.life1 = 0.6f; s.size0 = 0.05f; s.size1 = 0.08f; s.rvx = 2.2f; s.rvy = 1.4f;
    s.bvy = -1.2f; s.gravity = 6.0f; s.drag = 0.98f; s.align = true; s.stretch = 0.35f; s.blend = Blend::kGlow;
    s.sprite = Sprite::kStreak;
    set(TrailStyle::kForgeSparks, s);
    s = {}; s.rate = 0.3f; s.life0 = 0.4f; s.life1 = 0.7f; s.size0 = 0.04f; s.size1 = 0.06f; s.rvx = 0.3f; s.rvy = 0.2f;
    s.gravity = -0.6f; s.blend = Blend::kGlow; s.sprite = Sprite::kGlow;
    set(TrailStyle::kForgeSparks, s);
    // Runes: glyphs rising and turning, motes around them.
    s = {}; s.rate = 0.18f; s.idle = 0.02f; s.life0 = 1.0f; s.life1 = 1.5f; s.size0 = 0.1f; s.size1 = 0.14f; s.rvx = 0.2f;
    s.bvy = -0.35f; s.gravity = -0.15f; s.drag = 0.98f; s.spin = 1.2f; s.grow = 1.3f; s.pop = true; s.variants = 3;
    s.blend = Blend::kGlow; s.sprite = Sprite::kRune1;
    set(TrailStyle::kRunes, s);
    s = {}; s.rate = 0.5f; s.life0 = 0.5f; s.life1 = 0.9f; s.size0 = 0.03f; s.size1 = 0.05f; s.jx = 0.3f; s.jy = 0.4f;
    s.wander = 3; s.drag = 0.95f; s.blend = Blend::kGlow; s.sprite = Sprite::kGlow;
    set(TrailStyle::kRunes, s);
    // Frost: (icy ribbon) shards and flakes.
    s = {}; s.rate = 0.35f; s.life0 = 0.8f; s.life1 = 1.2f; s.size0 = 0.07f; s.size1 = 0.11f; s.rvx = 0.6f; s.rvy = 0.3f;
    s.bvy = -0.6f; s.gravity = 3.0f; s.spin = 6; s.sprite = Sprite::kShard;
    set(TrailStyle::kFrost, s);
    s = {}; s.rate = 0.6f; s.life0 = 1.0f; s.life1 = 1.6f; s.size0 = 0.03f; s.size1 = 0.05f; s.rvx = 0.3f; s.gravity = 0.3f;
    s.drag = 0.98f; s.sway = 0.3f; s.sway_freq = 3; s.spin = 1; s.sprite = Sprite::kSnow;
    set(TrailStyle::kFrost, s);
    // Gears: gears and nuts flung out, spinning.
    s = {}; s.rate = 0.25f; s.life0 = 1.0f; s.life1 = 1.4f; s.size0 = 0.1f; s.size1 = 0.15f; s.rvx = 0.8f; s.rvy = 0.3f;
    s.bvy = -1.2f; s.gravity = 4.0f; s.spin = 10; s.sprite = Sprite::kGear;
    set(TrailStyle::kGears, s);
    s.size0 = 0.05f; s.size1 = 0.07f; s.spin = 14; s.sprite = Sprite::kNut;
    set(TrailStyle::kGears, s);
    // Food fight: pizza, tomatoes and carrots, tumbling.
    s = {}; s.rate = 0.35f; s.life0 = 1.1f; s.life1 = 1.5f; s.size0 = 0.1f; s.size1 = 0.13f; s.inherit = -0.1f; s.rvx = 1.0f;
    s.rvy = 0.4f; s.bvy = -1.6f; s.gravity = 3.5f; s.spin = 8; s.variants = 3; s.sprite = Sprite::kPizza;
    set(TrailStyle::kFoodFight, s);
    // Deep sea: bubbles, and now and then a fish swimming off.
    s = {}; s.rate = 0.5f; s.idle = 0.03f; s.life0 = 1.0f; s.life1 = 1.6f; s.size0 = 0.03f; s.size1 = 0.08f; s.bvy = -0.8f;
    s.gravity = -0.6f; s.drag = 0.98f; s.sway = 0.3f; s.sway_freq = 4; s.sprite = Sprite::kBubble;
    set(TrailStyle::kDeepSea, s);
    s = {}; s.rate = 0.06f; s.idle = 0.01f; s.life0 = 1.6f; s.life1 = 2.2f; s.size0 = 0.09f; s.size1 = 0.12f; s.inherit = -0.05f;
    s.rvx = 0.9f; s.rvy = 0.2f; s.wander = 1.5f; s.drag = 0.98f; s.flip = true; s.sprite = Sprite::kFish;
    set(TrailStyle::kDeepSea, s);
    // Kapow: (speed lines) comic bursts popping up.
    s = {}; s.rate = 0.12f; s.life0 = 0.45f; s.life1 = 0.6f; s.size0 = 0.2f; s.size1 = 0.26f; s.jx = 0.3f; s.jy = 0.3f;
    s.inherit = -0.1f; s.spin = 0.6f; s.pop = true; s.variants = 2; s.sprite = Sprite::kPow;
    set(TrailStyle::kKapow, s);
    // Bats: flapping off into the dark.
    s = {}; s.rate = 0.25f; s.life0 = 1.0f; s.life1 = 1.5f; s.size0 = 0.09f; s.size1 = 0.13f; s.inherit = -0.1f; s.rvx = 0.8f;
    s.bvy = -0.9f; s.gravity = -0.4f; s.wander = 3; s.drag = 0.97f; s.flap = true; s.sprite = Sprite::kBat1;
    set(TrailStyle::kBats, s);
    // Harvest: leaves and straw, and the odd crow taking off.
    s = {}; s.rate = 0.4f; s.life0 = 1.4f; s.life1 = 2.0f; s.size0 = 0.1f; s.size1 = 0.14f; s.inherit = -0.1f; s.rvx = 0.6f;
    s.rvy = 0.3f; s.gravity = 1.0f; s.drag = 0.97f; s.spin = 2.5f; s.sway = 0.7f; s.sway_freq = 2; s.tumble = true;
    s.sprite = Sprite::kLeaf;
    set(TrailStyle::kHarvest, s);
    s = {}; s.rate = 0.4f; s.life0 = 0.8f; s.life1 = 1.2f; s.size0 = 0.06f; s.size1 = 0.08f; s.rvx = 0.8f; s.rvy = 0.4f;
    s.bvy = -0.6f; s.gravity = 1.5f; s.drag = 0.97f; s.spin = 6; s.sprite = Sprite::kStraw;
    set(TrailStyle::kHarvest, s);
    s = {}; s.rate = 0.02f; s.life0 = 1.6f; s.life1 = 2.0f; s.size0 = 0.12f; s.size1 = 0.15f; s.rvx = 1.2f; s.bvy = -1.0f;
    s.gravity = -0.3f; s.wander = 0.5f; s.flip = true; s.sprite = Sprite::kCrow;
    set(TrailStyle::kHarvest, s);
    // UFO: little saucers darting about, green motes.
    s = {}; s.rate = 0.08f; s.idle = 0.01f; s.life0 = 1.6f; s.life1 = 2.4f; s.size0 = 0.1f; s.size1 = 0.13f; s.jx = 0.4f;
    s.jy = 0.4f; s.rvx = 0.5f; s.rvy = 0.3f; s.wander = 6; s.drag = 0.95f; s.sprite = Sprite::kSaucer;
    set(TrailStyle::kUfo, s);
    s = {}; s.rate = 0.4f; s.life0 = 0.4f; s.life1 = 0.7f; s.size0 = 0.03f; s.size1 = 0.05f; s.rvx = 0.3f; s.rvy = 0.3f;
    s.blend = Blend::kGlow; s.sprite = Sprite::kGlow;
    set(TrailStyle::kUfo, s);
    // Thunder: (crackling ribbon) bolts flashing around.
    s = {}; s.rate = 0.3f; s.life0 = 0.15f; s.life1 = 0.3f; s.size0 = 0.1f; s.size1 = 0.16f; s.rvx = 0.6f; s.rvy = 0.6f;
    s.blend = Blend::kGlow; s.sprite = Sprite::kBolt;
    set(TrailStyle::kThunder, s);
    // Wood chips: chips flying, sawdust.
    s = {}; s.rate = 0.45f; s.life0 = 1.0f; s.life1 = 1.4f; s.size0 = 0.06f; s.size1 = 0.09f; s.rvx = 1.0f; s.rvy = 0.4f;
    s.bvy = -1.3f; s.gravity = 4.0f; s.spin = 10; s.tumble = true; s.sprite = Sprite::kChip;
    set(TrailStyle::kWoodChips, s);
    s = {}; s.rate = 0.7f; s.life0 = 0.5f; s.life1 = 0.8f; s.size0 = 0.012f; s.size1 = 0.02f; s.rvx = 0.5f; s.rvy = 0.3f;
    s.gravity = 0.5f; s.drag = 0.96f; s.sprite = Sprite::kPixel;
    set(TrailStyle::kWoodChips, s);
    return t;
  }();
  static const std::vector<Spec> none;
  auto it = table.find(uint32_t(style));
  return it == table.end() ? none : it->second;
}

// Particle colour by style; k = age / life.
Rgba ParticleColour(TrailStyle style, float k, float seed, float hue, float age, Sprite sprite) {
  const float fade = 1 - k;
  switch (style) {
    case TrailStyle::kSandstorm:
      return sprite == Sprite::kPixel ? Rgba{0.92f, 0.8f, 0.55f, fade} : Rgba{0.84f, 0.72f, 0.5f, 0.38f * fade};
    case TrailStyle::kHorseshoes:
      return sprite == Sprite::kDot ? Rgba{0.72f, 0.62f, 0.48f, 0.4f * fade} : Rgba{1, 1, 1, std::min(1.0f, fade * 4)};
    case TrailStyle::kRocket: {
      if (sprite == Sprite::kTwinkle) return {1.0f, 0.75f, 0.3f, fade};
      const float g = 0.55f + 0.2f * seed;
      return {g, g, g, 0.35f * fade};
    }
    case TrailStyle::kDoubloons:
      return sprite == Sprite::kTwinkle ? Rgba{1.0f, 0.9f, 0.45f, fade} : Rgba{1, 1, 1, std::min(1.0f, fade * 3)};
    case TrailStyle::kForgeSparks:
      if (sprite == Sprite::kGlow) return {1.0f, 0.45f, 0.1f, fade * 0.8f};
      return k < 0.3f ? Lerp({1.0f, 0.95f, 0.7f, 1}, {1.0f, 0.65f, 0.15f, 1}, k / 0.3f)
                      : Lerp({1.0f, 0.65f, 0.15f, 1}, {0.85f, 0.15f, 0.05f, 0}, (k - 0.3f) / 0.7f);
    case TrailStyle::kRunes: {
      Rgba c = Hsv(0.72f + 0.1f * std::sin(age * 2 + seed * 6.28f) + 0.08f * hue, 0.65f, 1.0f);
      c.a = std::min(1.0f, k * 6) * std::min(1.0f, fade * 2.5f) * (sprite == Sprite::kGlow ? 0.7f : 1.0f);
      return c;
    }
    case TrailStyle::kFrost: return {1, 1, 1, std::min(1.0f, fade * 2.5f)};
    case TrailStyle::kGears:
    case TrailStyle::kFoodFight:
    case TrailStyle::kWoodChips:
      if (sprite == Sprite::kPixel) return {0.86f, 0.7f, 0.46f, fade};
      return {1, 1, 1, std::min(1.0f, fade * 4)};
    case TrailStyle::kDeepSea:
      if (sprite == Sprite::kFish) return {1, 1, 1, std::min(1.0f, k * 8) * std::min(1.0f, fade * 3)};
      return {1, 1, 1, k > 0.9f ? (1 - k) * 10 : 0.9f};
    case TrailStyle::kKapow: return {1, 1, 1, std::min(1.0f, fade * 4)};
    case TrailStyle::kBats: return {1, 1, 1, std::min(1.0f, k * 8) * std::min(1.0f, fade * 2.5f)};
    case TrailStyle::kHarvest: {
      if (sprite == Sprite::kStraw) return {0.95f - 0.1f * hue, 0.82f - 0.14f * hue, 0.38f - 0.13f * hue, std::min(1.0f, fade * 3)};
      if (sprite == Sprite::kCrow) return {1, 1, 1, std::min(1.0f, k * 8) * std::min(1.0f, fade * 3)};
      static const Rgba autumn[] = {{0.93f, 0.55f, 0.12f, 1}, {0.85f, 0.25f, 0.1f, 1}, {0.95f, 0.78f, 0.2f, 1}, {0.6f, 0.35f, 0.15f, 1}};
      Rgba c = autumn[int(hue * 3.999f)];
      c.a = std::min(1.0f, fade * 2.5f);
      return c;
    }
    case TrailStyle::kUfo:
      if (sprite == Sprite::kGlow) return {0.45f, 1.0f, 0.55f, fade};
      return {1, 1, 1, std::min(1.0f, k * 6) * std::min(1.0f, fade * 4)};
    case TrailStyle::kThunder: {
      const float flick = (int(age * 40 + seed * 7) & 1) ? 1.0f : 0.55f;
      return {1.0f, 0.95f - 0.65f * hue, 0.45f + 0.3f * hue, fade * flick};
    }
    case TrailStyle::kFire: return Lerp({1.0f, 0.85f, 0.3f, 0.95f}, {0.85f, 0.15f, 0.05f, 0.0f}, k);
    case TrailStyle::kSparkle: return {1.0f, 0.8f, 0.15f, fade * (0.6f + 0.4f * std::sin(age * 30 + seed * 20))};
    case TrailStyle::kSmoke: { const float g = 0.35f + 0.15f * seed; return {g, g, g * 0.97f, 0.4f * fade}; }
    case TrailStyle::kElectric: return {0.4f, 0.85f, 1.0f, fade};
    case TrailStyle::kCash: return {1, 1, 1, std::min(1.0f, fade * 3)};
    case TrailStyle::kShuriken: return {1, 1, 1, std::min(1.0f, fade * 4)};
    case TrailStyle::kHearts: { Rgba c = Hsv(0.95f + 0.05f * seed, 0.55f + 0.3f * hue, 1.0f); c.a = std::min(1.0f, fade * 2.5f); return c; }
    case TrailStyle::kStars: { Rgba c = Hsv(0.08f + 0.08f * hue, 0.8f, 1.0f); c.a = std::min(1.0f, fade * 2); return c; }
    case TrailStyle::kConfetti: { Rgba c = Hsv(hue, 0.85f, 0.95f); c.a = std::min(1.0f, fade * 3); return c; }
    case TrailStyle::kBubbles: return {1, 1, 1, k > 0.9f ? (1 - k) * 10 : 0.9f};
    case TrailStyle::kSnow: return {1, 1, 1, std::min(1.0f, fade * 2.5f)};
    case TrailStyle::kSakura: { Rgba c = Lerp({1.0f, 0.62f, 0.78f, 1}, {0.92f, 0.38f, 0.6f, 1}, hue); c.a = std::min(1.0f, fade * 2.5f); return c; }
    case TrailStyle::kLeaves: {
      static const Rgba autumn[] = {{0.93f, 0.55f, 0.12f, 1}, {0.85f, 0.25f, 0.1f, 1}, {0.95f, 0.78f, 0.2f, 1}, {0.6f, 0.35f, 0.15f, 1}};
      Rgba c = autumn[int(hue * 3.999f)];
      c.a = std::min(1.0f, fade * 2.5f);
      return c;
    }
    case TrailStyle::kMusic: { Rgba c = Hsv(hue, 0.75f, 0.75f); c.a = std::min(1.0f, fade * 2.5f); return c; }
    case TrailStyle::kMatrix: { const float flick = 0.75f + 0.25f * std::sin(age * 40 + seed * 9); return {0.05f, 0.62f * flick + 0.1f, 0.22f, fade}; }
    case TrailStyle::kPixels: {
      static const Rgba retro[] = {{0.9f, 0.2f, 0.2f, 1}, {0.95f, 0.55f, 0.1f, 1}, {0.95f, 0.85f, 0.15f, 1},
                                   {0.2f, 0.75f, 0.3f, 1}, {0.2f, 0.45f, 0.9f, 1}, {0.6f, 0.3f, 0.85f, 1}};
      return retro[int(hue * 5.999f)];
    }
    case TrailStyle::kComet: return {0.6f, 0.85f, 1.0f, fade};
    case TrailStyle::kFireflies: {
      const float blink = 0.35f + 0.65f * std::max(0.0f, std::sin(age * 4 + seed * 6.28f));
      return {0.55f, 0.9f, 0.05f, std::min(1.0f, k * 5) * std::min(1.0f, fade * 3) * blink};
    }
    default: return {1, 1, 1, fade};
  }
}

}  // namespace

const char* TrailStyleName(TrailStyle style) {
  switch (style) {
    case TrailStyle::kOff: return "OFF";
    case TrailStyle::kStreak: return "STREAK";
    case TrailStyle::kRainbow: return "RAINBOW";
    case TrailStyle::kFire: return "FIRE";
    case TrailStyle::kSparkle: return "SPARKLE";
    case TrailStyle::kSmoke: return "SMOKE";
    case TrailStyle::kElectric: return "ELECTRIC";
    case TrailStyle::kGhost: return "GHOST";
    case TrailStyle::kShadow: return "SHADOW CLONE";
    case TrailStyle::kNeonGhost: return "NEON GHOST";
    case TrailStyle::kCash: return "CASH";
    case TrailStyle::kShuriken: return "SHURIKEN";
    case TrailStyle::kHearts: return "HEARTS";
    case TrailStyle::kStars: return "STARS";
    case TrailStyle::kConfetti: return "CONFETTI";
    case TrailStyle::kBubbles: return "BUBBLES";
    case TrailStyle::kSnow: return "SNOW";
    case TrailStyle::kSakura: return "SAKURA";
    case TrailStyle::kLeaves: return "AUTUMN";
    case TrailStyle::kMusic: return "MUSIC";
    case TrailStyle::kMatrix: return "BINARY";
    case TrailStyle::kPixels: return "8-BIT";
    case TrailStyle::kPlasma: return "PLASMA";
    case TrailStyle::kComet: return "COMET";
    case TrailStyle::kLaser: return "LASER";
    case TrailStyle::kFireflies: return "FIREFLIES";
    case TrailStyle::kSandstorm: return "SANDSTORM";
    case TrailStyle::kHorseshoes: return "HORSESHOES";
    case TrailStyle::kRocket: return "ROCKET";
    case TrailStyle::kDoubloons: return "DOUBLOONS";
    case TrailStyle::kForgeSparks: return "FORGE SPARKS";
    case TrailStyle::kRunes: return "RUNES";
    case TrailStyle::kFrost: return "FROST";
    case TrailStyle::kGears: return "GEARS";
    case TrailStyle::kFoodFight: return "FOOD FIGHT";
    case TrailStyle::kDeepSea: return "DEEP SEA";
    case TrailStyle::kKapow: return "KAPOW";
    case TrailStyle::kBats: return "BATS";
    case TrailStyle::kHarvest: return "HARVEST";
    case TrailStyle::kUfo: return "UFO";
    case TrailStyle::kThunder: return "THUNDER";
    case TrailStyle::kWoodChips: return "WOOD CHIPS";
    case TrailStyle::kMatchSkin: return "MATCH SKIN";
  }
  return "OFF";
}

Trails& Trails::Get() {
  static Trails trails;
  return trails;
}

void Trails::Load() {
  const uint32_t v = uint32_t(std::strtoul(ModSetting("trail", "0").c_str(), nullptr, 10));
  if (v < kTrailStyleCount) style_ = TrailStyle(v);
  REXLOG_INFO("nplus mods: trail style {}", TrailStyleName(style_));
}

void Trails::SetStyle(TrailStyle style) {
  if (style == style_) return;
  {
    std::lock_guard lock(mutex_);
    style_ = style;
    for (auto& [k, n] : ninjas_) n.particles.clear(), n.path.clear(), n.bodies.clear();
  }
  SetModSetting("trail", std::to_string(uint32_t(style)));
  REXLOG_INFO("nplus mods: trail style set to {}", TrailStyleName(style));
}

void Trails::SetTemporaryStyle(TrailStyle style) {
  std::lock_guard lock(mutex_);
  if (!temporary_) saved_style_ = style_, temporary_ = true;
  style_ = style;
  for (auto& [k, n] : ninjas_) n.particles.clear(), n.path.clear(), n.bodies.clear();
}

void Trails::EndTemporaryStyle() {
  std::lock_guard lock(mutex_);
  if (!temporary_) return;
  style_ = saved_style_, temporary_ = false;
  for (auto& [k, n] : ninjas_) n.particles.clear(), n.path.clear(), n.bodies.clear();
}

void Trails::OnNinjaUpdate(uint32_t key, float x, float y) {
  std::lock_guard lock(mutex_);
  if (style_ == TrailStyle::kOff) return;
  Update(ninjas_[key], x, y);
}

void Trails::Update(Ninja& n, float x, float y) {
  // MATCH SKIN follows the ninja's skin; a change of style starts afresh.
  if (const TrailStyle eff = Effective(n); eff != n.style) {
    n.style = eff;
    n.particles.clear();
    n.bodies.clear();
    n.emit = {};
  }
  // A jump of several units is a respawn or a new level: start over.
  if (n.ticks && (std::fabs(x - n.last_x) > 3.0f || std::fabs(y - n.last_y) > 3.0f)) {
    n.path.clear();
    n.particles.clear();
    n.bodies.clear();
  }
  const float vx = n.ticks ? (x - n.last_x) / kTick : 0.0f, vy = n.ticks ? (y - n.last_y) / kTick : 0.0f;
  n.last_x = x, n.last_y = y;
  ++n.ticks;
  n.seen_frame = frame_;
  n.path.emplace_front(x, y);
  while (n.path.size() > kPathMax) n.path.pop_back();
  Simulate(n);
  Emit(n, x, y, vx, vy, std::sqrt(vx * vx + vy * vy));
}

void Trails::Simulate(Ninja& n) {
  const std::vector<Spec>& specs = SpecsFor(n.style);
  if (specs.empty()) {
    n.particles.clear();
    return;
  }
  for (Particle& p : n.particles) {
    const Spec& spec = specs[std::min<size_t>(p.spec, specs.size() - 1)];
    p.age += kTick;
    if (spec.wander > 0) {
      p.vx += (Rand(rng_) - 0.5f) * spec.wander * kTick * 8;
      p.vy += (Rand(rng_) - 0.5f) * spec.wander * kTick * 8;
    }
    p.vy -= spec.gravity * kTick;  // the level's y points up
    p.vx *= spec.drag, p.vy *= spec.drag;
    const float sway = spec.sway > 0 ? spec.sway * std::sin(p.age * spec.sway_freq + p.seed * 6.28f) : 0.0f;
    p.x += (p.vx + sway) * kTick;
    p.y += p.vy * kTick;
    p.angle += p.spin * kTick;
  }
  n.particles.erase(std::remove_if(n.particles.begin(), n.particles.end(), [](const Particle& p) { return p.age >= p.life; }),
                    n.particles.end());
}

void Trails::Emit(Ninja& n, float x, float y, float vx, float vy, float speed) {
  const std::vector<Spec>& specs = SpecsFor(n.style);
  for (size_t si = 0; si < specs.size() && si < n.emit.size(); ++si) {
    const Spec& spec = specs[si];
    float& emit = n.emit[si];
    emit += speed < 0.6f ? spec.idle : spec.rate * std::min(1.0f, speed / 4.0f) + spec.idle;
    while (emit >= 1.0f) {
      emit -= 1.0f;
      if (n.particles.size() >= kParticleMax) continue;
      Particle p{};
      p.x = x + (Rand(rng_) - 0.5f) * spec.jx * 2;
      p.y = y - spec.oy + (Rand(rng_) - 0.5f) * spec.jy * 2;
      p.vx = vx * spec.inherit + spec.bvx + (Rand(rng_) - 0.5f) * 2 * spec.rvx;
      p.vy = vy * spec.inherit - spec.bvy + (Rand(rng_) - 0.5f) * 2 * spec.rvy;
      p.life = Range(rng_, spec.life0, spec.life1);
      p.size = Range(rng_, spec.size0, spec.size1);
      p.seed = Rand(rng_);
      p.hue = Rand(rng_);
      p.angle = Rand(rng_) * 6.28f;
      p.spin = (Rand(rng_) - 0.5f) * 2 * spec.spin;
      Sprite sprite = Rand(rng_) < spec.alt_chance ? spec.alt : spec.sprite;
      if (spec.variants > 1) sprite = Sprite(uint32_t(sprite) + std::min<uint32_t>(uint32_t(Rand(rng_) * spec.variants), spec.variants - 1));
      p.sprite = uint32_t(sprite);
      p.spec = uint32_t(si);
      n.particles.push_back(p);
    }
  }
}

gfx::Texture* Trails::Atlas() {
  if (atlas_) return atlas_;
  const std::vector<uint8_t> px = PaintTrailAtlas();
  auto& r = gfx::Renderer::Get();
  atlas_ = r.CreateTexture(kAtlasWidth, kAtlasHeight, 1, plume::RenderFormat::R8G8B8A8_UNORM);
  r.UploadTexture(atlas_, 0, px.data(), kAtlasWidth * 4, kAtlasHeight);
  return atlas_;
}

void Trails::OnFrame() {
  std::lock_guard lock(mutex_);
  ++frame_;
  // Forget ninjas that stopped updating a while ago (level over, menu demo gone).
  for (auto it = ninjas_.begin(); it != ninjas_.end();)
    it = frame_ - it->second.seen_frame > 120 ? ninjas_.erase(it) : std::next(it);
}

void Trails::BeforeDraw(const gfx::DrawCall& dc, uint32_t pos_offset, int32_t colour_offset) {
  // The ninja's body is a RenderBatchEffect line batch a couple of units
  // across; the trail is drawn just before it, through the same camera.
  if (style_ == TrailStyle::kOff || !dc.effect || dc.effect->name != "RenderBatchEffect" || dc.vertex_count == 0) return;
  std::lock_guard lock(mutex_);
  pos_offset_ = pos_offset;
  const uint32_t stride = dc.vertex_stride / 4;
  const float* verts = static_cast<const float*>(dc.vertices);
  float mnx = 1e30f, mny = 1e30f, mxx = -1e30f, mxy = -1e30f;
  // Bounds of what is visible: hidden parts (a themed skin's unused
  // headband, its markers) would pull the centre away from the body.
  for (uint32_t v = 0; v < dc.vertex_count; ++v) {
    if (colour_offset >= 0 && verts[size_t(v) * stride + uint32_t(colour_offset) + 3] <= 0.0f) continue;
    const float* p = verts + size_t(v) * stride + pos_offset;
    mnx = std::min(mnx, p[0]), mxx = std::max(mxx, p[0]), mny = std::min(mny, p[1]), mxy = std::max(mxy, p[1]);
  }
  if (mnx > mxx || mxx - mnx > 3.0f || mxy - mny > 3.0f) return;
  // A themed skin tags its body with its index (for MATCH SKIN).
  int skin = -1;
  if (colour_offset >= 0)
    for (uint32_t v = 0; v < dc.vertex_count; ++v) {
      const float* c = verts + size_t(v) * stride + colour_offset;
      if (std::fabs(c[0] * 255.0f - kMarkerRed) < 0.6f && std::fabs(c[1] * 255.0f - kMarkerSkin) < 0.6f) {
        skin = int(std::lround(c[2] * 255.0f));
        break;
      }
    }
  const auto& skins = ThemedSkins();
  const TrailStyle skin_style = skin >= 0 && size_t(skin) < skins.size() ? skins[size_t(skin)].trail : TrailStyle::kOff;
  bool matched = false;
  for (auto& [key, n] : ninjas_) {
    if (n.drawn_frame == frame_ || n.seen_frame + 2 < frame_ || n.path.empty()) continue;
    const float x = n.path.front().first, y = n.path.front().second;
    if (x < mnx - 1.0f || x > mxx + 1.0f || y < mny - 1.0f || y > mxy + 1.0f) continue;
    n.drawn_frame = frame_;
    matched = true;
    n.skin_style = skin_style;
    // The renderer can be a tick or more behind the simulation; shift the
    // trail so its head sits on the body as drawn.
    Draw(n, dc, (mnx + mxx) * 0.5f - x, (mny + mxy) * 0.5f - y);
    if (colour_offset >= 0) DrawGhosts(n, dc, colour_offset);
  }
  // The Settings screen's ninja (NinjaArt): drawn in the menus' own camera
  // (x scaled by 9/16, y by 1: the screen is 3.56 by 2 units), well under a
  // unit tall, and owned by no ninja in a level. It runs on the spot; its
  // trail is simulated as if it ran to the right, so the trail streams out
  // behind it as in a level, clipped to the preview box.
  const float* m = reinterpret_cast<const float*>(dc.constants);
  const float cx = (mnx + mxx) * 0.5f, cy = (mny + mxy) * 0.5f, height = mxy - mny;
  const bool menu_camera = m && std::fabs(m[0] - 0.5625f) < 0.01f && std::fabs(m[5] - 1.0f) < 0.01f &&
                           std::fabs(m[12]) < 0.01f && std::fabs(m[13]) < 0.01f;
  // Its skin's marker can come in a draw of its own, so remember it a while.
  if (!matched && menu_camera && skin >= 0) preview_skin_style_ = skin_style, preview_skin_frame_ = frame_;
  if (!matched && menu_camera && dc.vertex_count >= 60 && height > 0.15f && height < 1.0f) {
    Ninja& n = preview_;
    n.skin_style = skin >= 0 ? skin_style : frame_ - preview_skin_frame_ <= 3 ? preview_skin_style_ : TrailStyle::kOff;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    if (n.drawn_frame + 3 < frame_ || now - preview_time_ > 0.5) {  // not shown lately: start afresh
      const TrailStyle keep = n.skin_style;
      n = Ninja{};
      n.skin_style = keep;
      preview_x_ = 0, preview_time_ = now, preview_scale_ = 0;
    }
    n.drawn_frame = frame_;
    int ticks = 0;
    while (preview_time_ + kTick <= now && ticks++ < 8) {
      preview_time_ += kTick;
      preview_x_ += kPreviewSpeed * kTick;
      Update(n, preview_x_, 0.0f);
    }
    if (preview_time_ + kTick <= now) preview_time_ = now;
    if (preview_x_ > 1000.0f) {  // keep the numbers small
      for (auto& p : n.path) p.first -= 1000.0f;
      for (Particle& p : n.particles) p.x -= 1000.0f;
      preview_x_ -= 1000.0f, n.last_x -= 1000.0f;
    }
    // Level units to the menu camera's: the art's ninja against a level's
    // (about 0.85 units tall), smoothed over the running animation.
    const float k = height / 0.85f;
    preview_scale_ = preview_scale_ > 0 ? preview_scale_ * 0.95f + k * 0.05f : k;
    if (!n.path.empty()) {
      // The preview box: from the ninja's centre, in screen pixels, as the
      // Settings screen lays it out (data_patch.cpp).
      const float px = (cx * 0.5625f + 1.0f) * 640.0f, py = (1.0f - cy) * 360.0f;
      auto& r = gfx::Renderer::Get();
      r.ClipTo(px - kPreviewLeft, py - kPreviewUp, px + kPreviewRight, py + kPreviewDown);
      // The menus fill the depth buffer: bring the trail forward (z -10 is
      // about the near plane in their camera) so the depth test lets it
      // through; the body is drawn after it anyway.
      draw_scale_ = preview_scale_, draw_z_ = -10.0f;
      Draw(n, dc, cx - n.path.front().first * preview_scale_, cy - 0.06f * preview_scale_);
      draw_scale_ = 1.0f, draw_z_ = 0.0f;
      if (colour_offset >= 0) DrawGhosts(n, dc, colour_offset, kPreviewSpeed * preview_scale_);
      r.Unclip();
    }
  }
}

void Trails::DrawGhosts(Ninja& n, const gfx::DrawCall& body, int32_t colour_offset, float drift) {
  if (n.style != TrailStyle::kGhost && n.style != TrailStyle::kShadow && n.style != TrailStyle::kNeonGhost) return;
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
  const uint32_t stride = body.vertex_stride / 4;
  const float* src = static_cast<const float*>(body.vertices);

  // Earlier copies of the body, oldest first so the newest sits on top.
  static constexpr double kAges[] = {0.30, 0.24, 0.18, 0.12, 0.06};
  const BodySnapshot* last = nullptr;
  for (size_t gi = 0; gi < std::size(kAges); ++gi) {
    const double want = now - kAges[gi];
    const BodySnapshot* pick = nullptr;
    for (const BodySnapshot& s : n.bodies)
      if (s.time <= want) { pick = &s; break; }
    if (!pick || pick == last) continue;
    last = pick;
    const float k = float(gi + 1) / float(std::size(kAges) + 1);  // 0 = oldest
    ghost_verts_ = pick->vertices;
    if (drift != 0.0f) {
      // A body that runs on the spot: its earlier copies fall behind it.
      const float dx = -drift * float(now - pick->time);
      // ... and come forward past the menus' depth, like the preview's trail.
      for (size_t v = 0; v + stride <= ghost_verts_.size(); v += stride)
        ghost_verts_[v + pos_offset_] += dx, ghost_verts_[v + pos_offset_ + 2] = -10.0f;
    }
    // Ghost and Shadow Clone keep the costume's own colours (animated parts
    // included, the snapshot is taken after they are coloured); Neon Ghost
    // replaces them with a cycling hue.
    const Rgba neon = Hsv(float(now) * 0.8f + gi * 0.18f, 0.9f, 1.0f, 0.25f + 0.5f * k);
    for (size_t v = 0; v + stride <= ghost_verts_.size(); v += stride) {
      float* c = &ghost_verts_[v + size_t(colour_offset)];
      switch (n.style) {
        case TrailStyle::kShadow:  // the same colours, in shadow
          c[0] *= 0.6f, c[1] *= 0.6f, c[2] *= 0.64f, c[3] *= 0.28f + 0.45f * k;
          break;
        case TrailStyle::kGhost:  // the same colours, washed pale blue
          c[0] = c[0] * 0.55f + 0.6f * 0.45f, c[1] = c[1] * 0.55f + 0.75f * 0.45f, c[2] = c[2] * 0.55f + 1.0f * 0.45f;
          c[3] *= 0.15f + 0.4f * k;
          break;
        default:
          c[0] = neon.r, c[1] = neon.g, c[2] = neon.b, c[3] *= neon.a;
          break;
      }
    }
    gfx::DrawCall dc = body;
    dc.vertices = ghost_verts_.data();
    dc.vertex_count = uint32_t(ghost_verts_.size() / stride);
    gfx::Renderer::Get().Draw(dc);
  }

  // Keep this frame's body for later ghosts.
  BodySnapshot snap;
  snap.vertices.assign(src, src + size_t(body.vertex_count) * stride);
  snap.time = now;
  n.bodies.push_front(std::move(snap));
  while (!n.bodies.empty() && now - n.bodies.back().time > kGhostHistory) n.bodies.pop_back();
  while (n.bodies.size() > 64) n.bodies.pop_back();
}

void Trails::Draw(Ninja& n, const gfx::DrawCall& body, float ox, float oy) {
  static const fx::Effect* effect = gfx::Renderer::Get().Effects().FindByName("RenderVisualEffectBatch");
  if (!effect || effect->cbuffer_size < 64) return;
  const fx::Technique* alpha_tech = effect->FindTechnique("AlphaBlended");
  const fx::Technique* add_tech = effect->FindTechnique("Additive");
  if (!alpha_tech || alpha_tech->passes.empty()) return;

  alpha_verts_.clear();
  add_verts_.clear();
  const float t = float(n.ticks) * kTick;

  auto vert = [&](std::vector<float>& out, float x, float y, const Rgba& c, float u, float v) {
    out.insert(out.end(), {x * draw_scale_ + ox, y * draw_scale_ + oy, draw_z_, 1.0f, c.r, c.g, c.b, c.a, u, v, 0.0f, 0.0f});
  };
  // A sprite quad: centre, half width/height, rotation.
  auto quad = [&](std::vector<float>& out, Sprite s, float x, float y, float hx, float hy, float angle, const Rgba& c) {
    const SpriteUv uv = UvOf(s);
    const float ca = std::cos(angle), sa = std::sin(angle);
    auto corner = [&](float px, float py, float u, float v) {
      vert(out, x + px * ca - py * sa, y + px * sa + py * ca, c, u, v);
    };
    // The atlas is painted top-down and the level's y points up: the top
    // row of a sprite goes at +y.
    corner(-hx, hy, uv.u0, uv.v0), corner(hx, hy, uv.u1, uv.v0), corner(hx, -hy, uv.u1, uv.v1);
    corner(-hx, hy, uv.u0, uv.v0), corner(hx, -hy, uv.u1, uv.v1), corner(-hx, -hy, uv.u0, uv.v1);
  };
  // A glowing point: soft coloured halo plus a bright additive core.
  auto glow = [&](Sprite core, float x, float y, float size, float angle, const Rgba& c) {
    quad(alpha_verts_, Sprite::kGlow, x, y, size * 2.6f, size * 2.6f, 0, {c.r, c.g, c.b, c.a * 0.55f});
    quad(add_verts_, core, x, y, size, size, angle, c);
  };
  // A strip along the given points (newest first); width(f) and colour(i, f)
  // with f running 1 at the head to 0 at the tail.
  auto ribbon = [&](std::vector<float>& out, const std::vector<std::pair<float, float>>& pts, Sprite s,
                    const std::function<float(float)>& width, const std::function<Rgba(size_t, float)>& colour,
                    const std::function<float(size_t, float)>& jitter = nullptr) {
    const size_t m = pts.size();
    if (m < 2) return;
    const SpriteUv uv = UvOf(s);
    const float um = (uv.u0 + uv.u1) * 0.5f;
    for (size_t i = 0; i + 1 < m; ++i) {
      auto [x0, y0] = pts[i];
      auto [x1, y1] = pts[i + 1];
      const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
      if (len < 1e-4f) continue;
      const float nx = -dy / len, ny = dx / len;
      const float f0 = 1.0f - float(i) / float(m - 1), f1 = 1.0f - float(i + 1) / float(m - 1);
      if (jitter) {
        const float j0 = jitter(i, f0), j1 = jitter(i + 1, f1);
        x0 += nx * j0, y0 += ny * j0, x1 += nx * j1, y1 += ny * j1;
      }
      const float w0 = width(f0), w1 = width(f1);
      const Rgba c0 = colour(i, f0), c1 = colour(i + 1, f1);
      vert(out, x0 + nx * w0, y0 + ny * w0, c0, um, uv.v0), vert(out, x0 - nx * w0, y0 - ny * w0, c0, um, uv.v1),
          vert(out, x1 - nx * w1, y1 - ny * w1, c1, um, uv.v1);
      vert(out, x0 + nx * w0, y0 + ny * w0, c0, um, uv.v0), vert(out, x1 - nx * w1, y1 - ny * w1, c1, um, uv.v1),
          vert(out, x1 + nx * w1, y1 + ny * w1, c1, um, uv.v0);
    }
  };
  auto path = [&](size_t length, size_t step = 1) {
    std::vector<std::pair<float, float>> pts;
    for (size_t i = 0; i < n.path.size() && i < length; i += step) pts.push_back(n.path[i]);
    return pts;
  };

  // ---- ribbons
  switch (n.style) {
    case TrailStyle::kStreak:
      ribbon(alpha_verts_, path(14), Sprite::kDot, [](float f) { return 0.13f * f; },
             [](size_t, float f) { return Rgba{0.18f, 0.18f, 0.18f, 0.45f * f}; });
      break;
    case TrailStyle::kRainbow:
      ribbon(alpha_verts_, path(16), Sprite::kDot, [](float f) { return 0.13f * f; },
             [&](size_t i, float f) { return Hsv(t * 0.6f + i * 0.07f, 0.9f, 0.95f, 0.8f * f); });
      break;
    case TrailStyle::kElectric:
      ribbon(alpha_verts_, path(14), Sprite::kDot, [](float f) { return 0.1f * f; },
             [](size_t, float f) { return Rgba{0.15f, 0.65f, 1.0f, 0.8f * f}; },
             [&](size_t i, float f) { return std::sin(t * 97.0f + i * 7.1f) * 0.12f * f; });
      break;
    case TrailStyle::kPlasma: {
      const auto pts = path(18);
      auto col = [&](size_t i, float f) { return Hsv(0.78f + 0.12f * std::sin(t * 3 + i * 0.35f), 0.85f, 1.0f, f); };
      ribbon(alpha_verts_, pts, Sprite::kGlow, [](float f) { return 0.32f * (0.4f + 0.6f * f); },
             [&](size_t i, float f) { Rgba c = col(i, f); c.a *= 0.45f; return c; },
             [&](size_t i, float f) { return std::sin(t * 9 + i * 0.6f) * 0.05f * f; });
      ribbon(add_verts_, pts, Sprite::kGlow, [](float f) { return 0.09f * (0.3f + 0.7f * f); },
             [&](size_t i, float f) { return col(i, f); },
             [&](size_t i, float f) { return std::sin(t * 9 + i * 0.6f) * 0.05f * f; });
      break;
    }
    case TrailStyle::kComet: {
      const auto pts = path(22);
      ribbon(alpha_verts_, pts, Sprite::kGlow, [](float f) { return 0.34f * f; },
             [](size_t, float f) { return Rgba{0.25f, 0.55f, 1.0f, 0.55f * f}; });
      ribbon(add_verts_, pts, Sprite::kGlow, [](float f) { return 0.12f * f; },
             [](size_t, float f) { return Rgba{0.7f, 0.85f, 1.0f, f}; });
      if (!pts.empty()) glow(Sprite::kGlow, pts.front().first, pts.front().second, 0.2f, 0, {0.55f, 0.8f, 1.0f, 0.9f});
      break;
    }
    case TrailStyle::kLaser: {
      // Straight segments: one point every few ticks.
      const auto pts = path(36, 4);
      ribbon(alpha_verts_, pts, Sprite::kGlow, [](float f) { return 0.17f * (0.5f + 0.5f * f); },
             [](size_t, float f) { return Rgba{1.0f, 0.12f, 0.1f, 0.4f * f}; });
      ribbon(alpha_verts_, pts, Sprite::kDot, [](float) { return 0.035f; },
             [](size_t, float f) { return Rgba{0.95f, 0.05f, 0.05f, 0.95f * f}; });
      ribbon(add_verts_, pts, Sprite::kDot, [](float) { return 0.018f; },
             [](size_t, float f) { return Rgba{1.0f, 0.6f, 0.6f, f}; });
      break;
    }
    case TrailStyle::kRocket: {
      // Exhaust: a short flame, orange halo and a white-hot core, flickering.
      const auto pts = path(9);
      auto flick = [&](size_t i, float f) { return std::sin(t * 61 + i * 2.3f) * 0.025f * f; };
      ribbon(alpha_verts_, pts, Sprite::kGlow, [&](float f) { return 0.24f * (0.3f + 0.7f * f); },
             [](size_t, float f) { return Rgba{1.0f, 0.45f, 0.1f, 0.6f * f}; }, flick);
      ribbon(add_verts_, pts, Sprite::kGlow, [](float f) { return 0.09f * f; },
             [](size_t, float f) { return Lerp({1.0f, 0.55f, 0.15f, 0}, {1.0f, 0.95f, 0.75f, 1}, f); }, flick);
      break;
    }
    case TrailStyle::kFrost:
      ribbon(alpha_verts_, path(14), Sprite::kGlow, [](float f) { return 0.2f * f; },
             [](size_t, float f) { return Rgba{0.7f, 0.9f, 1.0f, 0.35f * f}; });
      ribbon(add_verts_, path(10), Sprite::kDot, [](float f) { return 0.035f * f; },
             [](size_t, float f) { return Rgba{0.8f, 0.95f, 1.0f, 0.6f * f}; });
      break;
    case TrailStyle::kKapow:
      // Comic speed lines.
      for (float off : {-0.16f, 0.0f, 0.16f})
        ribbon(alpha_verts_, path(10), Sprite::kDot, [](float f) { return 0.018f * (0.3f + 0.7f * f); },
               [](size_t, float f) { return Rgba{1, 1, 1, 0.8f * f}; }, [off](size_t, float) { return off; });
      break;
    case TrailStyle::kThunder:
      ribbon(alpha_verts_, path(14), Sprite::kGlow, [](float f) { return 0.16f * f; },
             [](size_t, float f) { return Rgba{1.0f, 0.3f, 0.75f, 0.45f * f}; },
             [&](size_t i, float f) { return std::sin(t * 89.0f + i * 5.3f) * 0.14f * f; });
      ribbon(add_verts_, path(14), Sprite::kDot, [](float f) { return 0.05f * f; },
             [](size_t, float f) { return Rgba{1.0f, 0.95f, 0.5f, f}; },
             [&](size_t i, float f) { return std::sin(t * 89.0f + i * 5.3f) * 0.14f * f; });
      break;
    default: break;
  }

  // ---- particles
  const std::vector<Spec>& specs = SpecsFor(n.style);
  if (!specs.empty()) {
    for (const Particle& p : n.particles) {
      const Spec* spec = &specs[std::min<size_t>(p.spec, specs.size() - 1)];
      const float k = p.age / p.life;
      Sprite s = Sprite(p.sprite);
      Rgba c = ParticleColour(n.style, k, p.seed, p.hue, p.age, s);
      if (c.a <= 0.002f) continue;
      float size = p.size * (1.0f + (spec->grow - 1.0f) * k);
      if (spec->pop) size *= k < 0.12f ? 0.4f + 0.6f * (k / 0.12f) * (1.6f - 0.6f * k / 0.12f) : 1.0f;
      float x = p.x, y = p.y, angle = p.angle;
      if (s == Sprite::kCoin) size *= 0.55f;
      float hx = size, hy = size * spec->aspect;
      if (spec->tumble) hx *= std::max(0.2f, std::fabs(std::cos(p.angle * 0.8f + p.seed * 3)));
      if (spec->align) {
        const float sp = std::sqrt(p.vx * p.vx + p.vy * p.vy);
        angle = std::atan2(p.vy, p.vx);
        hx = size * (1.0f + sp * spec->stretch), hy = size * 0.35f;
      }
      if (spec->flip) {
        angle = 0.25f * std::sin(p.age * 5 + p.seed * 6.28f);
        if (p.vx < 0) hx = -hx;
      }
      if (spec->flap) {
        if (int(p.age * 12 + p.seed * 4) & 1) s = Sprite(uint32_t(s) + 1);
        angle = 0.2f * std::sin(p.age * 6 + p.seed * 6.28f);
      }
      switch (n.style) {
        case TrailStyle::kMatrix:
          s = (int(p.age * 10 + p.seed * 10) & 1) ? Sprite::kOne : Sprite::kZero;
          angle = 0;
          break;
        case TrailStyle::kPixels:
          x = std::round(x / 0.12f) * 0.12f, y = std::round(y / 0.12f) * 0.12f, angle = 0;
          break;
        case TrailStyle::kBubbles:
        case TrailStyle::kDeepSea:
          if (s == Sprite::kBubble) {
            if (k > 0.9f) size *= 1.0f + (k - 0.9f) * 6, hx = hy = size;  // pop
            angle = 0;
          }
          break;
        case TrailStyle::kHearts:
        case TrailStyle::kMusic:
          angle = 0.35f * std::sin(p.age * 3 + p.seed * 6.28f);
          break;
        case TrailStyle::kSparkle:
        case TrailStyle::kFireflies:
          angle = 0;
          break;
        case TrailStyle::kUfo:
          if (s == Sprite::kSaucer) {
            angle = 0.15f * std::sin(p.age * 4 + p.seed * 6.28f);
            // a soft green light under each saucer
            glow(Sprite::kGlow, x, y + size * 0.35f, size * 0.35f, 0, {0.45f, 1.0f, 0.55f, c.a * 0.6f});
          }
          break;
        case TrailStyle::kKapow:
          angle = (p.seed - 0.5f) * 0.6f;
          break;
        default: break;
      }
      switch (spec->blend) {
        case Blend::kAlpha: quad(alpha_verts_, s, x, y, hx, hy, angle, c); break;
        case Blend::kAdditive: quad(add_verts_, s, x, y, hx, hy, angle, c); break;
        case Blend::kGlow:
          if (spec->align) {
            quad(alpha_verts_, Sprite::kGlow, x, y, hx * 1.6f, hy * 3.0f, angle, {c.r, c.g, c.b, c.a * 0.45f});
            quad(add_verts_, s, x, y, hx, hy, angle, c);
          } else {
            glow(s, x, y, size, angle, c);
          }
          break;
      }
    }
  }

  auto submit = [&](std::vector<float>& verts, const fx::Technique* tech) {
    if (verts.empty() || !tech || tech->passes.empty()) return;
    gfx::DrawCall dc;
    dc.effect = effect;
    dc.pass = &tech->passes.front();
    dc.constants = body.constants;  // the ninja's camera
    dc.textures[0] = Atlas();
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

}  // namespace nplus::mods

// ---------------------------------------------------------------- hooks

namespace {
using namespace nplus::mods;
}  // namespace

REX_EXTERN(__imp__sub_82199348);

// Ninja movement update: (state, ?, ?, ?, ?) with the position at state+4.
REX_HOOK_RAW(sub_82199348) {
  const uint32_t state = ctx.r3.u32;
  __imp__sub_82199348(ctx, base);
  const float x = LdF(base, state + 4), y = LdF(base, state + 8);
  Deaths::Get().OnNinjaUpdate(state, x, y);  // alive (deaths.cpp)
  Replays::Get().OnNinjaUpdate(state, x, y);  // replays.cpp
  TrailerMode::Get().OnNinjaUpdate(state);    // trailer_mode.cpp
  if (Trails::Get().Style() == TrailStyle::kOff) return;
  Trails::Get().OnNinjaUpdate(state, x, y);
}
