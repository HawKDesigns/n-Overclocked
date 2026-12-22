// Ninja trails: a cosmetic effect chosen in Help & Options > Settings > Trail.
//
// The game updates each ninja through 0x82199348 (its movement state machine),
// which gives the ninja's position in level units. Trails are simulated per
// game tick there and drawn by the native renderer right before the ninja's
// body (a RenderBatchEffect line batch), through the camera matrix the game
// used for that ninja, so they sit in the level: behind the ninja, under the
// HUD, clipped to the same viewport, including the menu's demo panels.
//
// Three kinds of trail:
//   ribbons   - a strip along the last positions (streak, rainbow, plasma ...)
//   particles - sprites from a painted atlas (cash, shuriken, petals ...)
//   ghosts    - earlier copies of the ninja's own body draw, faded and tinted
// Glowing styles draw a soft alpha-blended halo and an additive core.
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace nplus::gfx { struct Texture; struct DrawCall; }

namespace nplus::mods {

enum class TrailStyle : uint32_t {
  kOff,
  kStreak,
  kRainbow,
  kFire,
  kSparkle,
  kSmoke,
  kElectric,
  kGhost,
  kShadow,
  kNeonGhost,
  kCash,
  kShuriken,
  kHearts,
  kStars,
  kConfetti,
  kBubbles,
  kSnow,
  kSakura,
  kLeaves,
  kMusic,
  kMatrix,
  kPixels,
  kPlasma,
  kComet,
  kLaser,
  kFireflies,
  // themed (one per themed skin; Sakura serves the Samurai)
  kSandstorm,
  kHorseshoes,
  kRocket,
  kDoubloons,
  kForgeSparks,
  kRunes,
  kFrost,
  kGears,
  kFoodFight,
  kDeepSea,
  kKapow,
  kBats,
  kHarvest,
  kUfo,
  kThunder,
  kWoodChips,
  // the trail of the ninja's themed skin, none for other skins
  kMatchSkin,
};
inline constexpr uint32_t kTrailStyleCount = 43;
const char* TrailStyleName(TrailStyle style);  // as shown in the menu (upper case)

class Trails {
 public:
  static Trails& Get();

  TrailStyle Style() const { return style_; }
  void SetStyle(TrailStyle style);  // saves the choice
  // A style shown for a while without saving it (the press start screen's
  // showcase); End puts the saved one back.
  void SetTemporaryStyle(TrailStyle style);
  void EndTemporaryStyle();
  void Load();                      // reads the saved choice

  // Game thread, once per ninja per game tick.
  void OnNinjaUpdate(uint32_t ninja, float x, float y);

  // Render thread, for every native draw before it is submitted. When the
  // draw is a ninja's body, the trail is drawn first. Offsets are in floats
  // into each vertex (colour < 0 when the draw has none).
  void BeforeDraw(const gfx::DrawCall& dc, uint32_t position_offset, int32_t colour_offset);
  void OnFrame();  // end of a presented frame

  gfx::Texture* Atlas();  // the painted sprite atlas (render thread)

 private:
  TrailStyle saved_style_ = TrailStyle::kOff;
  bool temporary_ = false;
  struct Particle {
    float x, y, vx, vy;
    float age, life, size, seed;
    float angle, spin, hue;
    uint32_t sprite;
    uint32_t spec;  // which of the style's emitters
  };
  struct BodySnapshot {
    std::vector<float> vertices;
    double time = 0;
  };
  struct Ninja {
    std::deque<std::pair<float, float>> path;  // newest first, one point per tick
    std::vector<Particle> particles;
    std::deque<BodySnapshot> bodies;            // newest first (ghost styles)
    float last_x = 0, last_y = 0;
    uint32_t ticks = 0;
    uint64_t seen_frame = 0;
    uint64_t drawn_frame = ~0ull;
    std::array<float, 4> emit{};
    TrailStyle style = TrailStyle::kOff;       // what it is drawing now
    TrailStyle skin_style = TrailStyle::kOff;  // its themed skin's trail, seen in its body draw
  };

  TrailStyle Effective(const Ninja& n) const { return style_ == TrailStyle::kMatchSkin ? n.skin_style : style_; }
  void Emit(Ninja& n, float x, float y, float vx, float vy, float speed);
  void Simulate(Ninja& n);
  void Update(Ninja& n, float x, float y);  // one game tick
  void Draw(Ninja& n, const gfx::DrawCall& body, float offset_x, float offset_y);
  void DrawGhosts(Ninja& n, const gfx::DrawCall& body, int32_t colour_offset, float drift = 0.0f);

  std::mutex mutex_;
  TrailStyle style_ = TrailStyle::kOff;
  std::unordered_map<uint32_t, Ninja> ninjas_;
  Ninja preview_;               // the Settings screen's ninja
  float preview_x_ = 0;         // where it would be if it really ran
  double preview_time_ = 0;     // simulated up to here (seconds since start_)
  float preview_scale_ = 0;     // level units to the menu camera's, smoothed
  float draw_scale_ = 1.0f;     // level units to the body's space
  float draw_z_ = 0.0f;
  TrailStyle preview_skin_style_ = TrailStyle::kOff;  // its themed skin's trail, seen lately
  uint64_t preview_skin_frame_ = 0;
  uint32_t pos_offset_ = 0;     // of the body draw being handled
  uint64_t frame_ = 0;
  uint32_t rng_ = 0x2545F491u;
  gfx::Texture* atlas_ = nullptr;
  std::vector<float> alpha_verts_, add_verts_, ghost_verts_;
  std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

}  // namespace nplus::mods
