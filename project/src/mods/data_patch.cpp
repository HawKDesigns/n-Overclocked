#include "mods/data_patch.h"
#include "mods/deaths.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <unordered_map>

#include <rex/logging/log_category.h>

#include "mods/guest.h"
#include "mods/achievement_toast.h"
#include "mods/costumes.h"
#include "mods/level_colours.h"
#include "mods/skins.h"
#include "mods/trails.h"
#include "mods/ui_draw.h"

namespace nplus::mods {

namespace {

// ---------------------------------------------------------------- .nscr
//
// A screen file is a tree of controls, all big-endian:
//   u32 version, str name, then the root control.
//   control: u32 type, u32 id, str name, i32 x, y, w, h, [version >= 2: f32 x2],
//            type data (type 1 panels end with u32 child count + children).
//   str: u8 length + bytes.
// Type data seen in Settings.nscr: 3 text (string id, alignment, colour),
// 9 selection box and 10 slider (left, right, up, down control ids).

struct Control {
  size_t start = 0;     // offset of the type field
  size_t rect = 0;      // offset of x
  size_t data = 0;      // offset of the type data
  uint32_t type = 0, id = 0;
};

uint32_t Get32(const std::vector<uint8_t>& d, size_t o) {
  return uint32_t(d[o]) << 24 | uint32_t(d[o + 1]) << 16 | uint32_t(d[o + 2]) << 8 | d[o + 3];
}
void Put32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
  d[o] = uint8_t(v >> 24), d[o + 1] = uint8_t(v >> 16), d[o + 2] = uint8_t(v >> 8), d[o + 3] = uint8_t(v);
}
void Append32(std::vector<uint8_t>& out, uint32_t v) {
  out.insert(out.end(), {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)});
}

std::optional<Control> FindControl(const std::vector<uint8_t>& d, const std::string& name, uint32_t type) {
  const std::string needle = std::string(1, char(name.size())) + name;
  for (size_t at = 0;;) {
    auto it = std::search(d.begin() + at, d.end(), needle.begin(), needle.end());
    if (it == d.end()) return std::nullopt;
    const size_t pos = size_t(it - d.begin());
    at = pos + 1;
    if (pos < 8 || pos + needle.size() + 24 > d.size()) continue;
    if (Get32(d, pos - 8) != type) continue;
    Control c;
    c.start = pos - 8;
    c.type = type;
    c.id = Get32(d, pos - 4);
    c.rect = pos + needle.size();
    c.data = c.rect + 16 + 8;
    return c;
  }
}

std::vector<uint8_t> MakeControl(uint32_t type, uint32_t id, const std::string& name, int32_t x, int32_t y,
                                 int32_t w, int32_t h, std::initializer_list<uint32_t> data) {
  std::vector<uint8_t> out;
  Append32(out, type);
  Append32(out, id);
  out.push_back(uint8_t(name.size()));
  out.insert(out.end(), name.begin(), name.end());
  for (int32_t v : {x, y, w, h}) Append32(out, uint32_t(v));
  Append32(out, 0);  // version >= 2 floats (0.0f)
  Append32(out, 0);
  for (uint32_t v : data) Append32(out, v);
  return out;
}

}  // namespace

