#include "mods/settings_pages.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
#include <windows.h>
#endif

#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/logging/log_category.h>
#include <rex/settings_registry.h>

#include "d3d/engine_bridge.h"
#include "mods/data_patch.h"
#include "mods/guest.h"
#include "mods/setting_overrides.h"
#include "settings.h"

namespace nplus::mods {

namespace {

// Controller buttons (XINPUT_GAMEPAD).
constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kStart = 0x0010, kBack = 0x0020,
                   kA = 0x1000, kB = 0x2000, kX = 0x4000;

// The pad inputs the controller column can remap: game input = physical input.
struct PadInput {
  const char* name;  // in hid.pad_remap
  uint16_t bit;      // 0 for a trigger
  int trigger;       // 0 none, 1 left, 2 right
  const char* text;  // shown when there is no glyph
};
constexpr PadInput kPad[] = {
    {"A", 0x1000, 0, "A"},          {"B", 0x2000, 0, "B"},        {"X", 0x4000, 0, "X"},
    {"Y", 0x8000, 0, "Y"},          {"LB", 0x0100, 0, "LB"},      {"RB", 0x0200, 0, "RB"},
    {"LT", 0, 1, "LT"},             {"RT", 0, 2, "RT"},           {"BACK", 0x0020, 0, "BACK"},
    {"START", 0x0010, 0, "START"},  {"LS", 0x0040, 0, "LS"},      {"RS", 0x0080, 0, "RS"},
    {"UP", 0x0001, 0, "D-PAD UP"},  {"DOWN", 0x0002, 0, "D-PAD DOWN"},
    {"LEFT", 0x0004, 0, "D-PAD LEFT"}, {"RIGHT", 0x0008, 0, "D-PAD RIGHT"},
};
constexpr int kPadCount = int(std::size(kPad));

bool PadDown(const PadReading& p, int i) {
  const PadInput& in = kPad[i];
  if (in.trigger == 1) return p.left_trigger > 128;
  if (in.trigger == 2) return p.right_trigger > 128;
  return (p.buttons & in.bit) != 0;
}

// Glyphs in CustomGlyphs.png and icons in ButtonIcons.png.
struct Cell { float x, y, w, h; };
constexpr Cell kGlyphA = {0, 0, 24, 24}, kGlyphB = {25, 0, 24, 24}, kGlyphX = {50, 0, 24, 24}, kGlyphY = {75, 0, 24, 24},
               kGlyphRT = {100, 0, 25, 24}, kGlyphLT = {126, 0, 24, 24}, kGlyphLS = {151, 0, 23, 24},
               kGlyphRS = {176, 0, 24, 24}, kGlyphRB = {0, 25, 24, 24}, kGlyphLB = {25, 25, 24, 24};
const Cell* PadGlyph(int i) {
  static const Cell* const glyphs[] = {&kGlyphA, &kGlyphB, &kGlyphX, &kGlyphY, &kGlyphLB, &kGlyphRB, &kGlyphLT, &kGlyphRT,
                                       nullptr,  nullptr,  &kGlyphLS, &kGlyphRS, nullptr, nullptr, nullptr, nullptr};
  return glyphs[i];
}
Cell IconCell(int index, bool yellow) {
  return {float(index % 10 * 47), float(index / 10 * 32 + (yellow ? 256 : 0)), 47, 32};
}
constexpr int kIconReset = 6, kIconCheck = 10, kIconCross = 11;

std::string Upper(std::string s) {
  for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
  return s;
}
std::vector<std::string> Split(const std::string& s) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= s.size()) {
    const size_t comma = s.find(',', start);
    std::string part = s.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    while (!part.empty() && part.front() == ' ') part.erase(part.begin());
    while (!part.empty() && part.back() == ' ') part.pop_back();
    if (!part.empty()) out.push_back(part);
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return out;
}

int Nearest(const std::vector<double>& values, double v) {
  int best = 0;
  for (int i = 1; i < int(values.size()); ++i)
    if (std::fabs(values[size_t(i)] - v) < std::fabs(values[size_t(best)] - v)) best = i;
  return best;
}
double Num(std::string_view name) { return std::strtod(GetSettingText(name).c_str(), nullptr); }
bool IsOn(std::string_view name) { return GetSettingText(name) == "true"; }

// Graphics.
const std::vector<double> kScales = {0.5, 0.75, 1.0, 1.5, 2.0};
const std::vector<double> kMsaa = {1, 2, 4, 8};
const std::vector<double> kSharpen = {0.0, 0.25, 0.5, 0.75, 1.0};
const std::vector<double> kAniso = {1, 2, 4, 8, 16};
const char* const kFilters[] = {"bilinear", "sharp_bilinear", "integer", "nearest"};
// Display.
struct Size { int w, h; };
constexpr Size kSizes[] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160}};

Size DesktopSize() {
#if defined(_WIN32)
  return {GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
#else
  return {0, 0};
#endif
}

constexpr std::string_view kGraphicsSettings[] = {"nplus.internal_scale", "nplus.msaa", "nplus.post_aa",
                                                  "nplus.sharpen", "nplus.anisotropy", "nplus.scale_filter"};
constexpr std::string_view kDisplaySettings[] = {"ui.fullscreen", "ui.fullscreen_exclusive", "ui.window_width",
                                                 "ui.window_height", "nplus.aspect", "ui.aspect_ratio",
                                                 "nplus.vsync", "gpu.vsync", "nplus.frame_latency", "nplus.hdr"};

// Layout, in the game's 1280x720 UI space (its Settings screen's).
constexpr float kRowPitch = 38, kRowH = 34;

}  // namespace

