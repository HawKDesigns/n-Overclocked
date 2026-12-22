// Launcher settings and the nplus.toml the game reads.
#pragma once

#include <filesystem>
#include <string>

namespace launcher {

struct GraphicsConfig {
  // Renderer
  std::string renderer = "xenos";        // native | xenos (xenos until the native bridge is complete)
  std::string api = "d3d12";             // d3d12 | vulkan
  std::string adapter;                   // empty: default GPU
  // Display
  std::string display_mode = "borderless";  // windowed | borderless | exclusive
  int monitor = 0;
  int width = 1920, height = 1080;       // window / fullscreen size
  bool match_desktop = true;             // borderless/exclusive at the desktop resolution
  std::string aspect = "16:9";           // 16:9 | stretch
  // Image quality
  double internal_scale = 1.0;           // multiple of the output size
  int msaa = 4;                          // 1, 2, 4, 8
  std::string post_aa = "fxaa";          // none | fxaa
  double sharpen = 0.0;
  int anisotropy = 16;
  std::string scale_filter = "bilinear"; // bilinear | sharp_bilinear | integer | nearest
  // Timing
  bool vsync = true;
  double frame_limit = 0.0;              // 0: none
  int frame_latency = 1;
  bool hdr = false;
};

struct GameConfig {
  int language = 1;            // XLanguage: 1 English, 2 Japanese, 3 German, 4 French, 5 Spanish, 6 Italian, 7 Korean, 8 TChinese, 9 Portuguese, 10 SChinese
  bool full_license = true;    // full game instead of the XBLA trial
  bool trace_bridge = false;   // bring-up logging
  bool show_console = false;   // ReXGlue debug overlays
  bool xenos_fallback_build = true;  // build option NPLUS_XENOS_FALLBACK
};

// Dev Options.
struct DevConfig {
  bool trailer_mode = false;               // LT/RT cycle appearances, level colours, trails
  std::string trailer_death_cycle = "death";  // death | x: when the death style moves on
  bool trailer_notices = true;             // name what was switched to, briefly
};

struct Config {
  GraphicsConfig gfx;
  GameConfig game;
  DevConfig dev;

  bool Load(const std::filesystem::path& file);
  // Takes over the settings changed inside the game (Help & Options), which
  // it keeps in nplus_overrides.toml next to its executable, and removes them
  // there; the rest of that file (key bindings, controller layout) stays for
  // the game. Returns true when something was taken over.
  bool ImportGameOverrides(const std::filesystem::path& file);
  bool Save(const std::filesystem::path& file) const;

  // Writes the game's config file (ReXGlue + [nplus] settings).
  bool WriteGameConfig(const std::filesystem::path& file, const std::filesystem::path& game_root,
                       const std::filesystem::path& user_root, int desktop_w, int desktop_h) const;
};

}  // namespace launcher