bool PatchSettingsScreen(std::vector<uint8_t>& d) {
  if (d.size() < 16 || Get32(d, 0) < 2) return false;
  if (FindControl(d, "SelectionBoxTrail", 9)) return false;  // already patched
  auto panel = FindControl(d, "Panel", 1);
  auto ninja_select = FindControl(d, "NinjaSelect", 9);
  auto vibration = FindControl(d, "SelectionBoxVibration", 9);
  auto vibration_label = FindControl(d, "LabelVibration", 3);
  if (!panel || !ninja_select || !vibration || !vibration_label) {
    REXLOG_WARN("nplus mods: Settings.nscr has an unexpected layout; the Trail option is not added");
    return false;
  }
  const uint32_t label_colour = Get32(d, vibration_label->data + 8);
  const uint32_t label_align = Get32(d, vibration_label->data + 4);

  // Eight rows now share the space five had: 34 px apart instead of 50,
  // each 31 tall instead of 40. The labels and boxes move left, and the
  // ninja's preview fills the space beside Appearance down to Allow Blood,
  // with room for its trail.
  constexpr int32_t kTop = 98, kPitch = 34, kH = 31;
  // The panel is 160 px wider than the game's (836 instead of 676, still
  // centred); the extra width goes to the preview and the long controls.
  constexpr int32_t kWiden = 160;
  constexpr int32_t kLabelX = 16, kLabelW = 240, kBoxX = 262, kBoxW = 240, kSliderW = 378 + kWiden;
  auto row_y = [&](int i) { return kTop + kPitch * i; };
  struct Row { const char* name; uint32_t type; int row; int32_t x, w; };
  const Row rows[] = {
      {"SoundTxt", 3, 0, kLabelX, kLabelW},        {"SoundSlider", 10, 0, kBoxX, kSliderW},
      {"MusicTxt", 3, 1, kLabelX, kLabelW},        {"MusicSlider", 10, 1, kBoxX, kSliderW},
      {"DefaultNinjaTxt", 3, 2, kLabelX, kLabelW}, {"NinjaSelect", 9, 2, kBoxX, kBoxW},
      {"LabelVibration", 3, 6, kLabelX, kLabelW},  {"SelectionBoxVibration", 9, 6, kBoxX, 120},
      {"LabelBlood", 3, 7, kLabelX, kLabelW},      {"SelectionBoxGore", 9, 7, kBoxX, 120},
  };
  for (const Row& r : rows)
    if (auto c = FindControl(d, r.name, r.type)) {
      Put32(d, c->rect + 0, uint32_t(r.x));
      Put32(d, c->rect + 4, uint32_t(row_y(r.row)));
      Put32(d, c->rect + 8, uint32_t(r.w));
      Put32(d, c->rect + 12, uint32_t(kH));
    }
  // The preview: beside the boxes, from Appearance to Allow Blood.
  constexpr int32_t kArtX = kBoxX + kBoxW + 6, kArtW = 656 + kWiden - kArtX;
  {
    const int32_t px = int32_t(Get32(d, panel->rect));
    Put32(d, panel->rect + 0, uint32_t(px - kWiden / 2));
    Put32(d, panel->rect + 8, Get32(d, panel->rect + 8) + uint32_t(kWiden));
    struct Grow { const char* name; uint32_t type; bool move; };  // wider, or moved right
    for (const Grow& g : {Grow{"RenderablePanel1", 8, false}, Grow{"BarArt", 5, false}, Grow{"BarArt2", 5, false},
                          Grow{"OkBtn", 2, false}, Grow{"ButtonResetToDefaults", 2, false},
                          Grow{"UserMapsTxt", 3, true}, Grow{"UserMapsSelect", 9, true}})
      if (auto c = FindControl(d, g.name, g.type)) {
        const size_t field = g.move ? c->rect + 0 : c->rect + 8;
        Put32(d, field, Get32(d, field) + uint32_t(kWiden));
      }
  }
  const int32_t art_y = row_y(2), art_h = row_y(7) + kH - row_y(2);
  if (auto bg = FindControl(d, "StaticArtNinjaBackground", 5)) {
    Put32(d, bg->rect + 0, uint32_t(kArtX)), Put32(d, bg->rect + 4, uint32_t(art_y));
    Put32(d, bg->rect + 8, uint32_t(kArtW)), Put32(d, bg->rect + 12, uint32_t(art_h));
  }
  // The ninja runs at the right of the box, its trail streaming out to the
  // left (trails.cpp clips it to the box: 248 px left of the ninja's centre,
  // 60 right, 93 up and down).
  if (auto art = FindControl(d, "NinjaArt", 11)) {
    constexpr int32_t kNinjaW = 120;
    Put32(d, art->rect + 0, uint32_t(kArtX + kArtW - kNinjaW)), Put32(d, art->rect + 4, uint32_t(art_y));
    Put32(d, art->rect + 8, uint32_t(kNinjaW)), Put32(d, art->rect + 12, uint32_t(art_h));
  }

  // Navigation: Appearance -> Trail -> Level colours -> Death -> Vibration.
  constexpr uint32_t kTrailLabelId = 29, kTrailBoxId = 30, kColoursLabelId = 31, kColoursBoxId = 32;
  constexpr uint32_t kDeathLabelId = 33, kDeathBoxId = 34;
  Put32(d, ninja_select->data + 12, kTrailBoxId);  // down
  Put32(d, vibration->data + 8, kDeathBoxId);      // up

  std::vector<uint8_t> added = MakeControl(3, kTrailLabelId, "LabelTrail", kLabelX, row_y(3), kLabelW, kH,
                                           {kStrTrail, label_align, label_colour});
  auto append = [&](const std::vector<uint8_t>& c) { added.insert(added.end(), c.begin(), c.end()); };
  append(MakeControl(9, kTrailBoxId, "SelectionBoxTrail", kBoxX, row_y(3), kBoxW, kH,
                     {0xFFFFFFFFu, 0xFFFFFFFFu, ninja_select->id, kColoursBoxId}));
  append(MakeControl(3, kColoursLabelId, "LabelLevelColours", kLabelX, row_y(4), kLabelW, kH,
                     {kStrLevelColours, label_align, label_colour}));
  append(MakeControl(9, kColoursBoxId, "SelectionBoxLevelColours", kBoxX, row_y(4), kBoxW, kH,
                     {0xFFFFFFFFu, 0xFFFFFFFFu, kTrailBoxId, kDeathBoxId}));
  append(MakeControl(3, kDeathLabelId, "LabelDeath", kLabelX, row_y(5), kLabelW, kH, {kStrDeath, label_align, label_colour}));
  append(MakeControl(9, kDeathBoxId, "SelectionBoxDeath", kBoxX, row_y(5), kBoxW, kH,
                     {0xFFFFFFFFu, 0xFFFFFFFFu, kColoursBoxId, vibration->id}));

  // Children of Panel follow its count; the vibration box is its last child.
  const size_t insert_at = vibration->data + 16;
  Put32(d, panel->data, Get32(d, panel->data) + 6);
  d.insert(d.begin() + ptrdiff_t(insert_at), added.begin(), added.end());
  return true;
}

