// Level colour schemes (Settings > LEVEL COLORS): CLASSIC and 30 more.
//
// A level is three kinds of draw, all changed here on their way to the
// renderer, wherever a level is drawn (play, the menus' previews and replays,
// the editor):
//   - the background: one quad with the game's circuit pattern
//     (Textures\Backgrounds\CirB001.png, 2048x2048, repeating every 51.2
//     units) through BackgroundEffect. Its texture is swapped for the
//     scheme's backdrop: the game's own pattern in new colours, or a picture
//     painted from nothing (a desert at dusk, deep space, the abyss, a city
//     at night, ...), plus a static motif. Some schemes then draw an animated
//     layer over it (falling snow, tumbleweeds, deep-sea life, rain and
//     lightning, aurora curtains, ...), still behind the tiles.
//   - the tiles' shadow, the lighter parallax shape behind every wall
//     (levelShader, tileColorMultiplier 0.627 0.608 0.584), and
//   - the tiles (levelShader, tileColorMultiplier 0.533 0.510 0.486): the
//     multiplier takes the scheme's colours. Any other multiplier the game
//     uses is placed on the same scale by its brightness.
// The screen around a level is cleared to the tile colour; so is it here
// (lifted to a readable grey for dark tiles: the level timer sits there).
#pragma once

#include <atomic>
#include <cstdint>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace nplus::gfx {
struct DrawCall;
struct Texture;
}  // namespace nplus::gfx

namespace nplus::mods {

// What the background is (level_backdrops.cpp). Colours c0..c3 mean what
// each painter says.
enum class Backdrop : uint8_t {
  kCircuit,     // the game's pattern: c0 background, c1 lines
  kGradient,    // c0 bottom, c1 top
  kStripes,     // candy stripes: c0, c1
  kCaustics,    // sunlit water: c0 deep, c1 light
  kJungle,      // canopy: c0 light, c1 leaves, c2 dark leaves
  kDesert,      // dusk over mesas: c0 horizon, c1 sky, c2 mesas, c3 sun
  kSpace,       // c0 deep, c1 c2 nebulae, c3 planet
  kBlossom,     // c0 bottom, c1 top, c2 branches, c3 blossoms
  kAbyss,       // c0 murky top, c1 black bottom
  kNotebook,    // c0 paper, c1 rules, c2 margin
  kChalkboard,  // c0 board, c1 chalk
  kPixelSky,    // c0 sky, c1 hills
  kStorm,       // c0 dark cloud, c1 light cloud
  kToxic,       // c0 grime, c1 glow
  kHoneycomb,   // c0 honey, c1 wax
  kAurora,      // snowy hills and pines: c0 sky low, c1 sky high, c2 snow; strength: the aurora's glow
  kCity,        // c0 sky low, c1 sky high, c2 buildings, c3 windows
  kZen,         // c0 sand, c1 grooves, c2 stones
  kCrystal,     // c0 cave, c1 crystals, c2 highlights
  kLavaLamp,    // c0 bottom, c1 top
  kMosaic,      // c0 base, c1 stars, c2 accents
};

enum class Motif : uint8_t { kNone, kGrid, kDots, kHalftone, kPetals, kBubbles, kSnow, kEmbers, kLeaves, kDunes };

// The animated layer (level_life.cpp).
enum class Life : uint8_t {
  kNone, kSnow, kPetals, kLeaves, kBubbles, kToxicBubbles, kFireflies, kSparkle, kEmbers, kStars, kRain, kAurora,
  kCityLights, kFallingCode, kLavaBlobs, kClouds, kPixelClouds, kScanline, kTumbleweeds, kAbyss,
};

struct LevelScheme {
  const char* name;
  uint32_t tile, shadow;  // RGB
  Backdrop backdrop;
  uint32_t c0, c1, c2, c3;
  float strength;         // kCircuit: how far the lines go toward c1
  Motif motif;
  uint32_t motif_colour;
  float motif_alpha;
  Life life;
  uint32_t life_colour;
};

inline constexpr uint32_t kLevelSchemeCount = 31;  // CLASSIC and thirty more
const LevelScheme& LevelSchemeAt(uint32_t index);

inline constexpr const char* kLevelPatternFile = "Textures\\Backgrounds\\CirB001.png";

// Points of interest a painter leaves for the animated layer (a city's
// windows, its beacons), in texture space (0..1).
struct BackdropAnchor {
  float u, v;
  uint8_t kind;  // 0 window, 1 beacon
  uint32_t colour;
};

struct PaintedBackdrop {
  std::vector<uint8_t> rgba;  // size x size
  std::vector<BackdropAnchor> anchors;
};

// Paints a scheme's background, `size` square. `pattern` is the game's
// pattern as luminance (needed by kCircuit only).
PaintedBackdrop PaintLevelBackground(const LevelScheme& scheme, const std::vector<uint8_t>& pattern, uint32_t size);

// Draws a scheme's animated layer over a background quad (level_life.cpp).
void DrawLevelLife(const LevelScheme& scheme, const gfx::DrawCall& background, const std::vector<BackdropAnchor>& anchors,
                   double seconds);

class LevelColours {
 public:
  static LevelColours& Get();

  void Load();  // the saved choice
  uint32_t Scheme() const { return scheme_; }
  void SetScheme(uint32_t index);  // saves it
  void SetTemporaryScheme(uint32_t index);  // not saved (the press start screen)
  void EndTemporaryScheme();
  // Render thread: paint a scheme's background ahead of its first use, and
  // keep the painting going (once a frame).
  void Prepare(uint32_t scheme);
  void Pump();
  // How many painted backgrounds are kept (6; trailer mode keeps them all).
  void SetCacheSize(size_t n) { std::lock_guard lock(mutex_); max_cached_ = n; }

  // Game thread: the game's own background pattern, as a PNG.
  void SetPatternSource(std::vector<uint8_t> png);

  // Render thread, for every draw: recolours level draws. `constants` holds
  // a copy of the draw's constants when they had to change.
  void Apply(gfx::DrawCall& dc, std::vector<uint8_t>& constants);
  // Render thread, right after a draw: the animated layer over a background.
  void AfterDraw(const gfx::DrawCall& dc);
  void ApplyClear(float rgba[4]) const;
  // Whether a draw is the level's tiles (levelShader in the game's own tile
  // colour, before Apply changes it), not their shadow.
  static bool IsTilePass(const gfx::DrawCall& dc);

 private:
  gfx::Texture* Background(uint32_t scheme);
  void CollectJob();
  bool StartJob(uint32_t scheme);

  std::atomic<uint32_t> scheme_{0};
  uint32_t saved_scheme_ = 0;
  std::atomic<bool> temporary_{false};
  std::mutex mutex_;
  std::vector<uint8_t> png_;
  std::vector<uint8_t> luminance_;  // decoded pattern, kept for scheme changes
  uint32_t size_ = 0;
  struct Painted {
    uint32_t size = 0;
    std::vector<std::vector<uint8_t>> mips;
    std::vector<BackdropAnchor> anchors;
  };
  std::future<Painted> job_;  // a background being painted
  uint32_t job_scheme_ = ~0u;
  std::vector<uint32_t> queue_;  // backgrounds to paint next
  struct Cached {
    gfx::Texture* texture = nullptr;
    std::vector<BackdropAnchor> anchors;
    uint64_t used = 0;
  };
  size_t max_cached_ = 6;
  std::map<uint32_t, Cached> cache_;
  uint64_t use_clock_ = 0;
  gfx::Texture* last_ = nullptr;
  bool decode_failed_ = false;
};

}  // namespace nplus::mods
