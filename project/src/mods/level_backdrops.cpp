// Painted level backgrounds for the colour schemes (level_colours.h): the
// game's own circuit pattern in new colours, or whole pictures painted here,
// plus a static motif on top. Everything is painted into one square texture
// that the game repeats every 51.2 level units; the level shows about two
// thirds of it across and half of it up, always the same part, so pictures
// (a sun, a skyline, hills) are placed in the level's own frame: X 0..34
// left to right, Y 0..26 bottom to top. The rest of the texture is never on
// screen; patterns that run everywhere still repeat seamlessly.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "mods/level_colours.h"

namespace nplus::mods {

namespace {

constexpr float kPi = 3.14159265f;
// The pattern's range in the game's file: light background ~215, lines ~193.
constexpr float kPatternLight = 215.0f, kPatternDark = 193.0f;
// Where the level sits in the texture (texture coordinates of the level's
// bottom-left and top-right corners), and its size in level units.
constexpr float kU0 = -0.078f, kU1 = 0.586f, kV0 = -0.052f, kV1 = 0.456f;
constexpr float kRepeat = 51.2f;  // level units per texture
constexpr float kLevelW = (kU1 - kU0) * kRepeat, kLevelH = (kV1 - kV0) * kRepeat;  // 34 x 26

using B = Backdrop;
using M = Motif;
using L = Life;

// name, tile, shadow, backdrop, c0..c3, strength, motif, motif colour, alpha, life, life colour
const LevelScheme kSchemes[kLevelSchemeCount] = {
    {"CLASSIC", 0x888279, 0xA09B95, B::kCircuit, 0xD7D2CA, 0xC1BBB2, 0, 0, 1.0f, M::kNone, 0, 0, L::kNone, 0},
    // ---- the game's pattern in new colours
    {"CIRCUIT BOARD", 0x173322, 0x4F9E62, B::kCircuit, 0x2E7D4C, 0xE0B04A, 0, 0, 0.7f, M::kNone, 0, 0, L::kSparkle, 0xFFD36A},
    {"BLUEPRINT", 0xEAF2FB, 0x7EA3D6, B::kCircuit, 0x2F62A8, 0x22508F, 0, 0, 0.8f, M::kGrid, 0xFFFFFF, 0.38f, L::kNone, 0},
    {"SYNTHWAVE", 0x35E2F0, 0xB64BC8, B::kCircuit, 0x6A2D90, 0x45195F, 0, 0, 0.8f, M::kGrid, 0xFF4FD8, 0.55f, L::kScanline, 0xFF5FD8},
    {"VOLCANO", 0x2A1A17, 0xE0662A, B::kCircuit, 0x3A2622, 0xC2481C, 0, 0, 0.75f, M::kEmbers, 0xFF8A2A, 0.7f, L::kEmbers, 0xFF8A2A},
    {"NOIR", 0x1C1C1C, 0xB3252B, B::kCircuit, 0xEFEBE1, 0xCDC6B5, 0, 0, 0.9f, M::kHalftone, 0x1C1C1C, 0.16f, L::kNone, 0},
    {"MIDNIGHT", 0xC9D3E8, 0x4A5F94, B::kCircuit, 0x1E2B52, 0x7F96C8, 0, 0, 0.6f, M::kNone, 0, 0, L::kSparkle, 0xDDE8FF},
    {"ROSE GOLD", 0xB76E79, 0xE2B0A8, B::kCircuit, 0xF5DED8, 0xCC9C6C, 0, 0, 0.8f, M::kNone, 0, 0, L::kNone, 0},
    {"TERMINAL", 0x1E4A2E, 0x2E8F52, B::kCircuit, 0x173A25, 0x2EE36A, 0, 0, 0.45f, M::kNone, 0, 0, L::kFallingCode, 0x3CFF7A},
    // ---- painted backgrounds
    {"SANDSTONE", 0xB4643A, 0xD8A878, B::kGradient, 0xE6CC9C, 0xF4E4C4, 0, 0, 0, M::kDunes, 0xCFA468, 0.35f, L::kNone, 0},
    {"ARCTIC", 0x4C77A6, 0xA3C1D9, B::kAurora, 0xE4F0F8, 0x9FC8E6, 0xF6FAFD, 0, 0.0f, M::kSnow, 0xFFFFFF, 0.6f, L::kSnow, 0xFFFFFF},
    {"JUNGLE", 0x2F5A2A, 0x7FA862, B::kJungle, 0xDCEBB8, 0x8DB86A, 0x5E8F48, 0, 0, M::kNone, 0, 0, L::kFireflies, 0xE8FF6A},
    {"SAKURA", 0x8C4769, 0xD8A0B5, B::kBlossom, 0xF4D7DF, 0xFBF0F3, 0x5A3A3C, 0xF6A9C0, 0, M::kPetals, 0xF29BB6, 0.5f, L::kPetals, 0xF6A9C0},
    {"CANDY", 0xF27AA8, 0xF7B8CF, B::kStripes, 0xD4F5EA, 0xE8FBF5, 0, 0, 0, M::kDots, 0xFFFFFF, 0.5f, L::kNone, 0},
    {"OCEAN", 0x1C6875, 0x5CA6B2, B::kCaustics, 0x5DB6C6, 0xBDEAF0, 0, 0, 0, M::kNone, 0, 0, L::kBubbles, 0xFFFFFF},
    {"FRONTIER", 0x9C5A35, 0xC98A5A, B::kDesert, 0xF7B267, 0x6E3A66, 0x8E4B3A, 0xFFE09A, 0, M::kNone, 0, 0, L::kTumbleweeds, 0},
    {"ORBIT", 0xB9C2D6, 0x4E5880, B::kSpace, 0x161A3D, 0x6A3E9A, 0x2C77A6, 0xD98A5A, 0, M::kNone, 0, 0, L::kStars, 0xFFFFFF},
    {"ABYSS", 0x1A3236, 0x2C6468, B::kAbyss, 0x114858, 0x04121A, 0, 0, 0, M::kNone, 0, 0, L::kAbyss, 0x3FE6FF},
    {"NOTEBOOK", 0x4A4A52, 0xC9CDD6, B::kNotebook, 0xFBFAF3, 0x9CC3E6, 0xE88A8A, 0, 0, M::kNone, 0, 0, L::kNone, 0},
    {"CHALKBOARD", 0xDCD8C8, 0x50705C, B::kChalkboard, 0x2F4A3B, 0xE8EDE5, 0, 0, 0, M::kNone, 0, 0, L::kNone, 0},
    {"AUTUMN", 0x8A3B1E, 0xD08A50, B::kGradient, 0xF2C28A, 0xFCE6C2, 0, 0, 0, M::kLeaves, 0xD9823F, 0.3f, L::kLeaves, 0},
    {"PIXEL SKY", 0xC0603A, 0x9ACDE8, B::kPixelSky, 0x6EC0F0, 0x5DB04A, 0, 0, 0, M::kNone, 0, 0, L::kPixelClouds, 0},
    {"STORM", 0x2E343C, 0x5E6A78, B::kStorm, 0x46515E, 0x8C98A5, 0, 0, 0, M::kNone, 0, 0, L::kRain, 0xC8D6E6},
    {"TOXIC", 0x5A6470, 0x7FB24A, B::kToxic, 0x3A4430, 0x9BE34A, 0, 0, 0, M::kNone, 0, 0, L::kToxicBubbles, 0x9BFF4A},
    {"HONEYCOMB", 0x6B3E12, 0xE0A33A, B::kHoneycomb, 0xF5C04A, 0xC98418, 0, 0, 0, M::kNone, 0, 0, L::kSparkle, 0xFFF2B0},
    {"AURORA", 0x2A3550, 0x4C6E86, B::kAurora, 0x1F4458, 0x0B1530, 0xDCE8F0, 0, 1.0f, M::kNone, 0, 0, L::kAurora, 0x4FFFA8},
    {"NEON CITY", 0x8E3A86, 0xB45FA8, B::kCity, 0x6A2E7E, 0x1A1033, 0x24183A, 0xFFD86B, 0, M::kNone, 0, 0, L::kCityLights, 0xFFD86B},
    {"ZEN GARDEN", 0x6E6A62, 0xB8B09C, B::kZen, 0xE8E1D0, 0xCFC6AF, 0x7D7A72, 0, 0, M::kNone, 0, 0, L::kNone, 0},
    {"CRYSTAL CAVE", 0x24183A, 0x7A5CC0, B::kCrystal, 0x3E2D5C, 0x9C7BE0, 0xE8D8FF, 0, 0, M::kNone, 0, 0, L::kSparkle, 0xE8D8FF},
    {"LAVA LAMP", 0x2E1A3A, 0xC0569A, B::kLavaLamp, 0x5B2A7A, 0x9A4AA8, 0, 0, 0, M::kNone, 0, 0, L::kLavaBlobs, 0xFF8A3D},
    {"MOSAIC", 0x7A2E1E, 0xE3C9A0, B::kMosaic, 0xF3E6CC, 0x2E6E8E, 0xC8553A, 0, 0, M::kNone, 0, 0, L::kNone, 0},
};

struct Rgb {
  float r, g, b;
};
Rgb Unpack(uint32_t c) { return {float((c >> 16) & 255) / 255.0f, float((c >> 8) & 255) / 255.0f, float(c & 255) / 255.0f}; }

// xorshift, for scattered motifs (fixed seed: the same picture every time).
struct Random {
  uint32_t s;
  float Next() {
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return float(s & 0xFFFFFF) / float(0x1000000);
  }
  float Range(float a, float b) { return a + (b - a) * Next(); }
};

class Canvas {
 public:
  Canvas(uint32_t size) : size_(size), px_(size_t(size) * size * 3) {}
  uint32_t Size() const { return size_; }
  float* At(int x, int y) {
    const int n = int(size_);
    x = ((x % n) + n) % n, y = ((y % n) + n) % n;
    return &px_[(size_t(y) * size_ + size_t(x)) * 3];
  }
  void Blend(int x, int y, Rgb c, float a) {
    if (a <= 0) return;
    a = std::min(a, 1.0f);
    float* p = At(x, y);
    p[0] += (c.r - p[0]) * a, p[1] += (c.g - p[1]) * a, p[2] += (c.b - p[2]) * a;
  }
  // Calls f(x, y, px, py) for every pixel of a box around (cx, cy), wrapping
  // at the edges; px/py are offsets from the centre.
  template <typename F>
  void Stamp(float cx, float cy, float r, F&& f) {
    for (int y = int(std::floor(cy - r)); y <= int(std::ceil(cy + r)); ++y)
      for (int x = int(std::floor(cx - r)); x <= int(std::ceil(cx + r)); ++x) f(x, y, float(x) + 0.5f - cx, float(y) + 0.5f - cy);
  }
  std::vector<float>& Pixels() { return px_; }

