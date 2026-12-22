#include "mods/skins.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace nplus::mods {

namespace {

using L = SkinBuilder::Layer;
constexpr uint32_t kO = kSlotOutfit, kV = kSlotVest, kH = kSlotHeadband;
constexpr uint32_t C(uint32_t rgb) { return 0xFF000000u | rgb; }
constexpr float kPi = 3.14159265f;

const char* const kLimbs[] = {"Upper Left Arm", "Lower Left Arm", "Upper Right Arm", "Lower Right Arm"};
const char* const kLegs[] = {"upper left leg", "Lower Left Leg", "Upper Right Leg", "Lower Right Leg"};
const char* const kTorso[] = {"Upper Back", "Lower Back"};

void HideHeadband(SkinBuilder& s) {
  for (int i = 1; i <= 5; ++i) s.Hide("Headband" + std::to_string(i));
}
void Arms(SkinBuilder& s, uint32_t from, uint32_t to) {
  for (const char* p : kLimbs) s.Recolour(p, from, to);
}
void Legs(SkinBuilder& s, uint32_t from, uint32_t to) {
  for (const char* p : kLegs) s.Recolour(p, from, to);
}
void Torso(SkinBuilder& s, uint32_t from, uint32_t to) {
  for (const char* p : kTorso) s.Recolour(p, from, to);
}

// The lower leg's outline: back and front edge at `along` (it flares to the foot).
float ShinBack(float a) { return -0.026f + (-0.064f + 0.026f) * std::clamp(a / 0.29f, 0.0f, 1.0f); }
float ShinFront(float a) { return 0.018f + (0.075f - 0.018f) * std::clamp(a / 0.29f, 0.0f, 1.0f); }
// A shape covering the lower leg between two points along it, `grow` wider on each side.
void Shin(SkinBuilder& s, float a0, float a1, uint32_t c, float grow = 0.006f) {
  s.Poly({{a0, ShinBack(a0) - grow}, {a1, ShinBack(a1) - grow}, {a1, ShinFront(a1) + grow}, {a0, ShinFront(a0) + grow}}, c);
}
// The forearm's outline (widening to the hand).
float ArmBack(float a) { return -0.014f + (-0.034f + 0.014f) * std::clamp(a / 0.22f, 0.0f, 1.0f); }
float ArmFront(float a) { return 0.013f + (0.039f - 0.013f) * std::clamp(a / 0.246f, 0.0f, 1.0f); }
void Forearm(SkinBuilder& s, float a0, float a1, uint32_t c, float grow = 0.005f) {
  s.Poly({{a0, ArmBack(a0) - grow}, {a1, ArmBack(a1) - grow}, {a1, ArmFront(a1) + grow}, {a0, ArmFront(a0) + grow}}, c);
}
void Thigh(SkinBuilder& s, float a0, float a1, uint32_t c, float grow = 0.006f) { s.Rect(a0, -0.04f - grow, a1, 0.021f + grow, c); }
void UpperArm(SkinBuilder& s, float a0, float a1, uint32_t c, float grow = 0.005f) { s.Rect(a0, -0.016f - grow, a1, 0.018f + grow, c); }

// A five-point star.
void Star(SkinBuilder& s, Vec2 c, float r, uint32_t col, float spin = 0) {
  std::vector<Vec2> pts{c};
  for (int i = 0; i <= 10; ++i) {
    const float a = spin + kPi * float(i) / 5.0f, rr = (i & 1) ? r * 0.45f : r;
    pts.push_back({c.x + std::cos(a) * rr, c.y + std::sin(a) * rr});
  }
  s.Poly(pts, col);
}

// A part on each leg / arm bone in turn.
template <typename F>
void EachLeg(SkinBuilder& s, L layer, F&& f) {
  for (uint32_t b : {kBoneUpperLeftLeg, kBoneLowerLeftLeg, kBoneUpperRightLeg, kBoneLowerRightLeg}) {
    s.Part(b, layer);
    f(b, b == kBoneLowerLeftLeg || b == kBoneLowerRightLeg);
  }
}
template <typename F>
void EachArm(SkinBuilder& s, L layer, F&& f) {
  for (uint32_t b : {kBoneUpperLeftArm, kBoneLowerLeftArm, kBoneUpperRightArm, kBoneLowerRightArm}) {
    s.Part(b, layer);
    f(b, b == kBoneLowerLeftArm || b == kBoneLowerRightArm);
  }
}

// Slanted bands across a stretch of a limb or the torso.
void Wraps(SkinBuilder& s, float a0, float a1, float f0, float f1, int count, float slant, float width, uint32_t c) {
  for (int i = 0; i < count; ++i) {
    const float a = a0 + (a1 - a0) * (float(i) + 0.5f) / float(count);
    s.Band({a - slant, f0}, {a + slant, f1}, width, c);
  }
}

// ------------------------------------------------------------------ Mummy
// Wrapped head to toe in old linen, glowing eyes, loose ends trailing.
constexpr uint32_t kLinen = C(0xDCD2B2), kLinenDark = C(0xB9AC88), kLinenShade = C(0x9C8E6A);

void BuildMummy(SkinBuilder& s) {
  HideHeadband(s);
  s.Hide("Head");
  s.Recolour("Lower Back", kH, kO);
  // Head: a wrapped dome, a dark gap for the eyes.
  s.Part(kBoneHead);
  s.Ellipse({0.082f, -0.012f}, 0.07f, 0.062f, kLinen, 18);
  s.Band({0.036f, -0.06f}, {0.05f, 0.05f}, 0.012f, kLinenDark);
  s.Band({0.122f, -0.062f}, {0.134f, 0.03f}, 0.011f, kLinenDark);
  s.Band({0.145f, -0.04f}, {0.11f, 0.03f}, 0.008f, kLinenShade);
  s.Band({0.03f, -0.035f}, {0.065f, -0.07f}, 0.009f, kLinenShade);
  s.Poly({{0.083f, -0.012f}, {0.107f, -0.006f}, {0.112f, 0.052f}, {0.084f, 0.056f}}, C(0x2E241A));
  s.Circle({0.096f, 0.036f}, 0.0095f, C(0xE9F56A), 10);
  s.Circle({0.097f, 0.012f}, 0.0075f, C(0xC9D85A), 10);
  // Torso and limbs: slanted wraps with a loose flap.
  s.Part(kBoneUpperBack);
  Wraps(s, -0.03f, 0.15f, -0.062f, 0.044f, 5, 0.018f, 0.011f, kLinenDark);
  s.Tri({0.03f, -0.066f}, {0.055f, -0.07f}, {0.02f, -0.09f}, kLinenDark);
  s.Part(kBoneLowerBack);
  Wraps(s, 0.0f, 0.16f, -0.044f, 0.046f, 4, -0.016f, 0.011f, kLinenDark);
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      for (int i = 0; i < 5; ++i) {
        const float a = 0.02f + 0.055f * float(i);
        s.Band({a + 0.012f, ShinBack(a) + 0.002f}, {a - 0.006f, ShinFront(a) - 0.002f}, 0.01f, kLinenDark);
      }
      s.Band({0.27f, ShinBack(0.27f)}, {0.28f, ShinFront(0.28f)}, 0.014f, kLinenShade);
    } else {
      Wraps(s, 0.0f, 0.3f, -0.038f, 0.019f, 5, 0.012f, 0.01f, kLinenDark);
    }
  });
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower)
      Wraps(s, 0.01f, 0.23f, -0.024f, 0.026f, 4, 0.01f, 0.009f, kLinenDark);
    else
      Wraps(s, 0.06f, 0.2f, -0.014f, 0.017f, 3, 0.01f, 0.008f, kLinenDark);
  });
  // Loose ends: from the back of the head (like the headband did), off the
  // far arm, off the near leg and off the back.
  s.Anchor(kBoneHead, {0.115f, -0.05f}, 0);
  s.Anchor(kBoneLowerLeftArm, {0.2f, -0.01f}, 1);
  s.Anchor(kBoneLowerRightLeg, {0.12f, -0.035f}, 2);
  s.Anchor(kBoneUpperBack, {0.02f, -0.06f}, 3);
}

// ------------------------------------------------------------------ Cowboy
// Ten-gallon hat, bandana, leather vest with a tin star, chaps with fringe,
// boots with spurs and a holster on the hip.
constexpr uint32_t kHat = C(0xB07A45), kHatDark = C(0x7A4F28), kSkin = C(0xE2AC7A), kSkinShade = C(0xC48A5C);
constexpr uint32_t kShirt = C(0xE6D9B6), kLeather = C(0x8A5A30), kLeatherLight = C(0xA8743F), kBoot = C(0x553219);
constexpr uint32_t kSilver = C(0xD4D6DE), kGold = C(0xE7B93A), kMoustache = C(0x5A3A1E);