// ---------------------------------------------------------------- localize.dat
// UTF-16LE text: `ID<tab><tab>"text"<tab><tab>// comment` per line.

namespace {

void AppendUtf16(std::vector<uint8_t>& d, const std::string& ascii) {
  for (char c : ascii) {
    d.push_back(uint8_t(c));
    d.push_back(0);
  }
}

std::string Line(uint32_t id, const std::string& text) {
  char num[16];
  std::snprintf(num, sizeof(num), "%05u", id);
  return std::string(num) + "\t\t\"" + text + "\"\t\t// NPlusRecomp\r\n";
}

// Replaces the text of an existing string, keeping its line and comment.
bool ReplaceString(std::vector<uint8_t>& d, uint32_t id, const std::string& text) {
  char num[16];
  std::snprintf(num, sizeof(num), "\n%05u\t", id);
  std::vector<uint8_t> needle;
  AppendUtf16(needle, num);
  auto it = std::search(d.begin(), d.end(), needle.begin(), needle.end());
  if (it == d.end()) return false;
  auto quote = [&](std::vector<uint8_t>::iterator from) {
    for (auto q = from; q + 1 < d.end(); q += 2)
      if (q[0] == '"' && q[1] == 0) return q;
      else if (q[0] == '\n' && q[1] == 0) break;
    return d.end();
  };
  auto open = quote(it + ptrdiff_t(needle.size()));
  if (open == d.end()) return false;
  auto close = quote(open + 2);
  if (close == d.end()) return false;
  std::vector<uint8_t> repl;
  AppendUtf16(repl, text);
  const ptrdiff_t at = open + 2 - d.begin();
  d.erase(open + 2, close);
  d.insert(d.begin() + at, repl.begin(), repl.end());
  return true;
}

}  // namespace

