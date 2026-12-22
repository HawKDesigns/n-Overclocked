// N+ Recomp launcher.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include "launcher_config.h"
#include "stfs_package.h"
#include "pipeline.h"
#include "proc_runner.h"

namespace fs = std::filesystem;
using namespace launcher;

namespace {

struct DisplayInfo {
  std::string name;
  int desktop_w = 0, desktop_h = 0;
  std::vector<std::pair<int, int>> modes;  // unique sizes, largest first
};

std::vector<DisplayInfo> QueryDisplays() {
  std::vector<DisplayInfo> out;
  int count = 0;
  SDL_DisplayID* ids = SDL_GetDisplays(&count);
  for (int i = 0; i < count; ++i) {
    DisplayInfo d;
    const char* n = SDL_GetDisplayName(ids[i]);
    d.name = n ? n : ("Display " + std::to_string(i));
    if (const SDL_DisplayMode* dm = SDL_GetDesktopDisplayMode(ids[i])) d.desktop_w = dm->w, d.desktop_h = dm->h;
    int mc = 0;
    SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(ids[i], &mc);
    std::set<std::pair<int, int>> seen;
    for (int m = 0; m < mc; ++m) {
      auto key = std::make_pair(modes[m]->w, modes[m]->h);
      if (seen.insert(key).second) d.modes.push_back(key);
    }
    SDL_free(modes);
    std::sort(d.modes.begin(), d.modes.end(), [](auto& a, auto& b) { return a.first * a.second > b.first * b.second; });
    out.push_back(d);
  }
  SDL_free(ids);
  if (out.empty()) out.push_back({"Default", 1920, 1080, {{1920, 1080}, {1280, 720}}});
  return out;
}

fs::path FindRoot() {
  // The launcher lives in the repository root next to game/, dlc/ and project/.
  fs::path base = SDL_GetBasePath() ? fs::path(SDL_GetBasePath()) : fs::current_path();
  for (fs::path p = base; !p.empty(); p = p.parent_path()) {
    if (fs::exists(p / "project" / "CMakeLists.txt") && fs::exists(p / "thirdparty")) return p;
    if (p == p.parent_path()) break;
  }
#ifdef NPLUS_ROOT_HINT
  if (fs::exists(fs::path(NPLUS_ROOT_HINT) / "project")) return fs::path(NPLUS_ROOT_HINT);
#endif
  return base;
}

ImVec4 StateColor(StepState s) {
  switch (s) {
    case StepState::kDone: return {0.45f, 0.85f, 0.45f, 1};
    case StepState::kSkipped: return {0.6f, 0.6f, 0.6f, 1};
    case StepState::kRunning: return {1.0f, 0.8f, 0.3f, 1};
    case StepState::kFailed: return {1.0f, 0.4f, 0.4f, 1};
    default: return {0.5f, 0.5f, 0.55f, 1};
  }
}

const char* StateIcon(StepState s) {
  switch (s) {
    case StepState::kDone: return "[ok]";
    case StepState::kSkipped: return "[--]";
    case StepState::kRunning: return "[..]";
    case StepState::kFailed: return "[!!]";
    default: return "[  ]";
  }
}

template <typename T>
bool Combo(const char* label, T& value, const std::vector<std::pair<T, const char*>>& items) {
  const char* preview = "";
  for (auto& [v, n] : items)
    if (v == value) preview = n;
  bool changed = false;
  if (ImGui::BeginCombo(label, preview)) {
    for (auto& [v, n] : items) {
      if (ImGui::Selectable(n, v == value)) value = v, changed = true;
    }
    ImGui::EndCombo();
  }
  return changed;
}

void Help(const char* text) {
  ImGui::SameLine();
  ImGui::TextDisabled("(?)");
  if (ImGui::BeginItemTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}

void StyleUI() {
  ImGuiStyle& s = ImGui::GetStyle();
  ImGui::StyleColorsDark();
  s.WindowRounding = 0;
  s.FrameRounding = 4;
  s.GrabRounding = 4;
  s.TabRounding = 4;
  s.FramePadding = ImVec2(8, 5);
  s.ItemSpacing = ImVec2(8, 7);
  ImVec4* c = s.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0.09f, 0.09f, 0.10f, 1);
  c[ImGuiCol_Header] = ImVec4(0.20f, 0.22f, 0.26f, 1);
  c[ImGuiCol_Button] = ImVec4(0.20f, 0.22f, 0.27f, 1);
  c[ImGuiCol_ButtonHovered] = ImVec4(0.28f, 0.31f, 0.38f, 1);
  c[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.16f, 0.18f, 1);
  c[ImGuiCol_Tab] = ImVec4(0.14f, 0.15f, 0.17f, 1);
  c[ImGuiCol_TabSelected] = ImVec4(0.26f, 0.29f, 0.36f, 1);
}

}  // namespace