void BuildCowboy(SkinBuilder& s) {
  HideHeadband(s);
  s.Hide("Head");
  Torso(s, kO, kShirt);
  Arms(s, kO, kShirt);
  s.Recolour("Lower Back", kH, kShirt);
  // Head under the hat: tanned face, moustache.
  s.Part(kBoneHead);
  s.Ellipse({0.072f, -0.014f}, 0.06f, 0.056f, kSkin, 16);
  s.Poly({{0.03f, 0.0f}, {0.045f, 0.05f}, {0.075f, 0.052f}, {0.06f, 0.0f}}, kSkin);          // jaw
  s.Tri({0.088f, 0.04f}, {0.07f, 0.063f}, {0.064f, 0.042f}, kSkinShade);                      // nose
  s.Circle({0.06f, -0.03f}, 0.014f, kSkinShade, 8);                                           // ear
  s.Circle({0.094f, 0.024f}, 0.0075f, C(0x2A1A10), 8);                                        // eye
  s.Poly({{0.058f, 0.026f}, {0.064f, 0.068f}, {0.048f, 0.072f}, {0.05f, 0.03f}}, kMoustache);  // moustache
  s.Tri({0.05f, 0.03f}, {0.032f, 0.035f}, {0.045f, 0.052f}, kMoustache);
  s.Rect(0.1f, -0.074f, 0.125f, -0.02f, C(0x6A4424));  // hair under the brim
  // Ten-gallon hat: tall dented crown, wide brim curled up at both ends.
  s.Poly({{0.118f, -0.082f}, {0.232f, -0.074f}, {0.262f, -0.048f}, {0.236f, -0.018f}, {0.262f, 0.01f}, {0.236f, 0.036f},
          {0.118f, 0.045f}},
         kHat);
  s.Rect(0.12f, -0.08f, 0.15f, 0.043f, kHatDark);  // hat band
  s.Circle({0.135f, 0.03f}, 0.009f, kSilver, 8);   // concho
  s.Poly({{0.118f, -0.175f}, {0.14f, -0.19f}, {0.128f, -0.1f}, {0.128f, 0.06f}, {0.152f, 0.135f}, {0.13f, 0.125f},
          {0.105f, 0.07f}, {0.103f, -0.11f}},
         kHat);  // brim
  s.Band({0.106f, -0.1f}, {0.107f, 0.065f}, 0.006f, kHatDark);
  // Bandana at the neck; its knot's tail swings like the headband did.
  s.Part(kBoneUpperBack, L::kOver);
  s.Poly({{0.125f, -0.065f}, {0.165f, -0.06f}, {0.16f, 0.05f}, {0.09f, 0.03f}, {0.125f, 0.0f}}, kH);
  // Leather vest, open at the front, with a tin star.
  s.Poly({{-0.035f, -0.072f}, {0.155f, -0.07f}, {0.16f, 0.0f}, {0.05f, 0.022f}, {-0.035f, 0.03f}}, kV);
  Star(s, {0.075f, 0.002f}, 0.02f, kGold, kPi / 2);
  s.Part(kBoneLowerBack, L::kOver);
  s.Poly({{0.075f, -0.05f}, {0.168f, -0.052f}, {0.168f, 0.02f}, {0.075f, 0.026f}}, kV);
  // Gun belt with a buckle.
  s.Rect(-0.012f, -0.052f, 0.026f, 0.054f, C(0x3E2614));
  s.Rect(-0.008f, 0.03f, 0.022f, 0.058f, kGold);
  // Jeans are the outfit colour; chaps over them, open at the front.
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      s.Poly({{0.0f, ShinBack(0.0f) - 0.008f}, {0.245f, ShinBack(0.245f) - 0.012f}, {0.245f, 0.03f}, {0.0f, 0.004f}},
             kLeather);
      s.Band({0.01f, ShinBack(0.01f) - 0.004f}, {0.24f, ShinBack(0.24f) - 0.008f}, 0.008f, kLeatherLight);
      // Boot with a heel, a pointed toe and a spur.
      Shin(s, 0.235f, 0.298f, kBoot, 0.004f);
      s.Rect(0.285f, -0.072f, 0.312f, -0.035f, C(0x3A2010));
      s.Tri({0.28f, ShinFront(0.28f)}, {0.3f, ShinFront(0.3f) + 0.03f}, {0.3f, ShinFront(0.3f) - 0.01f}, kBoot);
      s.Band({0.272f, -0.06f}, {0.278f, -0.09f}, 0.007f, kSilver);
      Star(s, {0.28f, -0.1f}, 0.017f, kSilver);
    } else {
      s.Poly({{-0.01f, -0.05f}, {0.3f, -0.05f}, {0.3f, 0.012f}, {-0.01f, 0.024f}}, kLeather);
      s.Band({0.0f, -0.047f}, {0.3f, -0.047f}, 0.008f, kLeatherLight);
    }
  });
  // Holster on the near hip, drawn over the torso; the grip sticks out.
  s.Part(kBoneUpperRightLeg, L::kOver, "Lower Back");
  s.Poly({{-0.035f, -0.03f}, {-0.005f, -0.04f}, {-0.005f, -0.012f}, {-0.03f, -0.008f}}, C(0x6B4A2E));  // grip
  s.Rect(-0.012f, -0.046f, 0.0f, -0.006f, kSilver);
  s.Poly({{0.0f, -0.058f}, {0.13f, -0.05f}, {0.135f, -0.02f}, {0.0f, -0.004f}}, C(0x5E3A1C));  // holster
  s.Band({0.015f, -0.056f}, {0.015f, -0.006f}, 0.006f, kLeatherLight);
  // Fringe at the bottom of the chaps (three per leg) and the bandana's tail.
  for (uint32_t b : {kBoneLowerLeftLeg, kBoneLowerRightLeg}) {
    const uint8_t first = b == kBoneLowerLeftLeg ? 0 : 3;
    for (int i = 0; i < 3; ++i) {
      const float a = 0.17f + 0.03f * float(i);
      s.Anchor(b, {a, ShinBack(a) - 0.01f}, uint8_t(first + i));
    }
  }
  s.Anchor(kBoneUpperBack, {0.15f, -0.06f}, 6);
}

// Shared head parts.
void NewHead(SkinBuilder& s, uint32_t c, Vec2 at = {0.075f, -0.012f}, float ra = 0.062f, float rf = 0.056f) {
  s.Hide("Head");
  s.Part(kBoneHead);
  s.Ellipse(at, ra, rf, c, 18);
}
void Face(SkinBuilder& s, uint32_t skin, uint32_t shade, uint32_t eye) {
  s.Poly({{0.03f, 0.0f}, {0.04f, 0.048f}, {0.07f, 0.052f}, {0.06f, 0.0f}}, skin);  // jaw
  s.Tri({0.088f, 0.04f}, {0.07f, 0.064f}, {0.064f, 0.042f}, shade);               // nose
  s.Circle({0.062f, -0.03f}, 0.013f, shade, 8);                                    // ear
  s.Circle({0.094f, 0.026f}, 0.0078f, eye, 8);                                     // eye
}
// A wedge from `a` (wide) to `b` (point): horns, spikes, crests.
void Spike(SkinBuilder& s, Vec2 a, Vec2 b, float width, uint32_t c) {
  const float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
  const float nx = -dy / len * width * 0.5f, ny = dx / len * width * 0.5f;
  s.Tri({a.x + nx, a.y + ny}, b, {a.x - nx, a.y - ny}, c);
}

// --------------------------------------------------------------- Astronaut
constexpr uint32_t kSuit = C(0xECEFF2), kSuitShade = C(0xC3C9D2), kOrange = C(0xF07A1E), kVisor = C(0x1E2C4A);
constexpr uint32_t kPack = C(0xB2BAC4), kPackDark = C(0x87909C);

void BuildAstronaut(SkinBuilder& s) {
  HideHeadband(s);
  s.Hide("Head");
  s.RecolourAll(kH, kOrange);
  // Life-support pack behind the torso.
  s.Part(kBoneUpperBack, L::kUnder);
  s.Rect(-0.035f, -0.13f, 0.165f, -0.035f, kPack);
  s.Rect(-0.005f, -0.14f, 0.13f, -0.118f, kPackDark);
  s.Rect(0.125f, -0.115f, 0.155f, -0.08f, kOrange);
  // Helmet: white bubble, dark visor with a glint, a little antenna.
  s.Part(kBoneHead);
  s.Band({0.155f, -0.05f}, {0.215f, -0.075f}, 0.01f, kPackDark);
  s.Circle({0.215f, -0.075f}, 0.014f, C(0xE23B3B), 8);
  s.Ellipse({0.085f, -0.012f}, 0.09f, 0.082f, kSuit, 22);
  s.Ellipse({0.02f, -0.012f}, 0.022f, 0.088f, kSuitShade, 16);
  s.Ellipse({0.09f, 0.024f}, 0.057f, 0.052f, kVisor, 18);
  s.Ellipse({0.113f, 0.043f}, 0.018f, 0.011f, C(0x9CC4EE), 10);
  s.Arc({0.085f, -0.012f}, 0.072f, 0.086f, -2.3f, -1.0f, kSuitShade, 6);
  // Chest controls and the suit's orange trim.
  s.Part(kBoneUpperBack);
  s.Rect(0.025f, -0.008f, 0.1f, 0.058f, kSuitShade);
  s.Circle({0.045f, 0.035f}, 0.01f, C(0xE23B3B), 8);
  s.Circle({0.075f, 0.035f}, 0.01f, C(0x2FC25A), 8);
  s.Rect(0.035f, 0.0f, 0.09f, 0.016f, C(0x3A8EE0));
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Forearm(s, 0.17f, 0.26f, kPack, 0.006f);
      Forearm(s, 0.155f, 0.18f, kOrange, 0.008f);
    } else {
      UpperArm(s, 0.07f, 0.1f, kOrange, 0.003f);
    }
  });
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      s.Circle({0.0f, 0.0f}, 0.03f, kSuitShade, 10);
      Shin(s, 0.2f, 0.305f, kPack, 0.01f);
      Shin(s, 0.185f, 0.21f, kOrange, 0.011f);
      s.Rect(0.295f, -0.075f, 0.318f, 0.09f, kPackDark);
    } else {
      s.Rect(0.12f, -0.046f, 0.15f, 0.027f, kOrange);
    }
  });
  s.Anchor(kBoneUpperBack, {0.0f, -0.11f}, 0);  // tether
}

// ------------------------------------------------------------------ Pirate
constexpr uint32_t kCoat = C(0x203063), kCoatDark = C(0x151F42), kTrim = C(0xDDA933), kSash = C(0xB3202A);
constexpr uint32_t kLinenW = C(0xF1EBDD), kBlack = C(0x18130F), kWood = C(0x8A5A2B), kWoodDark = C(0x5E3A18);