gfx::RendererConfig RendererConfigFromSettings() {
  auto& s = nplus::Settings();
  gfx::RendererConfig cfg;
  cfg.api = s.graphics_api.Get();
  cfg.adapter = s.adapter.Get();
  cfg.internal_scale = s.internal_scale.Get();
  cfg.msaa = uint32_t(s.msaa.Get());
  cfg.fxaa = s.post_aa.Get() == "fxaa";
  cfg.sharpen = float(s.sharpen.Get());
  cfg.anisotropy = uint32_t(s.anisotropy.Get());
  cfg.scale_filter = s.scale_filter.Get();
  cfg.keep_aspect = s.aspect.Get() != "stretch";
  cfg.vsync = s.vsync.Get();
  cfg.frame_latency = uint32_t(s.frame_latency.Get());
  cfg.hdr = s.hdr.Get();
  cfg.debug = s.debug_layer.Get();
  return cfg;
}

SettingsPages& SettingsPages::Get() {
  static SettingsPages pages;
  return pages;
}

// ---------------------------------------------------------------- pages

void SettingsPages::BuildGraphics() {
  title_ = "GRAPHICS SETTINGS";
  options_.clear();
  auto add = [&](const char* label, const char* help, std::vector<std::string> names, int index, int fallback) {
    Option o;
    o.label = label, o.help = help, o.names = std::move(names), o.index = o.initial = index, o.fallback = fallback;
    options_.push_back(std::move(o));
  };
  const double scale = Num("nplus.internal_scale");
  add("RESOLUTION SCALE", "Render above your screen's resolution for smoother edges, or below for speed.",
      {"50%", "75%", "100%", "150%", "200%"}, Nearest(kScales, scale <= 0 ? 1.0 : scale), 2);
  add("MSAA", "Multisample anti-aliasing smooths the edges of the level and the ninja.", {"OFF", "2X", "4X", "8X"},
      Nearest(kMsaa, Num("nplus.msaa")), 2);
  add("EDGE SMOOTHING", "Smooths the edges that are left after MSAA (FXAA).", {"OFF", "ON"},
      GetSettingText("nplus.post_aa") == "fxaa" ? 1 : 0, 1);
  add("SHARPENING", "Sharpens the picture, most useful below 100% resolution scale.", {"OFF", "25%", "50%", "75%", "100%"},
      Nearest(kSharpen, Num("nplus.sharpen")), 0);
  add("TEXTURE FILTERING", "Anisotropic filtering keeps textures sharp at an angle.", {"OFF", "2X", "4X", "8X", "16X"},
      Nearest(kAniso, Num("nplus.anisotropy")), 4);
  int filter = 0;
  for (int i = 0; i < 4; ++i)
    if (GetSettingText("nplus.scale_filter") == kFilters[i]) filter = i;
  add("SCALING FILTER", "How the picture is fitted to your screen.", {"SMOOTH", "SHARP", "WHOLE MULTIPLES", "PIXELATED"},
      filter, 0);
}

void SettingsPages::BuildDisplay() {
  title_ = "DISPLAY SETTINGS";
  options_.clear();
  auto add = [&](const char* label, const char* help, std::vector<std::string> names, int index, int fallback) {
    Option o;
    o.label = label, o.help = help, o.names = std::move(names), o.index = o.initial = index, o.fallback = fallback;
    options_.push_back(std::move(o));
    return &options_.back();
  };
  const int mode = !IsOn("ui.fullscreen") ? 0 : IsOn("ui.fullscreen_exclusive") ? 2 : 1;
  add("DISPLAY MODE", "Play in a window, in a borderless window over the whole screen, or in exclusive fullscreen.",
      {"WINDOWED", "BORDERLESS", "FULLSCREEN"}, mode, 1);
  // Window sizes that fit the screen (all of them when its size is unknown).
  const Size desktop = DesktopSize();
  std::vector<std::string> sizes;
  const int ww = int(Num("ui.window_width")), wh = int(Num("ui.window_height"));
  int current = -1, fallback = 0;
  for (const Size& s : kSizes) {
    if (desktop.w > 0 && (s.w > desktop.w || s.h > desktop.h)) continue;
    if (s.w == ww && s.h == wh) current = int(sizes.size());
    if (s.w == 1920 || sizes.empty() || (desktop.w && s.w <= desktop.w * 3 / 4)) fallback = int(sizes.size());
    sizes.push_back(std::to_string(s.w) + " X " + std::to_string(s.h));
  }
  if (current < 0 && ww > 0 && wh > 0) {
    current = int(sizes.size());
    sizes.push_back(std::to_string(ww) + " X " + std::to_string(wh));
  }
  Option* window = add("WINDOW SIZE", "The size of the window when playing in a window.", sizes, std::max(0, current), fallback);
  window->enabled = [this] { return options_[0].index == 0; };
  add("ASPECT", "Keep the game's 16:9 shape with bars at the sides, or stretch it to fill the screen.",
      {"16:9", "STRETCH"}, GetSettingText("nplus.aspect") == "stretch" ? 1 : 0, 0);
  add("VSYNC", "Wait for the screen between frames: no tearing, a little more delay.", {"OFF", "ON"},
      IsOn("nplus.vsync") ? 1 : 0, 1);
  add("FRAME QUEUE", "How many frames may wait for the graphics card: 1 for the least delay, 3 for the smoothest.",
      {"1", "2", "3"}, std::clamp(int(Num("nplus.frame_latency")), 1, 3) - 1, 0);
  Option* hdr = add("HDR OUTPUT", "Output in HDR on screens that support it.", {"OFF", "ON"}, IsOn("nplus.hdr") ? 1 : 0, 0);
  hdr->restart = true;
}

