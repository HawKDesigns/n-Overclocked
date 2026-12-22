#include "launcher_config.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <cstdlib>
#include <vector>

namespace launcher {

namespace fs = std::filesystem;

namespace {

std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string Str(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '\\' || c == '"') o += '\\';
    o += c;
  }
  return o + "\"";
}

std::string Path(const fs::path& p) { return Str(p.generic_string()); }

std::string Bool(bool b) { return b ? "true" : "false"; }

std::string Num(double v) {
  std::ostringstream ss;
  ss << v;
  std::string s = ss.str();
  if (s.find('.') == std::string::npos && s.find('e') == std::string::npos) s += ".0";
  return s;
}

}  // namespace

bool Config::Load(const fs::path& file) {
  std::ifstream f(file);
  if (!f) return false;
  std::map<std::string, std::string> kv;
  std::string line;
  while (std::getline(f, line)) {
    line = Trim(line);
    if (line.empty() || line[0] == '#') continue;
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    kv[Trim(line.substr(0, eq))] = Trim(line.substr(eq + 1));
  }
  auto s = [&](const char* k, std::string& v) { if (kv.count(k)) v = kv[k]; };
  auto i = [&](const char* k, int& v) { if (kv.count(k)) v = std::atoi(kv[k].c_str()); };
  auto d = [&](const char* k, double& v) { if (kv.count(k)) v = std::atof(kv[k].c_str()); };
  auto b = [&](const char* k, bool& v) { if (kv.count(k)) v = kv[k] == "1" || kv[k] == "true"; };
  s("renderer", gfx.renderer);
  s("api", gfx.api);
  s("adapter", gfx.adapter);
  s("display_mode", gfx.display_mode);
  i("monitor", gfx.monitor);
  i("width", gfx.width);
  i("height", gfx.height);
  b("match_desktop", gfx.match_desktop);
  s("aspect", gfx.aspect);
  d("internal_scale", gfx.internal_scale);
  i("msaa", gfx.msaa);
  s("post_aa", gfx.post_aa);
  d("sharpen", gfx.sharpen);
  i("anisotropy", gfx.anisotropy);
  s("scale_filter", gfx.scale_filter);
  b("vsync", gfx.vsync);
  d("frame_limit", gfx.frame_limit);
  i("frame_latency", gfx.frame_latency);
  b("hdr", gfx.hdr);
  i("language", game.language);
  b("full_license", game.full_license);
  b("trace_bridge", game.trace_bridge);
  b("show_console", game.show_console);
  b("xenos_fallback_build", game.xenos_fallback_build);
  b("trailer_mode", dev.trailer_mode);
  s("trailer_death_cycle", dev.trailer_death_cycle);
  if (dev.trailer_death_cycle != "x") dev.trailer_death_cycle = "death";
  b("trailer_notices", dev.trailer_notices);
  return true;
}

bool Config::Save(const fs::path& file) const {
  std::ofstream f(file);
  if (!f) return false;
  f << "# N+ Recomp launcher settings\n";
  f << "renderer = " << gfx.renderer << "\napi = " << gfx.api << "\nadapter = " << gfx.adapter
    << "\ndisplay_mode = " << gfx.display_mode << "\nmonitor = " << gfx.monitor << "\nwidth = " << gfx.width
    << "\nheight = " << gfx.height << "\nmatch_desktop = " << gfx.match_desktop << "\naspect = " << gfx.aspect
    << "\ninternal_scale = " << gfx.internal_scale << "\nmsaa = " << gfx.msaa << "\npost_aa = " << gfx.post_aa
    << "\nsharpen = " << gfx.sharpen << "\nanisotropy = " << gfx.anisotropy << "\nscale_filter = " << gfx.scale_filter
    << "\nvsync = " << gfx.vsync << "\nframe_limit = " << gfx.frame_limit << "\nframe_latency = " << gfx.frame_latency
    << "\nhdr = " << gfx.hdr << "\nlanguage = " << game.language << "\nfull_license = " << game.full_license
    << "\ntrace_bridge = " << game.trace_bridge << "\nshow_console = " << game.show_console
    << "\nxenos_fallback_build = " << game.xenos_fallback_build << "\ntrailer_mode = " << dev.trailer_mode
    << "\ntrailer_death_cycle = " << dev.trailer_death_cycle << "\ntrailer_notices = " << dev.trailer_notices << "\n";
  return bool(f);
}