bool PatchLocalization(std::vector<uint8_t>& d) {
  if (d.size() < 2 || d[0] != 0xFF || d[1] != 0xFE) return false;
  // Already there (a second load of the same buffer)?
  std::vector<uint8_t> marker;
  AppendUtf16(marker, Line(kStrTrail, "TRAIL").substr(0, 5));
  if (std::search(d.begin(), d.end(), marker.begin(), marker.end()) != d.end()) return false;

  std::string text = "\r\n#03950-04099\tNPlusRecomp\r\n";
  text += Line(kStrTrail, "TRAIL");
  for (uint32_t i = 0; i < kTrailStyleCount; ++i) text += Line(kStrTrailFirstOption + i, TrailStyleName(TrailStyle(i)));
  text += Line(kStrTrailHelp, "Choose a trail that follows your ninja.");
  for (size_t i = 0; i < ExtraCostumes().size(); ++i) text += Line(kStrCostumeFirstName + uint32_t(i), ExtraCostumes()[i].name);
  for (size_t i = 0; i < ThemedSkins().size(); ++i) text += Line(kStrThemedFirstName + uint32_t(i), ThemedSkins()[i].name);
  text += Line(kStrAchievementsHelp, "Scroll through your achievements.");
  text += Line(kStrLevelColours, "LEVEL COLORS");
  for (uint32_t i = 0; i < kLevelSchemeCount; ++i) text += Line(kStrLevelColoursFirstOption + i, LevelSchemeAt(i).name);
  text += Line(kStrLevelColoursHelp, "Choose the colors and backgrounds of the levels.");
  text += Line(kStrDeath, "DEATH");
  for (uint32_t i = 0; i < kDeathStyleCount; ++i) text += Line(kStrDeathFirstOption + i, DeathStyleName(DeathStyle(i)));
  text += Line(kStrDeathHelp, "Choose what happens when your ninja dies.");
  text += Line(kStrAchievementUnlocked, "ACHIEVEMENT UNLOCKED");
  text += Line(kStrGraphicsSettings, "GRAPHICS SETTINGS");
  text += Line(kStrDisplaySettings, "DISPLAY SETTINGS");
  text += Line(kStrControlSettings, "CONTROL SETTINGS");
  text += Line(kStrGraphicsHelp, "Change the image quality.");
  text += Line(kStrDisplayHelp, "Change the window, screen mode and timing.");
  text += Line(kStrControlSettingsHelp, "Change the buttons and keys for each control.");
  AppendUtf16(d, text);
  // The main menu's last item leaves the game for Windows; Settings is now
  // one of three settings pages.
  ReplaceString(d, 1005, "EXIT TO WINDOWS");
  ReplaceString(d, 10006, "Close N+ and return to Windows.");
  ReplaceString(d, 500, "Do you really want to exit to Windows?");
  ReplaceString(d, 1202, "GAME SETTINGS");
  return true;
}

// ---------------------------------------------------------------- HelpInfo.txt
// Maps a control name to its help-bar text and button hints, per screen.

bool PatchHelpInfo(std::vector<uint8_t>& d) {
  std::string s(d.begin(), d.end());
  if (s.find("SelectionBoxTrail") != std::string::npos) return false;
  const size_t gore = s.find("\t\tSelectionBoxGore");
  if (gore == std::string::npos) return false;
  const size_t close = s.find("\t}", gore);
  if (close == std::string::npos) return false;
  const size_t eol = s.find('\n', close);
  if (eol == std::string::npos) return false;
  auto entry = [](const char* control, uint32_t help) {
    return "\t{\r\n\t\t" + std::string(control) + "\r\n\t\ttxt 0 " + std::to_string(help) +
           "\r\n\t\tkey 3 LS\r\n\t\ttxt 3 10073\r\n\t\ttxt 4 20\r\n\t\tkey 4 B\r\n\t}\r\n";
  };
  const std::string block = entry("SelectionBoxTrail", kStrTrailHelp) + entry("SelectionBoxLevelColours", kStrLevelColoursHelp) +
                            entry("SelectionBoxDeath", kStrDeathHelp);
  s.insert(eol + 1, block);
  // Help & Options: the new buttons, after SettingsBtn.
  if (const size_t settings = s.find("\t\tSettingsBtn"); settings != std::string::npos) {
    const size_t sclose = s.find("\t}", settings);
    const size_t seol = sclose == std::string::npos ? sclose : s.find('\n', sclose);
    if (seol != std::string::npos) {
      auto button = [](const char* control, uint32_t help) {
        return "\t{\r\n\t\t" + std::string(control) + "\r\n\t\ttxt 0 " + std::to_string(help) +
               "\r\n\t\ttxt 3 21\r\n\t\tkey 3 A\r\n\t\ttxt 4 22\r\n\t\tkey 4 B\r\n\t}\r\n";
      };
      s.insert(seol + 1, button("GraphicsSettingsBtn", kStrGraphicsHelp) + button("DisplaySettingsBtn", kStrDisplayHelp) +
                             button("ControlSettingsBtn", kStrControlSettingsHelp));
    }
  }
  d.assign(s.begin(), s.end());
  return true;
}