void SettingsPages::BuildControls() {
  title_ = "CONTROL SETTINGS";
  bindings_ = {
      {"JUMP / SELECT", "a", 0, nullptr},        {"BACK", "b", 1, nullptr},
      {"RESTART", "x", 2, nullptr},              {"LEADERBOARD", "y", 3, nullptr},
      {"JUMP", "left_trigger", 6, nullptr},      {"JUMP", "right_trigger", 7, nullptr},
      {"PREVIOUS", "left_shoulder", 4, nullptr}, {"NEXT", "right_shoulder", 5, nullptr},
      {"PAUSE", "start", 9, nullptr},            {"BACK BUTTON", "back", 8, nullptr},
      {"MOVE UP", "lstick_up", -1, "LS UP"},     {"MOVE DOWN", "lstick_down", -1, "LS DOWN"},
      {"MOVE LEFT", "lstick_left", -1, "LS LEFT"}, {"MOVE RIGHT", "lstick_right", -1, "LS RIGHT"},
      {"D-PAD UP", "dpad_up", 12, nullptr},      {"D-PAD DOWN", "dpad_down", 13, nullptr},
      {"D-PAD LEFT", "dpad_left", 14, nullptr},  {"D-PAD RIGHT", "dpad_right", 15, nullptr},
      {"CAMERA UP", "rstick_up", -1, "RS UP"},   {"CAMERA DOWN", "rstick_down", -1, "RS DOWN"},
      {"CAMERA LEFT", "rstick_left", -1, "RS LEFT"}, {"CAMERA RIGHT", "rstick_right", -1, "RS RIGHT"},
      {"ZOOM", "rstick_press", 11, nullptr},     {"LEFT STICK CLICK", "lstick_press", 10, nullptr},
  };
  key_initial_.clear();
  for (const Binding& b : bindings_) key_initial_.push_back(GetSettingText(std::string("hid.keybind_") + b.keybind));
  remap_initial_ = remap_ = GetSettingText("hid.pad_remap");
}

void SettingsPages::ApplyOptions() {
  auto set = [](std::string_view name, const std::string& v) { SetSettingText(name, v); };
  auto num = [](double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%g", v);
    return std::string(buf);
  };
  if (kind_ == SettingsPageKind::kGraphics) {
    set("nplus.internal_scale", num(kScales[size_t(options_[0].index)]));
    set("nplus.msaa", num(kMsaa[size_t(options_[1].index)]));
    set("nplus.post_aa", options_[2].index ? "fxaa" : "none");
    set("nplus.sharpen", num(kSharpen[size_t(options_[3].index)]));
    set("nplus.anisotropy", num(kAniso[size_t(options_[4].index)]));
    set("nplus.scale_filter", kFilters[options_[5].index]);
  } else if (kind_ == SettingsPageKind::kDisplay) {
    const int mode = options_[0].index;
    // The window size first, so leaving fullscreen lands on it.
    const std::string& size = options_[1].names[size_t(options_[1].index)];
    const size_t x = size.find(" X ");
    if (x != std::string::npos) {
      set("ui.window_width", size.substr(0, x));
      set("ui.window_height", size.substr(x + 3));
    }
    set("ui.fullscreen_exclusive", mode == 2 ? "true" : "false");
    set("ui.fullscreen", mode != 0 ? "true" : "false");
    set("nplus.aspect", options_[2].index ? "stretch" : "16:9");
    set("ui.aspect_ratio", options_[2].index ? "stretch" : "16:9");
    set("nplus.vsync", options_[3].index ? "true" : "false");
    set("gpu.vsync", options_[3].index ? "true" : "false");
    set("nplus.frame_latency", num(options_[4].index + 1));
    set("nplus.hdr", options_[5].index ? "true" : "false");
  }
  if (d3d::EngineBridge::Get().Native()) gfx::Renderer::Get().Reconfigure(RendererConfigFromSettings());
}

void SettingsPages::SaveOptions() {
  if (kind_ == SettingsPageKind::kGraphics) {
    SaveSettingOverrides({kGraphicsSettings[0], kGraphicsSettings[1], kGraphicsSettings[2], kGraphicsSettings[3],
                          kGraphicsSettings[4], kGraphicsSettings[5]});
  } else if (kind_ == SettingsPageKind::kDisplay) {
    SaveSettingOverrides({kDisplaySettings[0], kDisplaySettings[1], kDisplaySettings[2], kDisplaySettings[3],
                          kDisplaySettings[4], kDisplaySettings[5], kDisplaySettings[6], kDisplaySettings[7],
                          kDisplaySettings[8], kDisplaySettings[9]});
  } else {
    // Only what differs from the defaults is kept, so later defaults still apply to the rest.
    auto keep = [](const std::string& name) {
      auto found = rex::GetSettingsRegistry().Find(name);
      if (!found || !*found) return;
      if ((*found)->GetText() == (*found)->GetDefaultText()) RemoveSettingOverrides({name});
      else SaveSettingOverrides({name});
    };
    for (const Binding& b : bindings_) keep(std::string("hid.keybind_") + b.keybind);
    keep("hid.pad_remap");
  }
}

bool SettingsPages::Changed() const {
  if (kind_ == SettingsPageKind::kControls) {
    if (remap_ != remap_initial_) return true;
    for (size_t i = 0; i < bindings_.size(); ++i)
      if (GetSettingText(std::string("hid.keybind_") + bindings_[i].keybind) != key_initial_[i]) return true;
    return false;
  }
  for (const Option& o : options_)
    if (o.index != o.initial) return true;
  return false;
}

void SettingsPages::ResetToDefaults() {
  if (kind_ == SettingsPageKind::kControls) {
    for (const Binding& b : bindings_) {
      const std::string name = std::string("hid.keybind_") + b.keybind;
      auto found = rex::GetSettingsRegistry().Find(name);
      if (found && *found) SetSettingText(name, (*found)->GetDefaultText());
    }
    remap_.clear();
    SetSettingText("hid.pad_remap", remap_);
    return;
  }
  for (Option& o : options_) o.index = o.fallback;
  ApplyOptions();
}

