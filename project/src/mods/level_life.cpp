// The animated layer of the level colour schemes: snow, petals, fireflies,
// rain, a city's windows, the creatures of the deep and so on, drawn right
// over the level background and under everything else (the game draws its
// tiles, objects and ninja after the background).
//
// Nothing is simulated: every sprite's place is a function of the time and
// its own seed, so the layer needs no state, never builds up, and looks the
// same at any frame rate. Sprites come from the trail atlas and draw through
// the game's own sprite shader with the background's camera.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "fx/effect_library.h"
#include "gfx/renderer.h"
#include "mods/level_colours.h"
#include "mods/trail_sprites.h"
#include "mods/trails.h"

namespace nplus::mods {

namespace {

constexpr float kPi = 3.14159265f, kTau = 6.2831853f;
constexpr float kRepeat = 51.2f;  // level units per background texture

struct Rgba {
  float r, g, b, a;
};
Rgba Unpack(uint32_t rgb, float a = 1) {
  return {float((rgb >> 16) & 255) / 255.0f, float((rgb >> 8) & 255) / 255.0f, float(rgb & 255) / 255.0f, a};
}
Rgba WithAlpha(Rgba c, float a) { return {c.r, c.g, c.b, a}; }
Rgba Hsv(float h, float s, float v, float a) {
  h -= std::floor(h);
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

// Fixed random numbers per sprite.
float Hash(uint32_t i, uint32_t salt) {
  uint32_t x = i * 0x9E3779B1u ^ salt * 0x85EBCA77u;
  x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
  return float(x & 0xFFFFFF) / float(0x1000000);
}
float Wrap(float x, float lo, float hi) { return lo + (x - lo) - std::floor((x - lo) / (hi - lo)) * (hi - lo); }
float Smooth(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

// Sprites in level units (0..w left to right, 0..h bottom to top), kept inside that.
class Batch {
 public:
  Batch(float ox, float oy, float scale, float z, float w, float h) : ox_(ox), oy_(oy), k_(scale), z_(z), w_(w), h_(h) {}

  void Quad(Sprite s, float x, float y, float hx, float hy, float angle, Rgba c, bool additive = false) {
    if (c.a <= 0.004f) return;
    const SpriteUv uv = UvOf(s);
    Corners(x, y, hx, hy, angle, c, uv.u0, uv.v0, uv.u1, uv.v1, additive);
  }
  // A flat rectangle (the solid middle of the dot sprite).
  void Rect(float x, float y, float hx, float hy, Rgba c, bool additive = false) {
    if (c.a <= 0.004f) return;
    const SpriteUv uv = UvOf(Sprite::kDot);
    const float u = (uv.u0 + uv.u1) * 0.5f, v = (uv.v0 + uv.v1) * 0.5f;
    Corners(x, y, hx, hy, 0, c, u, v, u, v, additive);
  }
  // Soft halo plus a bright core.
  void Glow(Sprite core, float x, float y, float size, Rgba c, float halo = 2.6f) {
    Quad(Sprite::kGlow, x, y, size * halo, size * halo, 0, WithAlpha(c, c.a * 0.5f));
    Quad(core, x, y, size, size, 0, c, true);
  }
  // A stretched glow from a to b.
  void Streak(float ax, float ay, float bx, float by, float width, Rgba c, bool additive = true) {
    const float dx = bx - ax, dy = by - ay, len = std::hypot(dx, dy);
    if (len < 1e-4f) return;
    Quad(Sprite::kStreak, (ax + bx) / 2, (ay + by) / 2, len / 2, width, std::atan2(dy, dx), c, additive);
  }

  void Submit(const gfx::DrawCall& background) {
    static const fx::Effect* effect = gfx::Renderer::Get().Effects().FindByName("RenderVisualEffectBatch");
    if (!effect || effect->cbuffer_size < 64 || effect->cbuffer_size > background.effect->cbuffer_size) return;
    auto submit = [&](std::vector<float>& verts, const char* technique) {
      const fx::Technique* tech = effect->FindTechnique(technique);
      if (verts.empty() || !tech || tech->passes.empty()) return;
      gfx::DrawCall dc;
      dc.effect = effect;
      dc.pass = &tech->passes.front();
      dc.constants = background.constants;  // the background's camera; worldViewProj leads both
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
    submit(alpha_, "AlphaBlended");
    submit(additive_, "Additive");
  }

 private:
  // Two triangles, clipped to the background quad: whatever reaches past it
  // would otherwise show over the plain margin around the level.
  void Corners(float x, float y, float hx, float hy, float angle, Rgba c, float u0, float v0, float u1, float v1, bool add) {
    std::vector<float>& out = add ? additive_ : alpha_;
    const float ca = std::cos(angle), sa = std::sin(angle);
    struct V {
      float x, y, u, v;
    };
    auto corner = [&](float px, float py, float u, float v) { return V{x + px * ca - py * sa, y + px * sa + py * ca, u, v}; };
    // The atlas is painted top-down and the level's y points up.
    const V a = corner(-hx, hy, u0, v0), b = corner(hx, hy, u1, v0), d = corner(hx, -hy, u1, v1), e = corner(-hx, -hy, u0, v1);
    const float r = std::max(std::fabs(hx), std::fabs(hy)) * 1.42f;
    const bool inside = x - r >= 0 && x + r <= w_ && y - r >= 0 && y + r <= h_;
    auto emit = [&](const V& p) {
      out.insert(out.end(), {ox_ + p.x * k_, oy_ + p.y * k_, z_, 1.0f, c.r, c.g, c.b, c.a, p.u, p.v, 0.0f, 0.0f});
    };
    if (inside) {
      for (const V* p : {&a, &b, &d, &a, &d, &e}) emit(*p);
      return;
    }
    std::vector<V> poly{a, b, d, e}, next;
    auto clip = [&](auto dist) {  // keeps dist >= 0
      next.clear();
      for (size_t i = 0; i < poly.size(); ++i) {
        const V& p = poly[i];
        const V& q = poly[(i + 1) % poly.size()];
        const float dp = dist(p), dq = dist(q);
        if (dp >= 0) next.push_back(p);
        if ((dp >= 0) != (dq >= 0)) {
          const float t = dp / (dp - dq);
          next.push_back({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.u + (q.u - p.u) * t, p.v + (q.v - p.v) * t});
        }
      }
      poly.swap(next);
    };
    clip([](const V& p) { return p.x; });
    clip([&](const V& p) { return w_ - p.x; });
    clip([](const V& p) { return p.y; });
    clip([&](const V& p) { return h_ - p.y; });
    for (size_t i = 1; i + 1 < poly.size(); ++i) emit(poly[0]), emit(poly[i]), emit(poly[i + 1]);
  }

  float ox_, oy_, k_, z_, w_, h_;
  std::vector<float> alpha_, additive_;
};

struct Scene {
  Batch& b;
  float w, h;  // the level, in units
  float t;     // seconds
  Rgba colour; // the scheme's life colour
};

// ---------------------------------------------------------------- weather

void Falling(Scene& s, Sprite sprite, int count, float speed, float size, Rgba colour, float sway, float spin,
             const Rgba* palette = nullptr, int palette_size = 0) {
  for (int i = 0; i < count; ++i) {
    const float r0 = Hash(i, 1), r1 = Hash(i, 2), r2 = Hash(i, 3), r3 = Hash(i, 4);
    const float v = speed * (0.6f + 0.8f * r1), sz = size * (0.6f + 0.7f * r2);
    const float y = Wrap(s.h + 1 - (s.t * v + r0 * 40), -1, s.h + 1);
    const float x = Wrap(r3 * (s.w + 2) - 1 + sway * std::sin(s.t * (0.6f + r1) + r0 * kTau) + s.t * 0.15f * v, -1, s.w + 1);
    const float angle = spin * (s.t * (0.5f + r2) + r0 * kTau);
    // flutter: leaves and petals turn edge-on now and then
    const float flip = spin > 0 ? 0.35f + 0.65f * std::fabs(std::cos(s.t * (1.0f + r1) + r3 * kTau)) : 1.0f;
    const Rgba c = palette ? palette[i % palette_size] : colour;
    s.b.Quad(sprite, x, y, sz * flip, sz, angle, WithAlpha(c, c.a * (0.55f + 0.45f * r2)));
  }
}

void Rising(Scene& s, int count, float speed, float size, Rgba colour, bool glow) {
  for (int i = 0; i < count; ++i) {
    const float r0 = Hash(i, 11), r1 = Hash(i, 12), r2 = Hash(i, 13), r3 = Hash(i, 14);
    const float v = speed * (0.6f + 0.8f * r1), sz = size * (0.5f + 1.0f * r2 * r2);
    const float y = Wrap(s.t * v + r0 * 40, -1, s.h + 1);
    const float x = r3 * s.w + 0.25f * std::sin(s.t * 2.2f * (0.7f + r1) + r0 * kTau);
    float a = colour.a * Smooth(-1, 1, y) * Smooth(s.h + 1, s.h - 1, y);
    if (glow) s.b.Quad(Sprite::kGlow, x, y, sz * 2.2f, sz * 2.2f, 0, WithAlpha(colour, a * 0.35f));
    s.b.Quad(Sprite::kBubble, x, y, sz, sz, 0, WithAlpha(glow ? colour : Rgba{1, 1, 1, 1}, a));
  }
}

void Fireflies(Scene& s, int count) {
  for (int i = 0; i < count; ++i) {
    const float r0 = Hash(i, 21), r1 = Hash(i, 22), r2 = Hash(i, 23), r3 = Hash(i, 24);
    const float x = r0 * s.w + 1.6f * std::sin(s.t * 0.23f * (1 + r1) + r2 * kTau) + 0.5f * std::sin(s.t * 0.9f + r3 * 9);
    const float y = 1 + r1 * (s.h - 2) + 1.2f * std::sin(s.t * 0.31f * (1 + r2) + r0 * kTau) + 0.4f * std::cos(s.t * 1.1f + r3 * 7);
    const float blink = std::pow(std::max(0.0f, std::sin(s.t * (0.8f + r3) + r2 * kTau)), 3.0f);
    s.b.Glow(Sprite::kDot, x, y, 0.09f, WithAlpha(s.colour, 0.25f + 0.75f * blink));
  }
}

void Sparkle(Scene& s, int count) {
  for (int i = 0; i < count; ++i) {
    const float period = 2.2f + 2.0f * Hash(i, 31), phase = s.t / period + Hash(i, 32);
    const uint32_t cycle = uint32_t(std::floor(phase));
    const float k = phase - std::floor(phase);  // 0..1 through this sparkle's life
    const float x = Hash(i * 977 + cycle, 33) * s.w, y = Hash(i * 977 + cycle, 34) * s.h;
    const float a = std::sin(std::min(1.0f, k * 2.5f) * kPi);  // quick twinkle, then rest
    if (a <= 0) continue;
    const float size = 0.16f + 0.14f * Hash(i, 35);
    s.b.Quad(Sprite::kGlow, x, y, size * 2.2f, size * 2.2f, 0, WithAlpha(s.colour, 0.25f * a));
    s.b.Quad(Sprite::kTwinkle, x, y, size * a, size * a, k * 1.2f, WithAlpha(s.colour, a), true);
  }
}

void Embers(Scene& s, int count) {
  for (int i = 0; i < count; ++i) {
    const float r0 = Hash(i, 41), r1 = Hash(i, 42), r2 = Hash(i, 43), r3 = Hash(i, 44);
    const float v = 1.2f + 1.6f * r1, y = Wrap(s.t * v + r0 * 40, -1, s.h + 1);
    const float x = r3 * s.w + 0.6f * std::sin(s.t * 1.7f * (0.5f + r2) + r0 * kTau) + 0.25f * y * (r2 - 0.5f);
    const float fade = Smooth(s.h + 1, s.h * 0.4f, y), flicker = 0.6f + 0.4f * std::sin(s.t * 13 + r0 * 50);
    const Rgba c = WithAlpha({s.colour.r, s.colour.g * (0.7f + 0.3f * r2), s.colour.b, 1}, fade * flicker);
    s.b.Quad(Sprite::kGlow, x, y, 0.22f, 0.22f, 0, WithAlpha(c, c.a * 0.35f));
    s.b.Quad(Sprite::kDot, x, y, 0.05f + 0.03f * r2, 0.05f + 0.03f * r2, 0, c, true);
  }
}

void Stars(Scene& s) {
  // twinkling stars
  for (int i = 0; i < 45; ++i) {
    const float x = Hash(i, 51) * s.w, y = s.h * 0.15f + Hash(i, 52) * s.h * 0.85f;
    const float tw = 0.5f + 0.5f * std::sin(s.t * (1.0f + 2.0f * Hash(i, 53)) + Hash(i, 54) * kTau);
    const float size = 0.08f + 0.1f * Hash(i, 55);
    s.b.Quad(Sprite::kTwinkle, x, y, size * (0.6f + 0.6f * tw), size * (0.6f + 0.6f * tw), 0, WithAlpha(s.colour, 0.25f + 0.6f * tw), true);
  }
  // a shooting star every few seconds
  const float period = 5.5f, phase = s.t / period;
  const uint32_t n = uint32_t(std::floor(phase));
  const float k = (phase - std::floor(phase)) * period / 0.9f;  // 0.9 s across
  if (k < 1) {
    const float x0 = Hash(n, 56) * s.w * 0.8f + s.w * 0.1f, y0 = s.h * (0.6f + 0.35f * Hash(n, 57));
    const float dir = Hash(n, 58) < 0.5f ? -1.0f : 1.0f, len = 7;
    const float hx = x0 + dir * len * k, hy = y0 - len * 0.45f * k;
    const float a = std::sin(k * kPi);
    s.b.Streak(hx - dir * 2.2f, hy + 1.0f, hx, hy, 0.07f, WithAlpha(s.colour, 0.8f * a));
    s.b.Glow(Sprite::kDot, hx, hy, 0.07f, WithAlpha(s.colour, a));
  }
}

void Rain(Scene& s) {
  const float slant = 0.25f;
  for (int i = 0; i < 140; ++i) {
    const float r0 = Hash(i, 61), r1 = Hash(i, 62), r2 = Hash(i, 63);
    const float v = 22 + 10 * r1, len = 0.7f + 0.5f * r2;
    const float y = Wrap(s.h + 2 - (s.t * v + r0 * 60), -2, s.h + 2);
    const float x = Wrap(r2 * (s.w + 8) - 4 - (y - s.h) * slant, -1, s.w + 1);
    s.b.Streak(x, y, x - slant * len, y - len, 0.025f, WithAlpha(s.colour, 0.25f + 0.2f * r1), false);
  }
  // Lightning: a double flicker every so often, with a bolt across the sky.
  const float period = 9.0f, phase = s.t / period;
  const uint32_t n = uint32_t(std::floor(phase));
  const float k = (phase - std::floor(phase)) * period;  // seconds into this cycle
  if (k < 0.6f) {
    const float flash = std::max(std::exp(-k * 14), std::exp(-std::fabs(k - 0.22f) * 20) * 0.8f);
    s.b.Rect(s.w / 2, s.h / 2, s.w / 2, s.h / 2, {0.85f, 0.9f, 1.0f, 0.28f * flash}, true);
    float x = s.w * (0.15f + 0.7f * Hash(n, 64)), y = s.h + 1;
    for (int seg = 0; seg < 12 && y > s.h * 0.35f; ++seg) {
      const float nx = x + (Hash(n * 31 + seg, 65) - 0.5f) * 2.2f, ny = y - 0.9f - Hash(n * 31 + seg, 66);
      s.b.Streak(x, y, nx, ny, 0.12f, {0.9f, 0.95f, 1.0f, flash});
      x = nx, y = ny;
    }
  }
}

// --------------------------------------------------------------- places

void Aurora(Scene& s) {
  // curtains: many soft columns along a slowly waving band, brightening in waves
  for (int i = 0; i < 70; ++i) {
    const float x = (float(i) + 0.5f) / 70 * (s.w + 4) - 2;
    const float band = 17 + 2.5f * std::sin(x * 0.25f + s.t * 0.05f) + 1.2f * std::sin(x * 0.7f + 1 + s.t * 0.13f);
    const float wave = 0.5f + 0.5f * std::sin(x * 0.45f - s.t * 0.7f) * std::sin(x * 0.17f + s.t * 0.31f);
    const float hue = 0.38f + 0.1f * std::sin(x * 0.12f + s.t * 0.1f);
    const float height = 2.2f + 1.5f * wave;
    s.b.Quad(Sprite::kGlow, x + 0.3f * std::sin(s.t * 0.6f + i), band + height * 0.45f, 0.55f, height, 0,
             Hsv(hue, 0.75f, 1.0f, 0.10f + 0.16f * wave), true);
  }
}

void CityLights(Scene& s, const std::vector<std::pair<std::array<float, 2>, const BackdropAnchor*>>& anchors) {
  int i = 0;
  for (auto& [p, a] : anchors) {
    ++i;
    if (a->kind == 1) {  // beacons: slow red blink
      const float on = std::pow(std::max(0.0f, std::sin(s.t * 2.2f + Hash(i, 71) * kTau)), 6.0f);
      s.b.Glow(Sprite::kDot, p[0], p[1], 0.08f, {1.0f, 0.2f, 0.15f, 0.2f + 0.8f * on});
    } else {  // windows: some switch on and off, some flicker like a TV
      const float r = Hash(i, 72);
      float lit;
      if (r < 0.3f) lit = 0.6f + 0.4f * std::sin(s.t * 9 + r * 50) * std::sin(s.t * 3.7f + r * 20);  // TV
      else lit = std::fmod(s.t / (6 + 10 * r) + Hash(i, 73), 1.0f) < 0.6f ? 1.0f : 0.0f;
      const Rgba c = r < 0.3f ? Rgba{0.45f, 0.75f, 1.0f, 1} : s.colour;
      s.b.Quad(Sprite::kGlow, p[0], p[1], 0.35f, 0.35f, 0, WithAlpha(c, 0.35f * lit), true);
    }
  }
}

void FallingCode(Scene& s) {
  const int columns = 26;
  for (int c = 0; c < columns; ++c) {
    const float speed = 3 + 4 * Hash(c, 81), len = 6 + 8 * Hash(c, 82);
    const float x = (float(c) + 0.2f + 0.6f * Hash(c, 83)) / columns * s.w;
    const float head = Wrap(s.h + len - (s.t * speed + Hash(c, 84) * 50), -2, s.h + len + 4);
    const float step = 0.42f;
    for (int k = 0; k < int(len / step); ++k) {
      const float y = std::round((head + k * step) / step) * step;  // glyphs sit in cells
      if (y < -0.5f || y > s.h + 0.5f) continue;
      const float f = 1 - float(k) / (len / step);
      const uint32_t flip = uint32_t(s.t * (2 + 3 * Hash(c * 64 + k, 85))) + k;
      const Sprite g = Hash(c * 131 + flip, 86) < 0.5f ? Sprite::kZero : Sprite::kOne;
      const Rgba col = k == 0 ? Rgba{0.85f, 1.0f, 0.9f, 0.9f} : WithAlpha(s.colour, 0.55f * f * f);
      s.b.Quad(g, x, y, 0.14f, 0.18f, 0, col, true);
    }
  }
}

void LavaBlobs(Scene& s) {
  for (int i = 0; i < 9; ++i) {
    const float r0 = Hash(i, 91), r1 = Hash(i, 92), r2 = Hash(i, 93);
    const float period = 26 + 18 * r1, k = 0.5f - 0.5f * std::cos((s.t / period + r0) * kTau);  // 0 at the bottom, 1 at the top
    const float x = (float(i) + 0.5f) / 9 * s.w + 1.2f * std::sin(s.t * 0.1f + r2 * kTau);
    const float y = -1.5f + k * (s.h + 3);
    const float size = 1.1f + 1.3f * r2;
    // stretch while moving fastest, squash at the ends
    const float v = std::fabs(std::sin((s.t / period + r0) * kTau));
    const float hx = size * (1.05f - 0.2f * v), hy = size * (0.9f + 0.35f * v);
    s.b.Quad(Sprite::kGlow, x, y, hx * 2.2f, hy * 2.2f, 0, WithAlpha(s.colour, 0.18f));
    s.b.Quad(Sprite::kDot, x, y, hx, hy, 0, WithAlpha(s.colour, 0.85f));
    s.b.Quad(Sprite::kDot, x - hx * 0.25f, y + hy * 0.3f, hx * 0.35f, hy * 0.3f, 0, {1, 0.9f, 0.6f, 0.35f}, true);
  }
}

void Clouds(Scene& s, bool pixel) {
  for (int i = 0; i < 7; ++i) {
    const float r0 = Hash(i, 101), r1 = Hash(i, 102), r2 = Hash(i, 103);
    const float size = 1.6f + 1.6f * r2, v = 0.25f + 0.35f * r1;
    float x = Wrap(r0 * (s.w + 8) + s.t * v, -4, s.w + 4);
    const float y = s.h * 0.45f + r1 * s.h * 0.5f;
    if (pixel) x = std::round(x / 0.4f) * 0.4f;  // steps like old games
    s.b.Quad(pixel ? Sprite::kPixelCloud : Sprite::kCloud, x, y, size, size * 0.6f, 0, {1, 1, 1, 0.9f});
  }
}

void Scanline(Scene& s) {
  const float period = 4.0f, k = std::fmod(s.t, period) / period;
  const float y = -2 + k * (s.h + 4);
  s.b.Quad(Sprite::kGlow, s.w / 2, y, s.w * 0.7f, 0.9f, 0, WithAlpha(s.colour, 0.22f), true);
  s.b.Rect(s.w / 2, y, s.w / 2, 0.03f, WithAlpha(s.colour, 0.5f), true);
  // and a slow sun pulse on the horizon of the grid
  Sparkle(s, 10);
}

void Tumbleweeds(Scene& s) {
  for (int i = 0; i < 3; ++i) {
    const float r0 = Hash(i, 111), r1 = Hash(i, 112), r2 = Hash(i, 113);
    const float v = 2.2f + 1.5f * r1, size = 0.45f + 0.25f * r2, span = s.w + 12;
    const float x = Wrap(r0 * span + s.t * v, -6, s.w + 6);
    const float bounce_t = s.t * (1.6f + 0.6f * r2) + r0 * 10;
    const float hop = std::fabs(std::sin(bounce_t)) * (0.5f + 0.6f * r1);
    const float ground = 1.2f + 2.6f * r2;
    const float y = ground + size + hop;
    s.b.Quad(Sprite::kGlow, x, ground + 0.05f, size * 1.4f, size * 0.25f, 0, {0, 0, 0, 0.18f * (1 - hop)});  // shadow
    s.b.Quad(Sprite::kTumbleweed, x, y, size, size, -x / size, {1, 1, 1, 0.95f});
    // a puff of dust as it lands
    const float since = std::fmod(bounce_t, kPi);
    if (since < 0.5f)
      for (int k = 0; k < 3; ++k)
        s.b.Quad(Sprite::kDot, x - size * 0.6f - since * (0.6f + 0.5f * k), ground + 0.1f + since * 0.4f * k, 0.18f + since * 0.5f,
                 0.12f + since * 0.3f, 0, {0.85f, 0.65f, 0.45f, 0.35f * (1 - since / 0.5f)});
  }
}

// ------------------------------------------------------------- the deep

void Abyss(Scene& s) {
  const Rgba cyan = s.colour, white{0.8f, 0.9f, 0.9f, 1};
  // marine snow, sinking slowly
  for (int i = 0; i < 60; ++i) {
    const float r0 = Hash(i, 121), r1 = Hash(i, 122), r2 = Hash(i, 123);
    const float y = Wrap(s.h + 1 - (s.t * (0.25f + 0.3f * r1) + r0 * 30), -1, s.h + 1);
    const float x = r2 * s.w + 0.3f * std::sin(s.t * 0.4f + r0 * kTau);
    s.b.Quad(Sprite::kDot, x, y, 0.035f + 0.03f * r1, 0.035f + 0.03f * r1, 0, WithAlpha(white, 0.22f));
  }
  // twinkling bioluminescent plankton
  for (int i = 0; i < 70; ++i) {
    const float r0 = Hash(i, 131), r1 = Hash(i, 132), r2 = Hash(i, 133);
    const float x = Wrap(r0 * s.w + s.t * 0.08f * (r1 - 0.5f), 0, s.w), y = r2 * s.h + 0.4f * std::sin(s.t * 0.3f + r1 * kTau);
    const float on = std::pow(std::max(0.0f, std::sin(s.t * (0.7f + 1.3f * r1) + r0 * 40)), 4.0f);
    s.b.Quad(Sprite::kGlow, x, y, 0.3f, 0.3f, 0, WithAlpha(cyan, 0.35f * on));
    s.b.Quad(Sprite::kDot, x, y, 0.05f, 0.05f, 0, WithAlpha(cyan, 0.15f + 0.85f * on), true);
  }

  // Comb jellies (Mnemiopsis): drifting up, with rainbow light running down
  // their eight comb rows.
  for (int i = 0; i < 3; ++i) {
    const float r0 = Hash(i, 141), r1 = Hash(i, 142);
    const float x = (0.15f + 0.3f * i + 0.1f * r0) * s.w + 1.5f * std::sin(s.t * 0.07f + r1 * kTau);
    const float y = Wrap(s.t * 0.35f + r1 * 40, -2, s.h + 2);
    // the body fills 0.45 x 0.85 of its sprite
    const float size = 0.95f, hx = 0.45f * size, hy = 0.85f * size, tilt = 0.2f * std::sin(s.t * 0.4f + r0 * kTau);
    s.b.Quad(Sprite::kGlow, x, y, hx * 2.5f, hy * 2, 0, {0.5f, 0.8f, 1.0f, 0.07f});
    s.b.Quad(Sprite::kCombJelly, x, y, size, size, tilt, {0.75f, 0.95f, 1.0f, 0.55f});
    const float ca = std::cos(tilt), sa = std::sin(tilt);
    for (int row = 0; row < 8; ++row) {
      const float across = (float(row) - 3.5f) / 3.5f;  // -1..1 across the body
      for (int k = 0; k < 7; ++k) {
        const float down = 0.75f - float(k) / 6 * 1.35f;  // from the top of the body down
        const float px = across * hx * 0.85f * std::sqrt(std::max(0.0f, 1 - down * down * 0.8f)), py = down * hy;
        const float hue = Hash(row, 143) * 0.1f + float(k) * 0.09f - s.t * 0.8f;
        const float on = 0.5f + 0.5f * std::sin(float(k) * 1.4f - s.t * 7 + row);
        s.b.Quad(Sprite::kDot, x + px * ca - py * sa, y + px * sa + py * ca, 0.055f, 0.055f, 0, Hsv(hue, 0.8f, 1.0f, 0.25f + 0.7f * on), true);
      }
    }
  }

  // Tomopterid worms: a transparent ribbon of segments rowing with pairs of
  // paddles, a few of them glowing yellow.
  for (int i = 0; i < 2; ++i) {
    const float r0 = Hash(i, 151), r1 = Hash(i, 152);
    const float dir = i == 0 ? 1.0f : -1.0f, v = 0.9f + 0.4f * r1;
    const float hx = Wrap(r0 * (s.w + 10) + dir * s.t * v, -5, s.w + 5);
    const float hy = (0.35f + 0.35f * r1) * s.h + 1.5f * std::sin(s.t * 0.15f + r0 * kTau);
    const int segments = 16;
    for (int k = segments - 1; k >= 0; --k) {
      const float f = float(k) / segments;
      const float sx = hx - dir * k * 0.26f, sy = hy + 0.3f * std::sin(s.t * 4 - k * 0.55f) * (0.3f + f);
      const float width = 0.14f * (1 - f * 0.6f);
      s.b.Quad(Sprite::kDot, sx, sy, width * 1.3f, width, 0, {0.75f, 0.85f, 1.0f, 0.5f});
      if (k > 0 && k < segments - 2) {  // paddles, flapping in a wave down the body
        const float flap = std::sin(s.t * 6 - k * 0.7f);
        for (float side : {-1.0f, 1.0f}) {
          const float reach = 0.3f + 0.12f * side * flap;
          s.b.Streak(sx, sy, sx - dir * 0.06f * flap, sy + side * reach, 0.045f, {0.75f, 0.85f, 1.0f, 0.35f}, false);
          if (k % 3 == 1) s.b.Glow(Sprite::kDot, sx - dir * 0.06f * flap, sy + side * reach, 0.04f, {1.0f, 0.89f, 0.35f, 0.9f});
        }
      }
    }
    // the head and its feelers
    s.b.Streak(hx, hy, hx + dir * 0.6f, hy + 0.35f + 0.05f * std::sin(s.t * 3), 0.03f, {0.8f, 0.9f, 1, 0.45f}, false);
    s.b.Streak(hx, hy, hx + dir * 0.6f, hy - 0.35f - 0.05f * std::sin(s.t * 3), 0.03f, {0.8f, 0.9f, 1, 0.45f}, false);
  }

  // Squid: jet, then glide, flashing their light organs.
  for (int i = 0; i < 2; ++i) {
    const float r0 = Hash(i, 161), r1 = Hash(i, 162);
    const float dir = i == 0 ? -1.0f : 1.0f, period = 2.6f + r1, v = 1.1f;
    const float ph = s.t / period * kTau + r0 * kTau;
    const float travel = v * (s.t + period / kTau * std::sin(ph));  // surges once per cycle
    const float x = Wrap(r0 * (s.w + 8) + dir * travel, -4, s.w + 4);
    const float y = (0.25f + 0.5f * r1 + 0.2f * i) * s.h + 0.6f * std::sin(s.t * 0.2f + r0 * 9);
    const float squeeze = 0.5f + 0.5f * std::cos(ph);  // 1 while jetting
    // the sprite is square; the mantle runs along its middle, head at +x
    const float hx = 1.25f * (1 + 0.1f * squeeze), hy = 1.25f * (1 - 0.12f * squeeze);
    s.b.Quad(Sprite::kSquid, x, y, hx * dir, hy, 0, {0.75f, 0.8f, 0.95f, 0.7f});
    for (int k = 0; k < 6; ++k) {
      const float px = x + dir * hx * (0.62f - k * 0.13f), py = y + hy * (k % 2 ? 0.07f : -0.07f);
      const float on = std::pow(std::max(0.0f, std::sin(s.t * 3 + k * 1.3f + r0 * 9)), 3.0f);
      s.b.Glow(Sprite::kDot, px, py, 0.045f, WithAlpha(i == 0 ? cyan : Rgba{0.5f, 0.6f, 1.0f, 1}, 0.2f + 0.8f * on));
    }
  }

  // An anglerfish drifting along the bottom, its lure bobbing ahead.
  {
    const float dir = 1.0f, v = 0.45f;
    const float x = Wrap(s.t * v + 3, -4, s.w + 4), y = s.h * 0.4f + 2.5f * std::sin(s.t * 0.05f) + 0.35f * std::sin(s.t * 0.5f);
    const float hx = 1.3f, hy = 1.3f;
    s.b.Quad(Sprite::kAngler, x, y, hx * dir, hy, 0.05f * std::sin(s.t * 0.7f), {0.5f, 0.55f, 0.6f, 0.75f});
    const float lx = x + 0.75f * hx * dir + 0.06f * std::sin(s.t * 1.7f), ly = y + 0.72f * hy + 0.05f * std::sin(s.t * 2.3f);
    const float pulse = 0.75f + 0.25f * std::sin(s.t * 2.0f);
    s.b.Quad(Sprite::kGlow, lx, ly, 1.0f, 1.0f, 0, WithAlpha(cyan, 0.18f * pulse));
    s.b.Glow(Sprite::kDot, lx, ly, 0.09f, {0.75f, 1.0f, 1.0f, pulse});
  }
}

}  // namespace

void DrawLevelLife(const LevelScheme& scheme, const gfx::DrawCall& background, const std::vector<BackdropAnchor>& anchors,
                   double seconds) {
  // Where the background quad sits, in its own space and in its texture.
  const gfx::VertexAttribute* pos = nullptr;
  const gfx::VertexAttribute* tex = nullptr;
  for (const auto& a : background.layout) {
    if (a.semantic_name == "POSITION" && a.semantic_index == 0) pos = &a;
    if (a.semantic_name == "TEXCOORD" && a.semantic_index == 0) tex = &a;
  }
  if (!pos || !tex || !background.vertices || background.vertex_count == 0 || !background.constants) return;
  float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f, z = 0;
  const auto* bytes = static_cast<const uint8_t*>(background.vertices);
  for (uint32_t i = 0; i < background.vertex_count; ++i) {
    const auto* p = reinterpret_cast<const float*>(bytes + size_t(i) * background.vertex_stride + pos->offset);
    const auto* t = reinterpret_cast<const float*>(bytes + size_t(i) * background.vertex_stride + tex->offset);
    x0 = std::min(x0, p[0]), x1 = std::max(x1, p[0]), y0 = std::min(y0, p[1]), y1 = std::max(y1, p[1]);
    u0 = std::min(u0, t[0]), u1 = std::max(u1, t[0]), v0 = std::min(v0, t[1]), v1 = std::max(v1, t[1]);
    if (pos->components >= 3) z = p[2];
  }
  if (!(x1 > x0) || !(y1 > y0) || !(u1 > u0) || !(v1 > v0)) return;
  // World units per level unit (1 in every level seen so far).
  const float k = (x1 - x0) / ((u1 - u0) * kRepeat);
  const float w = (u1 - u0) * kRepeat, h = (v1 - v0) * kRepeat;

  Batch batch(x0, y0, k, z, w, h);
  Scene s{batch, w, h, float(std::fmod(seconds, 3600.0)), Unpack(scheme.life_colour ? scheme.life_colour : 0xFFFFFF)};

  switch (scheme.life) {
    case Life::kNone: return;
    case Life::kSnow: Falling(s, Sprite::kSnow, 90, 1.1f, 0.13f, s.colour, 0.6f, 0.6f); break;
    case Life::kPetals: Falling(s, Sprite::kPetal, 55, 0.9f, 0.14f, s.colour, 1.2f, 1.0f); break;
    case Life::kLeaves: {
      static const Rgba palette[] = {Unpack(0xD9823F), Unpack(0xC0452B), Unpack(0xE8B34A), Unpack(0x9C5A2A)};
      Falling(s, Sprite::kLeaf, 40, 1.2f, 0.2f, s.colour, 1.6f, 1.2f, palette, 4);
      break;
    }
    case Life::kBubbles: Rising(s, 40, 1.3f, 0.12f, WithAlpha(s.colour, 0.55f), false); break;
    case Life::kToxicBubbles: Rising(s, 34, 0.9f, 0.14f, WithAlpha(s.colour, 0.85f), true); break;
    case Life::kFireflies: Fireflies(s, 28); break;
    case Life::kSparkle: Sparkle(s, 26); break;
    case Life::kEmbers: Embers(s, 60); break;
    case Life::kStars: Stars(s); break;
    case Life::kRain: Rain(s); break;
    case Life::kAurora: Aurora(s); break;
    case Life::kCityLights: {
      // anchors are texture coordinates; find each one's place over this quad
      std::vector<std::pair<std::array<float, 2>, const BackdropAnchor*>> placed;
      for (const BackdropAnchor& a : anchors) {
        const float u = a.u + std::ceil(u0 - a.u), v = a.v + std::ceil(v0 - a.v);  // first copy at or after the edge
        if (u > u1 || v > v1) continue;
        placed.push_back({{(u - u0) * kRepeat, (v - v0) * kRepeat}, &a});
      }
      CityLights(s, placed);
      break;
    }
    case Life::kFallingCode: FallingCode(s); break;
    case Life::kLavaBlobs: LavaBlobs(s); break;
    case Life::kClouds: Clouds(s, false); break;
    case Life::kPixelClouds: Clouds(s, true); break;
    case Life::kScanline: Scanline(s); break;
    case Life::kTumbleweeds: Tumbleweeds(s); break;
    case Life::kAbyss: Abyss(s); break;
  }
  batch.Submit(background);
}

}  // namespace nplus::mods
