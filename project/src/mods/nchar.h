// Reads and writes the game's character files (.nchar), so themed skins can be
// built at run time from the player's own Ninja.nchar.
//
// Layout (big-endian):
//   "CHAR", u32 version, u32 bone count,
//   bones: i32 parent, str name, u32 child count, u32 children[],
//   u32 bone count, then per bone f32 length, f32 angle (rest pose),
//   animations (kept as they are),
//   u32 part count, parts:
//     u32 1, f32 m00 m01 m10 m11 (part -> bone rotation), f32 tx ty, f32 sx sy,
//     u32 bone, u8 flags[4], str name,
//     u32 point count, f32 x y per point (part space),
//     u32 triangle count, per triangle u32 a b c + colour (A R G B bytes).
//   str: u8 length + characters.
// Triangle colours ff00ff00 / ff0000ff / ffff0000 take the costume's outfit,
// vest and headband colours; anything else is drawn as is.
//
// In bone space x runs along the bone from its joint, y across it.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace nplus::mods {

inline constexpr uint32_t kSlotOutfit = 0xFF00FF00u;
inline constexpr uint32_t kSlotVest = 0xFF0000FFu;
inline constexpr uint32_t kSlotHeadband = 0xFFFF0000u;

// Bones of Ninja.nchar.
enum NinjaBone : uint32_t {
  kBoneRoot, kBonePelvis, kBoneUpperRightLeg, kBoneLowerRightLeg, kBoneUpperLeftLeg, kBoneLowerLeftLeg,
  kBoneLowerBack, kBoneUpperBack, kBoneUpperRightArm, kBoneLowerRightArm, kBoneUpperLeftArm, kBoneLowerLeftArm,
  kBoneHead, kBoneHeadbandKnot,
};

struct Vec2 {
  float x, y;
};

struct NcharPart {
  std::array<float, 8> xf{1, 0, 0, 1, 0, 0, 1, 1};  // m00 m01 m10 m11 tx ty sx sy
  uint32_t bone = 0;
  std::array<uint8_t, 4> flags{1, 1, 0, 0};
  std::string name;
  std::vector<Vec2> points;
  struct Tri {
    uint32_t a, b, c;
    uint32_t argb;
  };
  std::vector<Tri> tris;

  Vec2 ToBone(Vec2 p) const;  // part space -> bone space
};

class Nchar {
 public:
  bool Parse(const std::vector<uint8_t>& data);
  std::vector<uint8_t> Write() const;

  std::vector<NcharPart> parts;
  std::vector<float> bone_length;
  NcharPart* Find(const std::string& name);

 private:
  std::vector<uint8_t> head_;  // everything before the part list
};

}  // namespace nplus::mods