void SettingsPages::Close(bool keep) {
  if (keep) {
    SaveOptions();
  } else if (kind_ == SettingsPageKind::kControls) {
    for (size_t i = 0; i < bindings_.size(); ++i)
      SetSettingText(std::string("hid.keybind_") + bindings_[i].keybind, key_initial_[i]);
    SetSettingText("hid.pad_remap", remap_initial_);
  } else {
    for (Option& o : options_) o.index = o.initial;
    ApplyOptions();
  }
  open_ = false;
  dialog_ = false;
  capture_ = Capture::kNone;
  close_guard_ = 1;
}

void SettingsPages::Open(SettingsPageKind kind, const std::function<std::vector<uint8_t>(const std::string&)>& read_file) {
  std::lock_guard lock(mutex_);
  if (!files_loaded_) {
    for (const char* f : {"Loc\\English\\uni 05_53_s24.font", "Loc\\English\\uni 05_53_s24_0.png",
                          "Loc\\English\\uni 05_53_s12.font", "Loc\\English\\uni 05_53_s12_0.png",
                          "Textures\\UserInterface\\ButtonIcons.png", "Textures\\CustomGlyphs.png",
                          "Textures\\UserInterface\\N+Logo.png", "Textures\\UserInterface\\PanelTop.png"}) {
      std::vector<uint8_t> data = read_file(std::string("DATA:") + f);
      if (!data.empty()) ui_.AddFile(f, std::move(data));
    }
    files_loaded_ = true;
  }
  kind_ = kind;
  options_.clear();
  bindings_.clear();
  switch (kind) {
    case SettingsPageKind::kGraphics: BuildGraphics(); break;
    case SettingsPageKind::kDisplay: BuildDisplay(); break;
    case SettingsPageKind::kControls: BuildControls(); break;
  }
  selected_ = 0, column_ = 0, scroll_ = 0;
  dialog_ = false;
  capture_ = Capture::kNone;
  held_ = 0xFFFF;  // the press that opened the page must be let go first
  repeat_dir_ = 0;
  open_ = true;
}

int SettingsPages::RowCount() const {
  return int(kind_ == SettingsPageKind::kControls ? bindings_.size() : options_.size()) + 2;
}

void SettingsPages::Move(int delta) {
  const int n = RowCount();
  int next = selected_;
  for (int tries = 0; tries < n; ++tries) {
    next = std::clamp(next + delta, 0, n - 1);
    // Skip greyed-out rows.
    if (kind_ != SettingsPageKind::kControls && next < int(options_.size()) && options_[size_t(next)].enabled &&
        !options_[size_t(next)].enabled()) {
      if (next == 0 || next == n - 1) break;
      continue;
    }
    break;
  }
  selected_ = next;
  if (kind_ == SettingsPageKind::kControls) {
    constexpr int kVisible = 9;
    const int rows = int(bindings_.size());
    if (selected_ < rows) {
      if (selected_ < scroll_) scroll_ = selected_;
      if (selected_ >= scroll_ + kVisible) scroll_ = selected_ - kVisible + 1;
    }
  }
}

void SettingsPages::Change(int delta) {
  if (kind_ == SettingsPageKind::kControls) {
    if (selected_ < int(bindings_.size())) column_ = std::clamp(column_ + delta, 0, 2);
    return;
  }
  if (selected_ >= int(options_.size())) return;
  Option& o = options_[size_t(selected_)];
  if (o.enabled && !o.enabled()) return;
  const int n = int(o.names.size());
  const int next = std::clamp(o.index + delta, 0, n - 1);
  if (next == o.index) return;
  o.index = next;
  ApplyOptions();
}

void SettingsPages::Activate() {
  const int rows = RowCount() - 2;
  if (selected_ == rows) {  // RESET TO DEFAULTS
    ResetToDefaults();
    return;
  }
  if (selected_ == rows + 1) {  // OK
    Close(true);
    return;
  }
  if (kind_ != SettingsPageKind::kControls) return;
  const Binding& b = bindings_[size_t(selected_)];
  if (column_ == 0 && b.pad < 0) return;  // a stick direction stays a stick direction
  capture_ = column_ == 0 ? Capture::kPad : Capture::kKey;
  capture_armed_ = false;
  capture_ticks_ = 0;
  // Read the controller as it is while choosing a button for it.
  if (capture_ == Capture::kPad) SetSettingText("hid.pad_remap", "");
}

// ---------------------------------------------------------------- controls

std::string SettingsPages::KeyText(int row, int slot) const {
  const auto keys = Split(GetSettingText(std::string("hid.keybind_") + bindings_[size_t(row)].keybind));
  return size_t(slot) < keys.size() ? keys[size_t(slot)] : std::string();
}

void SettingsPages::SetKey(int row, int slot, const std::string& source) {
  const std::string name = std::string("hid.keybind_") + bindings_[size_t(row)].keybind;
  auto keys = Split(GetSettingText(name));
  // A key bound here moves here: take it off the other rows first.
  if (!source.empty())
    for (size_t r = 0; r < bindings_.size(); ++r) {
      const std::string other = std::string("hid.keybind_") + bindings_[r].keybind;
      auto list = Split(GetSettingText(other));
      const auto it = std::find(list.begin(), list.end(), source);
      if (it == list.end() || int(r) == row) continue;
      list.erase(it);
      std::string text;
      for (const std::string& k : list) text += (text.empty() ? "" : ",") + k;
      SetSettingText(other, text);
    }
  keys.erase(std::remove(keys.begin(), keys.end(), source), keys.end());
  while (int(keys.size()) <= slot) keys.push_back("");
  keys[size_t(slot)] = source;
  std::string text;
  for (const std::string& k : keys)
    if (!k.empty()) text += (text.empty() ? "" : ",") + k;
  SetSettingText(name, text);
}