// ---------------------------------------------------------------- Costumes.txt
// Blocks of key=value lines in braces; the extra costumes go at the end.

bool PatchCostumes(std::vector<uint8_t>& d) {
  std::string s(d.begin(), d.end());
  if (s.find("--NPlusRecomp costumes") != std::string::npos || s.find("Ninja.nchar") == std::string::npos) return false;
  const std::string extra = ExtraCostumesText() + ThemedSkinsCostumesText();
  d.insert(d.end(), extra.begin(), extra.end());
  return true;
}

// ---------------------------------------------------------------- HelpAndOptions.nscr
// Six buttons 46 px apart become nine: GRAPHICS, DISPLAY and CONTROL
// SETTINGS go under (GAME) SETTINGS, and the panel grows to hold them.

bool PatchHelpAndOptionsScreen(std::vector<uint8_t>& d) {
  if (d.size() < 16 || Get32(d, 0) < 2) return false;
  if (FindControl(d, "GraphicsSettingsBtn", 2)) return false;
  auto panel = FindControl(d, "Panel1", 1);
  auto backing = FindControl(d, "RenderablePanel1", 8);
  auto settings = FindControl(d, "SettingsBtn", 2);
  auto credits = FindControl(d, "CreditsBtn", 2);
  auto done = FindControl(d, "DoneBtn", 2);
  if (!panel || !backing || !settings || !credits || !done) {
    REXLOG_WARN("nplus mods: HelpAndOptions.nscr has an unexpected layout; the settings pages are not added");
    return false;
  }
  // Button data after the two floats: left, right, up, down, string, 4, 1, icon, number.
  constexpr uint32_t kGraphicsId = 20, kDisplayId = 21, kControlsId = 22;
  constexpr int32_t kPitch = 46;
  const int32_t settings_y = int32_t(Get32(d, settings->rect + 4));
  const int32_t w = int32_t(Get32(d, settings->rect + 8)), h = int32_t(Get32(d, settings->rect + 12));
  const int32_t x = int32_t(Get32(d, settings->rect));
  const uint32_t extra = 3;
  // Below the new three: CREDITS and DONE move down, and are renumbered.
  Put32(d, credits->rect + 4, uint32_t(settings_y + kPitch * 4));
  Put32(d, done->rect + 4, uint32_t(settings_y + kPitch * 5));
  Put32(d, credits->data + 32, Get32(d, credits->data + 32) + extra);
  Put32(d, done->data + 32, Get32(d, done->data + 32) + extra);
  Put32(d, settings->data + 12, kGraphicsId);  // down
  Put32(d, credits->data + 8, kControlsId);    // up
  // The panel grows by three rows and moves up to stay on screen.
  const int32_t grow = kPitch * int32_t(extra);
  const int32_t panel_y = int32_t(Get32(d, panel->rect + 4));
  const int32_t panel_h = int32_t(Get32(d, panel->rect + 12));
  const int32_t new_y = std::max(60, panel_y - grow / 2 - 20);
  Put32(d, panel->rect + 4, uint32_t(new_y));
  Put32(d, panel->rect + 12, uint32_t(panel_h + grow));
  Put32(d, backing->rect + 12, Get32(d, backing->rect + 12) + uint32_t(grow));

  const uint32_t number = Get32(d, settings->data + 32);
  auto button = [&](uint32_t id, const char* name, int row, uint32_t up, uint32_t down, uint32_t str, uint32_t icon) {
    return MakeControl(2, id, name, x, settings_y + kPitch * row, w, h,
                       {0xFFFFFFFFu, 0xFFFFFFFFu, up, down, str, 4, 1, icon, number + uint32_t(row)});
  };
  std::vector<uint8_t> added = button(kGraphicsId, "GraphicsSettingsBtn", 1, settings->id, kDisplayId,
                                      kStrGraphicsSettings, kIconGraphics);
  for (const auto& c : {button(kDisplayId, "DisplaySettingsBtn", 2, kGraphicsId, kControlsId, kStrDisplaySettings, kIconDisplay),
                        button(kControlsId, "ControlSettingsBtn", 3, kDisplayId, credits->id, kStrControlSettings,
                               kIconControlSettings)})
    added.insert(added.end(), c.begin(), c.end());
  Put32(d, panel->data, Get32(d, panel->data) + extra);
  d.insert(d.begin() + ptrdiff_t(credits->start), added.begin(), added.end());
  return true;
}

