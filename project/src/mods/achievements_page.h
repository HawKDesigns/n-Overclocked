// The in-game Achievements page. The main menu's ACHIEVEMENTS item calls
// XShowAchievementsUI (0x82313188), which on a console opens the dashboard
// overlay; here it opens this page instead: a list in the style of the game's
// own menus (its panels, font, icons and colours, loaded from the player's
// game data), with the unlock state from ReXGlue's achievement store.
//
// While the page is open the game's controller reads (0x823147C0) come back
// idle, so the menu underneath does not react; the page reads them instead.
// It draws with the native renderer, after the game's frame.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "mods/ui_draw.h"

namespace rex::kernel { class TitleRuntime; }

namespace nplus::mods {

class AchievementsPage {
 public:
  static AchievementsPage& Get();

  void SetTitle(rex::kernel::TitleRuntime* title) { title_ = title; }
  bool IsOpen() const { return open_; }

  // Game thread. Open() is given a way to read DATA: files through the game.
  template <typename ReadFile>
  void Open(ReadFile&& read_file);
  // Filters one controller read; returns true when the game should see an idle pad.
  bool OnPadState(uint16_t buttons, int16_t stick_y);

  // Render thread, at the end of a frame.
  void Draw();

 private:
  struct Entry {
    std::string name, description;
    uint32_t gamerscore = 0;
    bool unlocked = false;
    uint64_t unlock_time = 0;
    std::string icon;  // file name in ui_, empty when the title has none
  };

  void LoadEntries();
  void Move(int delta);

  rex::kernel::TitleRuntime* title_ = nullptr;
  std::mutex mutex_;
  Ui ui_;
  std::vector<Entry> entries_;
  bool open_ = false;
  bool files_loaded_ = false;
  int selected_ = 0, scroll_ = 0;
  uint16_t held_ = 0;          // buttons down at the last read
  int repeat_dir_ = 0, repeat_ticks_ = 0;
  uint32_t close_guard_ = 0;   // reads to swallow after closing (until buttons are released)
};

// The game files the page uses (DATA: paths, read through the game's FSManager).
inline const char* const kAchievementsPageFiles[] = {
    "Loc\\English\\uni 05_53_s24.font",
    "Loc\\English\\uni 05_53_s24_0.png",
    "Loc\\English\\uni 05_53_s12.font",
    "Loc\\English\\uni 05_53_s12_0.png",
    "Textures\\UserInterface\\N+Logo.png",
    "Textures\\UserInterface\\PanelTop.png",
    "Textures\\UserInterface\\ButtonIcons.png",
    "Textures\\CustomGlyphs.png",
};

template <typename ReadFile>
void AchievementsPage::Open(ReadFile&& read_file) {
  {
    std::lock_guard lock(mutex_);
    if (!files_loaded_) {
      for (const char* name : kAchievementsPageFiles) {
        std::vector<uint8_t> data = read_file(std::string("DATA:") + name);
        if (!data.empty()) ui_.AddFile(name, std::move(data));
      }
      files_loaded_ = true;
    }
  }
  LoadEntries();
  std::lock_guard lock(mutex_);
  selected_ = scroll_ = 0;
  held_ = 0xFFFF;  // ignore whatever opened the page until it is released
  repeat_dir_ = repeat_ticks_ = 0;
  open_ = true;
}

}  // namespace nplus::mods