std::string SettingsPages::PadText(int row) const {
  const Binding& b = bindings_[size_t(row)];
  if (b.pad < 0) return b.fixed;
  // hid.pad_remap: "GAME=PAD" pairs.
  for (const std::string& pair : Split(remap_)) {
    const size_t eq = pair.find('=');
    if (eq != std::string::npos && pair.substr(0, eq) == kPad[b.pad].name) return pair.substr(eq + 1);
  }
  return kPad[b.pad].name;
}

void SettingsPages::SetPad(int row, int physical) {
  const Binding& b = bindings_[size_t(row)];
  if (b.pad < 0) return;
  std::vector<std::pair<std::string, std::string>> pairs;
  for (const std::string& pair : Split(remap_)) {
    const size_t eq = pair.find('=');
    if (eq != std::string::npos) pairs.push_back({pair.substr(0, eq), pair.substr(eq + 1)});
  }
  auto source_of = [&](const std::string& game) {
    for (auto& [g, p] : pairs)
      if (g == game) return p;
    return game;
  };
  // Swap: the input that had this physical button gets this row's old one.
  const std::string game = kPad[b.pad].name, want = kPad[physical].name, old = source_of(game);
  for (int i = 0; i < kPadCount; ++i) {
    const std::string other = kPad[i].name;
    if (other != game && source_of(other) == want) {
      std::erase_if(pairs, [&](auto& p) { return p.first == other; });
      if (other != old) pairs.push_back({other, old});
    }
  }
  std::erase_if(pairs, [&](auto& p) { return p.first == game; });
  if (want != game) pairs.push_back({game, want});
  std::string text;
  for (int i = 0; i < kPadCount; ++i)
    for (auto& [g, p] : pairs)
      if (g == kPad[i].name) text += (text.empty() ? "" : ",") + g + "=" + p;
  remap_ = text;
}

void SettingsPages::PollCapture(const PadReading& pad) {
  ++capture_ticks_;
  if (capture_ == Capture::kKey) {
    if (!input_) {
      capture_ = Capture::kNone;
      return;
    }
    const bool any = input_->IsAnyKeyDown() || input_->IsAnyButtonDown();
    if (!capture_armed_) {
      capture_armed_ = !any;
      return;
    }
    if (input_->IsKeyDown(rex::VirtualKey::kEscape) || capture_ticks_ > 60 * 8) {
      capture_ = Capture::kNone;
      return;
    }
    rex::InputSource source;
    bool found = false;
    static constexpr std::pair<rex::MouseButton, rex::VirtualKey> kMouse[] = {
        {rex::MouseButton::kLeft, rex::VirtualKey::kLButton},   {rex::MouseButton::kRight, rex::VirtualKey::kRButton},
        {rex::MouseButton::kMiddle, rex::VirtualKey::kMButton}, {rex::MouseButton::kX1, rex::VirtualKey::kXButton1},
        {rex::MouseButton::kX2, rex::VirtualKey::kXButton2}};
    for (auto [button, key] : kMouse)
      if (!found && input_->IsButtonDown(button)) source.code = uint16_t(key), found = true;
    for (uint16_t k = 8; k < 0xFF && !found; ++k) {
      if (k == 0x10 || k == 0x11 || k == 0x12) continue;  // either Shift/Ctrl/Alt: the left/right keys are named
      if (input_->IsKeyDown(rex::VirtualKey(k))) source.code = k, found = true;
    }
    if (!found) return;
    source.type = rex::InputSourceType::kKey;
    const std::string text = rex::InputSourceToString(source);
    if (text.empty() || !rex::ParseInputSource(text)) {
      REXLOG_WARN("nplus mods: key {:02X} cannot be bound", source.code);
      capture_ = Capture::kNone;
      return;
    }
    SetKey(selected_, column_ - 1, text);
    capture_ = Capture::kNone;
    return;
  }
  // Controller: the first button pressed once everything is let go.
  const bool keyboard = input_ && (input_->IsAnyKeyDown() || input_->IsAnyButtonDown());
  bool any = false;
  int first = -1;
  for (int i = 0; i < kPadCount; ++i)
    if (PadDown(pad, i)) {
      any = true;
      if (first < 0) first = i;
    }
  if (!capture_armed_) {
    capture_armed_ = !any;
    return;
  }
  if ((input_ && input_->IsKeyDown(rex::VirtualKey::kEscape)) || capture_ticks_ > 60 * 8) {
    capture_ = Capture::kNone;
    SetSettingText("hid.pad_remap", remap_);
    return;
  }
  if (first < 0 || keyboard) return;
  SetPad(selected_, first);
  capture_ = Capture::kNone;
  SetSettingText("hid.pad_remap", remap_);
}

// ---------------------------------------------------------------- input

