// N(#)+ Overclocked launcher.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include "launcher_config.h"
#include "stfs_package.h"
#include "pipeline.h"
#include "proc_runner.h"
#include "release.h"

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

struct RootInfo {
  fs::path root;
  bool managed = false;  // a release launcher's install folder, filled from the release's source zip
};

RootInfo FindRoot() {
  // Inside a source tree (a clone, or build_launcher.bat's output) the launcher builds that tree.
  fs::path base = SDL_GetBasePath() ? fs::path(SDL_GetBasePath()) : fs::current_path();
  for (fs::path p = base; !p.empty(); p = p.parent_path()) {
    if (fs::exists(p / "project" / "CMakeLists.txt") && fs::exists(p / "thirdparty"))
      // A release launcher placed inside its own install folder keeps updating it.
      return {p, BuiltRelease().IsRelease() && !InstalledSourceVersion(p).empty()};
    if (p == p.parent_path()) break;
  }
  // A release launcher works in its install folder and downloads the source there.
  if (BuiltRelease().IsRelease()) {
    fs::path saved = SavedInstallDir();
    return {saved.empty() ? DefaultInstallDir() : saved, true};
  }
#ifdef NPLUS_ROOT_HINT
  if (fs::exists(fs::path(NPLUS_ROOT_HINT) / "project")) return {fs::path(NPLUS_ROOT_HINT), false};
#endif
  return {base, false};
}

std::unique_ptr<Pipeline> MakePipeline(const RootInfo& r) {
  Paths p = MakePaths(r.root);
  p.managed_source = r.managed;
  return std::make_unique<Pipeline>(p);
}

