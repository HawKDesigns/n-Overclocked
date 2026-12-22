// Extra appearances for Help & Options > Settings > Appearance.
//
// The game reads its costumes from DATA:Costumes.txt (headband, outfit and
// vest colours for Ninja.nchar); data_patch appends the ones below, with
// names in localize.dat. Plain costumes are just colours. Animated parts
// (rainbow, flame, pulsing glow ...) are written with a reserved marker colour
// (250, 1 + part, effect); the ninja's body is a RenderBatchEffect line batch
// whose vertex colours are the costume colours exactly, so the engine bridge
// recolours marked vertices every frame before the draw, and draws a glow
// behind glowing headbands. This works wherever the ninja is drawn: levels,
// the Settings preview, the menu's demos.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nplus::gfx { struct DrawCall; }

namespace nplus::mods {

enum class PartFx : uint8_t {
  kNone,
  // headbands
  kRainbow, kFlame, kIce, kGold, kNeon, kToxic, kCandy, kPolice, kGalaxy, kEmber,
  kLava, kOcean, kSunset, kHornet, kWhiteGlow, kHeartbeat, kStatic, kSpirit, kLightning,
  // outfits
  kChameleon, kPrism,
};

struct CostumeDef {
  const char* name;
  uint8_t headband[3], outfit[3], vest[3];
  PartFx headband_fx = PartFx::kNone;
  PartFx outfit_fx = PartFx::kNone;
};

inline constexpr uint32_t kCostumeFirstId = 101;      // Costumes.txt ids
inline constexpr uint32_t kStrCostumeFirstName = 4000;  // localize.dat ids, one per costume

const std::vector<CostumeDef>& ExtraCostumes();

// Costumes.txt text for the extra costumes (appended by data_patch).
std::string ExtraCostumesText();

class Costumes {
 public:
  static Costumes& Get();
  // Render thread: recolours marked vertices in place (vertices are the
  // bridge's host floats) and draws glows behind them.
  void BeforeDraw(const gfx::DrawCall& dc, float* vertices, uint32_t position_offset, int32_t colour_offset);

 private:
  std::vector<float> glow_alpha_, glow_add_;
};

}  // namespace nplus::mods