 private:
  uint32_t size_;
  std::vector<float> px_;
};

float Cover(float distance_inside) { return std::clamp(distance_inside + 0.5f, 0.0f, 1.0f); }

// Distance from p to segment a-b.
float Segment(float px, float py, float ax, float ay, float bx, float by) {
  const float dx = bx - ax, dy = by - ay;
  const float t = std::clamp(((px - ax) * dx + (py - ay) * dy) / std::max(1e-6f, dx * dx + dy * dy), 0.0f, 1.0f);
  return std::hypot(px - ax - dx * t, py - ay - dy * t);
}

void PaintMotif(Canvas& c, const LevelScheme& s) {
  const Rgb col = Unpack(s.motif_colour);
  const float a = s.motif_alpha, k = float(c.Size()) / 2048.0f;
  const int n = int(c.Size());
  Random rnd{0x9E3779B9u};
  switch (s.motif) {
    case Motif::kNone: break;
    case Motif::kGrid: {
      // Minor lines every 32 px, major every 128: both divide the texture.
      const float minor = 32 * k, major = 128 * k;
      for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
          auto dist = [](float v, float p) { const float m = std::fmod(v, p); return std::min(m, p - m); };
          const float fx = float(x) + 0.5f, fy = float(y) + 0.5f;
          const float dmaj = std::min(dist(fx, major), dist(fy, major));
          const float dmin = std::min(dist(fx, minor), dist(fy, minor));
          const float cover = std::max(Cover(1.25f * k - dmaj), 0.55f * Cover(0.6f * k - dmin));
          c.Blend(x, y, col, cover * a);
        }
      break;
    }
    case Motif::kDots: {
      const float step = 128 * k, r = 16 * k;
      for (int row = 0; row < n / int(step); ++row)
        for (int i = 0; i < n / int(step); ++i) {
          const float cx = (float(i) + 0.5f + (row & 1) * 0.5f) * step, cy = (float(row) + 0.5f) * step;
          c.Stamp(cx, cy, r + 1, [&](int x, int y, float px, float py) {
            c.Blend(x, y, col, Cover(r - std::hypot(px, py)) * a);
          });
        }
      break;
    }
    case Motif::kHalftone: {
      // Dots on a 16 px grid, swelling and shrinking in slow waves.
      const float step = 16 * k;
      for (int gy = 0; gy < n / int(step); ++gy)
        for (int gx = 0; gx < n / int(step); ++gx) {
          const float cx = (float(gx) + 0.5f) * step, cy = (float(gy) + 0.5f) * step;
          const float w = 0.5f + 0.5f * std::sin(2 * kPi * cx / (1024 * k)) * std::cos(2 * kPi * cy / (1024 * k));
          const float r = (1.0f + 4.5f * w) * k;
          c.Stamp(cx, cy, r + 1, [&](int x, int y, float px, float py) {
            c.Blend(x, y, col, Cover(r - std::hypot(px, py)) * a);
          });
        }
      break;
    }
    case Motif::kPetals:
      for (int i = 0; i < 260; ++i) {
        const float cx = rnd.Next() * n, cy = rnd.Next() * n, ang = rnd.Next() * 2 * kPi;
        const float rx = rnd.Range(10, 17) * k, ry = rx * rnd.Range(0.5f, 0.65f), alpha = a * rnd.Range(0.5f, 1.0f);
        const float ca = std::cos(ang), sa = std::sin(ang);
        c.Stamp(cx, cy, rx + 2, [&](int x, int y, float px, float py) {
          const float u = px * ca + py * sa, v = -px * sa + py * ca;
          const float e = std::sqrt((u / rx) * (u / rx) + (v / ry) * (v / ry));
          float cover = Cover((1 - e) * ry);
          if (u > rx * 0.55f && std::fabs(v) < ry * 0.3f * (u / rx)) cover = 0;  // the notch at the tip
          c.Blend(x, y, col, cover * alpha);
        });
      }
      break;
    case Motif::kBubbles:
      for (int i = 0; i < 170; ++i) {
        const float cx = rnd.Next() * n, cy = rnd.Next() * n, r = rnd.Range(6, 28) * k, alpha = a * rnd.Range(0.5f, 1.0f);
        const float w = std::max(1.5f * k, r * 0.12f);
        c.Stamp(cx, cy, r + w + 1, [&](int x, int y, float px, float py) {
          const float d = std::hypot(px, py);
          float cover = Cover(w * 0.5f - std::fabs(d - r));
          cover = std::max(cover, Cover(r * 0.2f - std::hypot(px + r * 0.4f, py + r * 0.4f)));  // highlight
          c.Blend(x, y, col, cover * alpha);
        });
      }
      break;
    case Motif::kSnow:
      for (int i = 0; i < 700; ++i) {  // drifting specks
        const float cx = rnd.Next() * n, cy = rnd.Next() * n, r = rnd.Range(1.5f, 4.0f) * k, alpha = a * rnd.Range(0.4f, 1.0f);
        c.Stamp(cx, cy, r + 1, [&](int x, int y, float px, float py) {
          c.Blend(x, y, col, Cover(r - std::hypot(px, py)) * alpha);
        });
      }
      for (int i = 0; i < 60; ++i) {  // and some flakes
        const float cx = rnd.Next() * n, cy = rnd.Next() * n, r = rnd.Range(9, 18) * k, ang = rnd.Next() * kPi;
        const float alpha = a * rnd.Range(0.4f, 0.8f), w = 1.1f * k;
        c.Stamp(cx, cy, r + 2, [&](int x, int y, float px, float py) {
          float d = 1e9f;
          for (int arm = 0; arm < 3; ++arm) {
            const float t = ang + arm * kPi / 3, ex = std::cos(t) * r, ey = std::sin(t) * r;
            d = std::min(d, Segment(px, py, -ex, -ey, ex, ey));
            // little branches near each tip
            for (float side : {-1.0f, 1.0f}) {
              const float bx = ex * 0.6f, by = ey * 0.6f, bt = t + side * 0.7f;
              d = std::min(d, Segment(px, py, bx, by, bx + std::cos(bt) * r * 0.3f, by + std::sin(bt) * r * 0.3f));
              d = std::min(d, Segment(px, py, -bx, -by, -bx - std::cos(bt) * r * 0.3f, -by - std::sin(bt) * r * 0.3f));
            }
          }
          c.Blend(x, y, col, Cover(w - d) * alpha);
        });
      }
      break;
    case Motif::kEmbers:
      for (int i = 0; i < 420; ++i) {
        const float cx = rnd.Next() * n, cy = rnd.Next() * n, r = rnd.Range(3, 9) * k, alpha = a * rnd.Range(0.3f, 1.0f);
        c.Stamp(cx, cy, r + 1, [&](int x, int y, float px, float py) {
          const float d = std::hypot(px, py) / r;
          if (d < 1) c.Blend(x, y, col, (1 - d) * (1 - d) * alpha);
          if (d < 0.3f) c.Blend(x, y, Rgb{1.0f, 0.92f, 0.6f}, (0.3f - d) / 0.3f * alpha * 0.8f);
        });
      }
      break;
    case Motif::kLeaves:
      for (int i = 0; i < 150; ++i) {
        const float cx = rnd.Next() * n, cy = rnd.Next() * n, ang = rnd.Next() * 2 * kPi;
        const float rx = rnd.Range(18, 34) * k, ry = rx * 0.38f, alpha = a * rnd.Range(0.6f, 1.0f);
        const float ca = std::cos(ang), sa = std::sin(ang);
        c.Stamp(cx, cy, rx + 2, [&](int x, int y, float px, float py) {
          const float u = px * ca + py * sa, v = -px * sa + py * ca;
          // pointed at both ends: the width narrows with |u|
          const float half = ry * std::sqrt(std::max(0.0f, 1 - (u / rx) * (u / rx))) * (1 - 0.35f * std::fabs(u / rx));
          float cover = Cover(std::min(half - std::fabs(v), rx - std::fabs(u)));
          if (std::fabs(v) < 0.9f * k && std::fabs(u) < rx * 0.85f) cover *= 0.45f;  // midrib
          c.Blend(x, y, col, cover * alpha);
        });
      }
      break;
    case Motif::kDunes:
      // Wind ripples: soft wavy bands 128 px apart (periods divide the texture).
      for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
          const float fx = float(x) / k, fy = float(y) / k;
          const float dy = fy - 20 * std::sin(2 * kPi * fx / 1024) - 7 * std::sin(2 * kPi * fx / 256 + 1.3f);
          const float m = std::fmod(dy + 4096.0f, 128.0f), d = std::min(m, 128 - m) * k;
          c.Blend(x, y, col, Cover(2.0f * k - d) * a * 0.6f + std::max(0.0f, 1 - d / (14 * k)) * a * 0.4f);
        }
      break;
  }
}