std::vector<fs::path> ZipsIn(const fs::path& dir) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(dir, ec)) {
    std::string ext = e.path().extension().string();
    if (e.is_regular_file(ec) && (ext == ".zip" || ext == ".ZIP")) out.push_back(e.path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

void OpenFolder(const fs::path& dir) {
  std::error_code ec;
  fs::create_directories(dir, ec);
  std::string url = "file:///" + GenericUtf8(dir);
  SDL_OpenURL(url.c_str());
}

// SDL's file dialogs answer on their own thread; picks wait here for the next frame.
struct Picks {
  std::mutex m;
  std::vector<fs::path> game, dlc, folder;
};
Picks g_picks;

void SDLCALL OnPicked(void* which, const char* const* list, int) {
  if (!list) return;
  std::lock_guard lock(g_picks.m);
  auto& out = which == &g_picks.game ? g_picks.game : which == &g_picks.dlc ? g_picks.dlc : g_picks.folder;
  for (; *list; ++list) out.push_back(Utf8Path(*list));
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
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "N(#)+ Overclocked", SDL_GetError(), nullptr);
    return 1;
  }
  const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
  SDL_Window* window = SDL_CreateWindow("N(#)+ Overclocked Launcher", int(980 * std::max(1.0f, scale)),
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

  RootInfo root = FindRoot();
  const ReleaseInfo& release = BuiltRelease();
  std::unique_ptr<Pipeline> pipeline_ptr = MakePipeline(root);
  fs::path settings_file = root.root / "launcher_settings.ini";
  Config config;
  std::error_code ec;
  auto open_root = [&] {
    settings_file = root.root / "launcher_settings.ini";
    config = Config();
    config.Load(settings_file);
    const Paths& p = pipeline_ptr->GetPaths();
    // Settings changed inside the game since the last launch become the launcher's.
    if (config.ImportGameOverrides(p.game_exe.parent_path() / "nplus_overrides.toml")) config.Save(settings_file);
    fs::create_directories(p.game_dir, ec);
    fs::create_directories(p.dlc_dir, ec);
  };
  open_root();

  // Release launchers check once for a newer release.
  std::mutex update_mutex;
  std::string update_tag, update_url;
  std::thread update_thread;
  if (release.IsRelease()) {
    update_thread = std::thread([&] {
      std::string tag, url;
      if (LatestRelease(release.repo, &tag, &url) && IsNewer(tag, release.version)) {
        std::lock_guard lock(update_mutex);
        update_tag = tag, update_url = url;
      }
    });
  }

  auto displays = QueryDisplays();
  Pipeline::Tools tools = pipeline_ptr->CheckTools();
  std::deque<std::string> log;
  bool scroll_log = false;
  bool settings_dirty = false;
  std::string status;
  BuildOptions options;
  options.xenos_fallback = config.game.xenos_fallback_build;

  auto game_built = [&] { return fs::exists(pipeline_ptr->GetPaths().game_exe); };
  bool ask_install_tools = false;

  bool done = false;
  while (!done) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      ImGui_ImplSDL3_ProcessEvent(&ev);
      if (ev.type == SDL_EVENT_QUIT) done = true;
      if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && ev.window.windowID == SDL_GetWindowID(window)) done = true;
    }
    Pipeline& pipeline = *pipeline_ptr;
    const Paths& paths = pipeline.GetPaths();
    // Files picked in the dialogs are copied in, so the originals can go anywhere.
    {
      std::lock_guard lock(g_picks.m);
      auto copy_in = [&](const fs::path& from, const fs::path& dir) {
        fs::create_directories(dir, ec);
        fs::copy_file(from, dir / from.filename(), fs::copy_options::overwrite_existing, ec);
        status = ec ? "Could not copy " + PathUtf8(from.filename()) + ": " + ec.message()
                    : "Added " + PathUtf8(from.filename());
      };
      if (!g_picks.game.empty()) {
        for (auto& z : ZipsIn(paths.game_dir))
          if (z.filename() != g_picks.game.front().filename()) fs::remove(z, ec);
        copy_in(g_picks.game.front(), paths.game_dir);
      }
      for (auto& d : g_picks.dlc) copy_in(d, paths.dlc_dir);
      if (!g_picks.folder.empty() && root.managed && InstalledSourceVersion(root.root).empty()) {
        fs::path dir = g_picks.folder.front();
        if (dir.filename() != "NPlusOverclocked") dir /= "NPlusOverclocked";
        SaveInstallDir(dir);
        root.root = dir;
        pipeline_ptr = MakePipeline(root);
        open_root();
        status = "Install folder: " + PathUtf8(dir);
      }
      g_picks.game.clear(), g_picks.dlc.clear(), g_picks.folder.clear();
    }
    if (&pipeline != pipeline_ptr.get()) continue;  // the folder changed; draw next frame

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

    ImGui::TextColored(ImVec4(0.95f, 0.95f, 0.95f, 1), "N(#)+ Overclocked");
    ImGui::SameLine();
    ImGui::TextDisabled(release.IsRelease() ? "  v%s  -  N+ (Xbox 360 XBLA) recompiled with ReXGlue + Plume"
                                            : "  %s build  -  N+ (Xbox 360 XBLA) recompiled with ReXGlue + Plume",
                        release.version.c_str());
    {
      std::lock_guard lock(update_mutex);
      if (!update_tag.empty()) {
        ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.25f, 1), "%s is out.", update_tag.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Get the new launcher")) SDL_OpenURL(update_url.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("It updates the source here and rebuilds only what changed.");
      }
    }

    // ---- Action bar.
    const bool running = pipeline.Running();
    ImGui::BeginDisabled(running);
    auto start_build = [&](bool install_tools) {
      config.game.xenos_fallback_build = options.xenos_fallback;
      config.Save(settings_file);
      BuildOptions o = options;
      o.install_tools = install_tools;
      pipeline.Start(o, config);
      log.clear();
    };
    if (ImGui::Button(game_built() ? "Rebuild" : "Build", ImVec2(130, 0))) {
      tools = pipeline.CheckTools();
#if defined(_WIN32)
      if (!tools.ok && !tools.unzip.empty()) ask_install_tools = true;
      else
#endif
        start_build(false);
    }
    if (ask_install_tools) {
      ImGui::OpenPopup("Install build tools");
      ask_install_tools = false;
    }
    ImGui::SetNextWindowSize(ImVec2(560, 0));
    if (ImGui::BeginPopupModal("Install build tools", nullptr, ImGuiWindowFlags_NoResize)) {
      ImGui::TextWrapped("N(#)+ Overclocked is compiled on your PC from your own copy of N+, which needs "
                         "Microsoft's free C++ Build Tools with Clang. They were not found:");
      ImGui::Spacing();
      ImGui::TextDisabled("%s", tools.problems.c_str());
      ImGui::TextWrapped("Install Visual Studio Build Tools 2026 now? Windows asks for permission, then the "
                         "Visual Studio Installer downloads a few GB. The build carries on when it finishes.");
      ImGui::Spacing();
      if (ImGui::Button("Install and build", ImVec2(180, 0))) {
        start_build(true);
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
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
        if (root.managed) {
          ImGui::SeparatorText("Install folder");
          const std::string have = InstalledSourceVersion(root.root);
          ImGui::TextUnformatted(PathUtf8(root.root).c_str());
          ImGui::SameLine();
          if (ImGui::SmallButton("Open##root")) OpenFolder(root.root);
          if (have.empty()) {
            ImGui::SameLine();
            ImGui::BeginDisabled(running);
            if (ImGui::SmallButton("Change...")) {
              std::string start = PathUtf8(root.root.parent_path());
              SDL_ShowOpenFolderDialog(OnPicked, &g_picks.folder, window, start.c_str(), false);
            }
            ImGui::EndDisabled();
            ImGui::TextDisabled("Build downloads the v%s source here (about 140 MB); the build needs a few GB here.",
                                release.version.c_str());
          } else if (have != release.version) {
            ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.25f, 1), "Source v%s installed; Build updates it to v%s.",
                               have.c_str(), release.version.c_str());
          } else {
            ImGui::TextDisabled("Source v%s installed. Saves are in user\\, your game and level packs in game\\ and dlc\\.",
                                have.c_str());
          }
        }

        ImGui::SeparatorText("Your files");
        static const SDL_DialogFileFilter kZip[] = {{"Zip files", "zip"}};
        const float kCol = 120 * ImGui::GetIO().FontGlobalScale;
        auto games = ZipsIn(paths.game_dir), dlcs = ZipsIn(paths.dlc_dir);
        ImGui::TextColored(games.empty() ? ImVec4(1, 0.5f, 0.4f, 1) : ImVec4(0.45f, 0.85f, 0.45f, 1), "%s",
                           games.empty() ? "Missing" : "Game");
        ImGui::SameLine(kCol);
        ImGui::TextUnformatted(games.empty() ? "your N+ XBLA zip (it holds 5841085C\\000D0000\\...)"
                                             : PathUtf8(games.front().filename()).c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(running);
        if (ImGui::SmallButton(games.empty() ? "Choose..." : "Change...##game"))
          SDL_ShowOpenFileDialog(OnPicked, &g_picks.game, window, kZip, 1, nullptr, false);
        ImGui::EndDisabled();
        ImGui::TextColored(ImVec4(0.6f, 0.75f, 1, 1), "Level packs");
        ImGui::SameLine(kCol);
        if (dlcs.empty()) ImGui::TextDisabled("none (optional)");
        for (size_t i = 0; i < dlcs.size(); ++i) {
          if (i) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + kCol - ImGui::GetStyle().WindowPadding.x);
          ImGui::TextUnformatted(PathUtf8(dlcs[i].filename()).c_str());
          ImGui::SameLine();
          ImGui::BeginDisabled(running);
          if (ImGui::SmallButton(("Remove##dlc" + std::to_string(i)).c_str())) fs::remove(dlcs[i], ec);
          ImGui::EndDisabled();
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + kCol - ImGui::GetStyle().WindowPadding.x);
        ImGui::BeginDisabled(running);
        if (ImGui::SmallButton("Add level packs..."))
          SDL_ShowOpenFileDialog(OnPicked, &g_picks.dlc, window, kZip, 1, nullptr, true);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Open folders")) OpenFolder(paths.game_dir.parent_path());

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

  pipeline_ptr->Cancel();
  pipeline_ptr.reset();
  if (update_thread.joinable()) update_thread.join();
  ImGui_ImplSDLRenderer3_Shutdown();
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
