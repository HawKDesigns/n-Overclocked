// Ghosts of earlier attempts in the game's own replay, after Super Meat Boy.
//
// When a level is cleared the game offers its replay of the winning run
// (Y on the "level complete" prompt): it plays the level again from the
// start, objects, enemies and switches included. This module records every
// attempt at the level and, while that replay plays, runs the failed ones
// alongside it as ghosts that pop where they died.
//
// Recording: each attempt is one living stretch of a ninja on the playfield,
// from its (re)spawn to its death, a restart or the exit door. Its body is
// recorded as drawn (the game's own RenderBatchEffect line batch, with the
// costume's colours), every second game tick, positions quantised to 1/256 of
// a tile; colours only when they change. The ninja's movement update
// (0x82199348) counts the ticks, the ragdoll setup (0x8219A058) ends an
// attempt with a death, and the campaign overlay's level-end handler
// (0x82128CD8, result 1 = cleared) marks the level cleared.
//
// Playback: after a run ends (a clear, or a death), Y followed by a ninja
// moving again is the game's replay, which is never recorded as an attempt;
// A or X moves on instead (after a clear, the attempts start over). The ghosts
// run only in the replay of a clear, from their very first tick (idling at
// the start included), keeping pace with its ninja tick for tick; when it
// reaches the door they run on until the last has died or finished. They are
// drawn in the level camera right after the tiles.
#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <vector>

#include "gfx/renderer.h"

namespace nplus::mods {

class Replays {
 public:
  static Replays& Get();

  // ---- game thread
  void OnNinjaUpdate(uint32_t ninja, float x, float y);
  void OnDeath(uint32_t ninja, float x, float y);
  void OnLevelCleared();
  void OnPadButtons(uint16_t buttons);  // the controller as the game reads it

  // ---- render thread
  // A RenderBatchEffect draw on the playfield, before anything changes it.
  void OnBody(const gfx::DrawCall& dc, const float* vertices, uint32_t position_offset, int32_t colour_offset);
  void OnTiles(const gfx::DrawCall& dc);  // the level's tile pass: the level camera
  bool LevelCamera(float out[16]);        // that camera, as last drawn
  bool OverlayDue();                      // the first draw after the tiles, while ghosts run
  void DrawOverlay();
  void OnFrame(uint64_t level_hash);

 private:
  enum class End : uint8_t { kOpen, kDied, kWon, kRestarted };
  struct Sample {
    uint32_t tick = 0;
    uint32_t colours = 0;         // index into Attempt::colours
    float x = 0, y = 0;           // the ninja's position then
    std::vector<int16_t> xy;      // per vertex, 1/256 units
  };
  struct Attempt {
    uint32_t key = 0;
    uint32_t ticks = 0;           // movement updates so far
    End end = End::kOpen;
    uint32_t end_tick = 0;
    float x = 0, y = 0;           // latest position (game thread)
    float end_x = 0, end_y = 0;
    double updated = 0;
    bool drawn = false;           // matched to a body on the playfield
    float z = 0;                  // the body's depth
    std::vector<Sample> samples;
    std::vector<std::vector<uint8_t>> colours;  // RGBA8 per vertex
    size_t bytes = 0;
  };
  // What a body draw looks like, to draw recorded ones the same way.
  struct Template {
    const fx::Effect* effect = nullptr;
    const fx::Pass* pass = nullptr;
    std::array<gfx::Texture*, 16> textures{};
    std::array<gfx::SamplerState, 16> samplers{};
    std::vector<gfx::VertexAttribute> layout;
    plume::RenderPrimitiveTopology topology = plume::RenderPrimitiveTopology::LINE_LIST;
    uint32_t stride = 0, pos = 0;  // stride in floats
    int32_t colour = -1;
    std::vector<float> filler;     // one vertex, for the other attributes
    std::vector<uint16_t> indices16;
    std::vector<uint32_t> indices32;
    uint32_t vertex_count = 0;     // the indices are for this many vertices
  };

  double Now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count(); }
  Attempt* OpenAttempt(uint32_t key);
  void Close(Attempt& a, End end, float x, float y);
  void TrimMemory();
  float GhostTick();
  void DrawGhost(const Attempt& a, float tick, const uint8_t* constants);
  void DrawPops(const uint8_t* constants);

  std::mutex mutex_;
  std::vector<Attempt> attempts_;  // this level, so far
  std::vector<Attempt> ghosts_;    // the failed attempts of the level just cleared
  // The prompt after a run ("level complete" or "ouch"), or its replay, is up.
  enum class Prompt : uint8_t { kNone, kLost, kCleared };
  Prompt prompt_ = Prompt::kNone;
  bool y_pressed_ = false;         // Y on that prompt: the game's replay comes next
  bool watching_ = false;          // the game's replay is playing (ghosts too after a clear)
  uint32_t replay_tick_ = 0;       // its ninja's movement updates so far
  float shown_tick_ = 0;           // where the ghosts are (only forward)
  // The replay's ninja stopped (at the door, or skipped); the ghosts run on.
  bool ReplayOver() const { return replay_updated_ >= 0 && Now() - replay_updated_ > 0.5; }
  uint32_t ghosts_end_ = 0;        // when the last ghost ends
  double replay_updated_ = -1;
  uint16_t last_buttons_ = 0;      // game thread
  Template template_;
  float camera_[16] = {};          // the level camera (the tile pass's worldViewProj)
  bool have_camera_ = false;
  uint64_t frame_ = 0, tiles_frame_ = ~0ull, overlay_frame_ = ~0ull;
  uint64_t level_hash_ = 0;
  size_t bytes_ = 0;
  std::vector<float> verts_, sprite_verts_;
  std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

}  // namespace nplus::mods
