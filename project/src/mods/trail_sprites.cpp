#include "mods/trail_sprites.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>

namespace nplus::mods {

namespace {

constexpr float kPi = 3.14159265f;

struct Rgba {
  float r, g, b, a;
};
constexpr Rgba white{1, 1, 1, 1};

// One cell being painted. Coordinates are -1..1 across the cell, y down.
// Shapes are inside-tests, supersampled 4x4 for antialiasing, composited
// back to front.
class Cell {
 public:
  Cell(std::vector<float>& px, uint32_t index) : px_(px) {
    const uint32_t cols = kAtlasWidth / kAtlasCell;
    ox_ = index % cols * kAtlasCell, oy_ = index / cols * kAtlasCell;
  }

  void Fill(const std::function<bool(float, float)>& inside, Rgba c) {
    Shade([&](float x, float y, Rgba& out) {
      if (!inside(x, y)) return false;
      out = c;
      return true;
    });
  }
  // shader(x, y, colour) returns false where nothing is drawn.
  void Shade(const std::function<bool(float, float, Rgba&)>& shader) {
    constexpr int kSs = 4;
    for (uint32_t py = 0; py < kAtlasCell; ++py)
      for (uint32_t px = 0; px < kAtlasCell; ++px) {
        Rgba acc{0, 0, 0, 0};
        for (int sy = 0; sy < kSs; ++sy)
          for (int sx = 0; sx < kSs; ++sx) {
            const float x = ((px + (sx + 0.5f) / kSs) / kAtlasCell) * 2 - 1;
            const float y = ((py + (sy + 0.5f) / kSs) / kAtlasCell) * 2 - 1;
            Rgba c;
            if (!shader(x, y, c)) continue;
            acc.r += c.r * c.a, acc.g += c.g * c.a, acc.b += c.b * c.a, acc.a += c.a;
          }
        if (acc.a <= 0) continue;
        const float cov = acc.a / (kSs * kSs);
        Over(px, py, {acc.r / acc.a, acc.g / acc.a, acc.b / acc.a, cov});
      }
  }
  // Removes paint (alpha) where inside.
  void Erase(const std::function<bool(float, float)>& inside) {
    constexpr int kSs = 4;
    for (uint32_t py = 0; py < kAtlasCell; ++py)
      for (uint32_t px = 0; px < kAtlasCell; ++px) {
        int n = 0;
        for (int sy = 0; sy < kSs; ++sy)
          for (int sx = 0; sx < kSs; ++sx)
            n += inside(((px + (sx + 0.5f) / kSs) / kAtlasCell) * 2 - 1, ((py + (sy + 0.5f) / kSs) / kAtlasCell) * 2 - 1);
        Pixel(px, py)[3] *= 1.0f - float(n) / (kSs * kSs);
      }
  }

 private:
  float* Pixel(uint32_t x, uint32_t y) { return &px_[((oy_ + y) * kAtlasWidth + ox_ + x) * 4]; }
  void Over(uint32_t x, uint32_t y, Rgba c) {
    float* d = Pixel(x, y);
    const float a = c.a + d[3] * (1 - c.a);
    if (a <= 0) return;
    for (int i = 0; i < 3; ++i) d[i] = ((&c.r)[i] * c.a + d[i] * d[3] * (1 - c.a)) / a;
    d[3] = a;
  }