void BuildPirate(SkinBuilder& s) {
  HideHeadband(s);
  Torso(s, kO, kLinenW);
  Arms(s, kO, kCoat);
  s.Recolour("Lower Back", kH, kSash);
  // Weathered face, black beard, eye patch, gold earring, bandana under a tricorn.
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  s.Poly({{0.02f, -0.025f}, {0.028f, 0.054f}, {0.06f, 0.066f}, {0.062f, 0.03f}, {0.07f, -0.035f}}, kBlack);  // beard
  s.Band({0.115f, -0.07f}, {0.09f, 0.04f}, 0.007f, kBlack);
  s.Ellipse({0.094f, 0.03f}, 0.016f, 0.014f, kBlack, 10);  // patch
  s.Circle({0.045f, -0.03f}, 0.009f, kTrim, 8);
  s.Rect(0.1f, -0.075f, 0.13f, 0.045f, kSash);
  s.Poly({{0.165f, -0.01f}, {0.105f, -0.145f}, {0.13f, -0.15f}, {0.195f, -0.1f}, {0.225f, -0.03f}, {0.215f, 0.04f}, {0.175f, 0.1f},
          {0.13f, 0.12f}, {0.105f, 0.11f}, {0.135f, 0.05f}, {0.125f, -0.06f}},
         kBlack);  // tricorn
  s.Stroke({{0.105f, -0.145f}, {0.125f, -0.06f}, {0.135f, 0.05f}, {0.105f, 0.11f}}, 0.012f, 0.012f, kTrim);
  s.Circle({0.172f, 0.03f}, 0.016f, kLinenW, 10);  // skull and crossbones
  s.Band({0.145f, 0.005f}, {0.158f, 0.06f}, 0.007f, kLinenW);
  s.Band({0.145f, 0.06f}, {0.158f, 0.005f}, 0.007f, kLinenW);
  // Long coat with gold buttons over the shirt, sash at the waist.
  s.Part(kBoneUpperBack);
  s.Poly({{-0.045f, -0.075f}, {0.16f, -0.073f}, {0.162f, 0.005f}, {0.06f, 0.018f}, {-0.045f, 0.022f}}, kCoat);
  s.Band({0.16f, 0.0f}, {-0.04f, 0.018f}, 0.008f, kTrim);
  for (float a : {0.01f, 0.05f, 0.09f}) s.Circle({a, 0.008f}, 0.008f, kTrim, 8);
  s.Part(kBoneLowerBack);
  s.Rect(0.0f, -0.055f, 0.168f, 0.018f, kCoat);
  s.Rect(-0.005f, -0.054f, 0.035f, 0.054f, kSash);
  // Sleeves: gold cuffs; a hook for the near hand.
  EachArm(s, L::kOver, [&](uint32_t b, bool lower) {
    if (!lower) return;
    Forearm(s, 0.17f, 0.205f, kTrim, 0.006f);
    if (b == kBoneLowerRightArm) {
      s.Rect(0.225f, -0.008f, 0.27f, 0.008f, C(0xBFC5CC));
      s.Arc({0.29f, 0.012f}, 0.012f, 0.022f, 3.4f, 7.6f, C(0xBFC5CC), 8);
    }
  });
  s.Hide("Lower Right Arm");
  s.Part(kBoneLowerRightArm, L::kOver);
  Forearm(s, 0.0f, 0.205f, kCoat, 0.0f);
  Forearm(s, 0.17f, 0.205f, kTrim, 0.006f);
  // Boot on the far leg, a wooden peg on the near one.
  s.Part(kBoneLowerLeftLeg);
  Shin(s, 0.09f, 0.3f, kBlack, 0.006f);
  Shin(s, 0.08f, 0.12f, C(0x3A2A1C), 0.015f);
  s.Hide("Lower Right Leg");
  s.Part(kBoneLowerRightLeg);
  Shin(s, -0.005f, 0.06f, kO, 0.004f);
  s.Poly({{0.04f, -0.02f}, {0.04f, 0.02f}, {0.3f, 0.009f}, {0.3f, -0.009f}}, kWood);
  s.Rect(0.06f, -0.024f, 0.08f, 0.024f, kWoodDark);
  s.Rect(0.285f, -0.012f, 0.305f, 0.012f, kWoodDark);
  // Coat tails and the sash's ends swing.
  s.Anchor(kBoneLowerBack, {0.005f, -0.048f}, 0);
  s.Anchor(kBoneLowerBack, {0.005f, -0.02f}, 1);
  s.Anchor(kBoneLowerBack, {0.015f, 0.045f}, 2);
}

// ------------------------------------------------------------------- Knight
constexpr uint32_t kSteel = C(0xB7BDC7), kSteelDark = C(0x737B87), kSteelLight = C(0xE0E5EB), kTabard = C(0x2A4B9C);
constexpr uint32_t kHeraldGold = C(0xE9C64A);

void BuildKnight(SkinBuilder& s) {
  HideHeadband(s);
  s.Hide("Head");
  s.RecolourAll(kH, kSteelDark);
  // Great helm with an eye slit, breathing holes and a ridge.
  s.Part(kBoneHead);
  s.Poly({{0.018f, -0.078f}, {0.15f, -0.082f}, {0.178f, -0.05f}, {0.18f, 0.03f}, {0.155f, 0.064f}, {0.018f, 0.064f}}, kSteel);
  s.Rect(0.148f, -0.082f, 0.162f, 0.06f, kSteelDark);
  s.Rect(0.095f, -0.002f, 0.11f, 0.066f, C(0x1A1D22));
  for (float a : {0.045f, 0.065f})
    for (float f : {0.03f, 0.048f}) s.Circle({a, f}, 0.0055f, C(0x1A1D22), 6);
  s.Band({0.02f, 0.062f}, {0.172f, 0.045f}, 0.011f, kSteelLight);
  s.Rect(0.018f, -0.078f, 0.03f, 0.064f, kSteelDark);
  // Tabard with a gold diamond, belt, and a skirt over the hips.
  s.Part(kBoneUpperBack);
  s.Rect(-0.045f, -0.062f, 0.135f, 0.047f, kTabard);
  s.Poly({{0.05f, -0.035f}, {0.09f, -0.008f}, {0.05f, 0.02f}, {0.01f, -0.008f}}, kHeraldGold);
  s.Part(kBoneLowerBack);
  s.Rect(0.0f, -0.047f, 0.168f, 0.05f, kTabard);
  s.Poly({{0.0f, -0.05f}, {-0.1f, -0.058f}, {-0.1f, 0.06f}, {0.0f, 0.052f}}, kTabard);
  s.Rect(-0.1f, -0.058f, -0.085f, 0.06f, kHeraldGold);
  s.Rect(-0.006f, -0.05f, 0.022f, 0.054f, C(0x4E3420));
  s.Rect(-0.003f, 0.035f, 0.019f, 0.058f, kHeraldGold);
  // Pauldrons, elbow and knee cops, gauntlets, sabatons.
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      s.Circle({0.0f, 0.0f}, 0.022f, kSteelLight, 10);
      Forearm(s, 0.16f, 0.255f, kSteelDark, 0.006f);
    } else {
      s.Ellipse({0.045f, 0.0f}, 0.05f, 0.036f, kSteelLight, 12);
      s.Arc({0.045f, 0.0f}, 0.03f, 0.036f, -1.6f, 1.6f, kSteelDark, 6);
    }
  });
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      s.Band({0.03f, ShinFront(0.03f) - 0.01f}, {0.23f, ShinFront(0.23f) - 0.012f}, 0.012f, kSteelLight);
      s.Circle({0.0f, 0.012f}, 0.028f, kSteelLight, 10);
      Shin(s, 0.24f, 0.305f, kSteelDark, 0.008f);
    }
  });
  s.Anchor(kBoneHead, {0.172f, -0.03f}, 0);        // plume
  s.Anchor(kBoneUpperBack, {0.15f, -0.055f}, 1);   // cape
}

// ------------------------------------------------------------------ Wizard
constexpr uint32_t kRobe = C(0x3D2C80), kRobeDark = C(0x2A1E5C), kHatBlue = C(0x2E3C91), kBeardW = C(0xEDEDF2);
constexpr uint32_t kStaff = C(0x7A4B25), kOrb = C(0x7DF3FF), kOrbCore = C(0xE6FFFF);

void BuildWizard(SkinBuilder& s) {
  HideHeadband(s);
  s.RecolourAll(kH, kTrim);
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  s.Band({0.108f, 0.006f}, {0.112f, 0.05f}, 0.012f, kBeardW);  // brow
  // Hat: wide brim, tall cone with a gold band, a star and a moon.
  s.Ellipse({0.112f, -0.012f}, 0.016f, 0.125f, kHatBlue, 16);
  s.Poly({{0.118f, -0.08f}, {0.2f, -0.085f}, {0.31f, -0.12f}, {0.205f, -0.03f}, {0.118f, 0.058f}}, kHatBlue);
  s.Rect(0.118f, -0.08f, 0.142f, 0.058f, kTrim);
  Star(s, {0.18f, -0.005f}, 0.02f, kTrim, 0.3f);
  s.Circle({0.215f, -0.058f}, 0.014f, kTrim, 10);
  s.Circle({0.221f, -0.05f}, 0.012f, kHatBlue, 10);
  // Long beard, over the chest.
  s.Part(kBoneHead, L::kOver, "Lower Back");
  s.Poly({{0.05f, -0.015f}, {0.068f, 0.025f}, {0.05f, 0.06f}, {-0.02f, 0.075f}, {-0.1f, 0.06f}, {-0.165f, 0.03f}, {-0.11f, 0.0f},
          {-0.02f, -0.025f}},
         kBeardW);
  s.Poly({{0.06f, 0.03f}, {0.068f, 0.072f}, {0.05f, 0.075f}, {0.045f, 0.04f}}, kBeardW);  // moustache
  // Robe: stars on the chest, rope belt, wide sleeves, long skirt.
  s.Part(kBoneUpperBack);
  Star(s, {0.06f, -0.03f}, 0.014f, kTrim);
  Star(s, {0.0f, 0.01f}, 0.01f, kTrim);
  s.Part(kBoneLowerBack);
  s.Rect(0.01f, -0.05f, 0.035f, 0.054f, kTrim);
  Star(s, {0.1f, -0.01f}, 0.012f, kTrim);
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Forearm(s, 0.08f, 0.235f, kRobe, 0.022f);
      Forearm(s, 0.215f, 0.24f, kTrim, 0.024f);
    }
  });
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Shin(s, -0.01f, 0.2f, kRobe, 0.018f);
      Shin(s, 0.18f, 0.205f, kTrim, 0.02f);
      s.Poly({{0.27f, -0.05f}, {0.3f, -0.05f}, {0.3f, 0.12f}, {0.28f, 0.07f}}, kRobeDark);  // curled shoes
    } else {
      s.Rect(-0.02f, -0.07f, 0.31f, 0.048f, kRobe);
    }
  });
  // Staff in the near hand, glowing orb on top.
  s.Part(kBoneLowerRightArm);
  s.Band({-0.2f, 0.035f}, {0.36f, 0.035f}, 0.02f, kStaff);
  s.Circle({-0.225f, 0.035f}, 0.038f, kOrb, 14);
  s.Circle({-0.232f, 0.03f}, 0.016f, kOrbCore, 10);
  s.Anchor(kBoneHead, {0.3f, -0.115f}, 0);  // the hat's floppy tip
}