Rgb Mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
Rgb Scale(Rgb a, float k) { return {a.r * k, a.g * k, a.b * k}; }
float Smooth(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
float Fract(float x) { return x - std::floor(x); }
uint32_t HashU(uint32_t x) {
  x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
  return x;
}
float Hash(uint32_t a, uint32_t b, uint32_t seed) { return float(HashU(a * 73856093u ^ b * 19349663u ^ seed * 83492791u) & 0xFFFFFF) / float(0x1000000); }

// Tileable fractal noise, worked out once on a 512 grid and sampled smoothly.
class Noise {
 public:
  Noise(uint32_t seed, int cells, int octaves) : v_(kN * kN) {
    for (int y = 0; y < kN; ++y)
      for (int x = 0; x < kN; ++x) {
        float sum = 0, amp = 0.5f, norm = 0;
        int c = cells;
        for (int o = 0; o < octaves; ++o, c *= 2, amp *= 0.5f) {
          const float fx = float(x) / kN * c, fy = float(y) / kN * c;
          const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
          const float tx = Smooth(0, 1, fx - x0), ty = Smooth(0, 1, fy - y0);
          auto h = [&](int i, int j) { return Hash(uint32_t(((i % c) + c) % c), uint32_t(((j % c) + c) % c), seed + o); };
          const float a = h(x0, y0) + (h(x0 + 1, y0) - h(x0, y0)) * tx;
          const float b = h(x0, y0 + 1) + (h(x0 + 1, y0 + 1) - h(x0, y0 + 1)) * tx;
          sum += (a + (b - a) * ty) * amp, norm += amp;
        }
        v_[size_t(y) * kN + x] = sum / norm;
      }
  }
  // u, v: texture coordinates.
  float At(float u, float v) const {
    const float fx = Fract(u) * kN, fy = Fract(v) * kN;
    const int x0 = int(fx), y0 = int(fy), x1 = (x0 + 1) % kN, y1 = (y0 + 1) % kN;
    const float tx = fx - x0, ty = fy - y0;
    auto g = [&](int x, int y) { return v_[size_t(y % kN) * kN + (x % kN)]; };
    const float a = g(x0, y0) + (g(x1, y0) - g(x0, y0)) * tx, b = g(x0, y1) + (g(x1, y1) - g(x0, y1)) * tx;
    return a + (b - a) * ty;
  }

 private:
  static constexpr int kN = 512;
  std::vector<float> v_;
};

// Signed distance to a polygon in pixels (positive inside).
float PolyDist(float x, float y, const std::vector<std::array<float, 2>>& p) {
  float d = 1e9f;
  bool inside = false;
  for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
    d = std::min(d, Segment(x, y, p[i][0], p[i][1], p[j][0], p[j][1]));
    if ((p[i][1] > y) != (p[j][1] > y) && x < (p[j][0] - p[i][0]) * (y - p[i][1]) / (p[j][1] - p[i][1]) + p[i][0]) inside = !inside;
  }
  return inside ? d : -d;
}

// The level's frame over the canvas.
struct Frame {
  explicit Frame(uint32_t size) : s(float(size)), ppu(float(size) / kRepeat) {}
  float s, ppu;  // texture size, pixels per level unit
  // Level units of a texture column / row (only meaningful on screen).
  float X(float col) const {
    float u = col / s;
    const float uc = (kU0 + kU1) * 0.5f;
    u -= std::floor(u - uc + 0.5f);
    return (u - kU0) * kRepeat;
  }
  float Y(float row) const {
    float v = row / s;
    const float vc = (kV0 + kV1) * 0.5f;
    v -= std::floor(v - vc + 0.5f);
    return (v - kV0) * kRepeat;
  }
  float Col(float x) const { return (kU0 + x / kRepeat) * s; }
  float Row(float y) const { return (kV0 + y / kRepeat) * s; }
  float Px(float units) const { return units * ppu; }
};

// Every pixel: f(x, y, X, Y, rgb) with level units X, Y.
template <typename F>
void EachPixel(Canvas& c, const Frame& fr, F&& f) {
  const int n = int(c.Size());
  std::vector<float> xs(static_cast<size_t>(n));
  for (int x = 0; x < n; ++x) xs[size_t(x)] = fr.X(float(x) + 0.5f);
  for (int y = 0; y < n; ++y) {
    const float Y = fr.Y(float(y) + 0.5f);
    float* row = &c.Pixels()[size_t(y) * size_t(n) * 3];
    for (int x = 0; x < n; ++x) {
      Rgb p{row[x * 3], row[x * 3 + 1], row[x * 3 + 2]};
      f(x, y, xs[size_t(x)], Y, p);
      row[x * 3] = p.r, row[x * 3 + 1] = p.g, row[x * 3 + 2] = p.b;
    }
  }
}

// A filled polygon given in level units, anti-aliased.
void FillPoly(Canvas& c, const Frame& fr, const std::vector<std::array<float, 2>>& units, Rgb col, float alpha = 1) {
  std::vector<std::array<float, 2>> px;
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
  for (auto& p : units) {
    const float x = fr.Col(p[0]), y = fr.Row(p[1]);
    px.push_back({x, y});
    x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
  }
  for (int y = int(std::floor(y0)) - 1; y <= int(std::ceil(y1)) + 1; ++y)
    for (int x = int(std::floor(x0)) - 1; x <= int(std::ceil(x1)) + 1; ++x)
      c.Blend(x, y, col, Cover(PolyDist(float(x) + 0.5f, float(y) + 0.5f, px)) * alpha);
}
// A disc in level units; `soft` widens the edge (in units) for glows.
void FillDisc(Canvas& c, const Frame& fr, float X, float Y, float r, Rgb col, float alpha = 1, float soft = 0) {
  const float cx = fr.Col(X), cy = fr.Row(Y), rp = fr.Px(r), sp = std::max(1.0f, fr.Px(soft));
  c.Stamp(cx, cy, rp + sp + 1, [&](int x, int y, float px, float py) {
    const float d = rp - std::hypot(px, py);
    c.Blend(x, y, col, (soft > 0 ? std::clamp(d / sp + 0.5f, 0.0f, 1.0f) : Cover(d)) * alpha);
  });
}
// A line in level units.
void Line(Canvas& c, const Frame& fr, float ax, float ay, float bx, float by, float width, Rgb col, float alpha = 1) {
  const float x0 = fr.Col(ax), y0 = fr.Row(ay), x1 = fr.Col(bx), y1 = fr.Row(by), w = fr.Px(width) * 0.5f;
  const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, r = std::hypot(x1 - x0, y1 - y0) / 2 + w + 1;
  c.Stamp(cx, cy, r, [&](int x, int y, float, float) {
    c.Blend(x, y, col, Cover(w - Segment(float(x) + 0.5f, float(y) + 0.5f, x0, y0, x1, y1)) * alpha);
  });
}
// Little shapes for doodles (level units).
void Star(Canvas& c, const Frame& fr, float X, float Y, float r, float width, Rgb col, float alpha, float spin) {
  for (int i = 0; i < 5; ++i) {
    const float a0 = spin + i * 4 * kPi / 5, a1 = spin + (i + 1) * 4 * kPi / 5;
    Line(c, fr, X + std::cos(a0) * r, Y + std::sin(a0) * r, X + std::cos(a1) * r, Y + std::sin(a1) * r, width, col, alpha);
  }
}
void Spiral(Canvas& c, const Frame& fr, float X, float Y, float r, float width, Rgb col, float alpha) {
  float px = X, py = Y;
  for (int i = 1; i <= 60; ++i) {
    const float t = i / 60.0f, a = t * 3 * 2 * kPi, rr = r * t;
    const float nx = X + std::cos(a) * rr, ny = Y + std::sin(a) * rr;
    Line(c, fr, px, py, nx, ny, width, col, alpha);
    px = nx, py = ny;
  }
}
void Ring(Canvas& c, const Frame& fr, float X, float Y, float r, float width, Rgb col, float alpha) {
  float px = X + r, py = Y;
  for (int i = 1; i <= 40; ++i) {
    const float a = i / 40.0f * 2 * kPi, nx = X + std::cos(a) * r, ny = Y + std::sin(a) * r;
    Line(c, fr, px, py, nx, ny, width, col, alpha);
    px = nx, py = ny;
  }
}

// ------------------------------------------------------------- backdrops

