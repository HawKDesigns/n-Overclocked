// The pop-up shown when an achievement unlocks, in the look of the game's own
// panels: it slides up at the bottom of the screen with the achievement's
// icon, name and gamerscore, stays a few seconds and slides away. Several
// unlocks queue up and show one after the other.
//
// ReXGlue's achievement store raises a callback for each unlock the game
// reports (XUserWriteAchievements); the pop-up listens to it. It draws with
// the native renderer, over everything, after the game's frame.
#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "mods/ui_draw.h"

namespace rex::kernel { class TitleRuntime; }

namespace nplus::mods {

class AchievementToast {
 public:
  static AchievementToast& Get();

  // Starts listening for unlocks.
  void Start(rex::kernel::TitleRuntime* title);
  // A game file the pop-up draws with (see kAchievementToastFiles).
  void AddFile(const std::string& name, std::vector<uint8_t> data);
  // Queues a pop-up (any thread).
  void Show(const std::string& name, const std::string& description, uint32_t gamerscore, uint32_t image_id);

  // Render thread, at the end of a frame.
  void Draw();

 private:
  struct Toast {
    std::string name, description, icon;
    uint32_t gamerscore = 0;
  };
  using Clock = std::chrono::steady_clock;

  rex::kernel::TitleRuntime* title_ = nullptr;
  std::mutex mutex_;
  Ui ui_;
  std::deque<Toast> queue_;
  Clock::time_point shown_at_{};
  bool showing_ = false;
};

// The game files it uses (DATA: paths).
inline const char* const kAchievementToastFiles[] = {
    "Loc\\English\\uni 05_53_s24.font",
    "Loc\\English\\uni 05_53_s24_0.png",
    "Loc\\English\\uni 05_53_s12.font",
    "Loc\\English\\uni 05_53_s12_0.png",
    "Textures\\UserInterface\\ButtonIcons.png",
};

}  // namespace nplus::mods