// ---------------------------------------------------------------- ButtonIcons.png
// The menu item icons: 47 x 32 cells, grey ones from the top, the same cells
// in yellow (selected) from y 256. Three new ones are drawn into free cells
// in the same flat pixel style.

bool PatchButtonIcons(std::vector<uint8_t>& png) {
  std::vector<uint8_t> px;
  uint32_t w = 0, h = 0;
  if (!DecodePng(png, 4, px, w, h) || w != 512 || h != 512) return false;
  constexpr int kCellW = 47, kCellH = 32, kBlank = 12;  // cell 12: a plain underscore, used as the backing
  auto cell_xy = [](int i, int set) { return std::pair{(i % 10) * kCellW, (i / 10) * kCellH + set * 256}; };
  auto at = [&](int x, int y) { return &px[(size_t(y) * w + size_t(x)) * 4]; };
  for (int set = 0; set < 2; ++set) {
    const uint8_t ink[4] = {uint8_t(set ? 255 : 204), uint8_t(set ? 208 : 204), uint8_t(set ? 0 : 204), 255};
    const uint8_t back[4] = {102, 93, 87, 255};
    for (int icon : {int(kIconGraphics), int(kIconDisplay), int(kIconControlSettings)}) {
      auto [sx, sy] = cell_xy(kBlank, set);
      auto [dx, dy] = cell_xy(icon, set);
      // Copy the backing (its tab and corner), without the underscore.
      for (int y = 0; y < kCellH; ++y)
        for (int x = 0; x < kCellW; ++x) {
          const uint8_t* s = at(sx + x, sy + y);
          uint8_t* o = at(dx + x, dy + y);
          const bool is_ink = s[3] == 255 && std::abs(int(s[0]) - ink[0]) < 3 && std::abs(int(s[1]) - ink[1]) < 3 &&
                              std::abs(int(s[2]) - ink[2]) < 3;
          std::memcpy(o, is_ink ? back : s, 4);
        }
      // The glyph, on a 45 x 31 grid (the icons sit in x 9..37, y 3..28).
      auto dot = [&](int x, int y) {
        if (x >= 0 && y >= 0 && x < kCellW && y < kCellH) std::memcpy(at(dx + x, dy + y), ink, 4);
      };
      auto hole = [&](int x, int y) {
        if (x >= 0 && y >= 0 && x < kCellW && y < kCellH) std::memcpy(at(dx + x, dy + y), back, 4);
      };
      auto fill = [&](int x0, int y0, int x1, int y1, bool ink_on) {
        for (int y = y0; y <= y1; ++y)
          for (int x = x0; x <= x1; ++x) ink_on ? dot(x, y) : hole(x, y);
      };
      auto disc = [&](float cx, float cy, float r, bool ink_on) {
        for (int y = int(cy - r - 1); y <= int(cy + r + 1); ++y)
          for (int x = int(cx - r - 1); x <= int(cx + r + 1); ++x)
            if ((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy) <= r * r) ink_on ? dot(x, y) : hole(x, y);
      };
      switch (icon) {
        case kIconGraphics:  // a framed picture: hills and a sun
          fill(10, 4, 36, 27, true);
          fill(13, 7, 33, 24, false);
          disc(28.5f, 11.5f, 2.6f, true);
          for (int y = 12; y <= 24; ++y) {
            const int big = (y - 12);         // the big hill, peak at x 19
            const int small = (y - 16) * 6 / 5;  // the small one, peak at x 28
            fill(std::max(13, 19 - big), y, std::min(33, 19 + big), y, true);
            if (y >= 16) fill(std::max(13, 28 - small), y, std::min(33, 28 + small), y, true);
          }
          break;
        case kIconDisplay:  // a monitor on a stand
          fill(9, 4, 37, 22, true);
          fill(12, 7, 34, 19, false);
          fill(21, 23, 25, 25, true);
          fill(16, 26, 30, 28, true);
          break;
        case kIconControlSettings: {  // a controller
          fill(13, 8, 33, 19, true);
          disc(13.5f, 14.5f, 5.6f, true), disc(32.5f, 14.5f, 5.6f, true);
          // grips
          for (int y = 18; y <= 26; ++y) {
            const int k = (y - 18) / 3;
            fill(9 + k, y, 15 + k / 2, y, true);
            fill(31 - k / 2, y, 37 - k, y, true);
          }
          // d-pad and buttons, cut out
          fill(12, 13, 16, 15, false), fill(13, 12, 15, 16, false);
          disc(31.5f, 12.5f, 1.3f, false), disc(31.5f, 16.5f, 1.3f, false);
          disc(29.5f, 14.5f, 1.3f, false), disc(33.5f, 14.5f, 1.3f, false);
          fill(21, 11, 25, 12, false);
          break;
        }
      }
    }
  }
  png = EncodePng(px, w, h);
  return true;
}