  std::vector<float>& px_;
  uint32_t ox_, oy_;
};

// ---- shape helpers (x, y in -1..1)
bool Circle(float x, float y, float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; }
bool Ellipse(float x, float y, float cx, float cy, float rx, float ry, float angle = 0) {
  const float c = std::cos(angle), s = std::sin(angle);
  const float dx = x - cx, dy = y - cy;
  const float u = dx * c + dy * s, v = -dx * s + dy * c;
  return (u * u) / (rx * rx) + (v * v) / (ry * ry) <= 1;
}
bool Box(float x, float y, float x0, float y0, float x1, float y1) { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
bool Capsule(float x, float y, float ax, float ay, float bx, float by, float r) {
  const float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
  const float t = std::clamp((px * dx + py * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
  const float qx = px - dx * t, qy = py - dy * t;
  return qx * qx + qy * qy <= r * r;
}
bool Polygon(float x, float y, const std::vector<std::pair<float, float>>& p) {
  bool in = false;
  for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
    if (((p[i].second > y) != (p[j].second > y)) &&
        x < (p[j].first - p[i].first) * (y - p[i].second) / (p[j].second - p[i].second) + p[i].first)
      in = !in;
  }
  return in;
}
std::vector<std::pair<float, float>> StarPoints(int points, float outer, float inner, float rotation) {
  std::vector<std::pair<float, float>> p;
  for (int i = 0; i < points * 2; ++i) {
    const float a = rotation + kPi * i / points;
    const float r = i % 2 ? inner : outer;
    p.emplace_back(std::cos(a) * r, std::sin(a) * r);
  }
  return p;
}
// A blocky "$": three bars and two half-height sides, plus a vertical stroke.
bool DollarSign(float x, float y, float cx, float cy, float h) {
  const float w = h * 0.55f, t = h * 0.16f;
  x -= cx, y -= cy;
  return Box(x, y, -w, -h, w, -h + t) || Box(x, y, -w, -t / 2, w, t / 2) || Box(x, y, -w, h - t, w, h) ||
         Box(x, y, -w, -h, -w + t, 0) || Box(x, y, w - t, 0, w, h) || Box(x, y, -t * 0.55f, -h - t * 1.3f, t * 0.55f, h + t * 1.3f);
}
// 5x7 pixel digits.
bool Digit(float x, float y, const char* rows[7]) {
  const int cx = int(std::floor((x + 0.75f) / 1.5f * 5)), cy = int(std::floor((y + 1.0f) / 2.0f * 7));
  if (cx < 0 || cx >= 5 || cy < 0 || cy >= 7) return false;
  return rows[cy][cx] == '#';
}

Rgba Mix(Rgba a, Rgba b, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

// 5x7 pixel letters for the comic bursts.
bool Letter(float x, float y, char ch) {
  static const char* kP[7] = {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."};
  static const char* kO[7] = {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."};
  static const char* kW[7] = {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"};
  static const char* kB[7] = {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."};
  static const char* kA[7] = {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"};
  static const char* kM[7] = {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"};
  const char** rows = ch == 'P' ? kP : ch == 'O' ? kO : ch == 'W' ? kW : ch == 'B' ? kB : ch == 'A' ? kA : kM;
  const int cx = int(std::floor(x)), cy = int(std::floor(y));
  if (cx < 0 || cx >= 5 || cy < 0 || cy >= 7) return false;
  return rows[cy][cx] == '#';
}
// Text centred at (cx, cy), `h` tall.
bool Text(float x, float y, const char* text, float cx, float cy, float h) {
  const int n = int(std::strlen(text));
  const float px = h / 7.0f, w = (n * 6 - 1) * px;
  const float lx = (x - (cx - w / 2)) / px, ly = (y - (cy - h / 2)) / px;
  if (lx < 0 || ly < 0) return false;
  const int i = int(lx) / 6;
  if (i >= n) return false;
  return Letter(lx - i * 6, ly, text[i]);
}
bool Hexagon(float x, float y, float r) {
  const float ax = std::fabs(x), ay = std::fabs(y);
  return ay <= r * 0.866f && ax * 0.866f + ay * 0.5f <= r * 0.866f;
}

}  // namespace

std::vector<uint8_t> PaintTrailAtlas() {
  std::vector<float> px(size_t(kAtlasWidth) * kAtlasHeight * 4, 0.0f);
  auto cell = [&](Sprite s) { return Cell(px, uint32_t(s)); };


  // Soft dot: smooth falloff to the edge.
  cell(Sprite::kDot).Shade([](float x, float y, Rgba& c) {
    const float r = std::sqrt(x * x + y * y);
    if (r >= 1) return false;
    const float a = 1 - r;
    c = {1, 1, 1, a * a * (3 - 2 * a)};
    return true;
  });
  // Glow: gaussian.
  cell(Sprite::kGlow).Shade([](float x, float y, Rgba& c) {
    const float r2 = x * x + y * y;
    if (r2 >= 1) return false;
    c = {1, 1, 1, std::exp(-r2 * 5.0f) * (1 - r2)};
    return true;
  });
  // Star with a lighter centre.
  {
    auto pts = StarPoints(5, 0.95f, 0.42f, -kPi / 2);
    cell(Sprite::kStar).Shade([&](float x, float y, Rgba& c) {
      if (!Polygon(x, y + 0.05f, pts)) return false;
      c = Mix(white, {0.78f, 0.78f, 0.78f, 1}, std::sqrt(x * x + y * y));
      return true;
    });
  }
  // Heart: (x^2 + y^2 - 1)^3 - x^2 y^3 <= 0, y up; highlight top-left.
  cell(Sprite::kHeart).Shade([](float x, float y, Rgba& c) {
    const float hx = x * 1.25f, hy = -(y * 1.25f) + 0.2f;
    const float k = hx * hx + hy * hy - 1;
    if (k * k * k - hx * hx * hy * hy * hy > 0) return false;
    const bool shine = Ellipse(x, y, -0.38f, -0.38f, 0.16f, 0.1f, -0.6f);
    c = shine ? Rgba{1, 1, 1, 1} : Mix(white, {0.72f, 0.72f, 0.72f, 1}, (y + 0.6f) / 1.6f);
    return true;
  });
  // Banknote: green paper, dark border, pale oval with a "$", corner marks.
  {
    Cell c = cell(Sprite::kBill);
    const Rgba paper{0.47f, 0.70f, 0.38f, 1}, ink{0.16f, 0.36f, 0.16f, 1}, pale{0.74f, 0.88f, 0.64f, 1};
    c.Fill([](float x, float y) { return Box(x, y, -0.96f, -0.5f, 0.96f, 0.5f); }, ink);
    c.Fill([](float x, float y) { return Box(x, y, -0.9f, -0.44f, 0.9f, 0.44f); }, paper);
    c.Fill([](float x, float y) { return Box(x, y, -0.8f, -0.34f, 0.8f, 0.34f) && !Box(x, y, -0.76f, -0.3f, 0.76f, 0.3f); },
           {0.33f, 0.55f, 0.28f, 1});
    c.Fill([](float x, float y) { return Ellipse(x, y, 0, 0, 0.3f, 0.3f); }, pale);
    c.Fill([](float x, float y) { return DollarSign(x, y, 0, 0, 0.17f); }, ink);
    for (float sx : {-1.0f, 1.0f})
      for (float sy : {-1.0f, 1.0f})
        c.Fill([=](float x, float y) { return Circle(x, y, sx * 0.62f, sy * 0.2f, 0.07f); }, ink);
  }
  // Coin: rim, face, "$", shine.
  {
    Cell c = cell(Sprite::kCoin);
    c.Fill([](float x, float y) { return Circle(x, y, 0, 0, 0.92f); }, {0.78f, 0.52f, 0.08f, 1});
    c.Shade([](float x, float y, Rgba& out) {
      if (!Circle(x, y, 0, 0, 0.74f)) return false;
      out = Mix({1.0f, 0.88f, 0.35f, 1}, {0.93f, 0.68f, 0.12f, 1}, (x + y + 1.0f) / 2.0f);
      return true;
    });
    c.Fill([](float x, float y) { return DollarSign(x, y, 0, 0, 0.36f); }, {0.72f, 0.46f, 0.05f, 1});
    c.Fill([](float x, float y) { return Ellipse(x, y, -0.42f, -0.42f, 0.18f, 0.08f, -0.8f); }, {1, 1, 0.9f, 0.85f});
  }
  // Shuriken: four blades, steel shading, hole in the middle.
  {
    auto pts = StarPoints(4, 0.97f, 0.28f, kPi / 4);
    Cell c = cell(Sprite::kShuriken);
    c.Fill([&](float x, float y) { return Polygon(x, y, pts); }, {0.22f, 0.23f, 0.26f, 1});
    auto inner = StarPoints(4, 0.82f, 0.22f, kPi / 4);
    c.Shade([&](float x, float y, Rgba& out) {
      if (!Polygon(x, y, inner)) return false;
      out = Mix({0.86f, 0.88f, 0.92f, 1}, {0.45f, 0.47f, 0.52f, 1}, (x - y + 1.2f) / 2.4f);
      return true;
    });
    c.Fill([](float x, float y) { return Circle(x, y, 0, 0, 0.2f); }, {0.22f, 0.23f, 0.26f, 1});
    c.Erase([](float x, float y) { return Circle(x, y, 0, 0, 0.11f); });
  }
  // Snowflake: icy blue with a darker outline so it reads on light levels.
  {
    auto flake = [](float x, float y, float grow) {
      for (int i = 0; i < 6; ++i) {
        const float a = kPi / 3 * i, ca = std::cos(a), sa = std::sin(a);
        if (Capsule(x, y, 0, 0, ca * 0.86f, sa * 0.86f, 0.07f + grow)) return true;
        for (float side : {-1.0f, 1.0f}) {
          const float b = a + side * kPi / 4;
          const float bx = ca * 0.5f, by = sa * 0.5f;
          if (Capsule(x, y, bx, by, bx + std::cos(b) * 0.3f, by + std::sin(b) * 0.3f, 0.05f + grow)) return true;
        }
      }
      return Circle(x, y, 0, 0, 0.16f + grow);
    };
    Cell c = cell(Sprite::kSnow);
    c.Fill([&](float x, float y) { return flake(x, y, 0.05f); }, {0.38f, 0.55f, 0.82f, 1});
    c.Fill([&](float x, float y) { return flake(x, y, 0.0f); }, {0.9f, 0.96f, 1.0f, 1});
  }
  // Petal: rounded with a notch at the tip, darker base.
  cell(Sprite::kPetal).Shade([](float x, float y, Rgba& c) {
    if (!Ellipse(x, y, 0, 0.05f, 0.5f, 0.88f) || Circle(x, y, 0, -0.98f, 0.22f)) return false;
    c = Mix(white, {0.8f, 0.8f, 0.8f, 1}, (y + 0.8f) / 1.8f);
    return true;
  });
  // Leaf: pointed oval (two circles intersected), stem, vein.
  {
    Cell c = cell(Sprite::kLeaf);
    auto blade = [](float x, float y) { return Circle(x, y, -0.55f, 0.0f, 0.95f) && Circle(x, y, 0.55f, 0.0f, 0.95f); };
    c.Shade([&](float x, float y, Rgba& out) {
      if (!blade(x, y * 0.95f + 0.05f)) return false;
      out = Mix(white, {0.75f, 0.75f, 0.75f, 1}, (x + 0.4f) / 0.8f);
      return true;
    });
    c.Fill([](float x, float y) { return Capsule(x, y, 0, -0.72f, 0, 0.95f, 0.04f); }, {0.55f, 0.55f, 0.55f, 1});
  }
  // Eighth note.
  {
    Cell c = cell(Sprite::kNote);
    c.Fill([](float x, float y) {
      return Ellipse(x, y, -0.22f, 0.58f, 0.3f, 0.21f, -0.35f) || Capsule(x, y, 0.05f, 0.55f, 0.05f, -0.82f, 0.065f) ||
             Capsule(x, y, 0.05f, -0.82f, 0.42f, -0.42f, 0.075f) || Capsule(x, y, 0.42f, -0.42f, 0.36f, -0.12f, 0.06f);
    }, white);
  }
  // Digits.
  {
    static const char* zero[7] = {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."};
    static const char* one[7] = {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."};
    cell(Sprite::kZero).Fill([](float x, float y) { return Digit(x, y, zero); }, white);
    cell(Sprite::kOne).Fill([](float x, float y) { return Digit(x, y, one); }, white);
  }
  // Pixel block with a bevel.
  cell(Sprite::kPixel).Shade([](float x, float y, Rgba& c) {
    if (std::fabs(x) > 0.92f || std::fabs(y) > 0.92f) return false;
    const float e = 0.22f;
    if (x < -0.92f + e || y < -0.92f + e) c = {1, 1, 1, 1};
    else if (x > 0.92f - e || y > 0.92f - e) c = {0.62f, 0.62f, 0.62f, 1};
    else c = {0.85f, 0.85f, 0.85f, 1};
    return true;
  });
  // Bubble: faint fill, ring, highlight.
  {
    Cell c = cell(Sprite::kBubble);
    c.Fill([](float x, float y) { return Circle(x, y, 0, 0, 0.9f); }, {0.85f, 0.95f, 1.0f, 0.18f});
    c.Fill([](float x, float y) { return Circle(x, y, 0, 0, 0.9f) && !Circle(x, y, 0, 0, 0.8f); },
           {0.45f, 0.65f, 0.85f, 0.85f});
    c.Fill([](float x, float y) { return Ellipse(x, y, -0.38f, -0.4f, 0.22f, 0.12f, -0.75f); }, {1, 1, 1, 0.95f});
  }
  // Glint: two crossed thin glows.
  cell(Sprite::kTwinkle).Shade([](float x, float y, Rgba& c) {
    const float a = std::max(std::exp(-std::fabs(y) * 14) * (1 - std::fabs(x)), std::exp(-std::fabs(x) * 14) * (1 - std::fabs(y)));
    const float core = std::exp(-(x * x + y * y) * 18);
    const float v = std::clamp(a + core, 0.0f, 1.0f);
    if (v < 0.01f) return false;
    c = {1, 1, 1, v};
    return true;
  });


  // ---- themed trails
  // Horseshoe: steel U with nail holes, opening upward.
  {
    Cell c = cell(Sprite::kHorseshoe);
    auto shoe = [](float x, float y, float grow) {
      const float r = std::sqrt(x * x + y * y), a = std::atan2(y, x);
      return r >= 0.42f - grow && r <= 0.84f + grow && std::fabs(a + kPi / 2) > 0.55f - grow;
    };
    c.Fill([&](float x, float y) { return shoe(x, y + 0.05f, 0.07f); }, {0.25f, 0.26f, 0.3f, 1});
    c.Shade([&](float x, float y, Rgba& o) {
      if (!shoe(x, y + 0.05f, 0.0f)) return false;
      o = Mix({0.92f, 0.93f, 0.96f, 1}, {0.55f, 0.57f, 0.62f, 1}, (y + 1) / 2);
      return true;
    });
    for (float a : {0.35f, 1.0f, 2.14f, 2.8f, -0.25f, 3.4f})
      c.Fill([=](float x, float y) { return Circle(x, y + 0.05f, std::cos(a) * 0.63f, std::sin(a) * 0.63f, 0.06f); },
             {0.25f, 0.26f, 0.3f, 1});
  }
  // Doubloon: gold with an embossed cross.
  {
    Cell c = cell(Sprite::kDoubloon);
    c.Fill([](float x, float y) { return Circle(x, y, 0, 0, 0.92f); }, {0.72f, 0.48f, 0.06f, 1});
    c.Shade([](float x, float y, Rgba& out) {
      if (!Circle(x, y, 0, 0, 0.76f)) return false;
      out = Mix({1.0f, 0.88f, 0.36f, 1}, {0.9f, 0.64f, 0.1f, 1}, (x + y + 1.0f) / 2.0f);
      return true;
    });
    c.Fill([](float x, float y) { return Box(x, y, -0.12f, -0.55f, 0.12f, 0.55f) || Box(x, y, -0.55f, -0.12f, 0.55f, 0.12f); },
           {0.78f, 0.52f, 0.06f, 1});
    for (float a = 0.4f; a < 6.3f; a += kPi / 2)
      c.Fill([=](float x, float y) { return Circle(x, y, std::cos(a) * 0.5f, std::sin(a) * 0.5f, 0.07f); }, {0.78f, 0.52f, 0.06f, 1});
    c.Fill([](float x, float y) { return Ellipse(x, y, -0.42f, -0.42f, 0.18f, 0.08f, -0.8f); }, {1, 1, 0.9f, 0.85f});
  }
  // Streak: a glow stretched along x.
  cell(Sprite::kStreak).Shade([](float x, float y, Rgba& c) {
    const float v = std::exp(-y * y * 60) * std::clamp(1 - std::fabs(x), 0.0f, 1.0f) * (x > 0 ? 1.0f : 0.6f + 0.4f * (1 + x));
    if (v < 0.01f) return false;
    c = {1, 1, 1, std::min(1.0f, v * 1.3f)};
    return true;
  });
  // Runes: angular glyphs in a faint ring.
  {
    auto ring = [](float x, float y) { const float r = std::sqrt(x * x + y * y); return r > 0.82f && r < 0.92f; };
    auto glyph = [&](Sprite s, const std::vector<std::array<float, 4>>& strokes) {
      Cell c = cell(s);
      c.Fill(ring, {1, 1, 1, 0.45f});
      c.Fill([&](float x, float y) {
        for (auto& k : strokes)
          if (Capsule(x, y, k[0], k[1], k[2], k[3], 0.09f)) return true;
        return false;
      }, white);
    };
    glyph(Sprite::kRune1, {{0, -0.6f, 0, 0.6f}, {0, -0.25f, 0.4f, -0.55f}, {0, 0.05f, 0.4f, -0.25f}});
    glyph(Sprite::kRune2, {{0, -0.6f, 0.4f, 0}, {0.4f, 0, 0, 0.6f}, {0, 0.6f, -0.4f, 0}, {-0.4f, 0, 0, -0.6f}, {0, -0.7f, 0, 0.7f}});
    glyph(Sprite::kRune3, {{0, -0.6f, 0, 0.6f}, {-0.4f, -0.2f, 0, -0.6f}, {0.4f, -0.2f, 0, -0.6f}, {-0.35f, 0.25f, 0.35f, 0.25f}});
  }
  // Ice shard: a long crystal, lit on one facet.
  {
    Cell c = cell(Sprite::kShard);
    const std::vector<std::pair<float, float>> outer{{0, -0.95f}, {0.36f, -0.15f}, {0.12f, 0.95f}, {-0.3f, 0.1f}};
    c.Fill([&](float x, float y) { return Polygon(x * 0.9f, y * 0.95f, outer); }, {0.3f, 0.55f, 0.8f, 1});
    const std::vector<std::pair<float, float>> fill{{0, -0.82f}, {0.28f, -0.14f}, {0.1f, 0.82f}, {-0.22f, 0.1f}};
    c.Shade([&](float x, float y, Rgba& o) {
      if (!Polygon(x, y, fill)) return false;
      o = x < 0.06f - y * 0.08f ? Rgba{0.93f, 0.98f, 1.0f, 0.95f} : Rgba{0.62f, 0.85f, 0.98f, 0.9f};
      return true;
    });
  }
  // Gear: eight teeth, a hole, steel shading.
  {
    auto gear = [](float x, float y, float grow) {
      const float r = std::sqrt(x * x + y * y), a = std::atan2(y, x);
      const float tooth = std::fmod(a + kPi * 2 + kPi / 8, kPi / 4) < kPi / 8 ? 0.92f : 0.68f;
      return r <= tooth + grow && r >= 0.24f - grow;
    };
    Cell c = cell(Sprite::kGear);
    c.Fill([&](float x, float y) { return gear(x, y, 0.05f); }, {0.2f, 0.22f, 0.25f, 1});
    c.Shade([&](float x, float y, Rgba& o) {
      if (!gear(x, y, 0.0f)) return false;
      o = Mix({0.86f, 0.88f, 0.92f, 1}, {0.5f, 0.53f, 0.58f, 1}, (x + y + 1.4f) / 2.8f);
      if (Circle(x, y, 0, 0, 0.5f) && !Circle(x, y, 0, 0, 0.42f)) o = {0.45f, 0.47f, 0.52f, 1};
      return true;
    });
  }
  // Nut: a brass hexagon with a hole.
  {
    Cell c = cell(Sprite::kNut);
    c.Fill([](float x, float y) { return Hexagon(x, y, 0.85f); }, {0.45f, 0.32f, 0.08f, 1});
    c.Shade([](float x, float y, Rgba& o) {
      if (!Hexagon(x, y, 0.75f)) return false;
      o = Mix({1.0f, 0.85f, 0.42f, 1}, {0.75f, 0.55f, 0.15f, 1}, (x + y + 1.2f) / 2.4f);
      return true;
    });
    c.Erase([](float x, float y) { return Circle(x, y, 0, 0, 0.32f); });
  }
  // Pizza slice: cheese, crust, pepperoni.
  {
    Cell c = cell(Sprite::kPizza);
    const std::vector<std::pair<float, float>> slice{{-0.72f, -0.6f}, {0.72f, -0.6f}, {0.0f, 0.95f}};
    c.Fill([&](float x, float y) { return Polygon(x, y, slice); }, {1.0f, 0.82f, 0.3f, 1});
    c.Fill([](float x, float y) { return Capsule(x, y, -0.74f, -0.68f, 0.74f, -0.68f, 0.17f); }, {0.8f, 0.48f, 0.18f, 1});
    for (const auto& pep : std::vector<std::pair<float, float>>{{-0.25f, -0.25f}, {0.22f, -0.2f}, {0.0f, 0.3f}})
      c.Fill([pep](float x, float y) { return Circle(x, y, pep.first, pep.second, 0.16f); }, {0.78f, 0.15f, 0.12f, 1});
  }
  // Tomato.
  {
    Cell c = cell(Sprite::kTomato);
    c.Shade([](float x, float y, Rgba& o) {
      if (!Ellipse(x, y, 0, 0.08f, 0.85f, 0.75f)) return false;
      o = Mix({1.0f, 0.3f, 0.22f, 1}, {0.7f, 0.08f, 0.06f, 1}, (x + y + 1) / 2);
      return true;
    });
    auto leaf = StarPoints(5, 0.42f, 0.14f, -kPi / 2);
    c.Fill([&](float x, float y) { return Polygon(x, y + 0.6f, leaf); }, {0.22f, 0.62f, 0.2f, 1});
    c.Fill([](float x, float y) { return Ellipse(x, y, -0.4f, -0.15f, 0.16f, 0.09f, -0.7f); }, {1, 0.85f, 0.8f, 0.9f});
  }
  // Carrot.
  {
    Cell c = cell(Sprite::kCarrot);
    const std::vector<std::pair<float, float>> root{{-0.55f, -0.35f}, {-0.2f, -0.68f}, {0.85f, 0.75f}};
    c.Fill([&](float x, float y) { return Polygon(x, y, root); }, {0.98f, 0.52f, 0.1f, 1});
    for (float t : {0.25f, 0.45f, 0.65f})
      c.Fill([=](float x, float y) { return Capsule(x, y, -0.5f + t * 1.1f, -0.4f + t * 0.9f, -0.34f + t * 1.1f, -0.58f + t * 0.9f, 0.035f); },
             {0.8f, 0.35f, 0.05f, 1});
    c.Fill([](float x, float y) {
      return Capsule(x, y, -0.45f, -0.6f, -0.75f, -0.95f, 0.07f) || Capsule(x, y, -0.45f, -0.6f, -0.55f, -0.98f, 0.07f) ||
             Capsule(x, y, -0.45f, -0.6f, -0.92f, -0.7f, 0.07f);
    }, {0.3f, 0.68f, 0.22f, 1});
  }
  // Fish (facing +x).
  {
    Cell c = cell(Sprite::kFish);
    const std::vector<std::pair<float, float>> tail{{-0.45f, 0}, {-0.92f, -0.45f}, {-0.92f, 0.45f}};
    c.Fill([&](float x, float y) { return Polygon(x, y, tail); }, {0.95f, 0.45f, 0.1f, 1});
    c.Shade([](float x, float y, Rgba& o) {
      if (!Ellipse(x, y, 0.12f, 0, 0.66f, 0.42f)) return false;
      o = Mix({1.0f, 0.75f, 0.2f, 1}, {0.95f, 0.42f, 0.08f, 1}, (y + 0.4f) / 0.8f);
      return true;
    });
    c.Fill([](float x, float y) { return Capsule(x, y, -0.05f, -0.38f, -0.05f, 0.38f, 0.06f) && Ellipse(x, y, 0.12f, 0, 0.66f, 0.42f); },
           {1, 1, 1, 0.9f});
    c.Fill([](float x, float y) { return Circle(x, y, 0.45f, -0.1f, 0.09f); }, {0.1f, 0.1f, 0.12f, 1});
  }
  // Comic bursts.
  auto burst = [&](Sprite s, const char* word, Rgba fill, Rgba ink) {
    Cell c = cell(s);
    auto outer = StarPoints(12, 0.98f, 0.72f, 0.1f), inner = StarPoints(12, 0.86f, 0.62f, 0.1f);
    c.Fill([&](float x, float y) { return Polygon(x, y, outer); }, ink);
    c.Fill([&](float x, float y) { return Polygon(x, y, inner); }, fill);
    c.Fill([&](float x, float y) { return Text(x + 0.04f, y + 0.04f, word, 0, 0, 0.5f); }, {0, 0, 0, 0.6f});
    c.Fill([&](float x, float y) { return Text(x, y, word, 0, 0, 0.5f); }, ink);
  };
  burst(Sprite::kPow, "POW", {1.0f, 0.88f, 0.15f, 1}, {0.86f, 0.12f, 0.12f, 1});
  burst(Sprite::kBam, "BAM", {0.35f, 0.85f, 1.0f, 1}, {0.12f, 0.15f, 0.6f, 1});
  // Bat, wings up and down.
  auto bat = [&](Sprite s, bool up) {
    Cell c = cell(s);
    const float w = up ? -0.55f : 0.35f;
    const std::vector<std::pair<float, float>> wings{
        {-0.98f, w}, {-0.7f, w + 0.2f}, {-0.5f, w + (up ? 0.45f : 0.05f)}, {-0.3f, 0.2f}, {-0.15f, 0.05f}, {0.15f, 0.05f},
        {0.3f, 0.2f}, {0.5f, w + (up ? 0.45f : 0.05f)}, {0.7f, w + 0.2f}, {0.98f, w}, {0.45f, up ? -0.2f : -0.05f},
        {0.0f, -0.2f}, {-0.45f, up ? -0.2f : -0.05f}};
    const Rgba ink{0.13f, 0.1f, 0.16f, 1};
    c.Fill([&](float x, float y) {
      return Polygon(x, y, wings) || Ellipse(x, y, 0, 0.05f, 0.2f, 0.3f) || Circle(x, y, 0, -0.25f, 0.16f) ||
             Polygon(x, y, {{-0.14f, -0.3f}, {-0.1f, -0.52f}, {-0.02f, -0.32f}}) || Polygon(x, y, {{0.14f, -0.3f}, {0.1f, -0.52f}, {0.02f, -0.32f}});
    }, ink);
    c.Fill([](float x, float y) { return Circle(x, y, -0.06f, -0.27f, 0.035f) || Circle(x, y, 0.06f, -0.27f, 0.035f); },
           {0.95f, 0.25f, 0.25f, 1});
  };
  bat(Sprite::kBat1, true);
  bat(Sprite::kBat2, false);
  // Straw: a thin stalk.
  cell(Sprite::kStraw).Fill([](float x, float y) { return Capsule(x, y, -0.85f, 0.5f, 0.85f, -0.5f, 0.07f); }, white);
  // Crow in flight.
  {
    Cell c = cell(Sprite::kCrow);
    const Rgba ink{0.08f, 0.08f, 0.1f, 1};
    c.Fill([](float x, float y) {
      return Ellipse(x, y, 0, 0.12f, 0.42f, 0.16f) || Circle(x, y, 0.42f, 0.02f, 0.14f) ||
             Polygon(x, y, {{-0.1f, 0.05f}, {-0.55f, -0.7f}, {-0.2f, -0.45f}, {0.15f, 0.05f}}) ||
             Polygon(x, y, {{0.05f, 0.05f}, {0.35f, -0.6f}, {0.55f, -0.55f}, {0.25f, 0.1f}}) ||
             Polygon(x, y, {{-0.38f, 0.12f}, {-0.85f, 0.3f}, {-0.8f, 0.05f}});
    }, ink);
    c.Fill([](float x, float y) { return Polygon(x, y, {{0.54f, -0.02f}, {0.78f, 0.06f}, {0.54f, 0.1f}}); }, {0.95f, 0.75f, 0.2f, 1});
  }
  // Flying saucer.
  {
    Cell c = cell(Sprite::kSaucer);
    c.Shade([](float x, float y, Rgba& o) {
      if (!Ellipse(x, y, 0, -0.2f, 0.42f, 0.42f) || y > -0.05f) return false;
      o = Mix({0.7f, 1.0f, 0.75f, 0.9f}, {0.25f, 0.75f, 0.45f, 0.9f}, (x + 0.4f) / 0.8f);
      return true;
    });
    c.Shade([](float x, float y, Rgba& o) {
      if (!Ellipse(x, y, 0, 0.05f, 0.95f, 0.26f)) return false;
      o = Mix({0.92f, 0.94f, 0.97f, 1}, {0.5f, 0.53f, 0.6f, 1}, (y + 0.15f) / 0.45f);
      return true;
    });
    for (float lx : {-0.6f, -0.2f, 0.2f, 0.6f})
      c.Fill([=](float x, float y) { return Circle(x, y, lx, 0.1f, 0.07f); }, {1.0f, 0.85f, 0.2f, 1});
  }
  // Lightning bolt.
  cell(Sprite::kBolt).Fill([](float x, float y) {
    return Polygon(x, y, {{0.2f, -0.95f}, {-0.45f, 0.1f}, {-0.02f, 0.1f}, {-0.25f, 0.95f}, {0.5f, -0.18f}, {0.08f, -0.18f}, {0.35f, -0.95f}});
  }, white);
  // Wood chip: light wood with grain.
  {
    Cell c = cell(Sprite::kChip);
    const std::vector<std::pair<float, float>> chip{{-0.8f, -0.3f}, {0.2f, -0.6f}, {0.85f, -0.1f}, {0.6f, 0.45f}, {-0.5f, 0.4f}};
    c.Fill([&](float x, float y) { return Polygon(x, y, chip); }, {0.55f, 0.35f, 0.18f, 1});
    const std::vector<std::pair<float, float>> face{{-0.68f, -0.24f}, {0.2f, -0.5f}, {0.74f, -0.08f}, {0.54f, 0.36f}, {-0.44f, 0.31f}};
    c.Fill([&](float x, float y) { return Polygon(x, y, face); }, {0.92f, 0.74f, 0.48f, 1});
    for (float k : {-0.2f, 0.0f, 0.18f})
      c.Fill([&, k](float x, float y) { return Polygon(x, y, face) && std::fabs(y - k - 0.12f * std::sin(x * 4)) < 0.035f; },
             {0.72f, 0.5f, 0.28f, 1});
  }


  // ---- animated level backgrounds
  // Tumbleweed: a tangle of thin dry stems.
  {
    Cell c = cell(Sprite::kTumbleweed);
    uint32_t seed = 12345;
    auto rnd = [&] { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return float(seed % 10000) / 10000.0f; };
    std::vector<std::array<float, 5>> arcs;  // centre x, y, radius, start, length
    for (int i = 0; i < 26; ++i) arcs.push_back({(rnd() - 0.5f) * 0.6f, (rnd() - 0.5f) * 0.6f, 0.3f + rnd() * 0.45f, rnd() * 6.28f, 1.2f + rnd() * 2.0f});
    for (int pass = 0; pass < 2; ++pass)
      c.Fill([&](float x, float y) {
        if (x * x + y * y > 0.9f) return false;
        for (const auto& a : arcs) {
          const float dx = x - a[0], dy = y - a[1], r = std::sqrt(dx * dx + dy * dy);
          float ang = std::atan2(dy, dx) - a[3];
          while (ang < 0) ang += 6.2832f;
          if (ang < a[4] && std::fabs(r - a[2]) < (pass ? 0.025f : 0.045f)) return true;
        }
        return false;
      }, pass ? Rgba{0.86f, 0.72f, 0.48f, 1} : Rgba{0.5f, 0.36f, 0.2f, 1});
  }
  // Soft cloud: overlapping puffs, a little grey underneath.
  {
    Cell c = cell(Sprite::kCloud);
    const float puffs[][3] = {{-0.5f, 0.15f, 0.36f}, {-0.1f, -0.1f, 0.5f}, {0.35f, 0.05f, 0.42f}, {0.65f, 0.25f, 0.28f}, {-0.78f, 0.3f, 0.2f}};
    c.Shade([&](float x, float y, Rgba& o) {
      float d = 1e9f;
      for (auto& p : puffs) d = std::min(d, std::sqrt((x - p[0]) * (x - p[0]) + (y - p[1]) * (y - p[1])) - p[2]);
      if (y > 0.42f) d = std::max(d, y - 0.42f);
      if (d > 0.08f) return false;
      const float a = std::clamp((0.08f - d) / 0.16f, 0.0f, 1.0f);
      const float shade = std::clamp((y + 0.2f) / 0.7f, 0.0f, 1.0f);
      o = {1.0f - 0.16f * shade, 1.0f - 0.14f * shade, 1.0f - 0.08f * shade, a};
      return true;
    });
  }
  // Pixel cloud: blocky, with a shaded underside.
  {
    Cell c = cell(Sprite::kPixelCloud);
    static const char* rows[] = {"..........", "...####...", "..######..", ".########.", "##########", "##########", ".########.", "..........",
                                 ".........."};
    c.Shade([&](float x, float y, Rgba& o) {
      const int cx = int((x + 1) * 5), cy = int((y + 1) * 4.5f);
      if (cx < 0 || cx > 9 || cy < 0 || cy > 8 || rows[cy][cx] != '#') return false;
      o = cy >= 5 ? Rgba{0.82f, 0.88f, 0.96f, 1} : Rgba{1, 1, 1, 1};
      return true;
    });
  }
  // Squid: torpedo mantle with fins at the back (left), arms trailing (left).
  {
    Cell c = cell(Sprite::kSquid);
    const Rgba body{0.78f, 0.32f, 0.36f, 0.85f}, dark{0.55f, 0.18f, 0.24f, 0.85f};
    c.Fill([](float x, float y) {
      return Ellipse(x, y, 0.25f, 0, 0.55f, 0.2f) || Polygon(x, y, {{0.65f, 0}, {0.95f, -0.32f}, {0.95f, 0.32f}});
    }, body);
    c.Fill([](float x, float y) {
      for (int i = 0; i < 4; ++i) {
        const float yy = -0.12f + 0.08f * i;
        if (Capsule(x, y, -0.25f, yy * 0.6f, -0.95f, yy + 0.06f * std::sin(i * 2.0f), 0.035f)) return true;
      }
      return false;
    }, dark);
    c.Fill([](float x, float y) { return Circle(x, y, -0.18f, -0.05f, 0.07f); }, {0.08f, 0.05f, 0.06f, 1});
  }
  // Anglerfish: round dark body, a wide jaw with teeth, the lure's stalk.
  {
    Cell c = cell(Sprite::kAngler);
    const Rgba body{0.24f, 0.2f, 0.2f, 0.95f};
    c.Fill([](float x, float y) {
      return Ellipse(x, y, -0.05f, 0.05f, 0.62f, 0.5f) || Polygon(x, y, {{-0.6f, 0.05f}, {-0.95f, -0.3f}, {-0.95f, 0.4f}});
    }, body);
    c.Fill([](float x, float y) { return Polygon(x, y, {{0.58f, 0.1f}, {0.15f, 0.22f}, {0.6f, 0.42f}}); }, {0.06f, 0.04f, 0.05f, 1});
    c.Fill([](float x, float y) {
      for (int i = 0; i < 4; ++i)
        if (Polygon(x, y, {{0.22f + i * 0.1f, 0.2f}, {0.27f + i * 0.1f, 0.3f}, {0.32f + i * 0.1f, 0.19f}})) return true;
      return false;
    }, {0.92f, 0.9f, 0.85f, 1});
    c.Fill([](float x, float y) { return Circle(x, y, 0.25f, -0.15f, 0.07f); }, {0.85f, 0.85f, 0.7f, 1});
    c.Fill([](float x, float y) { return Capsule(x, y, 0.1f, -0.38f, 0.45f, -0.85f, 0.025f) || Capsule(x, y, 0.45f, -0.85f, 0.75f, -0.72f, 0.025f); },
           {0.35f, 0.3f, 0.28f, 1});
  }
  // Comb jelly: a faint, lobed oval.
  {
    Cell c = cell(Sprite::kCombJelly);
    c.Shade([](float x, float y, Rgba& o) {
      const float e = (x / 0.45f) * (x / 0.45f) + (y / 0.85f) * (y / 0.85f);
      const bool lobe = Ellipse(x, y, -0.25f, 0.55f, 0.28f, 0.35f) || Ellipse(x, y, 0.25f, 0.55f, 0.28f, 0.35f);
      if (e > 1 && !lobe) return false;
      const float rim = e > 0.75f && e <= 1 ? 0.45f : 0.2f;
      o = {0.75f, 0.9f, 1.0f, lobe && e > 1 ? 0.18f : rim};
      return true;
    });
  }

  // Feather: a curved quill with soft vanes, pointing +x.
  cell(Sprite::kFeather).Shade([](float x, float y, Rgba& c) {
    const float bend = 0.12f * x * x;  // the quill curves a little
    const float yy = y - bend;
    const float t = (x + 0.95f) / 1.85f;  // 0 at the base, 1 at the tip
    if (t < 0 || t > 1) return false;
    const float half = 0.46f * std::sin(std::min(1.0f, t * 1.15f) * kPi) * (t < 0.12f ? t / 0.12f * 0.5f : 1.0f);
    if (std::fabs(yy) < 0.035f && x < 0.92f) {  // quill
      c = {0.86f, 0.84f, 0.8f, 1};
      return true;
    }
    if (std::fabs(yy) > half || t < 0.1f) return false;
    // barbs: faint stripes across the vane, and a ragged edge
    const float barb = 0.85f + 0.15f * std::sin((x * 9 + std::fabs(yy) * 14) * 3.1f);
    const float edge = std::fabs(yy) / std::max(half, 0.01f);
    c = {barb, barb, barb * 0.98f, edge > 0.85f ? 0.55f : 0.95f};
    return true;
  });

  // Splat: an irregular blob with a ring of droplets, white for tinting.
  cell(Sprite::kSplat).Shade([](float x, float y, Rgba& c) {
    const float r = std::hypot(x, y), a = std::atan2(y, x);
    const float edge = 0.5f + 0.08f * std::sin(a * 5 + 0.7f) + 0.06f * std::sin(a * 9 + 2.1f) + 0.05f * std::sin(a * 13);
    bool in = r < edge;
    // finger-like spurts
    for (int k = 0; k < 7; ++k) {
      const float sa = k * 0.9f + 0.4f, len = 0.62f + 0.22f * std::sin(k * 2.3f);
      in = in || Capsule(x, y, 0, 0, std::cos(sa) * len, std::sin(sa) * len, 0.05f + 0.02f * (k % 3));
      in = in || Circle(x, y, std::cos(sa) * (len + 0.12f), std::sin(sa) * (len + 0.12f), 0.06f + 0.02f * (k % 2));
    }
    for (int k = 0; k < 9; ++k) {  // loose droplets
      const float da = k * 0.7f + 1.3f, dr = 0.78f + 0.12f * std::sin(k * 3.7f);
      in = in || Circle(x, y, std::cos(da) * dr, std::sin(da) * dr, 0.035f + 0.015f * (k % 3));
    }
    if (!in) return false;
    const float shade = 0.88f + 0.12f * std::clamp(1 - r * 1.4f, 0.0f, 1.0f);  // a slightly wet centre
    c = {shade, shade, shade, 1};
    return true;
  });

  // Flower: five round petals around a yellow centre, white petals for tinting.
  cell(Sprite::kFlower).Shade([](float x, float y, Rgba& c) {
    if (Circle(x, y, 0, 0, 0.24f)) {
      c = {1.0f, 0.82f, 0.2f, 1};
      return true;
    }
    for (int k = 0; k < 5; ++k) {
      const float a = k * 2 * kPi / 5 - kPi / 2;
      if (Ellipse(x, y, std::cos(a) * 0.5f, std::sin(a) * 0.5f, 0.38f, 0.27f, a)) {
        const float d = std::hypot(x - std::cos(a) * 0.5f, y - std::sin(a) * 0.5f);
        const float v = 0.82f + 0.18f * std::clamp(1 - d * 2, 0.0f, 1.0f);
        c = {v, v, v, 1};
        return true;
      }
    }
    return false;
  });

  // Candy: a round sweet with twisted wrapper ends; the sweet is white (tinted),
  // with a pale stripe, the ends keep a light tint of their own.
  cell(Sprite::kCandy).Shade([](float x, float y, Rgba& c) {
    if (Ellipse(x, y, 0, 0, 0.42f, 0.36f)) {
      const bool stripe = std::fmod(std::fabs(x * 1.2f + y * 0.8f) + 10, 0.36f) < 0.12f;
      const float v = stripe ? 1.0f : 0.8f;
      c = {v, v, v, 1};
      return true;
    }
    for (float side : {-1.0f, 1.0f})
      if (Polygon(x, y, {{side * 0.36f, -0.08f}, {side * 0.9f, -0.36f}, {side * 0.82f, 0}, {side * 0.9f, 0.36f}, {side * 0.36f, 0.08f}})) {
        c = {0.95f, 0.95f, 0.95f, 0.9f};
        return true;
      }
    return false;
  });

  // Ring: a thin soft-edged circle.
  cell(Sprite::kRing).Shade([](float x, float y, Rgba& c) {
    const float d = std::fabs(std::hypot(x, y) - 0.8f);
    if (d > 0.14f) return false;
    c = {1, 1, 1, std::clamp(1 - d / 0.14f, 0.0f, 1.0f)};
    return true;
  });

  std::vector<uint8_t> out(px.size());
  for (size_t i = 0; i < px.size(); ++i) out[i] = uint8_t(std::lround(std::clamp(px[i], 0.0f, 1.0f) * 255.0f));
  return out;
}

}  // namespace nplus::mods