bool Config::ImportGameOverrides(const fs::path& file) {
  std::ifstream in(file);
  if (!in) return false;
  struct Line {
    std::string scope, key, value, text;
  };
  std::vector<Line> lines;
  std::string text, scope;
  while (std::getline(in, text)) {
    Line l;
    l.text = text;
    const std::string t = Trim(text);
    if (t.size() > 2 && t.front() == '[' && t.back() == ']') scope = t.substr(1, t.size() - 2);
    const size_t eq = t.find('=');
    if (!t.empty() && t[0] != '#' && t[0] != '[' && eq != std::string::npos) {
      l.scope = scope, l.key = Trim(t.substr(0, eq)), l.value = Trim(t.substr(eq + 1));
      if (l.value.size() >= 2 && l.value.front() == '"' && l.value.back() == '"') l.value = l.value.substr(1, l.value.size() - 2);
    }
    lines.push_back(l);
  }
  in.close();
  std::map<std::string, std::string> v;
  for (const Line& l : lines)
    if (!l.key.empty()) v[l.scope + "." + l.key] = l.value;
  auto has = [&](const char* k) { return v.count(k) != 0; };
  auto num = [&](const char* k) { return std::strtod(v[k].c_str(), nullptr); };
  auto flag = [&](const char* k) { return v[k] == "true"; };
  bool took = false;
  auto take = [&](const char* k, auto apply) {
    if (has(k)) apply(), took = true;
  };
  take("nplus.internal_scale", [&] { gfx.internal_scale = num("nplus.internal_scale"); });
  take("nplus.msaa", [&] { gfx.msaa = int(num("nplus.msaa")); });
  take("nplus.post_aa", [&] { gfx.post_aa = v["nplus.post_aa"]; });
  take("nplus.sharpen", [&] { gfx.sharpen = num("nplus.sharpen"); });
  take("nplus.anisotropy", [&] { gfx.anisotropy = int(num("nplus.anisotropy")); });
  take("nplus.scale_filter", [&] { gfx.scale_filter = v["nplus.scale_filter"]; });
  take("nplus.aspect", [&] { gfx.aspect = v["nplus.aspect"]; });
  take("nplus.vsync", [&] { gfx.vsync = flag("nplus.vsync"); });
  take("nplus.frame_latency", [&] { gfx.frame_latency = int(num("nplus.frame_latency")); });
  take("nplus.hdr", [&] { gfx.hdr = flag("nplus.hdr"); });
  take("ui.fullscreen", [&] {
    gfx.display_mode = !flag("ui.fullscreen") ? "windowed" : flag("ui.fullscreen_exclusive") ? "exclusive" : "borderless";
    if (gfx.display_mode != "windowed") gfx.match_desktop = true;  // the game's fullscreen is the desktop's mode
  });
  take("ui.window_width", [&] {
    if (gfx.display_mode == "windowed" && has("ui.window_height"))
      gfx.width = int(num("ui.window_width")), gfx.height = int(num("ui.window_height"));
  });
  if (!took) return false;
  // Keep what the launcher has no option for.
  static const char* const kTaken[] = {"nplus.internal_scale", "nplus.msaa", "nplus.post_aa", "nplus.sharpen",
                                       "nplus.anisotropy", "nplus.scale_filter", "nplus.aspect", "nplus.vsync",
                                       "nplus.frame_latency", "nplus.hdr", "ui.fullscreen", "ui.fullscreen_exclusive",
                                       "ui.window_width", "ui.window_height", "ui.aspect_ratio", "gpu.vsync"};
  std::ostringstream out;
  for (const Line& l : lines) {
    const std::string full = l.scope + "." + l.key;
    if (!l.key.empty() && std::find(std::begin(kTaken), std::end(kTaken), full) != std::end(kTaken)) continue;
    out << l.text << "\n";
  }
  std::ofstream f(file, std::ios::trunc);
  f << out.str();
  return true;
}

