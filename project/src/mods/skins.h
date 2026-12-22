// Themed skins: whole outfits (hats, helmets, capes, chaps ...) built at run
// time on top of the player's Ninja.nchar and served to the game as extra
// character files (DATA:Characters/NPlusSkin_<name>.nchar), with a costume
// entry each. Designs are original; see skins.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "mods/skin_builder.h"
#include "mods/trails.h"

namespace nplus::mods {

// Something that hangs and swings (capes, tassels, plumes, loose bandages):
// the character file only marks its root, the renderer simulates and draws
// it (see dangles.h). Lengths and widths are in bone-space units.
struct DangleSpec {
  uint8_t segments = 5;
  float length = 0.2f;
  float width0 = 0.03f, width1 = 0.012f;  // full width at the root / the tip
  float bulge = 0;                        // extra width at the middle (plumes)
  uint32_t colour = 0xFFFFFFFFu;          // ARGB
  uint32_t colour2 = 0;                   // with bands > 0: every other band; else the tip
  uint8_t bands = 0;
  float knob = 0;                         // a ball of colour2 at the tip, this radius
  bool front = false;                     // drawn over the body (else behind it)
  Vec2 rest{1, 0};                        // rest direction, (along, forward) in the anchor bone's frame
  float stiffness = 0.06f;                // pull toward the rest shape, per tick
  float gravity = 1.0f;                   // times normal gravity
  float drag = 0.92f;                     // velocity kept per tick
};

struct ThemedSkin {
  const char* name;  // menu name
  const char* file;  // NPlusSkin_<file>.nchar
  uint8_t headband[3], outfit[3], vest[3];
  TrailStyle trail;  // the skin's own trail (TRAIL > MATCH SKIN)
  void (*build)(SkinBuilder&);
  std::vector<DangleSpec> dangles;  // by local index (SkinBuilder::Anchor)
};

inline constexpr uint32_t kThemedFirstId = 130;          // Costumes.txt ids
inline constexpr uint32_t kStrThemedFirstName = 4030;    // localize.dat ids

const std::vector<ThemedSkin>& ThemedSkins();
std::string ThemedSkinsCostumesText();

// "DATA:Characters/NPlusSkin_x.nchar" -> index, or -1.
int ThemedSkinForPath(const std::string& path);
// A dangle's spec by the id in its marker (skin * 12 + local), or nullptr.
const DangleSpec* DangleFor(uint32_t id);
// Builds the skin's character file from the game's Ninja.nchar.
bool BuildThemedSkin(int index, const std::vector<uint8_t>& ninja, std::vector<uint8_t>& out);

}  // namespace nplus::mods