bool PatchDataFile(const std::string& path, std::vector<uint8_t>& data) {
  std::string p = path;
  std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return char(std::tolower(c == '/' ? '\\' : c)); });
  if (p.rfind("data:", 0) != 0) return false;  // the game's own data, not DLC packs
  auto ends = [&](const std::string& tail) { return p.size() >= tail.size() && p.compare(p.size() - tail.size(), tail.size(), tail) == 0; };
  if (ends("screens\\settings.nscr")) return PatchSettingsScreen(data);
  if (ends("screens\\helpandoptions.nscr")) return PatchHelpAndOptionsScreen(data);
  if (ends("userinterface\\buttonicons.png")) return PatchButtonIcons(data);
  if (ends("\\localize.dat")) return PatchLocalization(data);
  if (ends("helpinfo.txt")) return PatchHelpInfo(data);
  if (ends("\\costumes.txt") || p == "data:costumes.txt") return PatchCostumes(data);
  return false;
}

}  // namespace nplus::mods

// ---------------------------------------------------------------- hook

namespace {
// Edited files, built once and kept for the life of the process: the zip
// lookup hands out pointers into its own cache that callers copy from and
// never free, so ours are handed out the same way.
struct PatchedFile {
  uint32_t buffer = 0, size = 0;
  bool unchanged = false;
};
std::mutex g_patch_mutex;
std::unordered_map<std::string, PatchedFile> g_patched;
}  // namespace

REX_EXTERN(sub_82385508);  // malloc
REX_EXTERN(__imp__sub_822A1C40);

// FSManager: find a DATA: path in the mounted zips.
// (this, const char* path, const void** data, u32* size) -> bool. The data
// stays owned by FSManager; every loader (screens, help, localisation, ...)
// copies out of it.
namespace {
// Game files the project's own drawing uses (the achievement pop-up's font and
// icons, the level background to recolour), read through the game's file
// system as soon as it answers, and handed over once.
struct WantedFile {
  const char* path;
  void (*deliver)(const char* path, std::vector<uint8_t> data);
  bool done = false;
};
std::vector<WantedFile> g_wanted;
uint32_t g_wanted_tries = 0;

void DeliverToast(const char* path, std::vector<uint8_t> data) {
  nplus::mods::AchievementToast::Get().AddFile(path, std::move(data));
}
void DeliverPattern(const char*, std::vector<uint8_t> data) {
  nplus::mods::LevelColours::Get().SetPatternSource(std::move(data));
}

void FetchWantedFiles(PPCContext& ctx, uint8_t* base, uint32_t fsmgr) {
  using namespace nplus::mods;
  if (g_wanted.empty() && g_wanted_tries == 0) {
    for (const char* f : kAchievementToastFiles) g_wanted.push_back({f, DeliverToast});
    g_wanted.push_back({kLevelPatternFile, DeliverPattern});
  }
  if (g_wanted_tries > 400) return;  // not in this game's data: give up
  bool missing = false;
  for (WantedFile& w : g_wanted) {
    if (w.done) continue;
    GuestCall call(ctx, base, 512);
    const uint32_t scratch = call.Scratch();
    const std::string path = std::string("DATA:") + w.path;
    std::memcpy(base + scratch + 16, path.c_str(), path.size() + 1);
    St32(base, scratch, 0), St32(base, scratch + 4, 0);
    const uint32_t ok = call.Call(__imp__sub_822A1C40, fsmgr, scratch + 16, scratch, scratch + 4);
    const uint32_t data = Ld32(base, scratch), size = Ld32(base, scratch + 4);
    if ((ok & 0xFF) && data && size && size < (16u << 20)) {
      w.deliver(w.path, std::vector<uint8_t>(base + data, base + data + size));
      w.done = true;
    } else {
      missing = true;
    }
  }
  if (missing && ++g_wanted_tries == 400) REXLOG_WARN("nplus mods: some of the files the pop-ups and level colours use were not found");
  if (!missing) g_wanted_tries = 401;
}
}  // namespace