// ------------------------------------------------------------------- Viking
constexpr uint32_t kHelm = C(0x9AA3AD), kHelmDark = C(0x646C76), kHorn = C(0xEFE6CF), kGinger = C(0xD9792B);
constexpr uint32_t kFur = C(0x6B4A2E), kFurLight = C(0x8E6A45), kTunic = C(0x4E6B3A), kBelt = C(0x4A2E18);

void BuildViking(SkinBuilder& s) {
  HideHeadband(s);
  Torso(s, kO, kTunic);
  Arms(s, kO, kSkin);
  s.Recolour("Lower Back", kH, kTunic);
  // Round shield on the back.
  s.Part(kBoneUpperBack, L::kUnder);
  s.Circle({0.06f, -0.085f}, 0.092f, C(0x9C6B37), 20);
  s.Band({0.06f, -0.175f}, {0.06f, 0.005f}, 0.012f, C(0x7A4F25));
  s.Band({-0.03f, -0.085f}, {0.15f, -0.085f}, 0.012f, C(0x7A4F25));
  s.Arc({0.06f, -0.085f}, 0.082f, 0.094f, 0.0f, 6.2832f, kHelmDark, 16);
  s.Circle({0.06f, -0.085f}, 0.024f, kHelm, 10);
  // Face, helmet with horns and a nose guard.
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  Spike(s, {0.135f, -0.055f}, {0.235f, -0.13f}, 0.04f, kHorn);
  Spike(s, {0.135f, 0.03f}, {0.24f, 0.09f}, 0.04f, kHorn);
  s.Ellipse({0.095f, -0.012f}, 0.075f, 0.072f, kHelm, 16, -1.5708f, 1.5708f);
  s.Rect(0.088f, -0.084f, 0.108f, 0.06f, kHelmDark);
  s.Rect(0.05f, 0.048f, 0.1f, 0.064f, kHelmDark);
  s.Band({0.098f, -0.01f}, {0.165f, -0.012f}, 0.01f, kHelmDark);
  // Big ginger beard over the chest, fur collar.
  s.Part(kBoneHead, L::kOver, "Lower Back");
  s.Poly({{0.06f, -0.03f}, {0.07f, 0.02f}, {0.06f, 0.07f}, {0.0f, 0.08f}, {-0.07f, 0.055f}, {-0.05f, 0.0f}, {0.0f, -0.035f}}, kGinger);
  s.Part(kBoneUpperBack, L::kOver, "Lower Back");
  s.Ellipse({0.15f, -0.035f}, 0.035f, 0.055f, kFur, 12);
  s.Circle({0.135f, -0.075f}, 0.025f, kFurLight, 8);
  // Belt, bracers, leg wraps, fur boots.
  s.Part(kBoneLowerBack);
  s.Rect(0.0f, -0.05f, 0.03f, 0.054f, kBelt);
  s.Rect(0.004f, 0.03f, 0.026f, 0.056f, C(0xC9CCD2));
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) Forearm(s, 0.09f, 0.2f, kBelt, 0.004f);
    else UpperArm(s, 0.02f, 0.08f, kTunic, 0.004f);
  });
  Legs(s, kO, C(0x7A6E5E));
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (!lower) return;
    for (int i = 0; i < 4; ++i) {
      const float a = 0.03f + 0.045f * float(i);
      s.Band({a + 0.03f, ShinBack(a + 0.03f)}, {a, ShinFront(a)}, 0.012f, C(0xC2A577));
    }
    Shin(s, 0.21f, 0.305f, kFur, 0.014f);
  });
  s.Anchor(kBoneHead, {0.0f, 0.03f}, 0);           // beard braids
  s.Anchor(kBoneHead, {0.0f, 0.06f}, 1);
  s.Anchor(kBoneUpperBack, {0.15f, -0.06f}, 2);    // fur cape
}

// ------------------------------------------------------------------ Samurai
constexpr uint32_t kLacquer = C(0x1D1C26), kArmorRed = C(0xA8232B), kLace = C(0xE0B54A), kHakama = C(0x2B3552);

void BuildSamurai(SkinBuilder& s) {
  HideHeadband(s);
  s.RecolourAll(kH, kArmorRed);
  // Neck guard, face with a red half mask, helmet with a gold crest.
  s.Part(kBoneHead, L::kUnder);
  s.Poly({{0.11f, -0.06f}, {0.04f, -0.125f}, {0.0f, -0.115f}, {0.06f, -0.05f}}, kLacquer);
  s.Band({0.075f, -0.09f}, {0.025f, -0.112f}, 0.008f, kArmorRed);
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  s.Poly({{0.02f, -0.01f}, {0.022f, 0.056f}, {0.07f, 0.064f}, {0.075f, 0.0f}}, C(0x8E1A20));
  s.Band({0.058f, 0.035f}, {0.062f, 0.062f}, 0.006f, kLinenW);
  s.Ellipse({0.098f, -0.012f}, 0.07f, 0.072f, kLacquer, 16, -1.5708f, 1.5708f);
  s.Band({0.104f, 0.04f}, {0.095f, 0.09f}, 0.012f, kLacquer);
  Spike(s, {0.15f, 0.03f}, {0.255f, -0.03f}, 0.022f, kLace);
  Spike(s, {0.15f, 0.03f}, {0.245f, 0.1f}, 0.022f, kLace);
  s.Circle({0.15f, 0.03f}, 0.016f, kLace, 10);
  // Lacquered plates laced in red on the torso, a plated skirt below.
  s.Part(kBoneUpperBack);
  for (float a : {-0.02f, 0.025f, 0.07f, 0.115f}) s.Rect(a, -0.07f, a + 0.022f, 0.05f, kArmorRed);
  s.Part(kBoneLowerBack);
  for (float a : {0.03f, 0.09f}) s.Rect(a, -0.05f, a + 0.022f, 0.052f, kArmorRed);
  s.Poly({{0.0f, -0.055f}, {-0.12f, -0.068f}, {-0.12f, 0.065f}, {0.0f, 0.055f}}, kLacquer);
  for (float a : {-0.04f, -0.08f}) s.Rect(a - 0.008f, -0.064f, a + 0.008f, 0.062f, kArmorRed);
  // Sword at the hip.
  s.Band({0.11f, 0.06f}, {-0.2f, -0.19f}, 0.02f, kBlack);
  s.Band({0.14f, 0.085f}, {0.065f, 0.025f}, 0.022f, C(0x3B2E63));
  s.Circle({0.065f, 0.025f}, 0.016f, kLace, 10);
  // Shoulder plates, wide trousers, white socks and sandals.
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Forearm(s, 0.04f, 0.2f, kLacquer, 0.003f);
    } else {
      s.Rect(0.0f, -0.05f, 0.13f, 0.05f, kLacquer);
      for (float a : {0.02f, 0.06f, 0.1f}) s.Rect(a, -0.05f, a + 0.015f, 0.05f, kArmorRed);
    }
  });
  Legs(s, kO, kHakama);
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Shin(s, -0.01f, 0.245f, kHakama, 0.02f);
      Shin(s, 0.245f, 0.3f, kLinenW, 0.0f);
      s.Rect(0.295f, -0.065f, 0.31f, 0.08f, C(0x8C6A3A));
    } else {
      s.Rect(-0.01f, -0.06f, 0.3f, 0.04f, kHakama);
    }
  });
  s.Anchor(kBoneHead, {0.05f, -0.11f}, 0);  // helmet cords
  s.Anchor(kBoneHead, {0.04f, -0.1f}, 1);
}

// ------------------------------------------------------------------- Robot
constexpr uint32_t kMetal = C(0x8E9AA7), kMetalDark = C(0x5A6470), kMetalLight = C(0xC5CED8), kCyan = C(0x52F2FF);
constexpr uint32_t kWarn = C(0xF2C230);

