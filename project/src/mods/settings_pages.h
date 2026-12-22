// The GRAPHICS, DISPLAY and CONTROL SETTINGS pages under Help & Options.
//
// The menu's new buttons (HelpAndOptions.nscr, data_patch.cpp) reach the
// screen's button handler (0x82166BE8) by name; the hook opens these pages
// there. Like the achievements page they are drawn over the game's frame in
// the style of its own Settings screen (its panel, rows, selection boxes,
// buttons, font, icons and help bar, from the player's game data), and while
// one is open the game's controller reads come back idle and the page reads
// them instead.
//
// Every change applies at once; OK keeps the changes (setting_overrides.h),
// B offers to discard them, RESET TO DEFAULTS restores the defaults.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "gfx/renderer.h"
#include "mods/ui_draw.h"

namespace rex::hid { class IInputSystem; }

namespace nplus::mods {

// The renderer options as the nplus.* settings hold them now.
gfx::RendererConfig RendererConfigFromSettings();

enum class SettingsPageKind { kGraphics, kDisplay, kControls };

// One pad reading: XINPUT_GAMEPAD.
struct PadReading {
  uint16_t buttons = 0;
  uint8_t left_trigger = 0, right_trigger = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

class SettingsPages {
 public:
  static SettingsPages& Get();

  void SetInput(rex::hid::IInputSystem* input) { input_ = input; }
  bool IsOpen() const { return open_; }

  // Game thread. `read_file` reads a DATA: file through the game.
  void Open(SettingsPageKind kind, const std::function<std::vector<uint8_t>(const std::string&)>& read_file);
  // Filters one controller read; returns true when the game should see an idle pad.
  bool OnPadState(const PadReading& pad);

  // Render thread, at the end of a frame.
  void Draw();

 private:
  struct Option {
    std::string label, help;
    std::vector<std::string> names;
    int index = 0, initial = 0, fallback = 0;  // now, when the page opened, the default
    bool restart = false;                      // applies on the next start
    std::function<bool()> enabled;             // greyed out when it returns false
  };
  // A row of the controls page: one pad input of the game.
  struct Binding {
    std::string label;
    const char* keybind;  // hid.keybind_* suffix
    int pad;              // index in the remappable pad inputs, -1 for a stick direction
    const char* fixed;    // what the controller column shows when pad < 0
  };
  enum class Capture { kNone, kKey, kPad };

  void BuildGraphics();
  void BuildDisplay();
  void BuildControls();
  void ApplyOptions();  // the options of the open page, to the settings
  void SaveOptions();
  void Close(bool keep);
  bool Changed() const;
  void ResetToDefaults();

  int RowCount() const;  // rows plus the two buttons
  void Move(int delta);
  void Change(int delta);
  void Activate();

  // Controls page.
  std::string KeyText(int row, int slot) const;
  void SetKey(int row, int slot, const std::string& source);
  std::string PadText(int row) const;
  void SetPad(int row, int physical);
  void PollCapture(const PadReading& pad);

  void DrawOptions(Ui& ui);
  void DrawControls(Ui& ui);
  void DrawButtons(Ui& ui, float x, float y, float w, int first_row);
  void DrawHelpBar(Ui& ui, const std::string& text, bool buttons_row);
  void DrawDialog(Ui& ui);

  rex::hid::IInputSystem* input_ = nullptr;
  std::mutex mutex_;
  Ui ui_;
  bool files_loaded_ = false;
  bool open_ = false;
  SettingsPageKind kind_ = SettingsPageKind::kGraphics;
  std::string title_;
  std::vector<Option> options_;
  std::vector<Binding> bindings_;
  std::vector<std::string> key_initial_;   // hid.keybind_* text per row when the page opened
  std::string remap_initial_, remap_;       // hid.pad_remap
  int selected_ = 0, column_ = 0, scroll_ = 0;
  bool dialog_ = false;
  int dialog_choice_ = 1;  // 0 yes, 1 no
  Capture capture_ = Capture::kNone;
  bool capture_armed_ = false;  // everything was let go since the capture started
  uint32_t capture_ticks_ = 0;
  uint16_t held_ = 0;
  int repeat_dir_ = 0, repeat_ticks_ = 0, repeat_axis_ = 0;
  uint32_t close_guard_ = 0;
};

}  // namespace nplus::mods
