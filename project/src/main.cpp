// N+ recomp - entry point.
//
// The launcher writes nplus.toml next to this executable. It holds the ReXGlue
// settings ([ui], [gpu], [kernel], [title]) and the renderer settings under
// [nplus] (see settings.h).

#include <filesystem>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

#include <rex/app/title_app.h>
#include <rex/logging/log_category.h>
#include <rex/gpu/graphics_system.h>
#include <rex/ui/ui_system.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/title_exit.h>
#include <rex/app/app.h>

#include "generated/default/nplus_init.h"

#include "d3d/engine_bridge.h"
#include "mods/achievement_toast.h"
#include "mods/level_colours.h"
#include "mods/achievements_page.h"
#include "mods/deaths.h"
#include "mods/trails.h"
#include "mods/setting_overrides.h"
#include "mods/settings_pages.h"
#include "gfx/renderer.h"
#include "settings.h"

namespace {

std::filesystem::path ExecutableDir() {
#if defined(_WIN32)
  wchar_t buf[MAX_PATH * 4];
  DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
  return std::filesystem::path(std::wstring(buf, n)).parent_path();
#else
  std::error_code ec;
  auto p = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::current_path() : p.parent_path();
#endif
}

}  // namespace

class NplusApp : public rex::app::TitleApp {
 public:
  NplusApp() : TitleApp("nplus", kPPCImageConfig) {}

 protected:
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    REX_TRY_VOID(TitleApp::OnConfigure(settings));
    REX_TRY_VOID(settings.Register(nplus::Settings()));
    // Settings changed inside the game (Help & Options), above the launcher's nplus.toml.
    nplus::mods::LoadSettingOverrides(settings);
    return {};
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    REX_TRY_VOID(TitleApp::OnTitleLaunch(title));
    auto& s = nplus::Settings();
    const bool want_native = s.renderer.Get() == "native";
    const std::string driver = GetGraphics().GetDriverName();

#if !NPLUS_XENOS_FALLBACK
    if (!want_native) REXLOG_WARN("nplus: built without the Xenos fallback; using the native renderer");
#endif
    bool native = want_native || !NPLUS_XENOS_FALLBACK;
    if (native && driver != "null") {
      // The native renderer owns the window's swap chain; a Xenos driver that
      // presents would fight it. The launcher writes gpu.driver = "null".
      REXLOG_WARN("nplus: native renderer selected but gpu.driver is '{}'; staying on Xenos. "
                  "Set gpu.driver = \"null\" (the launcher does this).", driver);
      native = false;
    }

    if (native) {
      auto window = GetUI().GetNativeWindow();
      if (!window) {
        REXLOG_ERROR("nplus: no window for the native renderer");
        native = false;
      } else {
        const nplus::gfx::RendererConfig cfg = nplus::mods::RendererConfigFromSettings();
        if (!nplus::gfx::Renderer::Get().Initialize(*window, cfg, ExecutableDir() / "shaders")) {
          REXLOG_ERROR("nplus: native renderer failed to start");
          native = false;
        }
      }
    }
    nplus::d3d::EngineBridge::Get().Initialize(
        native ? nplus::d3d::RenderMode::kNative : nplus::d3d::RenderMode::kXenos, s.trace_bridge.Get(), nullptr);
    nplus::mods::Trails::Get().Load();
    nplus::mods::Deaths::Get().Load();
    nplus::mods::LevelColours::Get().Load();
    nplus::mods::AchievementsPage::Get().SetTitle(&title);
    nplus::mods::AchievementToast::Get().Start(&title);
    nplus::mods::SettingsPages::Get().SetInput(&GetInput());
    return {};
  }

  // EXIT TO WINDOWS (the main menu's last item) ends the title: close the app
  // instead of offering to restart it.
  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    if (reason == rex::kernel::TitleExitReason::kNormalExit || reason == rex::kernel::TitleExitReason::kHardExit) {
      REXLOG_INFO("nplus: the title exited; closing");
      rex::app::RequestShutdown(0);
      return;
    }
    TitleApp::OnTitleExit(reason);
  }

  void OnStop() override {
    TitleApp::OnStop();
    nplus::gfx::Renderer::Get().Shutdown();
  }
};

REX_TITLE_APP(NplusApp)