bool SettingsPages::OnPadState(const PadReading& pad) {
  std::lock_guard lock(mutex_);
  if (!open_) {
    // After closing, keep the pad idle for the game until everything is let
    // go, so the press that closed the page does not also act on the menu.
    if (close_guard_) {
      if (pad.buttons) return true;
      close_guard_ = 0;
    }
    return false;
  }
  if (capture_ != Capture::kNone) {
    PollCapture(pad);
    held_ = 0xFFFF;  // what ended the capture must be let go
    return true;
  }
  const uint16_t pressed = pad.buttons & ~held_;
  held_ = pad.buttons;

  if (dialog_) {
    if (pressed & (kLeft | kRight)) dialog_choice_ ^= 1;
    if (pad.lx < -16000 && repeat_dir_ != -2) dialog_choice_ = 0, repeat_dir_ = -2;
    if (pad.lx > 16000 && repeat_dir_ != 2) dialog_choice_ = 1, repeat_dir_ = 2;
    if (std::abs(pad.lx) < 8000) repeat_dir_ = 0;
    if (pressed & kA) {
      if (dialog_choice_ == 0) Close(false);
      else dialog_ = false;
    } else if (pressed & kB) {
      dialog_ = false;
    }
    return true;
  }

  if (pressed & (kB | kBack)) {
    if (Changed()) dialog_ = true, dialog_choice_ = 1;
    else Close(false);
    return true;
  }
  if (pressed & (kA | kStart)) {
    Activate();
    return true;
  }
  if ((pressed & kX) && kind_ == SettingsPageKind::kControls && selected_ < int(bindings_.size())) {
    // Clear: a key slot loses its key; the controller column goes back to its own button.
    if (column_ > 0) SetKey(selected_, column_ - 1, "");
    else if (bindings_[size_t(selected_)].pad >= 0) {
      SetPad(selected_, bindings_[size_t(selected_)].pad);
      SetSettingText("hid.pad_remap", remap_);
    }
    return true;
  }

  // Directions, with the game's repeat when held.
  int dir = 0, axis = 0;
  if ((pad.buttons & kUp) || pad.ly > 16000) dir = -1, axis = 1;
  else if ((pad.buttons & kDown) || pad.ly < -16000) dir = 1, axis = 1;
  else if ((pad.buttons & kLeft) || pad.lx < -16000) dir = -1, axis = 2;
  else if ((pad.buttons & kRight) || pad.lx > 16000) dir = 1, axis = 2;
  auto step = [&] { axis == 1 ? Move(dir) : Change(dir); };
  if (dir == 0) {
    repeat_dir_ = 0;
  } else if (dir != repeat_dir_ || axis != repeat_axis_) {
    repeat_dir_ = dir, repeat_axis_ = axis, repeat_ticks_ = 0;
    step();
  } else if (++repeat_ticks_ > 18 && repeat_ticks_ % 5 == 0) {
    step();
  }
  return true;
}

// ---------------------------------------------------------------- drawing

void SettingsPages::Draw() {
  std::lock_guard lock(mutex_);
  if (!open_) return;
  auto& r = gfx::Renderer::Get();
  r.SetRenderTarget(nullptr);
  r.SetViewport(0, 0, 1280, 720);
  Ui& ui = ui_;
  ui.Begin();
  ui.Rect(0, 0, 1280, 720, {0, 0, 0, 0.55f});  // dim the menu behind, as the game's dialogs do
  if (kind_ == SettingsPageKind::kControls) DrawControls(ui);
  else DrawOptions(ui);
  if (dialog_) DrawDialog(ui);
  ui.Flush();
}

namespace {
struct Assets {
  const Font* big;
  const Font* small;
  const Image* icons;
  const Image* glyphs;
  const Image* logo;
  const Image* panel_top;
};
Assets Load(Ui& ui) {
  return {ui.GetFont("Loc\\English\\uni 05_53_s24", -2.0f), ui.GetFont("Loc\\English\\uni 05_53_s12", -1.0f),
          ui.GetImage("Textures\\UserInterface\\ButtonIcons.png"), ui.GetImage("Textures\\CustomGlyphs.png"),
          ui.GetImage("Textures\\UserInterface\\N+Logo.png"), ui.GetImage("Textures\\UserInterface\\PanelTop.png")};
}
void DrawCell(Ui& ui, const Image* img, const Cell& c, float x, float y, float w, float h, Colour tint = {1, 1, 1, 1}) {
  if (!img) return;
  ui.Sprite(img, x, y, w, h, tint, c.x / img->width, c.y / img->height, (c.x + c.w) / img->width, (c.y + c.h) / img->height);
}
void DrawPanel(Ui& ui, const Assets& a, float x, float y, float w, float h, const std::string& title) {
  DrawGamePanel(ui, a.panel_top, a.big, x, y, w, h, title);
}
// A selection box: < value >.
void DrawSelection(Ui& ui, const Assets& a, float x, float y, float w, const std::string& value, bool selected,
                   bool enabled, bool arrows = true) {
  const Colour back = selected ? palette::kYellow : palette::kDark;
  const Colour ink = !enabled ? palette::kBody : selected ? palette::kDark : palette::kText;
  ui.Rect(x, y, w, kRowH - 2, back);
  if (arrows) {
    ui.Text(a.big, "<", x + 8, y + 25, ink);
    ui.Text(a.big, ">", x + w - 8, y + 25, ink, 2);
  }
  ui.Text(a.big, value, x + w / 2, y + 25, ink, 1);
}
}  // namespace

void SettingsPages::DrawButtons(Ui& ui, float x, float y, float w, int first_row) {
  const Assets a = Load(ui);
  // The two buttons of the Settings screen: RESET TO DEFAULTS and OK.
  const struct {
    const char* text;
    int icon;
  } buttons[] = {{"RESET TO DEFAULTS", kIconReset}, {"OK", kIconCheck}};
  for (int i = 0; i < 2; ++i) {
    const bool sel = selected_ == first_row + i;
    const float by = y + i * 50;
    ui.Rect(x, by, w, 38, sel ? palette::kYellow : palette::kDark);
    DrawCell(ui, a.icons, IconCell(buttons[i].icon, sel), x + 4, by + 3, 47, 32);
    char num[8];
    std::snprintf(num, sizeof(num), ".%02d", i + 1);
    ui.Text(a.small, num, x + 52, by + 12, sel ? palette::kDark : palette::kYellow);
    ui.Text(a.big, buttons[i].text, x + 82, by + 29, sel ? palette::kDark : palette::kText);
    ui.Text(a.big, "+", x + w + 4, by + 24, sel ? palette::kYellow : palette::kText);
  }
}

