// Death styles: a cosmetic choice in Help & Options > Game Settings > Death.
//
// When a ninja dies the game sets up its ragdoll (0x8219A058, with the death
// kind at state+80), plays an explosion or a laser burn where it died, and
// then, for several seconds, a "NinjaDieRagdollWet" (or Dry) effect wherever
// a piece of the body hits the level: the red block blood. All effects go
// through one dispatcher (0x82190860) as messages carrying a transform (the
// position and the surface's angle), a .visfx path and an intensity.
//
// With a style other than CLASSIC the dispatcher hook keeps those messages'
// sounds but drops their blood, swaps the explosion and laser burst for the
// game's own blood-free versions, and hands every impact to this module. The
// renderer then:
//   - changes the ragdoll's body draw (tint, fade, swirl, melt, hide ...),
//   - draws particles from the painted sprite atlas the trails use, some
//     behind the level's tiles (with the body), some over them,
//   - and leaves decals (paint, ink, slime, frost, flowers, a puddle) where
//     pieces hit, kept until the level changes.
#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace nplus::gfx { struct DrawCall; }

namespace nplus::mods {

enum class DeathStyle : uint32_t {
  kClassic,
  kConfetti,
  kPaint,
  kInk,
  kSlime,
  kWormhole,
  kFireworks,
  kPixels,
  kIce,
  kGold,
  kBubbles,
  kFeathers,
  kSmokeBomb,
  kElectric,
  kFlowers,
  kStardust,
  kMelt,
  kTeleport,
  kSpirit,
  kHearts,
  kCandy,
  kRandom,  // a different one of the above (not CLASSIC) each death
};
inline constexpr uint32_t kDeathStyleCount = 22;
const char* DeathStyleName(DeathStyle style);  // as shown in the menu (upper case)

class Deaths {
 public:
  static Deaths& Get();

  DeathStyle Style() const { return style_; }
  void SetStyle(DeathStyle style);  // saves the choice
  void SetTemporaryStyle(DeathStyle style);  // not saved (the press start screen)
  void EndTemporaryStyle();
  void ClearEffects();
  // Whether this ninja is on the playfield (drawn there in the last half second; not a menu demo).
  bool OnPlayfield(uint32_t key);  // every death, particle and decal now showing (the press start screen)
  void Load();

  // ---- game thread
  void OnNinjaUpdate(uint32_t ninja, float x, float y);  // alive, once a tick
  void OnDeath(uint32_t ninja, float x, float y, uint32_t kind);
  enum class EffectAction { kKeep, kDropVisual, kNoBloodExplosion, kNoBloodLaser };
  enum class EffectKind { kOther, kRagdollHit, kExplosion, kLaser };
  // An effect about to play at (x, y); `angle` turns its up direction to the
  // surface's normal, `k` is its strength.
  EffectAction OnEffect(EffectKind kind, float x, float y, float angle, float k);

  // ---- render thread
  // Every native draw, before the level colours are applied (so the tiles
  // are still in the game's own colour). True when the first draw after the
  // tiles comes: the caller then calls DrawOverlay with the tiles' view.
  bool BeforeAnyDraw(const gfx::DrawCall& dc);
  void DrawOverlay();  // decals and the particles over the tiles
  // A RenderBatchEffect draw on the playfield (a body, perhaps): may change
  // its vertices; returns false when the body should not be drawn.
  bool BeforeBody(const gfx::DrawCall& dc, float* vertices, uint32_t position_offset, int32_t colour_offset);
  void OnFrame();  // end of a presented frame
  uint64_t LevelHash() const { return level_hash_; }  // changes with the level

  struct Rgba { float r, g, b, a; };

