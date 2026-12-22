// Trailer mode (launcher > Dev Options): switching looks on the fly, for
// recording footage.
//
//   RT, held     cycles the level colours (or the trails: B switches), one a
//                second at the lightest press up to four at a full press;
//                from CLASSIC, starting with the press, stopping on release.
//   LT, held     cycles the appearances added by this recomp (costumes, then
//                themed skins) the same way, from the game's default one. A
//                themed skin brings its own trail, and its level colours where
//                one fits (Diver: ABYSS ...).
//   a death      the next death style (CLASSIC first, RANDOM left out), taken
//                up when the ninja is back; or with every X press instead.
//
// Nothing is saved: the level colours, trail and death style are the modules'
// temporary overrides, and the appearance is put on the player's ninja with
// the game's own costume call (as a profile change would), not written to the
// profile. The triggers (JUMP by default) don't reach the game while it is on.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "mods/ui_draw.h"

struct PPCContext;

namespace nplus::mods {

class TrailerMode {
 public:
  static TrailerMode& Get();
  bool Enabled();

  // ---- game thread
  bool WantsFiles() const { return Enabled_() && !files_loaded_; }
  void LoadFiles(const std::function<std::vector<uint8_t>(const std::string&)>& read_file);
  // A controller read (XINPUT_GAMEPAD buttons and triggers). True: hide the
  // triggers from the game.
  bool OnPad(PPCContext& ctx, uint8_t* base, uint16_t buttons, uint8_t left_trigger, uint8_t right_trigger);
  // The game puts a costume on a player's ninjas (manager, player, costume
  // record): which manager and player; with trailer mode, the trailer's
  // appearance instead (returns the record to use, or 0 for the game's own).
  uint32_t OnSetCostume(PPCContext& ctx, uint8_t* base, uint32_t manager, uint32_t player);
  void OnNinjaUpdate(uint32_t key);  // a ninja is alive this tick
  void OnDeath(uint32_t key);        // a ninja on the playfield died

  // ---- render thread
  void OnFrame();  // applies the level colours, trail and death style chosen
  void Draw();     // the notice naming what was switched to

 private:
  enum class RtTarget { kLevelColours, kTrails };
  // A trigger cycling while held: a step on the press, then 1 to 4 a second.
  struct Cycler {
    bool held = false;
    double acc = 0;
    int Steps(uint8_t value, double dt);
  };

  bool Enabled_() const { return enabled_ == 1; }
  double Now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count(); }
  void StepScheme();
  void StepTrail();
  void StepSkin();
  void Notice(const std::string& label, const std::string& value);
  std::string SkinName(int index) const;
  uint32_t SkinId(int index) const;
  int SkinCount() const;
  void ApplySkinToSkin(int index);  // the skin's own trail and level colours

  int enabled_ = -1;  // -1 not read yet
  bool painting_started_ = false;  // render thread
  bool death_on_x_ = false, notices_ = true;
  std::mutex mutex_;
  bool files_loaded_ = false;
  double files_tried_ = -10;
  Ui ui_;
  // What is chosen (game thread) and what has been put in place (render thread).
  uint32_t scheme_ = 0, user_scheme_ = 0;  // shown; last chosen with RT
  uint32_t trail_ = 0, user_trail_ = 0;
  uint32_t death_ = 0;
  int skin_ = -1;  // -1: the game's default appearance; else an index into the cycle
  uint64_t version_ = 1, applied_version_ = 0;
  RtTarget rt_target_ = RtTarget::kLevelColours;
  Cycler rt_, lt_;
  uint16_t last_buttons_ = 0;
  double last_pad_ = -1;
  // The costume: the player's ninja manager and players (from the game's own
  // costume calls), whether the appearance needs putting on, ninjas updating.
  uint32_t manager_ = 0;
  std::vector<uint32_t> players_;
  bool skin_dirty_ = false;
  std::atomic<double> last_update_{-10};
  bool death_pending_ = false;
  double died_at_ = 0;
  // The notice.
  std::string notice_label_, notice_value_;
  double notice_at_ = -10;
  std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

}  // namespace nplus::mods
