// The press start screen: between the splash screens and the main menu.
//
// The main menu plays its demo replays in a column of panels scrolling down
// the left of the screen (each a scissored panel drawn in its own level
// camera). This screen moves that column to the right of the screen and
// skips everything else of the menu; each panel's level is dressed in its
// own random look (level colour scheme and costume; a trail and a death style
// when it is shown large), none of it saved. Now and then the column slides
// away to the right and one demo, the whole level, slides in from the right
// edge like a door, and back. The title ("N(#)+" assembling block by block,
// OVERCLOCKED typed beneath it, circuitry, PRESS START) stands at the left of
// the column; for a large demo it glitches out and in again, small, at the
// left of it. Arrows in the menu's style run along the backdrop into the
// replays. All drawn with the game's own font, textures and palette.
//
// A or Start leaves (a fade through black into the menu); until then the
// game's controller reads come back idle.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "mods/ui_draw.h"

namespace nplus::gfx { struct DrawCall; }

namespace nplus::mods {

class PressStart {
 public:
  static PressStart& Get();

  // ---- game thread
  bool WantsFiles() const { return !files_loaded_; }  // read here on the game thread until found
  void LoadFiles(const std::function<std::vector<uint8_t>(const std::string&)>& read_file);
  // One controller read (XINPUT_GAMEPAD buttons); true: the game should see an idle pad.
  bool OnPad(uint16_t buttons);

  // ---- render thread
  // Whether the screen owns the frame (the menu is behind it).
  bool Showing() const { const Phase p = phase_; return p == Phase::kShowing || p == Phase::kLeaving; }
  // A draw on the main target, with its scissor: kPass leaves it alone,
  // kSkip drops it; kShow draws it (its matrices remapped) with a full
  // viewport and the scissor given back, after the screen's backdrop with
  // kShowBackdrop.
  enum : int { kSkip, kPass, kShow, kShowBackdrop };
  int FilterDraw(gfx::DrawCall& dc, bool scissor, const int32_t rect[4], bool& out_scissor, int32_t out_rect[4]);
  void DrawBackdrop();
  // A ninja's body (RenderBatchEffect) of the draw just filtered, before the
  // costume effects: recoloured to its panel's costume.
  void Recolour(const gfx::DrawCall& dc, float* vertices, uint32_t position_offset, int32_t colour_offset);
  void Draw();     // over the finished frame
  void OnFrame();  // end of a presented frame

 private:
  enum class Phase { kWaiting, kShowing, kLeaving, kDone };
  struct Look {
    uint32_t scheme = 0, costume = 0, trail = 1, death = 1;
  };
  // A demo panel of the menu's column, followed down the screen.
  struct Tracked {
    int id = 0;
    float top = 0;
    uint64_t seen = 0;  // the frame its tiles were last drawn
    Look look;
  };
  // Where the title stands and how big it is.
  struct TitleLayout {
    float centre, logo_scale, logo_y, word_scale, word_track, word_y, box_y, box_scale, reach;
    bool small;
  };

  double Now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count(); }
  float Rand();
  Look NewLook();
  Look TakeLook();
  void Finish();
  float ZoomNow() const;  // 0: the column; 1: one demo large, the door open
  void StartZoom(float to);
  float FrameZoom();
  void Follow(int id);
  void TrackFollowed(const gfx::DrawCall& dc, float top, bool tiles);
  float LargeLeft(float door) const;  // the large demo's left edge
  void DrawLogo(Ui& ui, float t, float centre, float scale, float y, float dx);
  void DrawCircuit(Ui& ui, float t, const TitleLayout& L, float wl, float wr, float box_w, float dx);
  void DrawTitle(Ui& ui, float t, const TitleLayout& L, float dx);
  void Glitch(Ui& ui, float amount, float t, const float bounds[4], const std::function<void(float)>& draw);
  void DrawSidebar(Ui& ui, float x, float t, float dir_x, float dir_y, float speed);
  void DrawBackdropLocked(Ui& ui);

  std::mutex mutex_;
  bool files_loaded_ = false;
  double files_tried_ = -10;
  Ui ui_;
  std::atomic<Phase> phase_{Phase::kWaiting};
  double shown_at_ = 0, leave_at_ = 0, done_at_ = 0;
  uint16_t last_buttons_ = 0;
  bool released_ = false;  // every button let go (since the screen showed, or since it was left)
  // The column, or one demo large.
  enum class View { kColumn, kPicked, kFull, kReturning };
  View view_ = View::kColumn;
  double view_at_ = 0, zoom_at_ = -10;
  float zoom_from_ = 0, zoom_to_ = 0;
  int zooms_ = 0;
  uint64_t zoom_frame_ = ~0ull;
  float frame_zoom_ = 0;
  // The panels, how far they scroll a frame, the looks waiting for the next
  // ones (their backgrounds painted ahead), the look of the draw last filtered.
  std::vector<Tracked> panels_;
  int next_id_ = 1;
  float speed_ = 0;
  std::vector<Look> upcoming_;
  Look current_look_;
  bool current_known_ = false;
  // The panel shown large: its level's extent, its camera (m0, m5, m12, m13)
  // and how that moves a frame; the background's corner from the camera
  // (level units) and where it was this frame; how wide the level shows.
  int following_ = 0;  // a Tracked id; 0: none
  uint64_t followed_at_ = 0;
  float bounds_[4] = {1e30f, 1e30f, -1e30f, -1e30f};
  float cam_[4] = {}, cam_vel_[2] = {};
  uint64_t cam_frame_ = ~0ull, bg_frame_ = ~0ull;
  float bg_[2] = {}, bg_off_[2] = {};
  bool bg_known_ = false;
  float fit_w_ = 950;
  std::vector<float> candidates_;
  uint64_t frame_ = 0, backdrop_frame_ = ~0ull;
  std::vector<uint8_t> constants_;
  uint32_t rng_ = 0x2545F491u;
  std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

}  // namespace nplus::mods