void PaintCircuit(Canvas& c, const LevelScheme& s, const std::vector<uint8_t>& lum) {
  const Rgb base = Unpack(s.c0), line = Unpack(s.c1);
  std::vector<float>& px = c.Pixels();
  const size_t n = size_t(c.Size()) * c.Size();
  for (size_t i = 0; i < n && i < lum.size(); ++i) {
    const float t = std::clamp((kPatternLight - float(lum[i])) / (kPatternLight - kPatternDark), 0.0f, 1.0f) * s.strength;
    const Rgb p = Mix(base, line, t);
    px[i * 3] = p.r, px[i * 3 + 1] = p.g, px[i * 3 + 2] = p.b;
  }
}

void PaintGradient(Canvas& c, const Frame& fr, Rgb bottom, Rgb top) {
  EachPixel(c, fr, [&](int, int, float, float Y, Rgb& p) { p = Mix(bottom, top, Smooth(-2, kLevelH + 2, Y)); });
}

void PaintStripes(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb a = Unpack(s.c0), b = Unpack(s.c1);
  const float period = 128 * c.Size() / 2048.0f;
  EachPixel(c, fr, [&](int x, int y, float, float, Rgb& p) {
    const float t = std::fmod(float(x + y), period) / period;  // diagonal, repeats with the texture
    const float d = std::min(std::fabs(t - 0.25f), std::fabs(t - 0.75f)) * period;  // distance to an edge
    const float k = Cover(d - 0.5f);
    const bool in_a = t > 0.25f && t < 0.75f;
    p = Mix(in_a ? b : a, in_a ? a : b, 1 - k * 0.5f - 0.5f);
  });
}

void PaintCaustics(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb deep = Unpack(s.c0), light = Unpack(s.c1);
  const float S = float(c.Size());
  EachPixel(c, fr, [&](int x, int y, float, float Y, Rgb& p) {
    const float u = float(x) / S, v = float(y) / S, depth = Smooth(-2, kLevelH + 4, Y);
    p = Mix(deep, Mix(deep, light, 0.55f), depth);
    // Rippling light on the sea floor: two interfering wave fields.
    const float f1 = std::sin(2 * kPi * (6 * u + 4 * v) + 2.0f * std::sin(2 * kPi * (3 * u - 5 * v)));
    const float f2 = std::sin(2 * kPi * (-5 * u + 7 * v) + 2.0f * std::sin(2 * kPi * (4 * u + 3 * v)));
    const float web = std::pow(std::clamp(1 - std::fabs(f1 + f2) * 0.5f, 0.0f, 1.0f), 7.0f);
    p = Mix(p, light, web * (0.25f + 0.4f * depth));
    // Shafts of sunlight from the surface.
    const float shaft = std::pow(0.5f + 0.5f * std::sin(2 * kPi * (5 * u + 2 * v) + 1.0f), 10.0f);
    p = Mix(p, light, shaft * 0.22f * depth * depth);
  });
}

void PaintJungle(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb sky = Unpack(s.c0), leaf = Unpack(s.c1), dark = Unpack(s.c2);
  EachPixel(c, fr, [&](int, int, float X, float Y, Rgb& p) {
    p = Mix(Mix(leaf, sky, 0.55f), sky, Smooth(0, kLevelH, Y));
    const float shaft = std::pow(0.5f + 0.5f * std::sin((X * 0.55f + Y * 0.3f) * 0.9f), 12.0f);
    p = Mix(p, Rgb{1, 1, 0.85f}, shaft * 0.25f * Smooth(4, kLevelH, Y));
  });
  Random rnd{777};
  // Hanging vines.
  for (int i = 0; i < 14; ++i) {
    const float x0 = rnd.Range(-1, kLevelW + 1), len = rnd.Range(5, 15), ph = rnd.Range(0, 6);
    float px = x0, py = kLevelH + 1;
    for (int k = 1; k <= 30; ++k) {
      const float y = kLevelH + 1 - len * k / 30.0f, x = x0 + 0.5f * std::sin(y * 0.6f + ph);
      Line(c, fr, px, py, x, y, 0.07f, dark, 0.7f);
      if (k % 4 == 0) FillDisc(c, fr, x + (k % 8 ? 0.2f : -0.2f), y, 0.17f, leaf, 0.8f);
      px = x, py = y;
    }
  }
  // Big leaves, two layers, thickest at the top and the sides.
  for (int layer = 0; layer < 2; ++layer)
    for (int i = 0; i < 55; ++i) {
      const float r = rnd.Next();
      float X = rnd.Range(-2, kLevelW + 2), Y = kLevelH + 2 - r * r * (kLevelH + 2);
      if (rnd.Next() < 0.35f) X = rnd.Next() < 0.5f ? rnd.Range(-2, 3) : rnd.Range(kLevelW - 3, kLevelW + 2), Y = rnd.Range(0, kLevelH);
      const float len = rnd.Range(1.6f, 3.6f), wid = len * rnd.Range(0.32f, 0.45f), ang = rnd.Range(0, 2 * kPi);
      const Rgb col = layer == 0 ? Mix(leaf, sky, 0.45f) : (rnd.Next() < 0.5f ? leaf : dark);
      const float ca = std::cos(ang), sa = std::sin(ang);
      std::vector<std::array<float, 2>> pts;
      for (int k = 0; k <= 16; ++k) {  // pointed at the tip, round at the base
        const float t = float(k) / 16, w = wid * std::sin(kPi * t) * (1 - 0.3f * t);
        pts.push_back({X + ca * t * len - sa * w, Y + sa * t * len + ca * w});
      }
      for (int k = 16; k >= 0; --k) {
        const float t = float(k) / 16, w = wid * std::sin(kPi * t) * (1 - 0.3f * t);
        pts.push_back({X + ca * t * len + sa * w, Y + sa * t * len - ca * w});
      }
      FillPoly(c, fr, pts, col, layer == 0 ? 0.55f : 0.92f);
      Line(c, fr, X, Y, X + ca * len * 0.95f, Y + sa * len * 0.95f, 0.05f, Mix(col, sky, 0.35f), 0.8f);
    }
}

void PaintDesert(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb horizon = Unpack(s.c0), sky = Unpack(s.c1), rock = Unpack(s.c2), sun = Unpack(s.c3);
  const float ground = 5.0f;  // horizon height in level units
  EachPixel(c, fr, [&](int, int, float, float Y, Rgb& p) {
    p = Y > ground ? Mix(horizon, sky, std::pow(Smooth(ground, kLevelH + 3, Y), 0.8f))
                   : Mix(Mix(rock, horizon, 0.55f), Mix(rock, horizon, 0.3f), Smooth(0, ground, Y));
  });
  // The sun, low and big, with a glow.
  FillDisc(c, fr, 23.5f, ground + 4.5f, 5.5f, sun, 0.25f, 4.0f);
  FillDisc(c, fr, 23.5f, ground + 4.5f, 2.6f, sun, 1.0f);
  // Thin streaky clouds catching the light.
  Random rnd{4242};
  for (int i = 0; i < 7; ++i) {
    const float X = rnd.Range(-2, kLevelW), Y = rnd.Range(ground + 8, kLevelH), len = rnd.Range(5, 10);
    const Rgb col = Mix(sun, horizon, 0.35f + 0.4f * Smooth(ground, kLevelH, Y));
    for (int k = 0; k < 18; ++k) {
      const float t = k / 17.0f;
      FillDisc(c, fr, X + len * t, Y + 0.25f * std::sin(t * 5 + i), 0.35f + 0.45f * std::sin(kPi * t), col, 0.16f, 0.7f);
    }
  }
  // Mesas: a hazy row behind, a darker row in front, with strata.
  for (int layer = 0; layer < 2; ++layer) {
    float X = -3;
    while (X < kLevelW + 3) {
      const float w = rnd.Range(3, 7), h = layer == 0 ? rnd.Range(3.0f, 5.5f) : rnd.Range(1.5f, 4.0f), slope = rnd.Range(0.6f, 1.4f);
      const Rgb col = layer == 0 ? Mix(rock, horizon, 0.55f) : rock;
      const float base = ground - 0.5f;
      FillPoly(c, fr, {{X, base}, {X + slope, base + h}, {X + w - slope, base + h}, {X + w, base}}, col);
      for (int k = 1; k < 4; ++k) {
        const float yy = base + h * k / 4.0f, inset = slope * (1 - float(k) / 4);
        Line(c, fr, X + inset + 0.1f, yy, X + w - inset - 0.1f, yy, 0.12f, Mix(col, horizon, 0.25f), 0.6f);
      }
      X += w + rnd.Range(layer == 0 ? -1.0f : 2.0f, layer == 0 ? 1.0f : 7.0f);
    }
  }
  // Saguaros and a few circling birds.
  const Rgb cactus = Scale(rock, 0.55f);
  for (int i = 0; i < 7; ++i) {
    const float X = rnd.Range(0, kLevelW), Y = rnd.Range(0.5f, ground - 0.8f), h = rnd.Range(1.4f, 2.6f), w = 0.16f * h;
    Line(c, fr, X, Y, X, Y + h, w * 2, cactus);
    for (int side : {-1, 1})
      if (rnd.Next() < 0.8f) {
        const float ay = Y + h * rnd.Range(0.35f, 0.6f), ax = X + side * h * 0.28f;
        Line(c, fr, X, ay, ax, ay, w * 1.5f, cactus);
        Line(c, fr, ax, ay, ax, ay + h * 0.3f, w * 1.5f, cactus);
      }
  }
  for (int i = 0; i < 4; ++i) {
    const float X = rnd.Range(4, kLevelW - 4), Y = rnd.Range(ground + 9, kLevelH - 2), w = rnd.Range(0.35f, 0.6f);
    Line(c, fr, X - w, Y + w * 0.4f, X, Y, 0.08f, Scale(sky, 0.5f), 0.8f);
    Line(c, fr, X, Y, X + w, Y + w * 0.4f, 0.08f, Scale(sky, 0.5f), 0.8f);
  }
}