void SettingsPages::DrawHelpBar(Ui& ui, const std::string& text, bool on_button) {
  const Assets a = Load(ui);
  ui.Rect(0, 612, 1280, 108, palette::kDark);
  if (a.logo) ui.Sprite(a.logo, 59, 597, 102.4f, 102.4f);
  ui.TextWrapped(a.big, text, 170, 645, 780, 30, palette::kText, 2);
  auto hint = [&](const Cell& glyph, const char* label, int line) {
    DrawCell(ui, a.glyphs, glyph, 980, 618 + line * 34, 34, 34);
    ui.Text(a.big, label, 1028, 645 + line * 34, palette::kText);
  };
  if (capture_ != Capture::kNone) return;
  if (dialog_) {
    hint(kGlyphA, "Select", 0);
    hint(kGlyphB, "Back", 1);
  } else if (on_button) {
    hint(kGlyphA, "Accept", 0);
    hint(kGlyphB, "Cancel", 1);
  } else if (kind_ == SettingsPageKind::kControls) {
    DrawCell(ui, a.glyphs, kGlyphA, 900, 618, 34, 34);
    ui.Text(a.big, "Change", 948, 645, palette::kText);
    DrawCell(ui, a.glyphs, kGlyphX, 1080, 618, 34, 34);
    ui.Text(a.big, "Clear", 1128, 645, palette::kText);
    DrawCell(ui, a.glyphs, kGlyphB, 900, 652, 34, 34);
    ui.Text(a.big, "Cancel", 948, 679, palette::kText);
  } else {
    hint(kGlyphLS, "Select option", 0);
    hint(kGlyphB, "Cancel", 1);
  }
}

void SettingsPages::DrawOptions(Ui& ui) {
  const Assets a = Load(ui);
  const int rows = int(options_.size());
  constexpr float kX = 300, kW = 676;
  const float content = 46 + rows * kRowPitch + 22 + 100 + 16;
  const float top = std::max(30.0f, std::floor((612 - content) / 2));
  DrawPanel(ui, a, kX, top, kW, content, title_);
  const float row0 = top + 46;
  for (int i = 0; i < rows; ++i) {
    const Option& o = options_[size_t(i)];
    const bool enabled = !o.enabled || o.enabled();
    const bool sel = selected_ == i;
    const float y = row0 + i * kRowPitch;
    ui.Text(a.big, o.label, kX + 292, y + 25, enabled ? palette::kText : palette::kBody, 2);
    std::string value = o.names[size_t(o.index)];
    if (!enabled) value = "DESKTOP";
    DrawSelection(ui, a, kX + 300, y, 300, value, sel, enabled);
    if (o.restart && o.index != o.initial) ui.Text(a.small, "AFTER RESTART", kX + 610, y + 21, palette::kYellow);
  }
  const float bar = row0 + rows * kRowPitch + 6;
  ui.Rect(kX + 20, bar, kW - 40, 5, palette::kDark);
  DrawButtons(ui, kX + 20, bar + 21, kW - 70, rows);

  std::string help;
  if (selected_ < rows) {
    help = options_[size_t(selected_)].help;
    if (options_[size_t(selected_)].restart) help += " Takes effect the next time N+ starts.";
  } else {
    help = selected_ == rows ? "Select to reset all settings to their default settings." : "Accept current settings";
  }
  DrawHelpBar(ui, help, selected_ >= rows);
}

void SettingsPages::DrawControls(Ui& ui) {
  const Assets a = Load(ui);
  constexpr float kX = 150, kW = 980, kTop = 34;
  constexpr int kVisible = 9;
  const int rows = int(bindings_.size());
  const float content = 46 + 34 + kVisible * kRowPitch + 22 + 100 + 14;
  DrawPanel(ui, a, kX, kTop, kW, content, title_);
  // Column heads.
  constexpr float kPadX = kX + 330, kPadW = 200, kKeyX = kX + 545, kKeyW = 190, kAltX = kX + 745, kAltW = 190;
  const float head = kTop + 46;
  ui.Text(a.big, "CONTROLLER", kPadX + kPadW / 2, head + 22, palette::kBright, 1);
  ui.Text(a.big, "KEY", kKeyX + kKeyW / 2, head + 22, palette::kBright, 1);
  ui.Text(a.big, "ALT KEY", kAltX + kAltW / 2, head + 22, palette::kBright, 1);
  const float row0 = head + 34;
  for (int vi = 0; vi < kVisible && scroll_ + vi < rows; ++vi) {
    const int i = scroll_ + vi;
    const Binding& b = bindings_[size_t(i)];
    const bool row_sel = selected_ == i;
    const float y = row0 + vi * kRowPitch;
    ui.Text(a.big, b.label, kPadX - 12, y + 25, row_sel ? palette::kBright : palette::kText, 2);
    for (int col = 0; col < 3; ++col) {
      const float x = col == 0 ? kPadX : col == 1 ? kKeyX : kAltX, w = col == 0 ? kPadW : col == 1 ? kKeyW : kAltW;
      const bool sel = row_sel && column_ == col;
      const bool capturing = sel && capture_ != Capture::kNone;
      std::string text;
      if (capturing) text = col == 0 ? "PUSH BUTTON" : "PRESS KEY";
      else if (col == 0) text = PadText(i);
      else text = Upper(KeyText(i, col - 1));
      const bool editable = col > 0 || b.pad >= 0;
      ui.Rect(x, y, w, kRowH - 2, sel ? palette::kYellow : palette::kDark);
      const Colour ink = sel ? palette::kDark : editable ? palette::kText : palette::kBody;
      if (!capturing && col == 0 && b.pad >= 0) {
        // The controller button: its glyph where the game has one.
        int physical = -1;
        for (int p = 0; p < kPadCount; ++p)
          if (text == kPad[p].name) physical = p;
        const Cell* glyph = physical >= 0 ? PadGlyph(physical) : nullptr;
        if (glyph) {
          DrawCell(ui, a.glyphs, *glyph, x + w / 2 - 15, y + 1, 30, 30);
          continue;
        }
        if (physical >= 0) text = kPad[physical].text;
      }
      if (text.empty()) text = "-";
      while (a.big && text.size() > 1 && a.big->Measure(text) > w - 12) text.pop_back();
      ui.Text(a.big, text, x + w / 2, y + 25, ink, 1);
    }
  }
  // Scroll bar.
  if (rows > kVisible) {
    const float track_x = kX + kW - 34, track_h = kVisible * kRowPitch - 4;
    ui.Rect(track_x, row0, 8, track_h, palette::kDark);
    const float frac = float(kVisible) / float(rows), pos = float(scroll_) / float(rows - kVisible);
    ui.Rect(track_x, row0 + (track_h - track_h * frac) * pos, 8, track_h * frac, palette::kText);
  }
  const float bar = row0 + kVisible * kRowPitch + 6;
  ui.Rect(kX + 20, bar, kW - 40, 5, palette::kDark);
  DrawButtons(ui, kX + 20, bar + 21, kW - 70, rows);

  std::string help;
  if (capture_ == Capture::kKey) help = "Press a key or mouse button for " + bindings_[size_t(selected_)].label + ". Esc cancels.";
  else if (capture_ == Capture::kPad) help = "Press a controller button for " + bindings_[size_t(selected_)].label + ".";
  else if (selected_ < rows)
    help = column_ == 0 ? (bindings_[size_t(selected_)].pad >= 0 ? "Choose the controller button for this control."
                                                                 : "The sticks stay as they are.")
                        : "Choose a key or mouse button for this control.";
  else help = selected_ == rows ? "Select to reset all controls to their defaults." : "Accept current settings";
  DrawHelpBar(ui, help, selected_ >= rows);
}