void BuildRobot(SkinBuilder& s) {
  HideHeadband(s);
  s.Hide("Head");
  s.RecolourAll(kH, kWarn);
  // Boxy head: visor, side bolt, antenna.
  s.Part(kBoneHead);
  s.Band({0.16f, -0.03f}, {0.215f, -0.03f}, 0.009f, kMetalDark);
  s.Poly({{0.02f, -0.08f}, {0.165f, -0.08f}, {0.172f, -0.072f}, {0.172f, 0.06f}, {0.02f, 0.06f}}, kMetal);
  s.Rect(0.02f, -0.08f, 0.05f, 0.06f, kMetalDark);
  for (float f : {-0.05f, -0.02f, 0.01f, 0.04f}) s.Rect(0.025f, f, 0.045f, f + 0.014f, kMetal);
  s.Rect(0.085f, -0.01f, 0.125f, 0.068f, kMetalDark);
  s.Rect(0.097f, 0.004f, 0.113f, 0.064f, kCyan);
  s.Circle({0.1f, -0.045f}, 0.02f, kMetalDark, 10);
  s.Circle({0.1f, -0.045f}, 0.009f, kCyan, 8);
  // Chest plate with lights, ribbed belly.
  s.Part(kBoneUpperBack);
  s.Rect(-0.01f, -0.06f, 0.14f, 0.046f, kMetalLight);
  s.Rect(0.035f, -0.005f, 0.105f, 0.04f, kMetalDark);
  s.Circle({0.05f, 0.018f}, 0.008f, C(0x3BE36A), 8);
  s.Circle({0.07f, 0.018f}, 0.008f, kWarn, 8);
  s.Circle({0.09f, 0.018f}, 0.008f, C(0xF0443A), 8);
  s.Part(kBoneLowerBack);
  for (float a : {0.03f, 0.065f, 0.1f, 0.135f}) s.Rect(a, -0.048f, a + 0.014f, 0.05f, kMetalDark);
  s.Rect(-0.005f, -0.05f, 0.02f, 0.054f, kWarn);
  // Joints, pistons, claws and big feet.
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      s.Band({0.03f, 0.0f}, {0.2f, 0.0f}, 0.01f, kMetalDark);
      s.Circle({0.0f, 0.0f}, 0.026f, kMetalDark, 10);
      s.Circle({0.0f, 0.0f}, 0.011f, kMetalLight, 8);
      s.Tri({0.22f, -0.03f}, {0.275f, -0.03f}, {0.23f, -0.005f}, kMetalDark);
      s.Tri({0.22f, 0.03f}, {0.275f, 0.035f}, {0.23f, 0.005f}, kMetalDark);
    } else {
      s.Circle({0.045f, 0.0f}, 0.03f, kMetalDark, 10);
    }
  });
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      s.Band({0.03f, 0.0f}, {0.24f, 0.0f}, 0.012f, kMetalDark);
      s.Circle({0.0f, 0.0f}, 0.032f, kMetalDark, 10);
      s.Circle({0.0f, 0.0f}, 0.013f, kMetalLight, 8);
      s.Rect(0.245f, -0.075f, 0.312f, 0.095f, kMetalDark);
      s.Rect(0.255f, 0.05f, 0.3f, 0.07f, kWarn);
    } else {
      s.Circle({0.0f, -0.01f}, 0.033f, kMetalDark, 10);
    }
  });
  s.Anchor(kBoneHead, {0.205f, -0.03f}, 0);  // antenna's springy tip
}

// -------------------------------------------------------------------- Chef
constexpr uint32_t kWhite = C(0xF7F7F2), kWhiteShade = C(0xD8D8D0), kNeckRed = C(0xD93A2E);

void BuildChef(SkinBuilder& s) {
  HideHeadband(s);
  s.RecolourAll(kH, kNeckRed);
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  s.Circle({0.078f, 0.036f}, 0.012f, C(0xEE9A8A), 8);  // rosy cheek
  // Curly moustache.
  s.Poly({{0.06f, 0.03f}, {0.068f, 0.07f}, {0.05f, 0.075f}, {0.048f, 0.035f}}, kBlack);
  s.Arc({0.065f, 0.02f}, 0.006f, 0.014f, 1.2f, 4.6f, kBlack, 6);
  // Toque: band and a puffy top with folds.
  s.Rect(0.105f, -0.072f, 0.15f, 0.05f, kWhite);
  s.Ellipse({0.205f, -0.012f}, 0.065f, 0.082f, kWhite, 18);
  s.Circle({0.25f, -0.05f}, 0.045f, kWhite, 14);
  s.Circle({0.255f, 0.02f}, 0.045f, kWhite, 14);
  for (float f : {-0.045f, -0.01f, 0.025f}) s.Band({0.15f, f}, {0.255f, f * 1.2f}, 0.006f, kWhiteShade);
  s.Rect(0.105f, -0.072f, 0.115f, 0.05f, kWhiteShade);
  // Double-breasted jacket, neckerchief, apron.
  s.Part(kBoneUpperBack);
  for (float a : {0.02f, 0.06f, 0.1f}) {
    s.Circle({a, 0.008f}, 0.007f, kBlack, 6);
    s.Circle({a, 0.034f}, 0.007f, kBlack, 6);
  }
  s.Poly({{0.13f, -0.02f}, {0.165f, -0.01f}, {0.16f, 0.055f}, {0.11f, 0.04f}}, kH);
  s.Part(kBoneLowerBack);
  s.Rect(-0.005f, -0.05f, 0.02f, 0.054f, kWhiteShade);
  s.Rect(-0.01f, 0.0f, 0.06f, 0.06f, kWhite);
  Legs(s, kO, C(0x3C3C3C));
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      for (float a : {0.03f, 0.09f, 0.15f, 0.21f}) s.Band({a, ShinBack(a)}, {a, ShinFront(a)}, 0.012f, C(0x8C8C8C));
      Shin(s, 0.255f, 0.305f, kBlack, 0.008f);
    } else {
      for (float a : {0.04f, 0.12f, 0.2f, 0.28f}) s.Rect(a - 0.006f, -0.04f, a + 0.006f, 0.021f, C(0x8C8C8C));
      s.Rect(-0.01f, 0.0f, 0.24f, 0.034f, kWhite);  // apron
    }
  });
  // A wooden spoon in the near hand.
  s.Part(kBoneLowerRightArm);
  s.Band({0.17f, 0.0f}, {0.38f, 0.0f}, 0.012f, C(0xC08A4E));
  s.Ellipse({0.4f, 0.0f}, 0.032f, 0.022f, C(0xC08A4E), 10);
  s.Anchor(kBoneUpperBack, {0.13f, 0.045f}, 0);  // neckerchief tip
}

// ------------------------------------------------------------- Deep-sea diver
constexpr uint32_t kBrass = C(0xC9973A), kBrassDark = C(0x8E6420), kBrassLight = C(0xF0C46A), kGlass = C(0x2F5F6E);
constexpr uint32_t kCanvas = C(0x9A8F76), kCanvasDark = C(0x6E6552), kLead = C(0x3E4246);

void Porthole(SkinBuilder& s, Vec2 c, float r) {
  s.Circle(c, r, kBrassDark, 14);
  s.Circle(c, r * 0.72f, kGlass, 14);
  s.Circle({c.x + r * 0.25f, c.y + r * 0.25f}, r * 0.2f, C(0x9FD6E0), 8);
}

void BuildDiver(SkinBuilder& s) {
  HideHeadband(s);
  s.Hide("Head");
  s.RecolourAll(kH, kLead);
  // Brass helmet with three portholes.
  s.Part(kBoneHead);
  s.Circle({0.08f, -0.012f}, 0.098f, kBrass, 22);
  s.Arc({0.08f, -0.012f}, 0.085f, 0.098f, 2.6f, 3.7f, kBrassLight, 6);
  Porthole(s, {0.1f, 0.045f}, 0.042f);
  s.Band({0.1f, 0.006f}, {0.1f, 0.084f}, 0.006f, kBrassDark);
  Porthole(s, {0.165f, -0.012f}, 0.022f);
  Porthole(s, {0.085f, -0.055f}, 0.026f);
  s.Rect(0.06f, -0.12f, 0.1f, -0.095f, kBrassDark);
  // Breastplate collar with bolts.
  s.Part(kBoneUpperBack, L::kOver, "Lower Back");
  s.Ellipse({0.145f, -0.012f}, 0.045f, 0.1f, kBrass, 16);
  for (float f : {-0.08f, -0.04f, 0.0f, 0.04f}) s.Circle({0.115f, f + 0.012f}, 0.007f, kBrassDark, 6);
  // Weight belt, gloves, patched knees, lead boots.
  s.Part(kBoneLowerBack);
  s.Rect(-0.005f, -0.054f, 0.04f, 0.058f, kLead);
  for (float f : {-0.03f, 0.01f}) s.Rect(0.0f, f, 0.035f, f + 0.025f, C(0x666B72));
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) Forearm(s, 0.17f, 0.255f, C(0x5A4A3A), 0.006f);
  });
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      s.Circle({0.0f, 0.01f}, 0.03f, kCanvasDark, 10);
      Shin(s, 0.19f, 0.31f, kLead, 0.016f);
      s.Rect(0.27f, 0.05f, 0.31f, 0.1f, kBrass);
    }
  });
  s.Anchor(kBoneHead, {0.075f, -0.1f}, 0);  // air hose
}

// ------------------------------------------------------------- Masked hero
constexpr uint32_t kHeroSuit = C(0x168A8C), kHeroCape = C(0xF26A1F), kHeroGold = C(0xF7D24A), kHair = C(0x2A1C14);

void BuildMaskedHero(SkinBuilder& s) {
  HideHeadband(s);
  s.RecolourAll(kH, kHeroGold);
  // Collar of the cape behind the neck.
  s.Part(kBoneUpperBack, L::kUnder);
  s.Tri({0.12f, -0.07f}, {0.2f, -0.1f}, {0.15f, -0.02f}, kHeroCape);
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  s.Poly({{0.03f, 0.03f}, {0.03f, 0.058f}, {0.06f, 0.06f}, {0.05f, 0.02f}}, kSkin);  // square chin
  s.Ellipse({0.105f, -0.03f}, 0.045f, 0.06f, kHair, 14, -1.9f, 1.4f);
  s.Tri({0.12f, 0.025f}, {0.15f, 0.06f}, {0.11f, 0.05f}, kHair);
  s.Poly({{0.08f, -0.06f}, {0.105f, -0.055f}, {0.112f, 0.06f}, {0.08f, 0.065f}}, C(0x111418));  // mask
  s.Ellipse({0.095f, 0.032f}, 0.009f, 0.012f, kWhite, 8);
  // Emblem: a comet in a circle. Belt, gloves, boots.
  s.Part(kBoneUpperBack);
  s.Circle({0.07f, -0.005f}, 0.04f, kHeroCape, 16);
  s.Circle({0.08f, 0.01f}, 0.013f, kWhite, 10);
  s.Tri({0.088f, 0.0f}, {0.04f, -0.03f}, {0.072f, 0.018f}, kWhite);
  s.Part(kBoneLowerBack);
  s.Rect(-0.005f, -0.05f, 0.026f, 0.054f, kHeroGold);
  s.Rect(-0.002f, 0.03f, 0.023f, 0.058f, kHeroCape);
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Forearm(s, 0.15f, 0.255f, kHeroCape, 0.006f);
      s.Tri({0.15f, ArmBack(0.15f) - 0.006f}, {0.11f, ArmBack(0.11f) - 0.012f}, {0.17f, ArmBack(0.17f) - 0.008f}, kHeroCape);
    }
  });
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Shin(s, 0.15f, 0.305f, kHeroCape, 0.008f);
      s.Band({0.15f, ShinBack(0.15f) - 0.008f}, {0.15f, ShinFront(0.15f) + 0.008f}, 0.01f, kHeroGold);
    }
  });
  s.Anchor(kBoneUpperBack, {0.15f, -0.045f}, 0);  // cape
}