void PaintBlossom(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb low = Unpack(s.c0), high = Unpack(s.c1), bark = Unpack(s.c2), bloom = Unpack(s.c3);
  PaintGradient(c, fr, low, high);
  FillDisc(c, fr, 26, 17, 4.5f, Rgb{1, 1, 1}, 0.35f, 4);  // a pale sun through the haze
  Random rnd{8128};
  // Branches reaching in from the top corners, each forking, with blossom clusters.
  struct Twig { float x, y, ang, len, w; int depth; };
  std::vector<Twig> todo{{-1, kLevelH - 2, -0.35f, 7, 0.45f, 0}, {kLevelW + 1, kLevelH - 4, kPi + 0.4f, 6, 0.4f, 0},
                         {-1, kLevelH - 9, 0.15f, 4, 0.3f, 1}};
  std::vector<std::array<float, 2>> tips;
  while (!todo.empty()) {
    Twig t = todo.back();
    todo.pop_back();
    float x = t.x, y = t.y, a = t.ang;
    for (int k = 0; k < 8; ++k) {
      a += rnd.Range(-0.25f, 0.25f);
      const float nx = x + std::cos(a) * t.len / 8, ny = y + std::sin(a) * t.len / 8;
      Line(c, fr, x, y, nx, ny, t.w * (1 - k / 12.0f), bark);
      if (t.depth < 3 && k > 2 && rnd.Next() < 0.28f)
        todo.push_back({nx, ny, a + (rnd.Next() < 0.5f ? -1 : 1) * rnd.Range(0.4f, 0.9f), t.len * 0.55f, t.w * 0.55f, t.depth + 1});
      if (k > 3) tips.push_back({nx, ny});
      x = nx, y = ny;
    }
    tips.push_back({x, y});
  }
  for (auto& t : tips)
    for (int k = 0; k < 4; ++k) {
      const float bx = t[0] + rnd.Range(-0.4f, 0.4f), by = t[1] + rnd.Range(-0.4f, 0.4f), r = rnd.Range(0.12f, 0.24f);
      FillDisc(c, fr, bx, by, r, Mix(bloom, Rgb{1, 1, 1}, rnd.Range(0, 0.5f)), 0.95f);
      FillDisc(c, fr, bx, by, r * 0.3f, Mix(bloom, bark, 0.4f), 0.8f);
    }
}

void PaintSpace(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb deep = Unpack(s.c0), neb1 = Unpack(s.c1), neb2 = Unpack(s.c2), planet = Unpack(s.c3);
  const Noise n1(11, 3, 6), n2(29, 4, 6), dust(47, 6, 5);
  const float S = float(c.Size());
  EachPixel(c, fr, [&](int x, int y, float, float, Rgb& p) {
    const float u = float(x) / S, v = float(y) / S;
    p = deep;
    p = Mix(p, neb1, Smooth(0.48f, 0.78f, n1.At(u, v)) * 0.7f);
    p = Mix(p, neb2, Smooth(0.5f, 0.8f, n2.At(u + 0.3f, v)) * 0.6f);
    p = Mix(p, Scale(deep, 0.6f), Smooth(0.55f, 0.75f, dust.At(u, v)) * 0.5f);
  });
  Random rnd{99};
  const int n = int(c.Size());
  for (int i = 0; i < 2200; ++i) {  // stars
    const float cx = rnd.Next() * n, cy = rnd.Next() * n, r = rnd.Range(0.5f, 1.6f) * S / 2048, b = rnd.Range(0.35f, 1.0f);
    const Rgb col = Mix(Rgb{0.75f, 0.85f, 1.0f}, Rgb{1.0f, 0.95f, 0.8f}, rnd.Next());
    c.Stamp(cx, cy, r + 2, [&](int px, int py, float dx, float dy) { c.Blend(px, py, col, Cover(r - std::hypot(dx, dy)) * b); });
    if (rnd.Next() < 0.03f)  // a few bright ones with glints
      c.Stamp(cx, cy, 9, [&](int px, int py, float dx, float dy) {
        const float g = std::max(std::max(0.0f, 1 - std::fabs(dy) * 1.5f) * std::max(0.0f, 1 - std::fabs(dx) / 9),
                                 std::max(0.0f, 1 - std::fabs(dx) * 1.5f) * std::max(0.0f, 1 - std::fabs(dy) / 9));
        c.Blend(px, py, col, g * 0.8f);
      });
  }
  // A ringed planet, top left, and a small moon.
  const float PX = 6.5f, PY = 19.5f, R = 3.2f;
  auto ring = [&](bool front) {
    for (int i = 0; i < 160; ++i) {
      const float a = i / 160.0f * 2 * kPi;
      const bool is_front = std::sin(a) < 0;
      if (is_front != front) continue;
      for (float rr : {1.45f, 1.6f, 1.75f})
        FillDisc(c, fr, PX + std::cos(a) * R * rr, PY + std::sin(a) * R * rr * 0.3f, 0.07f, Mix(planet, Rgb{1, 1, 1}, 0.3f), 0.55f);
    }
  };
  ring(false);
  const float cx = fr.Col(PX), cy = fr.Row(PY), rp = fr.Px(R);
  c.Stamp(cx, cy, rp + 2, [&](int x, int y, float dx, float dy) {
    const float d = std::hypot(dx, dy);
    if (d > rp + 1) return;
    const float lit = std::clamp(0.35f + 0.65f * ((-dx + dy) / rp * 0.6f + 0.4f), 0.15f, 1.0f);
    const float band = 0.5f + 0.5f * std::sin(dy / rp * 9.0f + 0.6f * std::sin(dx / rp * 3));
    const Rgb col = Scale(Mix(planet, Mix(planet, Rgb{1, 0.9f, 0.75f}, 0.5f), band), lit);
    c.Blend(x, y, col, Cover(rp - d));
  });
  ring(true);
  FillDisc(c, fr, 29.0f, 8.0f, 0.9f, Rgb{0.78f, 0.78f, 0.82f});
  FillDisc(c, fr, 29.25f, 8.15f, 0.72f, Scale(deep, 1.2f), 0.6f);
}

void PaintAbyss(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb top = Unpack(s.c0), bottom = Unpack(s.c1);
  const Noise murk(5, 4, 5);
  const float S = float(c.Size());
  EachPixel(c, fr, [&](int x, int y, float X, float Y, Rgb& p) {
    const float u = float(x) / S, v = float(y) / S;
    p = Mix(bottom, top, std::pow(Smooth(-3, kLevelH + 6, Y), 1.6f));
    p = Mix(p, Scale(p, 0.55f), Smooth(0.45f, 0.75f, murk.At(u, v)) * 0.6f);
    // the last of the daylight, slanting down from above
    const float ray = std::pow(0.5f + 0.5f * std::sin(X * 0.7f + Y * 0.25f), 16.0f);
    p = Mix(p, Mix(top, Rgb{0.6f, 0.9f, 0.95f}, 0.3f), ray * 0.18f * Smooth(10, kLevelH + 4, Y));
  });
  // A rocky floor in the dark and drifting specks.
  Random rnd{1234};
  std::vector<std::array<float, 2>> floor{{-2, -2}};
  for (float X = -2; X <= kLevelW + 2; X += 0.5f) floor.push_back({X, 1.2f + 0.8f * std::sin(X * 0.45f) + 0.4f * std::sin(X * 1.7f + 1)});
  floor.push_back({kLevelW + 2, -2});
  FillPoly(c, fr, floor, Scale(bottom, 0.6f));
  const int n = int(c.Size());
  for (int i = 0; i < 700; ++i) {
    const float cx = rnd.Next() * n, cy = rnd.Next() * n, r = rnd.Range(0.6f, 1.5f) * S / 2048;
    c.Stamp(cx, cy, r + 2, [&](int px, int py, float dx, float dy) {
      c.Blend(px, py, Rgb{0.7f, 0.85f, 0.85f}, Cover(r - std::hypot(dx, dy)) * 0.22f);
    });
  }
}