REX_HOOK_RAW(sub_822A1C40) {
  using namespace nplus::mods;
  const uint32_t fsmgr = ctx.r3.u32, path_ptr = ctx.r4.u32, data_ptr = ctx.r5.u32, size_ptr = ctx.r6.u32;
  const std::string path = LdStr(base, path_ptr);
  {
    std::lock_guard lock(g_patch_mutex);
    if (g_wanted_tries <= 400) FetchWantedFiles(ctx, base, fsmgr);
  }
  __imp__sub_822A1C40(ctx, base);
  if (!data_ptr || !size_ptr) return;
  const bool found = ctx.r3.u32 & 0xFF;
  const int skin = found ? -1 : ThemedSkinForPath(path);
  if (!found && skin < 0) return;

  std::lock_guard lock(g_patch_mutex);
  auto it = g_patched.find(path);
  if (it == g_patched.end()) {
    PatchedFile file;
    std::vector<uint8_t> data;
    if (skin >= 0) {
      // A themed skin: built from the game's own Ninja.nchar.
      GuestCall call(ctx, base, 128);
      const uint32_t scratch = call.Scratch();
      static const char kNinja[] = "DATA:Characters/Ninja.nchar";
      std::memcpy(base + scratch + 16, kNinja, sizeof(kNinja));
      St32(base, scratch, 0), St32(base, scratch + 4, 0);
      PPCContext& c = call.Ctx();
      c.r3.u64 = fsmgr, c.r4.u64 = scratch + 16, c.r5.u64 = scratch, c.r6.u64 = scratch + 4;
      const uint64_t sp = c.r1.u64;
      __imp__sub_822A1C40(c, base);
      c.r1.u64 = sp;
      const uint32_t nb = Ld32(base, scratch), ns = Ld32(base, scratch + 4);
      std::vector<uint8_t> ninja;
      if ((c.r3.u32 & 0xFF) && nb && ns && ns < (8u << 20)) ninja.assign(base + nb, base + nb + ns);
      if (!BuildThemedSkin(skin, ninja, data)) {
        REXLOG_WARN("nplus mods: could not build {}", path);
        data.clear();
      }
    } else {
      const uint32_t buffer = Ld32(base, data_ptr), size = Ld32(base, size_ptr);
      if (buffer && size <= (64u << 20)) data.assign(base + buffer, base + buffer + size);
      if (!PatchDataFile(path, data)) data.clear();
    }
    if (data.empty()) {
      file.unchanged = true;
    } else {
      GuestCall call(ctx, base);
      file.buffer = call.Call(sub_82385508, uint32_t(data.size()));
      file.size = uint32_t(data.size());
      if (file.buffer) {
        std::memcpy(base + file.buffer, data.data(), data.size());
        REXLOG_INFO("nplus mods: {} {} ({} bytes)", skin >= 0 ? "built" : "patched", path, data.size());
      } else {
        file.unchanged = true;
      }
    }
    it = g_patched.emplace(path, file).first;
  }
  if (it->second.unchanged) return;
  St32(base, data_ptr, it->second.buffer);
  St32(base, size_ptr, it->second.size);
  ctx.r3.u64 = 1;
}