void SettingsPages::DrawDialog(Ui& ui) {
  // As the game's own confirmation (its Settings screen's RESET TO DEFAULTS).
  const Assets a = Load(ui);
  ui.Rect(0, 0, 1280, 720, {0, 0, 0, 0.35f});
  constexpr float kX = 220, kY = 168, kW = 780, kH = 288, kHeader = 38;
  DrawGamePanel(ui, a.panel_top, a.big, kX, kY, kW, kH, "");
  ui.TextWrapped(a.big, "Are you sure you want to discard your changes?", kX + 46, kY + 136, kW - 92, 26, palette::kText, 2);
  for (int i = 0; i < 2; ++i) {
    const bool sel = dialog_choice_ == i;
    const float x = kX + 30 + i * 420, y = kY + 228;
    ui.Rect(x, y, 268, 38, sel ? palette::kYellow : palette::kDark);
    DrawCell(ui, a.icons, IconCell(i == 0 ? kIconCheck : kIconCross, sel), x + 2, y + 3, 47, 32);
    char num[8];
    std::snprintf(num, sizeof(num), ".%02d", i + 1);
    ui.Text(a.small, num, x + 50, y + 12, sel ? palette::kDark : palette::kYellow);
    ui.Text(a.big, i == 0 ? "YES" : "NO", x + 82, y + 29, sel ? palette::kDark : palette::kText);
    ui.Text(a.big, "+", x + 272, y + 24, sel ? palette::kYellow : palette::kText);
  }
}

}  // namespace nplus::mods

// ---------------------------------------------------------------- hooks

namespace {
using namespace nplus::mods;
}

REX_EXTERN(sub_822A1C40);  // FSManager: zip entry lookup (this, path, &data, &size)
REX_EXTERN(sub_82221718);  // menu sound: select
REX_EXTERN(__imp__sub_82166BE8);

// Help & Options screen: a control event (this, event). Event +0 is the kind
// (1: a button was pressed) and +4 the button.
REX_HOOK_RAW(sub_82166BE8) {
  const uint32_t event = ctx.r4.u32;
  if (event && Ld32(base, event) == 1 && nplus::d3d::EngineBridge::Get().Native()) {
    // The control's name: an MSVC std::string at +20 (inline below 16 characters).
    const uint32_t control = Ld32(base, event + 4);
    std::string name;
    if (control) {
      const uint32_t str = control + 16;
      name = LdStr(base, Ld32(base, str + 24) >= 16 ? Ld32(base, str + 4) : str + 4, 64);
    }
    SettingsPageKind kind;
    bool ours = true;
    if (name == "GraphicsSettingsBtn") kind = SettingsPageKind::kGraphics;
    else if (name == "DisplaySettingsBtn") kind = SettingsPageKind::kDisplay;
    else if (name == "ControlSettingsBtn") kind = SettingsPageKind::kControls;
    else ours = false;
    if (ours) {
      GuestCall call(ctx, base, 512);
      call.Call(sub_82221718);
      const uint32_t scratch = call.Scratch();
      const uint32_t fsmgr = Ld32(base, 0x8277A8CC);
      SettingsPages::Get().Open(kind, [&](const std::string& path) {
        std::vector<uint8_t> out;
        if (!fsmgr || path.size() > 400) return out;
        std::memcpy(base + scratch + 16, path.c_str(), path.size() + 1);
        St32(base, scratch, 0), St32(base, scratch + 4, 0);
        const uint32_t ok = call.Call(sub_822A1C40, fsmgr, scratch + 16, scratch, scratch + 4);
        const uint32_t data = Ld32(base, scratch), size = Ld32(base, scratch + 4);
        if ((ok & 0xFF) && data && size && size < (16u << 20)) out.assign(base + data, base + data + size);
        else REXLOG_WARN("nplus mods: {} not found for the settings pages", path);
        return out;
      });
      ctx.r3.u64 = 1;
      return;
    }
  }
  __imp__sub_82166BE8(ctx, base);
}
