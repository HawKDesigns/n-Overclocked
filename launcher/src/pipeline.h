// The setup pipeline: toolchain check, unpack, SDK build, codegen + build, config.
#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "launcher_config.h"
#include "proc_runner.h"

namespace launcher {

enum class StepState { kPending, kRunning, kDone, kSkipped, kFailed };

struct Step {
  std::string name;
  std::string detail;
  StepState state = StepState::kPending;
};

struct Paths {
  std::filesystem::path root;
  std::filesystem::path game_dir, dlc_dir, work, assets, shaders_out, user_root;
  std::filesystem::path sdk_dir, sdk_install, project_dir, project_build, game_exe;
  std::filesystem::path dxc, rexglue_tool, fxconv_tool;
  std::string preset;  // win-amd64 | linux-amd64
  bool managed_source = false;  // a release launcher: root is its install folder and it fetches the source
};

Paths MakePaths(const std::filesystem::path& root);

struct BuildOptions {
  bool rebuild_sdk = false;
  bool clean_game = false;
  bool xenos_fallback = true;
  bool install_tools = false;  // install Visual Studio Build Tools if the toolchain check fails
};

class Pipeline {
 public:
  explicit Pipeline(Paths paths);
  ~Pipeline();

  void Start(const BuildOptions& options, const Config& config);
  void Cancel();
  bool Running() const { return running_; }
  bool Succeeded() const { return succeeded_; }

  std::vector<Step> Steps();
  std::vector<std::string> TakeLog();  // lines since the last call
  float Progress();

  // Toolchain status for the Setup tab, filled by the first step or CheckTools().
  struct Tools {
    bool ok = false;
    std::string vs, clang, cmake, ninja, unzip, problems;
  };
  Tools CheckTools();
  const Environment& BuildEnv() const { return env_; }
  const Paths& GetPaths() const { return paths_; }

 private:
  void Worker(BuildOptions options, Config config);
  bool StepSource();
  bool StepTools(bool install);
  bool StepInputs();
  bool StepUnpack();
  bool StepDlc();
  bool StepSdk(bool force);
  bool StepDumpGame();
  bool StepConfigure(bool clean, bool fallback);
  bool StepShaders();
  bool StepBuildGame();
  bool StepWriteConfig(const Config& config);

  void Log(const std::string& line);
  void SetStep(size_t i, StepState s, const std::string& detail = {});
  int Exec(const std::filesystem::path& program, const std::vector<std::string>& args,
           const std::filesystem::path& cwd);
  bool Extract(const std::filesystem::path& zip, const std::filesystem::path& out);

  Paths paths_;
  Environment env_;
  std::filesystem::path cmake_, unzip_tool_;
  std::filesystem::path game_package_;
  std::vector<std::filesystem::path> dlc_packages_;

  std::mutex mutex_;
  std::vector<Step> steps_;
  std::vector<std::string> log_;
  std::thread thread_;
  std::atomic<bool> running_{false}, cancel_{false}, succeeded_{false};
};

}  // namespace launcher
