#include "mods/skin_builder.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace nplus::mods {

namespace {

bool SameName(const std::string& a, const std::string& b) {
  return a.size() == b.size() &&
         std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(x) == std::tolower(y); });
}

// Bones that point up at rest (spine, head) have forward = -y; the rest +y.
float ForwardSign(uint32_t bone) {
  return (bone == kBonePelvis || bone == kBoneLowerBack || bone == kBoneUpperBack || bone == kBoneHead) ? -1.0f : 1.0f;
}

}  // namespace

Vec2 SkinBuilder::ToBone(uint32_t bone, Vec2 p) const { return {p.x, p.y * ForwardSign(bone)}; }

void SkinBuilder::Part(uint32_t bone, Layer layer, const char* ref) {
  Pending p;
  p.part.bone = bone;
  p.part.name = "NPlus" + std::to_string(++parts_made_);
  p.layer = layer;
  if (ref) p.ref = ref;
  pending_.push_back(std::move(p));
}

void SkinBuilder::Poly(std::initializer_list<Vec2> pts, uint32_t argb) { Poly(std::vector<Vec2>(pts), argb); }

void SkinBuilder::Poly(const std::vector<Vec2>& pts, uint32_t argb) {
  if (pending_.empty() || pts.size() < 3) return;
  NcharPart& part = pending_.back().part;
  const uint32_t base = uint32_t(part.points.size());
  for (const Vec2& p : pts) part.points.push_back(ToBone(part.bone, p));
  for (uint32_t i = 1; i + 1 < pts.size(); ++i) part.tris.push_back({base, base + i, base + i + 1, argb});
}

void SkinBuilder::Ellipse(Vec2 c, float ra, float rf, uint32_t argb, int sides, float a0, float a1) {
  std::vector<Vec2> pts;
  const bool full = a1 - a0 >= 6.28f;
  if (!full) pts.push_back(c);
  const int n = std::max(3, sides);
  for (int i = 0; i <= (full ? n - 1 : n); ++i) {
    const float a = a0 + (a1 - a0) * float(i) / float(n);
    pts.push_back({c.x + std::cos(a) * ra, c.y + std::sin(a) * rf});
  }
  Poly(pts, argb);
}

void SkinBuilder::Arc(Vec2 c, float r0, float r1, float a0, float a1, uint32_t argb, int sides) {
  for (int i = 0; i < sides; ++i) {
    const float b0 = a0 + (a1 - a0) * float(i) / float(sides), b1 = a0 + (a1 - a0) * float(i + 1) / float(sides);
    Quad({c.x + std::cos(b0) * r0, c.y + std::sin(b0) * r0}, {c.x + std::cos(b0) * r1, c.y + std::sin(b0) * r1},
         {c.x + std::cos(b1) * r1, c.y + std::sin(b1) * r1}, {c.x + std::cos(b1) * r0, c.y + std::sin(b1) * r0}, argb);
  }
}

void SkinBuilder::Band(Vec2 a, Vec2 b, float width, uint32_t argb) { Stroke({a, b}, width, width, argb); }

void SkinBuilder::Stroke(const std::vector<Vec2>& pts, float w0, float w1, uint32_t argb) {
  const size_t n = pts.size();
  if (n < 2) return;
  for (size_t i = 0; i + 1 < n; ++i) {
    const Vec2 a = pts[i], b = pts[i + 1];
    const float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-6f) continue;
    const float ka = float(i) / float(n - 1), kb = float(i + 1) / float(n - 1);
    const float wa = (w0 + (w1 - w0) * ka) * 0.5f, wb = (w0 + (w1 - w0) * kb) * 0.5f;
    const float nx = -dy / len, ny = dx / len;
    Quad({a.x + nx * wa, a.y + ny * wa}, {b.x + nx * wb, b.y + ny * wb}, {b.x - nx * wb, b.y - ny * wb},
         {a.x - nx * wa, a.y - ny * wa}, argb);
  }
}

