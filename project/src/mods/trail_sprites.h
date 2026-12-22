// Sprites for the ninja trails, painted in code at start-up (no image files):
// one 512x512 RGBA atlas of 64x64 cells. Sprites meant to be tinted are drawn
// in white/grey shading; the rest (bills, coins, shuriken, bubbles, snow) carry
// their own colours, as do most of the themed ones.
#pragma once

#include <cstdint>
#include <vector>

namespace nplus::mods {

enum class Sprite : uint32_t {
  kDot,       // soft round dot
  kGlow,      // gaussian glow (halos, cores)
  kStar,      // five-point star
  kHeart,
  kBill,      // a generic green banknote (2:1, drawn into a square cell)
  kCoin,      // gold coin
  kShuriken,  // four-point throwing star with a centre hole
  kSnow,      // six-armed snowflake
  kPetal,     // blossom petal
  kLeaf,
  kNote,      // eighth note
  kZero,      // 5x7 pixel digits
  kOne,
  kPixel,     // bevelled square
  kBubble,
  kTwinkle,   // four-point glint
  // themed trails
  kHorseshoe,
  kDoubloon,  // gold coin with a cross
  kStreak,    // stretched glow (sparks along their path)
  kRune1,     // glowing glyphs
  kRune2,
  kRune3,
  kShard,     // ice crystal
  kGear,
  kNut,
  kPizza,     // food: pizza slice, tomato, carrot
  kTomato,
  kCarrot,
  kFish,
  kPow,       // comic bursts
  kBam,
  kBat1,      // wings up / down
  kBat2,
  kStraw,
  kCrow,
  kSaucer,
  kBolt,      // lightning bolt
  kChip,      // wood chip
  // animated level backgrounds
  kTumbleweed,
  kCloud,       // soft cloud
  kPixelCloud,  // blocky cloud
  kSquid,       // facing +x
  kAngler,      // anglerfish, facing +x; its lure is drawn separately
  kCombJelly,   // translucent body; the comb rows are drawn separately
  // death styles
  kFeather,     // pointing +x
  kSplat,       // white paint splat with droplets (tinted)
  kFlower,      // five petals and a centre
  kCandy,       // wrapped sweet, white wrapper ends (tinted body)
  kRing,        // thin bright ring (shock waves)
  kCount
};

inline constexpr uint32_t kAtlasWidth = 512, kAtlasHeight = 512, kAtlasCell = 64;

// RGBA8, straight alpha, kAtlasWidth x kAtlasHeight.
std::vector<uint8_t> PaintTrailAtlas();

struct SpriteUv {
  float u0, v0, u1, v1;
};
inline SpriteUv UvOf(Sprite s) {
  const uint32_t i = uint32_t(s), cols = kAtlasWidth / kAtlasCell;
  const float x = float(i % cols * kAtlasCell), y = float(i / cols * kAtlasCell);
  // Half a texel in, so neighbours never bleed under linear filtering.
  return {(x + 0.5f) / kAtlasWidth, (y + 0.5f) / kAtlasHeight, (x + kAtlasCell - 0.5f) / kAtlasWidth,
          (y + kAtlasCell - 0.5f) / kAtlasHeight};
}

}  // namespace nplus::mods