void PaintNotebook(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb paper = Unpack(s.c0), rule = Unpack(s.c1), margin = Unpack(s.c2);
  const Noise grain(3, 64, 3);
  const float S = float(c.Size()), period = 64 * S / 2048;
  EachPixel(c, fr, [&](int x, int y, float X, float, Rgb& p) {
    p = Scale(paper, 0.97f + 0.05f * grain.At(float(x) / S, float(y) / S));
    const float m = std::fmod(float(y) + 0.5f, period), d = std::min(m, period - m);
    p = Mix(p, rule, Cover(1.0f - d) * 0.8f);
    const float dm = std::min(std::fabs(X - 3.2f), std::fabs(X - 3.4f)) * fr.ppu;
    p = Mix(p, margin, Cover(1.0f - dm) * 0.85f);
  });
  // Pencil doodles.
  Random rnd{2024};
  const Rgb pencil{0.42f, 0.44f, 0.5f};
  for (int i = 0; i < 26; ++i) {
    const float X = rnd.Range(4.5f, kLevelW - 1), Y = rnd.Range(1, kLevelH - 1), r = rnd.Range(0.5f, 1.1f);
    switch (i % 4) {
      case 0: Star(c, fr, X, Y, r, 0.06f, pencil, 0.45f, rnd.Range(0, 6)); break;
      case 1: Spiral(c, fr, X, Y, r, 0.05f, pencil, 0.4f); break;
      case 2: {  // a paper plane
        Line(c, fr, X - r, Y, X + r, Y + r * 0.3f, 0.05f, pencil, 0.45f);
        Line(c, fr, X + r, Y + r * 0.3f, X - r * 0.4f, Y + r * 0.6f, 0.05f, pencil, 0.45f);
        Line(c, fr, X - r * 0.4f, Y + r * 0.6f, X - r, Y, 0.05f, pencil, 0.45f);
        Line(c, fr, X - r * 0.4f, Y + r * 0.6f, X - r * 0.1f, Y + r * 0.1f, 0.05f, pencil, 0.45f);
        break;
      }
      case 3: {  // a smiley
        Ring(c, fr, X, Y, r, 0.05f, pencil, 0.45f);
        FillDisc(c, fr, X - r * 0.35f, Y + r * 0.3f, r * 0.1f, pencil, 0.45f);
        FillDisc(c, fr, X + r * 0.35f, Y + r * 0.3f, r * 0.1f, pencil, 0.45f);
        for (int k = 0; k < 8; ++k) {
          const float a0 = kPi * (1.2f + 0.6f * k / 8), a1 = kPi * (1.2f + 0.6f * (k + 1) / 8);
          Line(c, fr, X + std::cos(a0) * r * 0.6f, Y + std::sin(a0) * r * 0.6f, X + std::cos(a1) * r * 0.6f,
               Y + std::sin(a1) * r * 0.6f, 0.05f, pencil, 0.45f);
        }
        break;
      }
    }
  }
}

void PaintChalkboard(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb board = Unpack(s.c0), chalk = Unpack(s.c1);
  const Noise smudge(8, 5, 5), grain(9, 128, 2);
  const float S = float(c.Size());
  EachPixel(c, fr, [&](int x, int y, float X, float Y, Rgb& p) {
    const float u = float(x) / S, v = float(y) / S;
    p = Mix(board, chalk, Smooth(0.45f, 0.85f, smudge.At(u, v)) * 0.09f);
    // wide eraser swipes
    const float swipe = std::pow(0.5f + 0.5f * std::sin(Y * 0.9f + 1.5f * std::sin(X * 0.2f)), 20.0f);
    p = Mix(p, chalk, swipe * 0.05f);
    p = Scale(p, 0.97f + 0.06f * grain.At(u, v));
  });
  // Chalk doodles: noughts and crosses, stars, arrows, circles.
  Random rnd{77};
  auto chalky = [&](float a) { return a * rnd.Range(0.45f, 0.6f); };
  for (int i = 0; i < 20; ++i) {
    const float X = rnd.Range(1, kLevelW - 1), Y = rnd.Range(1, kLevelH - 1), r = rnd.Range(0.6f, 1.3f);
    switch (i % 5) {
      case 0:
        for (int k = -1; k <= 1; k += 2) {
          Line(c, fr, X + k * r / 3, Y - r, X + k * r / 3, Y + r, 0.07f, chalk, chalky(1));
          Line(c, fr, X - r, Y + k * r / 3, X + r, Y + k * r / 3, 0.07f, chalk, chalky(1));
        }
        Line(c, fr, X - r * 0.9f, Y + r * 0.9f, X - r * 0.45f, Y + r * 0.45f, 0.07f, chalk, chalky(1));
        Line(c, fr, X - r * 0.45f, Y + r * 0.9f, X - r * 0.9f, Y + r * 0.45f, 0.07f, chalk, chalky(1));
        Ring(c, fr, X, Y, r * 0.22f, 0.07f, chalk, chalky(1));
        break;
      case 1: Star(c, fr, X, Y, r, 0.07f, chalk, chalky(1), rnd.Range(0, 6)); break;
      case 2:
        Line(c, fr, X - r, Y, X + r, Y + r * 0.2f, 0.07f, chalk, chalky(1));
        Line(c, fr, X + r, Y + r * 0.2f, X + r * 0.6f, Y + r * 0.5f, 0.07f, chalk, chalky(1));
        Line(c, fr, X + r, Y + r * 0.2f, X + r * 0.65f, Y - r * 0.15f, 0.07f, chalk, chalky(1));
        break;
      case 3: Ring(c, fr, X, Y, r, 0.07f, chalk, chalky(1)); break;
      case 4: Spiral(c, fr, X, Y, r, 0.06f, chalk, chalky(1)); break;
    }
  }
}

void PaintPixelSky(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb sky = Unpack(s.c0), hill = Unpack(s.c1);
  const float block = 0.4f;  // level units per "pixel"
  auto q = [&](float v) { return (std::floor(v / block) + 0.5f) * block; };
  EachPixel(c, fr, [&](int, int, float X, float Y, Rgb& p) {
    const float qy = q(Y), qx = q(X);
    const float band = std::floor(Smooth(0, kLevelH, qy) * 8) / 8;
    p = Mix(Mix(sky, Rgb{1, 1, 1}, 0.45f), sky, band);
    // round blocky hills with a darker rim
    float h = -1;
    for (auto [hx, hr] : {std::pair{4.0f, 6.0f}, {14.0f, 4.5f}, {24.0f, 7.0f}, {33.0f, 4.0f}}) {
      const float dx = qx - hx;
      if (std::fabs(dx) < hr) h = std::max(h, std::sqrt(hr * hr - dx * dx) * 0.55f);
    }
    if (qy < h) p = qy > h - block * 1.5f ? Scale(hill, 0.75f) : hill;
    if (qy < h - block * 2 && std::fmod(std::floor(qx / block) + std::floor(qy / block), 7.0f) == 0) p = Scale(hill, 0.85f);
  });
}

void PaintStorm(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb dark = Unpack(s.c0), light = Unpack(s.c1);
  const Noise cloud(21, 3, 6), detail(22, 8, 4);
  const float S = float(c.Size());
  EachPixel(c, fr, [&](int x, int y, float X, float Y, Rgb& p) {
    const float u = float(x) / S, v = float(y) / S;
    const float n = cloud.At(u, v) * 0.75f + detail.At(u, v) * 0.25f;
    p = Mix(Scale(dark, 0.8f), light, Smooth(0.35f, 0.75f, n) * (0.55f + 0.45f * Smooth(0, kLevelH, Y)));
    // faint sheets of rain in the distance
    const float sheet = std::pow(0.5f + 0.5f * std::sin((X + Y * 0.35f) * 9.0f), 30.0f);
    p = Mix(p, light, sheet * 0.07f);
  });
}

void PaintToxic(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb grime = Unpack(s.c0), glow = Unpack(s.c1);
  const Noise dirt(31, 6, 5);
  const float S = float(c.Size()), cell = 96 * S / 2048;
  EachPixel(c, fr, [&](int x, int y, float, float Y, Rgb& p) {
    const float u = float(x) / S, v = float(y) / S;
    p = Mix(Scale(grime, 0.75f), Mix(grime, Rgb{0.8f, 0.85f, 0.6f}, 0.15f), dirt.At(u, v));
    // a riveted panel grid
    const float mx = std::fmod(float(x), cell * 2), my = std::fmod(float(y), cell);
    const float edge = std::min(std::min(mx, cell * 2 - mx), std::min(my, cell - my));
    p = Mix(p, Scale(grime, 0.55f), Cover(1.5f - edge) * 0.6f);
    if (std::hypot(mx - 8, my - 8) < 3.0f || std::hypot(cell * 2 - mx - 8, my - 8) < 3.0f) p = Mix(p, Rgb{0.7f, 0.72f, 0.65f}, 0.5f);
    // hazard stripes along the top
    if (Y > kLevelH - 1.2f) {
      const bool yellow = std::fmod(float(x + y), 48.0f * S / 2048) < 24.0f * S / 2048;
      p = Mix(p, yellow ? Rgb{0.95f, 0.78f, 0.1f} : Rgb{0.1f, 0.1f, 0.1f}, 0.85f);
    }
  });
  // Glowing spills with drips.
  Random rnd{55};
  for (int i = 0; i < 22; ++i) {
    const float X = rnd.Range(0, kLevelW), Y = rnd.Range(1, kLevelH - 2), r = rnd.Range(0.4f, 1.2f);
    FillDisc(c, fr, X, Y, r * 2.2f, glow, 0.18f, r * 1.5f);
    FillDisc(c, fr, X, Y, r, glow, 0.85f);
    FillDisc(c, fr, X - r * 0.3f, Y + r * 0.3f, r * 0.35f, Mix(glow, Rgb{1, 1, 1}, 0.5f), 0.7f);
    for (int k = 0; k < 2; ++k) {
      const float dx = rnd.Range(-r * 0.7f, r * 0.7f), len = rnd.Range(0.5f, 2.0f);
      Line(c, fr, X + dx, Y, X + dx, Y - r - len, 0.18f, glow, 0.85f);
      FillDisc(c, fr, X + dx, Y - r - len, 0.14f, glow, 0.9f);
    }
  }
}