bool Config::WriteGameConfig(const fs::path& file, const fs::path& game_root, const fs::path& user_root,
                             int desktop_w, int desktop_h) const {
  std::ofstream f(file);
  if (!f) return false;
  const bool fullscreen = gfx.display_mode != "windowed";
  const bool use_desktop = fullscreen && gfx.match_desktop && desktop_w > 0;
  const int out_w = use_desktop ? desktop_w : gfx.width;
  const int out_h = use_desktop ? desktop_h : gfx.height;
  const bool native = gfx.renderer == "native";

  f << "# Written by the N+ Recomp launcher. Edit settings in the launcher; changes here are overwritten.\n\n";

  f << "[app]\n";
  f << "user_root = " << Path(user_root) << "\n\n";

  f << "[title]\n";
  f << "game_root = " << Path(game_root) << "\n\n";

  f << "[kernel]\n";
  f << "user_language = " << game.language << "\n";
  f << "license_mask = " << (game.full_license ? 4294967295u : 0u) << "\n\n";

  f << "[ui]\n";
  f << "fullscreen = " << Bool(fullscreen) << "\n";
  f << "fullscreen_exclusive = " << Bool(gfx.display_mode == "exclusive") << "\n";
  f << "monitor = " << gfx.monitor << "\n";
  f << "window_width = " << out_w << "\n";
  f << "window_height = " << out_h << "\n";
  // The game itself always sees a 720p console; scaling happens on the host.
  f << "video_mode_width = 1280\nvideo_mode_height = 720\n";
  f << "aspect_ratio = " << Str(gfx.aspect == "stretch" ? "stretch" : "16:9") << "\n\n";

  f << "[gpu]\n";
  // Native: the Xenos command stream still runs for fences, nothing is drawn by it.
  f << "driver = " << Str(native ? "null" : gfx.api) << "\n";
  f << "vsync = " << Bool(gfx.vsync) << "\n";
  f << "frame_limit = " << Num(gfx.frame_limit) << "\n";
  {
    // Xenos fallback: the closest whole multiple of 720p for the chosen output.
    int scale = std::clamp(int(std::lround(double(out_h) * gfx.internal_scale / 720.0)), 1, 8);
    f << "resolution_scale_x = " << scale << "\nresolution_scale_y = " << scale << "\n";
  }
  int aniso_level = gfx.anisotropy >= 16 ? 5 : gfx.anisotropy >= 8 ? 4 : gfx.anisotropy >= 4 ? 3 : gfx.anisotropy >= 2 ? 2 : 0;
  f << "anisotropic_override = " << aniso_level << "\n\n";

  f << "[gpu.xenos]\n";
  f << "swap_post_effect = " << Str(gfx.post_aa == "fxaa" ? "fxaa" : "none") << "\n";
  f << "present_letterbox = " << Bool(gfx.aspect != "stretch") << "\n\n";

  f << "[nplus]\n";
  f << "renderer = " << Str(gfx.renderer) << "\n";
  f << "graphics_api = " << Str(gfx.api) << "\n";
  f << "adapter = " << Str(gfx.adapter) << "\n";
  f << "internal_scale = " << Num(gfx.internal_scale) << "\n";
  f << "msaa = " << gfx.msaa << "\n";
  f << "post_aa = " << Str(gfx.post_aa) << "\n";
  f << "sharpen = " << Num(gfx.sharpen) << "\n";
  f << "anisotropy = " << gfx.anisotropy << "\n";
  f << "scale_filter = " << Str(gfx.scale_filter) << "\n";
  f << "aspect = " << Str(gfx.aspect) << "\n";
  f << "vsync = " << Bool(gfx.vsync) << "\n";
  f << "frame_latency = " << gfx.frame_latency << "\n";
  f << "hdr = " << Bool(gfx.hdr) << "\n";
  f << "trace_bridge = " << Bool(game.trace_bridge) << "\n";
  f << "trailer_mode = " << Bool(dev.trailer_mode) << "\n";
  f << "trailer_death_cycle = " << Str(dev.trailer_death_cycle) << "\n";
  f << "trailer_notices = " << Bool(dev.trailer_notices) << "\n";
  return bool(f);
}

}  // namespace launcher