// ----------------------------------------------------------------- Vampire
constexpr uint32_t kPale = C(0xD7DEE0), kPaleShade = C(0xB4BEC2), kCapeBlack = C(0x17141C), kLining = C(0xA3121F);

void BuildVampire(SkinBuilder& s) {
  HideHeadband(s);
  s.RecolourAll(kH, kLining);
  // Tall collar behind the head.
  s.Part(kBoneUpperBack, L::kUnder);
  s.Poly({{0.12f, -0.07f}, {0.3f, -0.13f}, {0.23f, -0.02f}, {0.15f, 0.0f}}, kCapeBlack);
  s.Poly({{0.13f, -0.06f}, {0.27f, -0.11f}, {0.21f, -0.03f}}, kLining);
  NewHead(s, kPale);
  Face(s, kPale, kPaleShade, C(0xD3192A));
  s.Tri({0.06f, -0.04f}, {0.115f, -0.055f}, {0.07f, -0.02f}, kPaleShade);  // pointed ear
  s.Ellipse({0.1f, -0.02f}, 0.045f, 0.065f, C(0x0E0D12), 16, -1.9f, 1.5f);  // hair
  s.Tri({0.11f, 0.02f}, {0.085f, 0.05f}, {0.125f, 0.05f}, C(0x0E0D12));     // widow's peak
  s.Band({0.106f, 0.014f}, {0.104f, 0.045f}, 0.008f, C(0x0E0D12));          // brow
  s.Band({0.045f, 0.03f}, {0.048f, 0.058f}, 0.005f, C(0x3A0A10));           // mouth
  s.Tri({0.044f, 0.044f}, {0.044f, 0.054f}, {0.025f, 0.05f}, kWhite);       // fang
  // Black suit, red waistcoat, white shirt front with a red gem.
  s.Part(kBoneUpperBack);
  s.Poly({{0.06f, 0.0f}, {0.155f, 0.01f}, {0.15f, 0.05f}, {0.06f, 0.048f}}, kWhite);
  s.Circle({0.14f, 0.035f}, 0.011f, kLining, 8);
  s.Rect(-0.04f, 0.015f, 0.06f, 0.048f, kLining);
  s.Anchor(kBoneUpperBack, {0.15f, -0.05f}, 0);  // cape lining
  s.Anchor(kBoneUpperBack, {0.15f, -0.055f}, 1); // cape
}

// --------------------------------------------------------------- Scarecrow
constexpr uint32_t kBurlap = C(0xB8975E), kBurlapDark = C(0x7E6334), kStraw = C(0xEACB5C), kStrawDark = C(0xC9A43B);
constexpr uint32_t kPlaid = C(0x3F6FA8), kPlaidDark = C(0x284A75), kPatch = C(0xC8553A), kOveralls = C(0x6B5233);

void StrawTuft(SkinBuilder& s, Vec2 at, float dir_a, float spread, float len, int n) {
  for (int i = 0; i < n; ++i) {
    const float a = dir_a + spread * (float(i) / float(n - 1) - 0.5f);
    Spike(s, at, {at.x + std::cos(a) * len, at.y + std::sin(a) * len}, 0.016f, (i & 1) ? kStrawDark : kStraw);
  }
}

void BuildScarecrow(SkinBuilder& s) {
  HideHeadband(s);
  Torso(s, kO, kPlaid);
  Arms(s, kO, kPlaid);
  s.RecolourAll(kH, kStraw);
  // Straw at the neck, sack head with stitched eyes and mouth, floppy hat.
  s.Part(kBoneHead, L::kUnder);
  StrawTuft(s, {0.02f, -0.01f}, kPi, 2.2f, 0.06f, 6);
  NewHead(s, kBurlap, {0.078f, -0.012f}, 0.066f, 0.06f);
  s.Band({0.085f, 0.02f}, {0.105f, 0.04f}, 0.006f, kBlack);
  s.Band({0.085f, 0.04f}, {0.105f, 0.02f}, 0.006f, kBlack);
  s.Tri({0.075f, 0.045f}, {0.065f, 0.072f}, {0.06f, 0.045f}, kPatch);
  s.Stroke({{0.045f, -0.005f}, {0.035f, 0.02f}, {0.04f, 0.045f}}, 0.006f, 0.006f, kBlack);
  for (float f : {0.0f, 0.02f, 0.04f}) s.Band({0.03f, f}, {0.05f, f + 0.004f}, 0.004f, kBlack);
  s.Band({0.03f, -0.07f}, {0.045f, 0.05f}, 0.008f, kBurlapDark);  // tied at the neck
  StrawTuft(s, {0.13f, -0.07f}, kPi * 0.85f, 1.0f, 0.07f, 4);
  s.Poly({{0.12f, -0.165f}, {0.135f, -0.17f}, {0.14f, -0.06f}, {0.14f, 0.07f}, {0.12f, 0.135f}, {0.1f, 0.13f}, {0.11f, 0.06f},
          {0.105f, -0.08f}},
         C(0xE3BF5F));  // brim
  s.Poly({{0.12f, -0.07f}, {0.2f, -0.06f}, {0.215f, -0.02f}, {0.2f, 0.0f}, {0.21f, 0.04f}, {0.12f, 0.05f}}, C(0xE3BF5F));
  s.Rect(0.125f, -0.068f, 0.145f, 0.05f, kPatch);
  s.Rect(0.16f, -0.04f, 0.185f, -0.015f, C(0x8EA65A));
  // Plaid shirt, patches, rope belt, overalls, straw at the wrists and ankles.
  s.Part(kBoneUpperBack);
  for (float f : {-0.04f, 0.0f, 0.035f}) s.Rect(-0.045f, f, 0.15f, f + 0.01f, kPlaidDark);
  for (float a : {0.0f, 0.06f, 0.12f}) s.Rect(a, -0.066f, a + 0.01f, 0.046f, kPlaidDark);
  s.Rect(0.02f, -0.055f, 0.06f, -0.02f, kPatch);
  s.Part(kBoneLowerBack);
  s.Rect(0.0f, -0.05f, 0.11f, 0.054f, kOveralls);
  s.Rect(0.11f, 0.0f, 0.168f, 0.04f, kOveralls);
  s.Rect(0.0f, -0.052f, 0.018f, 0.056f, kStraw);
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      StrawTuft(s, {0.21f, 0.0f}, 0.0f, 2.0f, 0.065f, 5);
      Forearm(s, 0.0f, 0.205f, kPlaid, 0.003f);
      s.Rect(0.06f, -0.025f, 0.1f, 0.02f, C(0x8EA65A));
      for (float a : {0.04f, 0.14f}) Forearm(s, a, a + 0.01f, kPlaidDark, 0.003f);
    }
  });
  Legs(s, kO, kOveralls);
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      StrawTuft(s, {0.26f, 0.0f}, 0.0f, 2.6f, 0.06f, 6);
      Shin(s, 0.0f, 0.255f, kOveralls, 0.004f);
      s.Rect(0.02f, -0.02f, 0.07f, 0.03f, kPatch);
    }
  });
  s.Anchor(kBoneLowerLeftArm, {0.22f, 0.0f}, 0);   // loose straw
  s.Anchor(kBoneLowerRightArm, {0.22f, 0.0f}, 1);
}

// ------------------------------------------------------------------- Alien
constexpr uint32_t kAlienGreen = C(0x86D94A), kAlienDark = C(0x5FA832), kSilverSuit = C(0xC9D1DB), kAlienPurple = C(0x8A4FD8);

void BuildAlien(SkinBuilder& s) {
  HideHeadband(s);
  s.Hide("Head");
  s.RecolourAll(kH, kAlienPurple);
  // Big bulb of a head, almond eye, narrow chin.
  s.Part(kBoneHead);
  s.Poly({{0.0f, 0.0f}, {0.07f, 0.055f}, {0.08f, -0.06f}}, kAlienGreen);
  s.Ellipse({0.115f, -0.01f}, 0.105f, 0.08f, kAlienGreen, 22);
  s.Arc({0.115f, -0.01f}, 0.07f, 0.08f, 3.6f, 4.6f, kAlienDark, 6);
  s.Poly({{0.1f, 0.012f}, {0.125f, 0.03f}, {0.13f, 0.068f}, {0.11f, 0.075f}, {0.09f, 0.055f}}, C(0x0E0E14));
  s.Circle({0.12f, 0.055f}, 0.007f, kWhite, 6);
  s.Band({0.045f, 0.045f}, {0.05f, 0.062f}, 0.004f, kAlienDark);
  // Silver suit with a purple collar, orbit emblem, glowing buckle.
  s.Part(kBoneUpperBack, L::kOver, "Lower Back");
  s.Ellipse({0.155f, -0.01f}, 0.018f, 0.07f, kAlienPurple, 12);
  s.Part(kBoneUpperBack);
  s.Arc({0.07f, -0.005f}, 0.026f, 0.034f, 0.0f, 6.2832f, kAlienPurple, 14);
  s.Circle({0.07f, -0.005f}, 0.012f, kAlienGreen, 10);
  s.Part(kBoneLowerBack);
  s.Rect(-0.005f, -0.05f, 0.024f, 0.054f, kAlienPurple);
  s.Rect(0.0f, 0.028f, 0.02f, 0.058f, C(0x7CFF8A));
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Forearm(s, 0.2f, 0.26f, kAlienGreen, 0.002f);
      Forearm(s, 0.18f, 0.205f, kAlienPurple, 0.006f);
    }
  });
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) Shin(s, 0.18f, 0.305f, kAlienPurple, 0.008f);
  });
  s.Anchor(kBoneHead, {0.2f, -0.03f}, 0);  // antennae
  s.Anchor(kBoneHead, {0.205f, -0.07f}, 1);
}

