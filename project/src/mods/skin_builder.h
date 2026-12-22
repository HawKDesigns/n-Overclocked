// Shape helpers for themed skins: add filled shapes to a character in the
// frame of one of its bones.
//
// Coordinates are (along, forward): `along` runs from the bone's joint
// toward its end (up the head and spine, down the legs and arms at rest);
// `forward` points the way the ninja faces. With Ninja.nchar at rest:
//   head      along 0.02 (chin) .. 0.15 (crown), forward -0.19 (the mask's
//             tail) .. +0.04 (face); a round head sits at about (0.085, -0.02)
//   upper back along -0.05 .. 0.16 (shoulders), forward -0.07 .. 0.05
//   lower back along  0 .. 0.165 (waist at 0), forward -0.045 .. 0.05
//   upper leg along 0 .. 0.30, about 0.06 wide; lower leg along 0 .. 0.295,
//             flaring to -0.065 .. 0.075 at the foot
//   upper arm along 0.05 .. 0.2; lower arm along 0 .. 0.245 (hand at the end)
#pragma once

#include <initializer_list>
#include <string>
#include <vector>

#include "mods/nchar.h"

namespace nplus::mods {

// Colour helpers (ARGB).
constexpr uint32_t Argb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
  return uint32_t(a) << 24 | uint32_t(r) << 16 | uint32_t(g) << 8 | b;
}

// Hidden marker triangles read by the renderer (colour 250, kind, value):
inline constexpr uint8_t kMarkerRed = 250;
inline constexpr uint8_t kMarkerDangle = 3;  // a dangle's root; value = dangle id
inline constexpr uint8_t kMarkerSkin = 4;    // value = themed skin index
// A dangle root triangle: the root, a point kAnchorAlong along the bone and a
// point kAnchorForward forward of the root (bone-space lengths).
inline constexpr float kAnchorAlong = 0.02f, kAnchorForward = 0.03f;

class SkinBuilder {
 public:
  SkinBuilder(Nchar& n, int skin_index) : n_(n), skin_(skin_index) {}
  ~SkinBuilder() { Finish(); }

  float Length(uint32_t bone) const { return bone < n_.bone_length.size() ? n_.bone_length[bone] : 0.1f; }

  enum class Layer {
    kOver,   // just after the bone's own parts (or after `ref`)
    kUnder,  // just before the bone's own parts (or before `ref`)
    kTop,    // after everything
    kBottom, // before everything
  };
  // Starts a new part on a bone; shapes go into it until the next Part().
  void Part(uint32_t bone, Layer layer = Layer::kOver, const char* ref = nullptr);

  void Poly(std::initializer_list<Vec2> pts, uint32_t argb);
  void Poly(const std::vector<Vec2>& pts, uint32_t argb);  // fan from the first point
  void Quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, uint32_t argb) { Poly({a, b, c, d}, argb); }
  void Rect(float a0, float f0, float a1, float f1, uint32_t argb) { Poly({{a0, f0}, {a1, f0}, {a1, f1}, {a0, f1}}, argb); }
  void Tri(Vec2 a, Vec2 b, Vec2 c, uint32_t argb) { Poly({a, b, c}, argb); }
  void Circle(Vec2 c, float r, uint32_t argb, int sides = 14) { Ellipse(c, r, r, argb, sides); }
  // Ellipse or a slice of one (angles in radians, 0 = along, pi/2 = forward).
  void Ellipse(Vec2 c, float ra, float rf, uint32_t argb, int sides = 14, float a0 = 0, float a1 = 6.2831853f);
  // Ring segment between two radii.
  void Arc(Vec2 c, float r0, float r1, float a0, float a1, uint32_t argb, int sides = 10);
  // A strip of constant width between two points (bands, straps, stripes).
  void Band(Vec2 a, Vec2 b, float width, uint32_t argb);
  // A strip through several points with a width per end.
  void Stroke(const std::vector<Vec2>& pts, float w0, float w1, uint32_t argb);

  // A dangle (cape, tassel, plume ...) hangs from here; `local` picks the
  // skin's DangleSpec. Invisible in the file; the renderer simulates it.
  void Anchor(uint32_t bone, Vec2 at, uint8_t local);
  // Tags the character with its skin (for the MATCH SKIN trail).
  void SkinTag();

  // Existing parts by name.
  void Recolour(const std::string& part, uint32_t from, uint32_t to);
  void RecolourAll(uint32_t from, uint32_t to);
  void Hide(const std::string& part);
  void HideTris(const std::string& part, uint32_t argb);  // just the triangles of one colour

  void Finish();  // inserts the new parts (also done by the destructor)

 private:
  struct Pending {
    NcharPart part;
    Layer layer;
    std::string ref;
  };
  Vec2 ToBone(uint32_t bone, Vec2 p) const;
  Nchar& n_;
  int skin_;
  std::vector<Pending> pending_;
  int parts_made_ = 0;
};

}  // namespace nplus::mods