int main(int, char**) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "N+ Recomp", SDL_GetError(), nullptr);
    return 1;
  }
  const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
  SDL_Window* window = SDL_CreateWindow("N+ Recomp Launcher", int(980 * std::max(1.0f, scale)),
                                        int(680 * std::max(1.0f, scale)), SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
  SDL_SetRenderVSync(renderer, 1);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  StyleUI();
  ImGui::GetStyle().ScaleAllSizes(std::max(1.0f, scale));
  io.FontGlobalScale = std::max(1.0f, scale);
  ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
  ImGui_ImplSDLRenderer3_Init(renderer);

  const fs::path root = FindRoot();
  const fs::path settings_file = root / "launcher_settings.ini";
  Config config;
  config.Load(settings_file);
  Pipeline pipeline(MakePaths(root));
  const Paths& paths = pipeline.GetPaths();
  // Settings changed inside the game since the last launch become the launcher's.
  if (config.ImportGameOverrides(paths.game_exe.parent_path() / "nplus_overrides.toml")) config.Save(settings_file);
  std::error_code ec;
  fs::create_directories(paths.game_dir, ec);
  fs::create_directories(paths.dlc_dir, ec);

  auto displays = QueryDisplays();
  Pipeline::Tools tools = pipeline.CheckTools();
  std::deque<std::string> log;
  bool scroll_log = false;
  bool settings_dirty = false;
  std::string status;
  BuildOptions options;
  options.xenos_fallback = config.game.xenos_fallback_build;

  auto game_built = [&] { return fs::exists(paths.game_exe); };
  auto count_zips = [&](const fs::path& d) {
    int n = 0;
    for (auto& e : fs::directory_iterator(d, ec))
      if (e.path().extension() == ".zip" || e.path().extension() == ".ZIP") ++n;
    return n;
  };

  bool done = false;
  while (!done) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      ImGui_ImplSDL3_ProcessEvent(&ev);
      if (ev.type == SDL_EVENT_QUIT) done = true;
      if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && ev.window.windowID == SDL_GetWindowID(window)) done = true;
    }
    for (auto& l : pipeline.TakeLog()) {
      log.push_back(l);
      scroll_log = true;
    }
    while (log.size() > 20000) log.pop_front();

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::TextColored(ImVec4(0.95f, 0.95f, 0.95f, 1), "N+ Recomp");
    ImGui::SameLine();
    ImGui::TextDisabled("  Xbox 360 XBLA (5841085C) - ReXGlue + Plume");

    // ---- Action bar.
    const bool running = pipeline.Running();
    ImGui::BeginDisabled(running);
    if (ImGui::Button(game_built() ? "Rebuild" : "Build", ImVec2(130, 0))) {
      config.game.xenos_fallback_build = options.xenos_fallback;
      config.Save(settings_file);
      pipeline.Start(options, config);
      log.clear();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!game_built());
    if (ImGui::Button("Play", ImVec2(130, 0))) {
      const DisplayInfo& d = displays[std::clamp(config.gfx.monitor, 0, int(displays.size()) - 1)];
      fs::path cfg = paths.game_exe.parent_path() / "nplus.toml";
      config.ImportGameOverrides(paths.game_exe.parent_path() / "nplus_overrides.toml");
      config.Save(settings_file);
      if (config.WriteGameConfig(cfg, paths.assets, paths.user_root, d.desktop_w, d.desktop_h) &&
          Launch(paths.game_exe, {}, paths.game_exe.parent_path()))
        status = "Started " + paths.game_exe.filename().string();
      else
        status = "Could not start the game";
      settings_dirty = false;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (running) {
      ImGui::SameLine();
      if (ImGui::Button("Cancel", ImVec2(100, 0))) pipeline.Cancel();
      ImGui::SameLine();
      ImGui::ProgressBar(pipeline.Progress(), ImVec2(-1, 0));
    } else if (!status.empty()) {
      ImGui::SameLine();
      ImGui::TextDisabled("%s", status.c_str());
    }
    ImGui::Separator();

    if (ImGui::BeginTabBar("tabs")) {
      // ================================================================= Setup
      if (ImGui::BeginTabItem("Setup")) {
        ImGui::SeparatorText("Your files");
        int games = count_zips(paths.game_dir), dlcs = count_zips(paths.dlc_dir);
        ImGui::TextColored(games ? ImVec4(0.45f, 0.85f, 0.45f, 1) : ImVec4(1, 0.5f, 0.4f, 1), "%s", games ? "Found" : "Missing");
        ImGui::SameLine();
        ImGui::Text("game zip in  %s", paths.game_dir.string().c_str());
        ImGui::TextColored(ImVec4(0.6f, 0.75f, 1, 1), "%d DLC", dlcs);
        ImGui::SameLine();
        ImGui::Text("zip(s) in  %s", paths.dlc_dir.string().c_str());
        if (ImGui::SmallButton("Rescan")) {}

        ImGui::SeparatorText("Toolchain");
        if (tools.ok) {
          ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "Ready");
          ImGui::TextDisabled("%s", tools.clang.c_str());
          ImGui::TextDisabled("%s", tools.cmake.c_str());
        } else {
          ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "Not ready");
          ImGui::TextWrapped("%s", tools.problems.c_str());
        }
        if (ImGui::SmallButton("Check again")) tools = pipeline.CheckTools();

        ImGui::SeparatorText("Build options");
        ImGui::Checkbox("Include the Xenos fallback renderer", &options.xenos_fallback);
        Help("Builds ReXGlue's Xenos GPU drivers alongside the native Plume renderer so you can switch between them "
             "under Graphics. Keep it on until the native renderer covers gameplay effects.");
        ImGui::Checkbox("Rebuild the ReXGlue SDK", &options.rebuild_sdk);
        ImGui::Checkbox("Clean build of the game", &options.clean_game);

        ImGui::SeparatorText("Steps");
        for (auto& s : pipeline.Steps()) {
          ImGui::TextColored(StateColor(s.state), "%s", StateIcon(s.state));
          ImGui::SameLine();
          ImGui::TextUnformatted(s.name.c_str());
          if (!s.detail.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("- %s", s.detail.c_str());
          }
        }
        ImGui::EndTabItem();
      }

      // ================================================================= Graphics
      if (ImGui::BeginTabItem("Graphics")) {
        auto& g = config.gfx;
        bool ch = false;
        ImGui::PushItemWidth(260);
        ImGui::SeparatorText("Renderer");
        ch |= Combo<std::string>("Renderer", g.renderer, {{"native", "Native (Plume) - experimental"}, {"xenos", "Xenos fallback (ReXGlue)"}});
        Help("Native draws the game's own effects with D3D12/Vulkan directly, at your resolution with MSAA. The main "
             "menus, level previews and gameplay render; Direct3D 12 is still being brought up. See "
             "docs/BRINGUP.md. Xenos is ReXGlue's GPU path and runs everything.");
        ch |= Combo<std::string>("Graphics API", g.api, {{"d3d12", "Direct3D 12"}, {"vulkan", "Vulkan"}});
        char adapter[128];
        std::snprintf(adapter, sizeof(adapter), "%s", g.adapter.c_str());
        if (ImGui::InputTextWithHint("GPU", "default", adapter, sizeof(adapter))) g.adapter = adapter, ch = true;
        Help("Native renderer only: part of the GPU name to prefer on machines with more than one GPU.");

        ImGui::SeparatorText("Display");
        ch |= Combo<std::string>("Mode", g.display_mode, {{"windowed", "Windowed"}, {"borderless", "Borderless fullscreen"}, {"exclusive", "Exclusive fullscreen"}});
        std::vector<std::pair<int, const char*>> mons;
        for (size_t i = 0; i < displays.size(); ++i) mons.push_back({int(i), displays[i].name.c_str()});
        ch |= Combo<int>("Monitor", g.monitor, mons);
        const DisplayInfo& d = displays[std::clamp(g.monitor, 0, int(displays.size()) - 1)];
        if (g.display_mode != "windowed") {
          ch |= ImGui::Checkbox("Use desktop resolution", &g.match_desktop);
        }
        if (g.display_mode == "windowed" || !g.match_desktop) {
          std::string cur = std::to_string(g.width) + " x " + std::to_string(g.height);
          if (ImGui::BeginCombo("Resolution", cur.c_str())) {
            for (auto& [w, h] : d.modes) {
              std::string n = std::to_string(w) + " x " + std::to_string(h);
              if (ImGui::Selectable(n.c_str(), w == g.width && h == g.height)) g.width = w, g.height = h, ch = true;
            }
            ImGui::EndCombo();
          }
          ch |= ImGui::InputInt("Width", &g.width, 0);
          ch |= ImGui::InputInt("Height", &g.height, 0);
          g.width = std::clamp(g.width, 640, 16384);
          g.height = std::clamp(g.height, 360, 16384);
        } else {
          ImGui::TextDisabled("Output: %d x %d", d.desktop_w, d.desktop_h);
        }
        ch |= Combo<std::string>("Aspect", g.aspect, {{"16:9", "16:9 (pillar/letterbox)"}, {"stretch", "Stretch to fill"}});

        ImGui::SeparatorText("Image quality");
        ch |= Combo<double>("Internal resolution", g.internal_scale,
                            {{0.5, "50%"}, {0.75, "75%"}, {1.0, "100% (output resolution)"}, {1.5, "150% (supersample)"},
                             {2.0, "200% (supersample)"}, {3.0, "300%"}, {4.0, "400%"}});
        Help("N+ is vector art, so it is rendered at your output resolution rather than upscaled from the Xbox 360's "
             "720p. Above 100% supersamples. The Xenos fallback rounds this to a whole multiple of 720p (up to 8x).");
        ch |= Combo<int>("MSAA", g.msaa, {{1, "Off"}, {2, "2x"}, {4, "4x"}, {8, "8x"}});
        Help("Native renderer only.");
        ch |= Combo<std::string>("Post-process AA", g.post_aa, {{"none", "Off"}, {"fxaa", "FXAA-style edge AA"}});
        float sharpen = float(g.sharpen);
        if (ImGui::SliderFloat("Sharpening", &sharpen, 0.0f, 1.0f, sharpen == 0.0f ? "Off" : "%.2f")) g.sharpen = sharpen, ch = true;
        Help("Native renderer only. Contrast-adaptive, useful with internal resolution below 100%.");
        ch |= Combo<int>("Anisotropic filtering", g.anisotropy, {{1, "Off"}, {2, "2x"}, {4, "4x"}, {8, "8x"}, {16, "16x"}});
        ch |= Combo<std::string>("Scaling filter", g.scale_filter,
                                 {{"bilinear", "Bilinear"}, {"sharp_bilinear", "Sharp bilinear"}, {"integer", "Integer scale"}, {"nearest", "Nearest"}});
        Help("How the finished frame is fitted to the window. Native renderer only.");

        ImGui::SeparatorText("Timing");
        ch |= ImGui::Checkbox("VSync", &g.vsync);
        float limit = float(g.frame_limit);
        if (ImGui::SliderFloat("Frame cap", &limit, 0.0f, 360.0f, limit == 0.0f ? "None" : "%.0f fps")) g.frame_limit = limit, ch = true;
        ch |= Combo<int>("Max queued frames", g.frame_latency, {{1, "1 (lowest latency)"}, {2, "2"}, {3, "3 (smoothest)"}});
        ch |= ImGui::Checkbox("HDR output", &g.hdr);
        Help("Native renderer only: uses a 16-bit float swap chain. The game's art is SDR either way.");
        ImGui::TextDisabled("The game logic stays at its original 60 Hz.");
        ImGui::PopItemWidth();
        if (ch) settings_dirty = true;
        ImGui::EndTabItem();
      }

      // ================================================================= Game
      if (ImGui::BeginTabItem("Game")) {
        auto& gm = config.game;
        bool ch = false;
        ImGui::PushItemWidth(260);
        ch |= Combo<int>("Language", gm.language,
                         {{1, "English"}, {3, "German"}, {4, "French"}, {5, "Spanish"}, {6, "Italian"}, {2, "Japanese"},
                          {7, "Korean"}, {8, "Traditional Chinese"}, {10, "Simplified Chinese"}});
        ch |= ImGui::Checkbox("Full game license", &gm.full_license);
        Help("Tells the game it is purchased, so the full game runs rather than the XBLA trial.");
        ImGui::PopItemWidth();
        ImGui::SeparatorText("Folders");
        ImGui::TextDisabled("Saves and DLC: %s", paths.user_root.string().c_str());
        ImGui::TextDisabled("Game files:    %s", paths.assets.string().c_str());
        ImGui::TextDisabled("Executable:    %s", paths.game_exe.string().c_str());
        if (ch) settings_dirty = true;
        ImGui::EndTabItem();
      }

      // ================================================================= Dev Options
      if (ImGui::BeginTabItem("Dev Options")) {
        auto& dv = config.dev;
        bool ch = false;
        ImGui::PushItemWidth(260);
        ImGui::SeparatorText("Trailer mode");
        ch |= ImGui::Checkbox("Trailer mode", &dv.trailer_mode);
        Help("For recording footage. Starts on the default appearance and level colours, then:\n"
             "  RT (held)  cycles the level colours, 1 a second at the lightest press up to 4 at full;\n"
             "  B          switches RT between level colours and trails;\n"
             "  LT (held)  cycles the added appearances and themed skins the same way;\n"
             "  death      the death style moves on after every death, or every X press.\n"
             "A themed skin brings its own trail and, where one fits, its level colours.\n"
             "The triggers no longer jump while it is on. Nothing it switches is saved.");
        ImGui::BeginDisabled(!dv.trailer_mode);
        ch |= Combo<std::string>("Next death style", dv.trailer_death_cycle,
                                 {{"death", "After every death"}, {"x", "On every X press"}});
        ch |= ImGui::Checkbox("Show what was switched to", &dv.trailer_notices);
        Help("A small label at the top left naming the new level colours, appearance, trail or death style.\n"
             "Turn it off for clean footage.");
        ImGui::EndDisabled();
        ImGui::SeparatorText("Development");
        ch |= ImGui::Checkbox("Trace engine render calls", &config.game.trace_bridge);
        Help("Logs the hooked engine and D3D calls (first 64 each) for native renderer bring-up.");
        ImGui::PopItemWidth();
        if (ch) settings_dirty = true;
        ImGui::EndTabItem();
      }

      // ================================================================= Log
      if (ImGui::BeginTabItem("Log")) {
        if (ImGui::SmallButton("Copy all")) {
          std::string all;
          for (auto& l : log) all += l + "\n";
          SDL_SetClipboardText(all.c_str());
        }
        ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
        ImGuiListClipper clip;
        clip.Begin(int(log.size()));
        while (clip.Step())
          for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
            const std::string& l = log[size_t(i)];
            bool err = l.find("error") != std::string::npos || l.rfind("  !", 0) == 0;
            bool head = l.rfind("===", 0) == 0;
            if (err) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.5f, 0.45f, 1));
            else if (head) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6f, 0.8f, 1, 1));
            ImGui::TextUnformatted(l.c_str());
            if (err || head) ImGui::PopStyleColor();
          }
        if (scroll_log) ImGui::SetScrollHereY(1.0f), scroll_log = false;
        ImGui::EndChild();
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
    if (settings_dirty) {
      config.Save(settings_file);
      settings_dirty = false;
    }
    ImGui::End();

    ImGui::Render();
    SDL_SetRenderDrawColor(renderer, 20, 20, 24, 255);
    SDL_RenderClear(renderer);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    SDL_RenderPresent(renderer);
  }

  pipeline.Cancel();
  ImGui_ImplSDLRenderer3_Shutdown();
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