void SkinBuilder::Anchor(uint32_t bone, Vec2 at, uint8_t local) {
  Part(bone, Layer::kOver);
  const uint32_t id = uint32_t(skin_) * 12u + local;
  Poly({at, {at.x + kAnchorAlong, at.y}, {at.x, at.y + kAnchorForward}}, Argb(kMarkerRed, kMarkerDangle, uint8_t(id), 0));
}

void SkinBuilder::SkinTag() {
  Part(kBoneHead, Layer::kOver);
  Poly({{0.08f, 0}, {0.09f, 0}, {0.08f, 0.01f}}, Argb(kMarkerRed, kMarkerSkin, uint8_t(skin_), 0));
}

void SkinBuilder::Recolour(const std::string& part, uint32_t from, uint32_t to) {
  if (NcharPart* p = n_.Find(part))
    for (auto& t : p->tris)
      if (t.argb == from) t.argb = to;
}

void SkinBuilder::RecolourAll(uint32_t from, uint32_t to) {
  for (NcharPart& p : n_.parts)
    for (auto& t : p.tris)
      if (t.argb == from) t.argb = to;
}

void SkinBuilder::Hide(const std::string& part) {
  if (NcharPart* p = n_.Find(part))
    for (auto& t : p->tris) t.argb &= 0x00FFFFFFu;
}

void SkinBuilder::HideTris(const std::string& part, uint32_t argb) {
  if (NcharPart* p = n_.Find(part))
    for (auto& t : p->tris)
      if (t.argb == argb) t.argb &= 0x00FFFFFFu;
}

void SkinBuilder::Finish() {
  if (pending_.empty()) return;
  // Insert by position in the original list; parts placed at the same spot
  // keep the order they were made in.
  const size_t original = n_.parts.size();
  std::vector<std::vector<NcharPart>> before(original + 1);  // before[i]: goes just before original part i
  for (Pending& p : pending_) {
    size_t slot = original;
    auto find_bone = [&](bool last) {
      size_t at = SIZE_MAX;
      for (size_t i = 0; i < original; ++i)
        if (n_.parts[i].bone == p.part.bone && (last || at == SIZE_MAX)) at = i;
      return at;
    };
    size_t ref = SIZE_MAX;
    if (!p.ref.empty())
      for (size_t i = 0; i < original; ++i)
        if (SameName(n_.parts[i].name, p.ref)) ref = i;
    switch (p.layer) {
      case Layer::kOver: {
        const size_t at = ref != SIZE_MAX ? ref : find_bone(true);
        slot = at == SIZE_MAX ? original : at + 1;
        break;
      }
      case Layer::kUnder: {
        const size_t at = ref != SIZE_MAX ? ref : find_bone(false);
        slot = at == SIZE_MAX ? 0 : at;
        break;
      }
      case Layer::kTop: slot = original; break;
      case Layer::kBottom: slot = 0; break;
    }
    if (p.part.tris.empty()) continue;
    // Merge with the previous new part at the same spot on the same bone:
    // fewer parts for the game to walk.
    auto& list = before[slot];
    if (!list.empty() && list.back().bone == p.part.bone) {
      NcharPart& into = list.back();
      const uint32_t base = uint32_t(into.points.size());
      into.points.insert(into.points.end(), p.part.points.begin(), p.part.points.end());
      for (auto t : p.part.tris) into.tris.push_back({t.a + base, t.b + base, t.c + base, t.argb});
    } else {
      list.push_back(std::move(p.part));
    }
  }
  std::vector<NcharPart> out;
  for (size_t i = 0; i <= original; ++i) {
    for (NcharPart& p : before[i]) out.push_back(std::move(p));
    if (i < original) out.push_back(std::move(n_.parts[i]));
  }
  n_.parts = std::move(out);
  pending_.clear();
}

}  // namespace nplus::mods