// ------------------------------------------------------------- Punk rocker
constexpr uint32_t kMohawk = C(0xFF2E9A), kMohawkDark = C(0xB0186A), kJacket = C(0x1A1A1E), kStud = C(0xD8DCE2);
constexpr uint32_t kJeans = C(0x4D6FA8), kJeansLight = C(0xA6BEE2);

void BuildPunk(SkinBuilder& s) {
  HideHeadband(s);
  s.RecolourAll(kH, kStud);
  Torso(s, kO, kJacket);
  Arms(s, kO, kJacket);
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  s.Ellipse({0.1f, -0.03f}, 0.035f, 0.045f, kSkinShade, 12);  // shaved sides
  s.Band({0.1f, 0.03f}, {0.11f, 0.04f}, 0.006f, kBlack);       // eyeliner
  s.Arc({0.072f, 0.062f}, 0.006f, 0.01f, -1.6f, 1.6f, kStud, 6); // nose ring
  s.Circle({0.06f, -0.035f}, 0.005f, kStud, 6);
  // Mohawk: a row of spikes over the crown.
  for (int i = 0; i < 6; ++i) {
    const float f = -0.07f + 0.024f * float(i), a = 0.13f - 0.004f * std::fabs(float(i) - 2.5f);
    Spike(s, {a, f}, {a + 0.11f - 0.008f * std::fabs(float(i) - 2.0f), f - 0.035f}, 0.03f, (i & 1) ? kMohawkDark : kMohawk);
  }
  // Leather jacket: popped collar, zip, studs. Ripped jeans, big boots.
  s.Part(kBoneUpperBack, L::kOver, "Lower Back");
  s.Poly({{0.135f, -0.07f}, {0.2f, -0.08f}, {0.17f, -0.02f}, {0.14f, -0.02f}}, kJacket);
  s.Part(kBoneUpperBack);
  s.Band({0.155f, 0.03f}, {0.0f, 0.04f}, 0.006f, kStud);
  s.Poly({{0.155f, 0.04f}, {0.1f, 0.05f}, {0.13f, 0.015f}}, C(0x2E2E34));
  s.Part(kBoneLowerBack);
  s.Rect(-0.005f, -0.05f, 0.024f, 0.054f, C(0x111113));
  s.Rect(-0.002f, 0.025f, 0.02f, 0.055f, kStud);
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Forearm(s, 0.175f, 0.215f, C(0x111113), 0.007f);
      for (float f : {-0.03f, 0.0f, 0.03f}) s.Tri({0.19f, f - 0.006f}, {0.19f, f + 0.006f}, {0.205f, f}, kStud);
    } else {
      for (float a : {0.06f, 0.09f, 0.12f}) s.Circle({a, 0.0f}, 0.006f, kStud, 6);
    }
  });
  Legs(s, kO, kJeans);
  EachLeg(s, L::kOver, [&](uint32_t b, bool lower) {
    if (lower) {
      s.Rect(0.01f, -0.01f, 0.05f, 0.03f, kJeansLight);
      for (float a : {0.018f, 0.03f, 0.042f}) s.Band({a, -0.01f}, {a, 0.03f}, 0.003f, kWhite);
      Shin(s, 0.13f, 0.3f, kJacket, 0.01f);
      for (float a : {0.15f, 0.18f, 0.21f}) s.Band({a, ShinFront(a) - 0.01f}, {a + 0.012f, ShinFront(a) + 0.01f}, 0.005f, kWhite);
      Shin(s, 0.29f, 0.315f, C(0x3A3A3A), 0.012f);
    } else if (b == kBoneUpperRightLeg) {
      s.Rect(0.12f, -0.03f, 0.17f, 0.015f, kJeansLight);
    }
  });
  s.Anchor(kBoneLowerBack, {0.0f, -0.03f}, 0);  // wallet chain
}

// -------------------------------------------------------------- Lumberjack
constexpr uint32_t kPlaidRed = C(0xB3262A), kPlaidMid = C(0x6E1216), kPlaidBlack = C(0x1A0C0E), kBeardL = C(0x6B3F1E);
constexpr uint32_t kBeanie = C(0x2F5A3A), kBeanieLight = C(0x3F7A4E), kSusp = C(0x4A2E18), kBootL = C(0x6A4226);

void Plaid(SkinBuilder& s, float a0, float a1, float f0, float f1, float step) {
  for (float a = a0 + step * 0.3f; a < a1; a += step) s.Rect(a, f0, a + step * 0.35f, f1, kPlaidMid);
  for (float f = f0 + step * 0.3f; f < f1; f += step) {
    s.Rect(a0, f, a1, f + step * 0.35f, kPlaidMid);
    for (float a = a0 + step * 0.3f; a < a1; a += step) s.Rect(a, f, a + step * 0.35f, f + step * 0.35f, kPlaidBlack);
  }
}

void BuildLumberjack(SkinBuilder& s) {
  HideHeadband(s);
  Torso(s, kO, kPlaidRed);
  Arms(s, kO, kPlaidRed);
  s.RecolourAll(kH, kSusp);
  // Axe on the back.
  s.Part(kBoneUpperBack, L::kUnder);
  s.Band({-0.12f, -0.04f}, {0.26f, -0.1f}, 0.02f, C(0xA0703C));
  s.Poly({{0.22f, -0.09f}, {0.245f, -0.165f}, {0.29f, -0.17f}, {0.275f, -0.095f}}, C(0xA9B0B8));
  // Face, bushy beard, green beanie with a pom-pom.
  NewHead(s, kSkin);
  Face(s, kSkin, kSkinShade, kBlack);
  s.Ellipse({0.105f, -0.012f}, 0.062f, 0.064f, kBeanie, 16, -1.5708f, 1.5708f);
  s.Rect(0.1f, -0.078f, 0.128f, 0.054f, kBeanieLight);
  s.Circle({0.168f, -0.035f}, 0.024f, kBeanieLight, 10);
  s.Part(kBoneHead, L::kOver, "Lower Back");
  s.Poly({{0.07f, -0.035f}, {0.075f, 0.02f}, {0.06f, 0.068f}, {0.0f, 0.075f}, {-0.05f, 0.05f}, {-0.03f, 0.0f}, {0.02f, -0.04f}}, kBeardL);
  s.Circle({-0.04f, 0.035f}, 0.02f, kBeardL, 8);
  s.Circle({0.0f, 0.065f}, 0.018f, kBeardL, 8);
  // Flannel plaid, suspenders.
  s.Part(kBoneUpperBack);
  Plaid(s, -0.045f, 0.15f, -0.066f, 0.046f, 0.04f);
  s.Band({0.16f, -0.045f}, {-0.05f, -0.035f}, 0.012f, kSusp);
  s.Band({0.16f, 0.03f}, {-0.05f, 0.032f}, 0.012f, kSusp);
  s.Part(kBoneLowerBack);
  Plaid(s, 0.06f, 0.165f, -0.046f, 0.048f, 0.04f);
  s.Rect(0.0f, -0.05f, 0.06f, 0.054f, C(0x3E5A86));
  s.Band({0.17f, -0.035f}, {0.0f, -0.035f}, 0.012f, kSusp);
  s.Band({0.17f, 0.032f}, {0.0f, 0.032f}, 0.012f, kSusp);
  EachArm(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      for (float a : {0.05f, 0.13f}) Forearm(s, a, a + 0.016f, kPlaidMid, 0.0f);
      Forearm(s, 0.17f, 0.195f, kPlaidBlack, 0.004f);
    } else {
      for (float a : {0.08f, 0.15f}) UpperArm(s, a, a + 0.016f, kPlaidMid, 0.0f);
    }
  });
  Legs(s, kO, C(0x3E5A86));
  EachLeg(s, L::kOver, [&](uint32_t, bool lower) {
    if (lower) {
      Shin(s, 0.19f, 0.22f, C(0x6E8BB8), 0.012f);
      Shin(s, 0.22f, 0.31f, kBootL, 0.012f);
      for (float a : {0.235f, 0.26f}) s.Band({a, ShinFront(a)}, {a + 0.01f, ShinFront(a) + 0.012f}, 0.005f, C(0xE6D5A8));
    }
  });
}

DangleSpec Tassel() {
  DangleSpec d;
  d.segments = 3, d.length = 0.085f, d.width0 = 0.014f, d.width1 = 0.006f, d.colour = kLeatherLight;
  d.rest = {0.6f, -1.0f}, d.stiffness = 0.02f, d.gravity = 1.0f, d.drag = 0.9f;
  return d;
}

}  // namespace