 private:
  struct Particle {
    float x, y, vx, vy;
    float age, life, size, angle, spin;
    float gravity, drag, seed;
    float aux0 = 0, aux1 = 0, aux2 = 0;
    Rgba c;
    uint32_t sprite;
    uint8_t blend;  // 0 alpha, 1 additive, 2 glow (soft halo + additive core)
    uint8_t layer;  // 0 with the body (under the tiles), 1 over the tiles
    uint16_t flags;
    uint8_t hit = 0;     // on meeting a tile: Hit
    bool resting = false;
  };
  enum Hit : uint8_t { kHitNone, kHitRest, kHitBounce, kHitSplat, kHitPop };
  struct Decal {
    float x, y, angle, size, age, seed;
    Rgba c;
    uint8_t kind;  // DecalKind
  };
  struct Sample { float x, y; Rgba c; };
  struct Impact { float x, y, angle, k; };
  struct Alive {
    float x = 0, y = 0;
    double updated = -1;           // last game tick seen alive (seconds)
    double drawn = -1;             // last matched to a body draw on the playfield
    uint32_t vertex_count = 0;     // of that body draw
    std::vector<float> pose;       // its vertices (for SPIRIT's ghost)
    uint32_t stride = 0, pos_off = 0;
    int32_t colour_off = -1;
  };
  struct Death {
    uint32_t key = 0, kind = 0;
    DeathStyle style = DeathStyle::kClassic;
    float x = 0, y = 0;            // where it died
    float cx = 0, cy = 0;          // the body's centre, as last drawn
    float minx = 0, miny = 0, maxx = 0, maxy = 0;
    double t0 = 0;
    uint32_t vertex_count = 0;
    bool body_seen = false;
    double body_drawn = -1;
    Rgba colour{1, 1, 1, 1};       // the style's colour for this death (paint ...)
    Rgba body_colour{0, 0, 0, 1};  // the body's average colour
    std::vector<Sample> samples;   // points on the body, as last drawn
    std::vector<Impact> pending;   // from the game thread
    std::vector<float> ghost;      // the last living pose (SPIRIT)
    float ghost_cx = 0, ghost_cy = 0;
    uint32_t ghost_stride = 0, ghost_pos = 0;
    int32_t ghost_colour = -1;
    uint32_t done = 0;             // one-off steps already taken (bits)
    float emit = 0;                // continuous emission carry
    float last_impact = -1;        // time of the last impact acted on
    uint32_t flowers = 0;
    int puddle = -1;               // MELT's puddle decal
  };

  double Now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count(); }
  float Rand();
  float Range(float a, float b) { return a + (b - a) * Rand(); }
  Particle& Spawn(float x, float y, float vx, float vy, float life, float size, uint32_t sprite, Rgba c);
  void AddDecal(uint8_t kind, float x, float y, float angle, float size, Rgba c, float merge);
  void Script(Death& d, float t, float dt);
  void HandleImpact(Death& d, const Impact& im, float t);
  void Simulate(float dt);
  void TransformBody(Death& d, const gfx::DrawCall& dc, float* v, uint32_t pos, int32_t col, float t, bool& draw);
  void DrawGhost(Death& d, const gfx::DrawCall& body, float t);
  void DrawParticles(uint8_t layer, const uint8_t* constants);

  std::mutex mutex_;
  DeathStyle style_ = DeathStyle::kClassic;
  DeathStyle saved_style_ = DeathStyle::kClassic;
  bool temporary_ = false;
  std::unordered_map<uint32_t, Alive> alive_;
  std::deque<Death> deaths_;
  std::vector<Particle> particles_;
  std::deque<Decal> decals_;
  uint32_t rng_ = 0x9E3779B9u;
  uint64_t frame_ = 0;
  uint64_t body_frame_ = ~0ull;  // the with-the-body particles were drawn
  double last_sim_ = -1;
  // The level camera, from the last body drawn on the playfield.
  std::vector<uint8_t> camera_;
  // The tile pass: decals and the over-the-tiles particles go right after it.
  uint64_t tiles_frame_ = ~0ull, overlay_frame_ = ~0ull;
  uint64_t tile_hash_ = 0, level_hash_ = 0;
  // The level's solid tiles, rasterised from the tile pass's triangles (in
  // level units) whenever the level changes: particles land on them.
  std::vector<float> frame_tris_;  // this frame's tile triangles (x, y)
  struct Solid {
    float x0 = 0, y0 = 0, cell = 0.125f;
    int w = 0, h = 0;
    std::vector<uint8_t> cells;
    bool At(float x, float y) const {
      const int cx = int(std::floor((x - x0) / cell)), cy = int(std::floor((y - y0) / cell));
      return cx >= 0 && cy >= 0 && cx < w && cy < h && cells[size_t(cy) * size_t(w) + size_t(cx)];
    }
  } solid_;
  void BuildSolid();
  float FloorBelow(float x, float y, float limit) const;  // y of the first solid below (x, y), or y - limit
  std::vector<float> alpha_verts_, add_verts_, ghost_verts_;
  std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

}  // namespace nplus::mods