void PaintHoneycomb(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb honey = Unpack(s.c0), wax = Unpack(s.c1);
  const int n = int(c.Size());
  const int cols = 32, rows = 36;  // both divide into the texture's repeat
  const float w = float(n) / cols, h = float(n) / rows;
  EachPixel(c, fr, [&](int x, int y, float, float, Rgb& p) {
    // nearest centre on an offset grid
    const int r0 = int(std::floor(float(y) / h));
    float best = 1e9f, second = 1e9f;
    int bc = 0, br = 0;
    for (int r = r0 - 1; r <= r0 + 1; ++r) {
      const float off = (((r % rows) + rows) % rows % 2) ? w * 0.5f : 0.0f;
      const int c0 = int(std::floor((float(x) - off) / w));
      for (int cc = c0 - 1; cc <= c0 + 1; ++cc) {
        const float cx = (float(cc) + 0.5f) * w + off, cy = (float(r) + 0.5f) * h;
        const float d = std::hypot(float(x) + 0.5f - cx, (float(y) + 0.5f - cy) * 1.1f);
        if (d < best) second = best, best = d, bc = cc, br = r;
        else if (d < second) second = d;
      }
    }
    const float edge = (second - best) * 0.5f;  // distance to the cell wall
    const float kind = Hash(uint32_t(((bc % cols) + cols) % cols), uint32_t(((br % rows) + rows) % rows), 3);
    Rgb cellc = Mix(honey, Rgb{1, 0.92f, 0.6f}, std::max(0.0f, 1 - best / (w * 0.5f)) * 0.45f);
    if (kind < 0.2f) cellc = Mix(wax, Rgb{1, 0.95f, 0.75f}, 0.55f);  // capped
    else if (kind > 0.9f) cellc = Scale(honey, 0.7f);                // empty
    p = Mix(wax, cellc, Cover(edge - 3.0f));
  });
}

void PaintAurora(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb low = Unpack(s.c0), high = Unpack(s.c1), snow = Unpack(s.c2);
  EachPixel(c, fr, [&](int, int, float X, float Y, Rgb& p) {
    p = Mix(low, high, Smooth(0, kLevelH + 2, Y));
    const float band = 17 + 2.5f * std::sin(X * 0.25f) + 1.2f * std::sin(X * 0.7f + 1);
    p = Mix(p, Rgb{0.3f, 1.0f, 0.65f}, std::exp(-std::pow((Y - band) / 2.5f, 2.0f)) * 0.18f * s.strength);
  });
  const float night = 1 - std::min(1.0f, 0.299f * high.r + 0.587f * high.g + 0.114f * high.b) * 1.6f;
  Random rnd{8};
  const int n = int(c.Size());
  for (int i = 0; i < 900; ++i) {
    const float cx = rnd.Next() * n, cy = rnd.Next() * n, r = rnd.Range(0.5f, 1.3f) * float(n) / 2048, b = rnd.Range(0.3f, 0.9f) * night;
    if (fr.Y(cy) < 9 || b <= 0) continue;
    c.Stamp(cx, cy, r + 2, [&](int px, int py, float dx, float dy) { c.Blend(px, py, Rgb{1, 1, 1}, Cover(r - std::hypot(dx, dy)) * b); });
  }
  // Snowy hills, two rows, with pines.
  for (int layer = 0; layer < 2; ++layer) {
    std::vector<std::array<float, 2>> hill{{-2, -2}};
    const float base = layer == 0 ? 5.5f : 3.0f, amp = layer == 0 ? 1.8f : 1.2f, ph = layer * 2.1f;
    for (float X = -2; X <= kLevelW + 2; X += 0.4f)
      hill.push_back({X, base + amp * std::sin(X * 0.21f + ph) + amp * 0.5f * std::sin(X * 0.53f + ph * 2)});
    hill.push_back({kLevelW + 2, -2});
    FillPoly(c, fr, hill, layer == 0 ? Mix(snow, low, 0.45f) : snow);
    for (int i = 0; i < 10; ++i) {
      const float X = rnd.Range(-1, kLevelW + 1);
      const float Y = base + amp * std::sin(X * 0.21f + ph) + amp * 0.5f * std::sin(X * 0.53f + ph * 2) - 0.2f;
      const float hgt = rnd.Range(1.2f, 2.2f) * (layer == 0 ? 0.7f : 1.0f);
      const Rgb tree = layer == 0 ? Mix(Rgb{0.1f, 0.18f, 0.22f}, low, 0.4f) : Rgb{0.08f, 0.14f, 0.18f};
      for (int k = 0; k < 3; ++k) {
        const float y0 = Y + hgt * k * 0.28f, wv = hgt * 0.35f * (1 - k * 0.25f);
        FillPoly(c, fr, {{X - wv, y0}, {X + wv, y0}, {X, y0 + hgt * 0.45f}}, tree);
      }
    }
  }
}

void PaintCity(Canvas& c, const Frame& fr, const LevelScheme& s, std::vector<BackdropAnchor>& anchors) {
  const Rgb low = Unpack(s.c0), high = Unpack(s.c1), build = Unpack(s.c2), lit = Unpack(s.c3);
  EachPixel(c, fr, [&](int, int, float, float Y, Rgb& p) { p = Mix(low, high, std::pow(Smooth(2, kLevelH + 2, Y), 0.7f)); });
  Random rnd{314};
  const int n = int(c.Size());
  for (int i = 0; i < 300; ++i) {
    const float cx = rnd.Next() * n, cy = rnd.Next() * n;
    if (fr.Y(cy) < 14) continue;
    c.Stamp(cx, cy, 3, [&](int px, int py, float dx, float dy) { c.Blend(px, py, Rgb{1, 1, 1}, Cover(0.9f - std::hypot(dx, dy)) * 0.6f); });
  }
  FillDisc(c, fr, 27.5f, 20.5f, 3.6f, Rgb{1, 0.95f, 0.85f}, 0.15f, 3.0f);  // moon and its halo
  FillDisc(c, fr, 27.5f, 20.5f, 1.8f, Rgb{1, 0.97f, 0.9f});
  auto to_uv = [&](float X, float Y, BackdropAnchor a) {
    a.u = kU0 + X / kRepeat, a.v = kV0 + Y / kRepeat;
    a.u -= std::floor(a.u), a.v -= std::floor(a.v);
    anchors.push_back(a);
  };
  for (int layer = 0; layer < 2; ++layer) {
    float X = -2;
    while (X < kLevelW + 2) {
      const float w = rnd.Range(1.6f, 3.4f), h = layer == 0 ? rnd.Range(8, 15) : rnd.Range(4, 11);
      const Rgb col = layer == 0 ? Mix(build, low, 0.45f) : build;
      FillPoly(c, fr, {{X, -1}, {X + w, -1}, {X + w, h}, {X, h}}, col);
      if (layer == 1) {
        // lit windows; some will flicker (anchors)
        for (float wy = 1.0f; wy < h - 0.6f; wy += 0.75f)
          for (float wx = X + 0.35f; wx < X + w - 0.4f; wx += 0.55f) {
            const float r = rnd.Next();
            if (r < 0.38f) {
              const Rgb wc = rnd.Next() < 0.2f ? Rgb{0.31f, 0.89f, 0.94f} : lit;
              FillPoly(c, fr, {{wx, wy}, {wx + 0.28f, wy}, {wx + 0.28f, wy + 0.36f}, {wx, wy + 0.36f}}, wc, 0.9f);
              if (rnd.Next() < 0.12f && anchors.size() < 160) to_uv(wx + 0.14f, wy + 0.18f, {0, 0, 0, 0});
            } else {
              FillPoly(c, fr, {{wx, wy}, {wx + 0.28f, wy}, {wx + 0.28f, wy + 0.36f}, {wx, wy + 0.36f}}, Mix(build, low, 0.25f), 0.8f);
            }
          }
        // neon signs and rooftop beacons
        if (rnd.Next() < 0.3f) {
          const Rgb neon = rnd.Next() < 0.5f ? Rgb{1, 0.3f, 0.65f} : Rgb{0.3f, 0.9f, 1};
          const float sy = rnd.Range(2, h - 1.5f);
          FillPoly(c, fr, {{X + 0.25f, sy}, {X + w - 0.25f, sy}, {X + w - 0.25f, sy + 0.45f}, {X + 0.25f, sy + 0.45f}}, neon, 0.85f);
        }
        if (h > 7 && rnd.Next() < 0.6f) {
          Line(c, fr, X + w * 0.5f, h, X + w * 0.5f, h + 1.4f, 0.08f, build);
          to_uv(X + w * 0.5f, h + 1.45f, {0, 0, 1, 0});
        }
      }
      X += w + rnd.Range(-0.3f, 0.5f);
    }
  }
}