const std::vector<ThemedSkin>& ThemedSkins() {
  static const std::vector<ThemedSkin> skins = [] {
    std::vector<ThemedSkin> v;
    {
      DangleSpec head;
      head.segments = 7, head.length = 0.36f, head.width0 = 0.026f, head.width1 = 0.018f, head.colour = kLinenDark;
      head.rest = {-0.15f, -1.0f}, head.stiffness = 0.015f, head.gravity = 0.5f;
      DangleSpec arm = head;
      arm.segments = 4, arm.length = 0.16f, arm.width0 = 0.018f, arm.width1 = 0.012f, arm.rest = {1, -0.2f};
      DangleSpec leg = arm;
      leg.length = 0.13f, leg.rest = {0.4f, -1.0f}, leg.front = true;
      DangleSpec back = arm;
      back.length = 0.12f, back.rest = {-0.3f, -1.0f}, back.colour = kLinenShade;
      v.push_back({"Mummy", "Mummy", {200, 190, 160}, {220, 210, 178}, {190, 178, 142}, TrailStyle::kSandstorm, BuildMummy,
                   {head, arm, leg, back}});
    }
    {
      DangleSpec tail;
      tail.segments = 4, tail.length = 0.13f, tail.width0 = 0.03f, tail.width1 = 0.008f, tail.colour = C(0xB42828);
      tail.rest = {-0.4f, -1.0f}, tail.stiffness = 0.02f, tail.gravity = 0.8f;
      DangleSpec near = Tassel();
      near.front = true;
      v.push_back({"Cowboy", "Cowboy", {180, 40, 40}, {62, 92, 140}, {92, 58, 30}, TrailStyle::kHorseshoes, BuildCowboy,
                   {Tassel(), Tassel(), Tassel(), near, near, near, tail}});
    }
    auto spec = [](uint8_t segs, float len, float w0, float w1, uint32_t c, Vec2 rest, float stiff, float grav) {
      DangleSpec d;
      d.segments = segs, d.length = len, d.width0 = w0, d.width1 = w1, d.colour = c, d.rest = rest;
      d.stiffness = stiff, d.gravity = grav;
      return d;
    };
    {
      DangleSpec tether = spec(6, 0.26f, 0.016f, 0.016f, kSuitShade, {-1, -0.5f}, 0.02f, 0.35f);
      tether.colour2 = kOrange, tether.bands = 1;
      v.push_back({"Astronaut", "Astronaut", {240, 122, 30}, {236, 239, 242}, {195, 201, 210}, TrailStyle::kRocket,
                   BuildAstronaut, {tether}});
    }
    {
      DangleSpec tail = spec(4, 0.2f, 0.05f, 0.045f, kCoat, {-1, -0.25f}, 0.05f, 1.0f);
      DangleSpec tail2 = tail;
      tail2.colour = kCoatDark, tail2.rest = {-1, -0.1f};
      v.push_back({"Pirate", "Pirate", {179, 32, 42}, {107, 90, 72}, {241, 235, 221}, TrailStyle::kDoubloons, BuildPirate,
                   {tail2, tail, [&] { DangleSpec d = spec(4, 0.12f, 0.024f, 0.02f, kSash, {-1, 0.3f}, 0.03f, 1.0f); d.front = true; return d; }()}});
    }
    {
      DangleSpec plume = spec(5, 0.2f, 0.026f, 0.01f, C(0xD62433), {1, -0.9f}, 0.14f, 0.35f);
      plume.bulge = 0.03f;
      v.push_back({"Knight", "Knight", {115, 123, 135}, {183, 189, 199}, {42, 75, 156}, TrailStyle::kForgeSparks, BuildKnight,
                   {plume, spec(7, 0.44f, 0.08f, 0.12f, C(0x8E1B24), {-1, -0.35f}, 0.03f, 1.0f)}});
    }
    v.push_back({"Wizard", "Wizard", {221, 169, 51}, {61, 44, 128}, {221, 169, 51}, TrailStyle::kRunes, BuildWizard,
                 {spec(3, 0.09f, 0.03f, 0.006f, kHatBlue, {0.3f, -1}, 0.06f, 0.9f)}});
    {
      DangleSpec braid = spec(4, 0.1f, 0.02f, 0.014f, kGinger, {-1, 0.25f}, 0.05f, 1.0f);
      braid.colour2 = C(0xC9CCD2), braid.knob = 0.012f, braid.front = true;
      v.push_back({"Viking", "Viking", {78, 107, 58}, {78, 107, 58}, {107, 74, 46}, TrailStyle::kFrost, BuildViking,
                   {braid, braid, spec(5, 0.26f, 0.09f, 0.1f, kFur, {-1, -0.3f}, 0.04f, 1.0f)}});
    }
    {
      DangleSpec cord = spec(4, 0.13f, 0.012f, 0.012f, C(0xB8306E), {-1, -0.4f}, 0.03f, 1.0f);
      cord.colour2 = kLace, cord.knob = 0.01f;
      v.push_back({"Samurai", "Samurai", {168, 35, 43}, {29, 28, 38}, {168, 35, 43}, TrailStyle::kSakura, BuildSamurai,
                   {cord, cord}});
    }
    {
      DangleSpec tip = spec(2, 0.05f, 0.008f, 0.008f, kMetalDark, {1, 0}, 0.35f, 0.3f);
      tip.colour2 = C(0xF0443A), tip.knob = 0.016f;
      v.push_back({"Robot", "Robot", {242, 194, 48}, {142, 154, 167}, {82, 242, 255}, TrailStyle::kGears, BuildRobot, {tip}});
    }
    {
      DangleSpec tip = spec(3, 0.08f, 0.035f, 0.006f, kNeckRed, {-1, 0.5f}, 0.04f, 1.0f);
      tip.front = true;
      v.push_back({"Chef", "Chef", {217, 58, 46}, {247, 247, 242}, {216, 216, 208}, TrailStyle::kFoodFight, BuildChef, {tip}});
    }
    {
      DangleSpec hose = spec(7, 0.34f, 0.022f, 0.022f, C(0x2E3236), {-1, -0.6f}, 0.02f, 1.0f);
      hose.colour2 = C(0x4A5056), hose.bands = 1;
      v.push_back({"Deep-Sea Diver", "Diver", {62, 66, 70}, {154, 143, 118}, {201, 151, 58}, TrailStyle::kDeepSea, BuildDiver,
                   {hose}});
    }
    v.push_back({"Masked Hero", "MaskedHero", {247, 210, 74}, {22, 138, 140}, {247, 210, 74}, TrailStyle::kKapow,
                 BuildMaskedHero, {spec(7, 0.46f, 0.1f, 0.15f, kHeroCape, {-1, -0.3f}, 0.025f, 1.0f)}});
    v.push_back({"Vampire", "Vampire", {163, 18, 31}, {30, 28, 36}, {163, 18, 31}, TrailStyle::kBats, BuildVampire,
                 {spec(7, 0.48f, 0.1f, 0.15f, kLining, {-1, -0.4f}, 0.02f, 1.0f),
                  spec(7, 0.46f, 0.11f, 0.15f, kCapeBlack, {-1, -0.35f}, 0.035f, 1.0f)}});
    {
      DangleSpec straw = spec(3, 0.07f, 0.012f, 0.004f, kStraw, {1, 0}, 0.03f, 1.0f);
      DangleSpec near = straw;
      near.front = true;
      v.push_back({"Scarecrow", "Scarecrow", {234, 203, 92}, {63, 111, 168}, {200, 85, 58}, TrailStyle::kHarvest,
                   BuildScarecrow, {straw, near}});
    }
    {
      DangleSpec ant = spec(3, 0.1f, 0.008f, 0.006f, kAlienGreen, {1, -0.35f}, 0.22f, 0.25f);
      ant.colour2 = kAlienPurple, ant.knob = 0.018f;
      DangleSpec ant2 = ant;
      ant2.rest = {1, -0.8f}, ant2.colour = kAlienDark;
      v.push_back({"Alien", "Alien", {138, 79, 216}, {201, 209, 219}, {138, 79, 216}, TrailStyle::kUfo, BuildAlien,
                   {ant, ant2}});
    }
    {
      DangleSpec chain = spec(4, 0.13f, 0.01f, 0.01f, kStud, {-1, 0.1f}, 0.02f, 1.2f);
      chain.colour2 = C(0x8A9098), chain.bands = 1, chain.front = true;
      v.push_back({"Punk Rocker", "Punk", {216, 220, 226}, {26, 26, 30}, {232, 227, 216}, TrailStyle::kThunder, BuildPunk,
                   {chain}});
    }
    v.push_back({"Lumberjack", "Lumberjack", {74, 46, 24}, {179, 38, 42}, {230, 213, 168}, TrailStyle::kWoodChips,
                 BuildLumberjack, {}});
    return v;
  }();
  return skins;
}

const DangleSpec* DangleFor(uint32_t id) {
  const auto& list = ThemedSkins();
  const uint32_t skin = id / 12, local = id % 12;
  if (skin >= list.size() || local >= list[skin].dangles.size()) return nullptr;
  return &list[skin].dangles[local];
}

std::string ThemedSkinsCostumesText() {
  std::string out = "\r\n--NPlusRecomp themed skins\r\n";
  const auto& list = ThemedSkins();
  for (size_t i = 0; i < list.size(); ++i) {
    const ThemedSkin& s = list[i];
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "--Codename: %s\r\n{\r\n\tid=%u\r\n\tname=%u\r\n\tchar=\"DATA:Characters/NPlusSkin_%s.nchar\"\r\n"
                  "\theadband_r=%u\r\n\theadband_g=%u\r\n\theadband_b=%u\r\n"
                  "\toutfit_r=%u\r\n\toutfit_g=%u\r\n\toutfit_b=%u\r\n"
                  "\tvest_r=%u\r\n\tvest_g=%u\r\n\tvest_b=%u\r\n}\r\n\r\n",
                  s.name, unsigned(kThemedFirstId + i), unsigned(kStrThemedFirstName + i), s.file, s.headband[0],
                  s.headband[1], s.headband[2], s.outfit[0], s.outfit[1], s.outfit[2], s.vest[0], s.vest[1], s.vest[2]);
    out += buf;
  }
  return out;
}

int ThemedSkinForPath(const std::string& path) {
  std::string p = path;
  for (char& c : p) c = char(std::tolower(static_cast<unsigned char>(c)));
  const size_t at = p.find("nplusskin_");
  if (at == std::string::npos) return -1;
  const std::string rest = p.substr(at + 10);
  const auto& list = ThemedSkins();
  for (size_t i = 0; i < list.size(); ++i) {
    std::string f = list[i].file;
    for (char& c : f) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (rest == f + ".nchar") return int(i);
  }
  return -1;
}

bool BuildThemedSkin(int index, const std::vector<uint8_t>& ninja, std::vector<uint8_t>& out) {
  const auto& list = ThemedSkins();
  if (index < 0 || size_t(index) >= list.size()) return false;
  Nchar n;
  if (!n.Parse(ninja)) return false;
  {
    SkinBuilder b(n, index);
    list[size_t(index)].build(b);
    b.SkinTag();
  }
  out = n.Write();
  return true;
}

}  // namespace nplus::mods