void PaintZen(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb sand = Unpack(s.c0), groove = Unpack(s.c1), stone = Unpack(s.c2);
  struct Stone { float x, y, rx, ry; };
  const Stone stones[] = {{6, 8, 1.6f, 1.0f}, {21, 15, 2.2f, 1.3f}, {28, 5, 1.2f, 0.8f}, {13, 21, 1.0f, 0.7f}, {31, 22, 1.5f, 0.9f}};
  const Noise grain(12, 96, 2);
  const float S = float(c.Size());
  EachPixel(c, fr, [&](int x, int y, float X, float Y, Rgb& p) {
    p = Scale(sand, 0.97f + 0.06f * grain.At(float(x) / S, float(y) / S));
    // raked lines, bending into rings around the stones
    float phase = Y * 3.2f;
    for (const Stone& st : stones) {
      const float d = std::hypot((X - st.x) / st.rx, (Y - st.y) / st.ry) * std::min(st.rx, st.ry);
      const float ring = d - std::min(st.rx, st.ry);
      if (ring < 2.2f) phase = ring * 3.2f * 1.4f;
    }
    p = Mix(p, groove, std::pow(0.5f + 0.5f * std::sin(phase * 2 * kPi / 1.6f), 3.0f) * 0.7f);
  });
  for (const Stone& st : stones) {
    std::vector<std::array<float, 2>> pts;
    for (int k = 0; k < 24; ++k) {
      const float a = k / 24.0f * 2 * kPi, wob = 1 + 0.08f * std::sin(a * 3 + st.x);
      pts.push_back({st.x + std::cos(a) * st.rx * wob, st.y + std::sin(a) * st.ry * wob});
    }
    FillPoly(c, fr, pts, stone);
    FillDisc(c, fr, st.x - st.rx * 0.3f, st.y + st.ry * 0.35f, std::min(st.rx, st.ry) * 0.35f, Mix(stone, Rgb{1, 1, 1}, 0.25f), 0.5f, 0.3f);
    FillDisc(c, fr, st.x + st.rx * 0.25f, st.y + st.ry * 0.5f, std::min(st.rx, st.ry) * 0.4f, Rgb{0.45f, 0.58f, 0.32f}, 0.75f);
  }
}

void PaintCrystal(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb cave = Unpack(s.c0), crystal = Unpack(s.c1), hi = Unpack(s.c2);
  const Noise rock(17, 5, 5);
  const float S = float(c.Size());
  EachPixel(c, fr, [&](int x, int y, float, float, Rgb& p) {
    p = Mix(Scale(cave, 0.65f), cave, rock.At(float(x) / S, float(y) / S) * 1.3f);
  });
  Random rnd{606};
  auto cluster = [&](float X, float Y, bool down, float size) {
    FillDisc(c, fr, X, Y + (down ? -1 : 1) * size * 0.6f, size * 1.6f, crystal, 0.16f, size * 1.4f);
    for (int k = 0; k < 6; ++k) {
      const float ang = (down ? -kPi / 2 : kPi / 2) + rnd.Range(-0.6f, 0.6f), len = size * rnd.Range(0.8f, 1.8f), w = len * rnd.Range(0.16f, 0.24f);
      const float ca = std::cos(ang), sa = std::sin(ang), px = -sa * w, py = ca * w;
      const float bx = X + rnd.Range(-size * 0.4f, size * 0.4f), by = Y;
      const float tx = bx + ca * len, ty = by + sa * len, sx = bx + ca * len * 0.8f, sy = by + sa * len * 0.8f;
      FillPoly(c, fr, {{bx + px, by + py}, {sx + px, sy + py}, {tx, ty}, {bx, by}}, Mix(crystal, hi, 0.45f));  // lit face
      FillPoly(c, fr, {{bx, by}, {tx, ty}, {sx - px, sy - py}, {bx - px, by - py}}, Scale(crystal, 0.75f));      // shaded face
      Line(c, fr, bx, by, tx, ty, 0.04f, hi, 0.7f);
    }
  };
  for (int i = 0; i < 9; ++i) cluster(rnd.Range(0, kLevelW), rnd.Range(-0.5f, 2.5f), false, rnd.Range(1.0f, 2.0f));
  for (int i = 0; i < 8; ++i) cluster(rnd.Range(0, kLevelW), rnd.Range(kLevelH - 2.5f, kLevelH + 0.5f), true, rnd.Range(0.8f, 1.6f));
  for (int i = 0; i < 40; ++i) FillDisc(c, fr, rnd.Range(0, kLevelW), rnd.Range(0, kLevelH), 0.06f, hi, 0.8f);
}

void PaintLavaLamp(Canvas& c, const Frame& fr, const LevelScheme& s) {
  const Rgb bottom = Unpack(s.c0), top = Unpack(s.c1);
  EachPixel(c, fr, [&](int, int, float X, float Y, Rgb& p) {
    p = Mix(bottom, top, Smooth(0, kLevelH, Y));
    // the glass: two soft vertical highlights
    p = Mix(p, Rgb{1, 1, 1}, (std::exp(-std::pow((X - 5) / 0.8f, 2.0f)) + std::exp(-std::pow((X - 29) / 0.5f, 2.0f)) * 0.6f) * 0.12f);
  });
  FillDisc(c, fr, 17, -2, 9, Rgb{1.0f, 0.55f, 0.25f}, 0.25f, 6);  // warm glow from the lamp's base
}

void PaintMosaic(Canvas& c, const Frame&, const LevelScheme& s) {
  const Rgb base = Unpack(s.c0), star = Unpack(s.c1), accent = Unpack(s.c2), grout{0.97f, 0.95f, 0.9f};
  const float cell = 128 * c.Size() / 2048.0f;
  auto star8 = [&](float px, float py, float r) {  // signed distance to an 8-point star: two squares
    const float a = std::max(std::fabs(px), std::fabs(py)) - r * 0.72f;
    const float rx = (px + py) * 0.7071f, ry = (px - py) * 0.7071f;
    const float b = std::max(std::fabs(rx), std::fabs(ry)) - r * 0.72f;
    return -std::min(a, b);
  };
  const int n = int(c.Size());
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      const float mx = std::fmod(float(x) + 0.5f, cell) - cell / 2, my = std::fmod(float(y) + 0.5f, cell) - cell / 2;
      Rgb p = base;
      const float d = star8(mx, my, cell * 0.5f);
      p = Mix(p, grout, Cover(d + 3));
      p = Mix(p, star, Cover(d));
      const float inner = star8(mx, my, cell * 0.22f);
      p = Mix(p, grout, Cover(inner + 2));
      p = Mix(p, accent, Cover(inner));
      // small crosses where four cells meet
      const float cx = std::fabs(std::fabs(mx) - cell / 2), cy = std::fabs(std::fabs(my) - cell / 2);
      const float cross = std::min(std::max(cx - cell * 0.04f, cy - cell * 0.12f), std::max(cy - cell * 0.04f, cx - cell * 0.12f));
      p = Mix(p, accent, Cover(-cross));
      float* o = c.At(x, y);
      o[0] = p.r, o[1] = p.g, o[2] = p.b;
    }
}

}  // namespace

const LevelScheme& LevelSchemeAt(uint32_t index) { return kSchemes[std::min(index, kLevelSchemeCount - 1)]; }

PaintedBackdrop PaintLevelBackground(const LevelScheme& s, const std::vector<uint8_t>& pattern, uint32_t size) {
  Canvas c(size);
  const Frame fr(size);
  PaintedBackdrop out;
  switch (s.backdrop) {
    case Backdrop::kCircuit: PaintCircuit(c, s, pattern); break;
    case Backdrop::kGradient: PaintGradient(c, fr, Unpack(s.c0), Unpack(s.c1)); break;
    case Backdrop::kStripes: PaintStripes(c, fr, s); break;
    case Backdrop::kCaustics: PaintCaustics(c, fr, s); break;
    case Backdrop::kJungle: PaintJungle(c, fr, s); break;
    case Backdrop::kDesert: PaintDesert(c, fr, s); break;
    case Backdrop::kSpace: PaintSpace(c, fr, s); break;
    case Backdrop::kBlossom: PaintBlossom(c, fr, s); break;
    case Backdrop::kAbyss: PaintAbyss(c, fr, s); break;
    case Backdrop::kNotebook: PaintNotebook(c, fr, s); break;
    case Backdrop::kChalkboard: PaintChalkboard(c, fr, s); break;
    case Backdrop::kPixelSky: PaintPixelSky(c, fr, s); break;
    case Backdrop::kStorm: PaintStorm(c, fr, s); break;
    case Backdrop::kToxic: PaintToxic(c, fr, s); break;
    case Backdrop::kHoneycomb: PaintHoneycomb(c, fr, s); break;
    case Backdrop::kAurora: PaintAurora(c, fr, s); break;
    case Backdrop::kCity: PaintCity(c, fr, s, out.anchors); break;
    case Backdrop::kZen: PaintZen(c, fr, s); break;
    case Backdrop::kCrystal: PaintCrystal(c, fr, s); break;
    case Backdrop::kLavaLamp: PaintLavaLamp(c, fr, s); break;
    case Backdrop::kMosaic: PaintMosaic(c, fr, s); break;
  }
  PaintMotif(c, s);
  out.rgba.resize(size_t(size) * size * 4);
  const std::vector<float>& px = c.Pixels();
  for (size_t i = 0; i < size_t(size) * size; ++i) {
    for (int ch = 0; ch < 3; ++ch) out.rgba[i * 4 + ch] = uint8_t(std::lround(std::clamp(px[i * 3 + ch], 0.0f, 1.0f) * 255.0f));
    out.rgba[i * 4 + 3] = 255;
  }
  return out;
}

}  // namespace nplus::mods
