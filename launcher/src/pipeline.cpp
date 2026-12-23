#include "pipeline.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>

#include "release.h"
#include "sha256.h"
#include "stfs_package.h"

namespace launcher {

namespace fs = std::filesystem;

namespace {

std::string Lower(std::string s) {
  for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string Hex(uint64_t v, int digits) {
  std::ostringstream ss;
  ss << std::hex << std::uppercase;
  ss.width(digits);
  ss.fill('0');
  ss << v;
  return ss.str();
}

std::vector<fs::path> ZipsIn(const fs::path& dir) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(dir, ec))
    if (e.is_regular_file() && Lower(e.path().extension().string()) == ".zip") out.push_back(e.path());
  std::sort(out.begin(), out.end());
  return out;
}

#if defined(_WIN32)
// Captures the environment that vcvars64.bat sets up.
Environment CaptureVcVars(const fs::path& vcvars, const fs::path& scratch, const LineSink& log) {
  // cmd.exe quoting through CreateProcess is fragile, so run a small batch file.
  Environment env;
  fs::create_directories(scratch);
  fs::path bat = scratch / "capture_vcvars.bat";
  {
    std::ofstream b(bat);
    b << "@echo off\r\ncall \"" << vcvars.string() << "\" >nul\r\nif errorlevel 1 exit /b 1\r\nset\r\n";
  }
  const char* comspec = std::getenv("ComSpec");
  fs::path cmd = comspec ? fs::path(comspec) : fs::path("C:\\Windows\\System32\\cmd.exe");
  std::vector<std::string> lines;
  RunOptions o;
  int rc = Run(cmd, {"/d", "/c", bat.string()}, o, [&](const std::string& l) { lines.push_back(l); });
  if (rc != 0) {
    log("vcvars64.bat failed (" + std::to_string(rc) + ")");
    return env;
  }
  for (auto& l : lines) {
    auto eq = l.find('=');
    if (eq != std::string::npos && eq > 0) env[l.substr(0, eq)] = l.substr(eq + 1);
  }
  return env;
}

std::string& PathVar(Environment& env) {
  for (auto& [k, v] : env)
    if (Lower(k) == "path") return v;
  return env["PATH"];
}
#endif

}  // namespace

Paths MakePaths(const fs::path& root) {
  Paths p;
  p.root = root;
  p.game_dir = root / "game";
  p.dlc_dir = root / "dlc";
  p.work = root / "work";
  p.project_dir = root / "project";
  p.assets = p.project_dir / "assets";
  p.shaders_out = p.project_dir / "shaders_out";
  p.user_root = root / "user";
  p.sdk_dir = root / "thirdparty" / "rexglue-sdk";
#if defined(_WIN32)
  p.preset = "win-amd64";
  const char* exe = ".exe";
#else
  p.preset = "linux-amd64";
  const char* exe = "";
#endif
  p.sdk_install = p.sdk_dir / "out" / "install" / p.preset;
  p.project_build = p.project_dir / "out" / "build" / p.preset;
  p.game_exe = p.project_build / "Release" / (std::string("nplus") + exe);
  p.rexglue_tool = p.sdk_install / "bin" / (std::string("rexglue") + exe);
  p.fxconv_tool = p.project_build / "Release" / (std::string("fxconv") + exe);
#if defined(_WIN32)
  p.dxc = root / "thirdparty" / "dxc" / "bin" / "x64" / "dxc.exe";
#else
  p.dxc = root / "thirdparty" / "dxc" / "bin" / "x64" / "dxc-linux";
#endif
  return p;
}

Pipeline::Pipeline(Paths paths) : paths_(std::move(paths)) {
  for (const char* n : {"Get the source", "Check toolchain", "Check game and DLC zips", "Unpack game package", "Install DLC",
                        "Build ReXGlue SDK", "Extract game files", "Configure recomp project",
                        "Convert game shaders", "Recompile and build N+", "Write game settings"})
    steps_.push_back({n, "", StepState::kPending});
}

Pipeline::~Pipeline() {
  Cancel();
  if (thread_.joinable()) thread_.join();
}

void Pipeline::Start(const BuildOptions& options, const Config& config) {
  if (running_) return;
  if (thread_.joinable()) thread_.join();
  for (auto& s : steps_) s.state = StepState::kPending, s.detail.clear();
  cancel_ = false;
  succeeded_ = false;
  running_ = true;
  thread_ = std::thread(&Pipeline::Worker, this, options, config);
}

void Pipeline::Cancel() { cancel_ = true; }

std::vector<Step> Pipeline::Steps() {
  std::lock_guard lock(mutex_);
  return steps_;
}

std::vector<std::string> Pipeline::TakeLog() {
  std::lock_guard lock(mutex_);
  std::vector<std::string> out;
  out.swap(log_);
  return out;
}

float Pipeline::Progress() {
  std::lock_guard lock(mutex_);
  float done = 0;
  for (auto& s : steps_)
    if (s.state == StepState::kDone || s.state == StepState::kSkipped) done += 1;
  return done / float(steps_.size());
}

void Pipeline::Log(const std::string& line) {
  std::lock_guard lock(mutex_);
  log_.push_back(line);
}

void Pipeline::SetStep(size_t i, StepState s, const std::string& detail) {
  std::lock_guard lock(mutex_);
  steps_[i].state = s;
  if (!detail.empty()) steps_[i].detail = detail;
}

int Pipeline::Exec(const fs::path& program, const std::vector<std::string>& args, const fs::path& cwd) {
  std::string cmdline = program.filename().string();
  for (auto& a : args) cmdline += " " + a;
  Log("> " + cmdline);
  RunOptions o;
  o.working_dir = cwd;
  o.env = env_.empty() ? nullptr : &env_;
  o.cancel = &cancel_;
  return Run(program, args, o, [this](const std::string& l) { Log(l); });
}

bool Pipeline::Extract(const fs::path& zip, const fs::path& out) {
  fs::create_directories(out);
#if defined(_WIN32)
  // bsdtar ships with Windows 10 1803 and later and reads zip files.
  fs::path tar = fs::path(std::getenv("SystemRoot") ? std::getenv("SystemRoot") : "C:\\Windows") / "System32" / "tar.exe";
  return Exec(tar, {"-xf", zip.string(), "-C", out.string()}, out) == 0;
#else
  return Exec(unzip_tool_.empty() ? fs::path("unzip") : unzip_tool_, {"-o", "-q", zip.string(), "-d", out.string()}, out) == 0;
#endif
}

Pipeline::Tools Pipeline::CheckTools() {
  Tools t;
  std::string problems;
#if defined(_WIN32)
  env_ = CurrentEnvironment();
  const char* pf86 = std::getenv("ProgramFiles(x86)");
  fs::path vswhere = fs::path(pf86 ? pf86 : "C:\\Program Files (x86)") / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
  std::string vs_path;
  if (fs::exists(vswhere)) {
    // Prefer an instance with Visual Studio's Clang; fall back to any with the C++ tools.
    for (bool clang : {true, false}) {
      std::vector<std::string> args = {"-latest", "-prerelease", "-products", "*", "-requires",
                                       "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"};
      if (clang) args.push_back("Microsoft.VisualStudio.Component.VC.Llvm.Clang");
      for (const char* a : {"-property", "installationPath"}) args.push_back(a);
      RunOptions o;
      Run(vswhere, args, o, [&](const std::string& l) { if (vs_path.empty() && !l.empty()) vs_path = l; });
      if (!vs_path.empty()) break;
    }
  }
  if (vs_path.empty()) {
    problems += "Visual Studio with the 'Desktop development with C++' workload was not found.\n";
  } else {
    t.vs = vs_path;
    fs::path vcvars = fs::path(vs_path) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
    Environment vc = CaptureVcVars(vcvars, paths_.work, [&](const std::string& l) { problems += l + "\n"; });
    if (!vc.empty()) env_ = vc;
    // Visual Studio's Clang (the 'C++ Clang Compiler for Windows' component).
    fs::path llvm = fs::path(vs_path) / "VC" / "Tools" / "Llvm" / "x64" / "bin";
    if (fs::exists(llvm / "clang.exe")) PathVar(env_) = llvm.string() + ";" + PathVar(env_);
  }
  // A standalone LLVM install also works and wins when it is newer.
  for (const char* base : {"C:\\Program Files\\LLVM\\bin"}) {
    if (fs::exists(fs::path(base) / "clang.exe") && FindInPath("clang", env_).empty())
      PathVar(env_) = std::string(base) + ";" + PathVar(env_);
  }
#else
  env_ = CurrentEnvironment();
#endif
  auto version_of = [&](const fs::path& exe, const std::string& flag) {
    std::string first;
    RunOptions o;
    o.env = &env_;
    Run(exe, {flag}, o, [&](const std::string& l) { if (first.empty()) first = l; });
    return first;
  };
#if defined(_WIN32)
  fs::path clang = FindInPath("clang", env_);
#else
  fs::path clang = FindInPath("clang-20", env_);
  if (clang.empty()) clang = FindInPath("clang", env_);
#endif
  if (clang.empty()) {
    problems += "Clang was not found. In the Visual Studio Installer add 'C++ Clang Compiler for Windows', or install LLVM 20+.\n";
  } else {
    t.clang = version_of(clang, "--version");
    auto pos = t.clang.find("version ");
    int major = pos == std::string::npos ? 0 : std::atoi(t.clang.c_str() + pos + 8);
    if (major < 20) problems += "ReXGlue needs Clang 20 or newer (found: " + t.clang + "). Update Visual Studio or install LLVM 20+.\n";
  }
  cmake_ = FindInPath("cmake", env_);
  if (cmake_.empty()) problems += "CMake was not found (it ships with Visual Studio's C++ workload).\n";
  else t.cmake = version_of(cmake_, "--version");
  fs::path ninja = FindInPath("ninja", env_);
  if (ninja.empty()) problems += "Ninja was not found (it ships with Visual Studio's C++ workload).\n";
  else t.ninja = version_of(ninja, "--version");
#if defined(_WIN32)
  const char* sysroot = std::getenv("SystemRoot");
  fs::path tar = fs::path(sysroot ? sysroot : "C:\\Windows") / "System32" / "tar.exe";
  if (!fs::exists(tar)) problems += "Windows tar.exe was not found (Windows 10 1803 or newer is needed).\n";
  else t.unzip = tar.string();
#else
  unzip_tool_ = FindInPath("unzip", env_);
  if (unzip_tool_.empty()) problems += "unzip was not found.\n";
  else t.unzip = unzip_tool_.string();
#endif
  t.problems = problems;
  t.ok = problems.empty();
  return t;
}

void Pipeline::Worker(BuildOptions options, Config config) {
  bool ok = true;
  auto run = [&](size_t i, auto fn) {
    if (!ok || cancel_) return;
    SetStep(i, StepState::kRunning);
    Log("=== " + steps_[i].name);
    bool r = fn();
    if (cancel_) {
      SetStep(i, StepState::kFailed, "cancelled");
      ok = false;
      return;
    }
    if (r) {
      std::lock_guard lock(mutex_);
      if (steps_[i].state == StepState::kRunning) steps_[i].state = StepState::kDone;
    } else {
      SetStep(i, StepState::kFailed);
      ok = false;
    }
  };
  run(0, [&] { return StepSource(); });
  run(1, [&] { return StepTools(options.install_tools); });
  run(2, [&] { return StepInputs(); });
  run(3, [&] { return StepUnpack(); });
  run(4, [&] { return StepDlc(); });
  run(5, [&] { return StepSdk(options.rebuild_sdk); });
  run(6, [&] { return StepDumpGame(); });
  run(7, [&] { return StepConfigure(options.clean_game, options.xenos_fallback); });
  run(8, [&] { return StepShaders(); });
  run(9, [&] { return StepBuildGame(); });
  run(10, [&] { return StepWriteConfig(config); });
  Log(ok ? "=== Done. Press Play." : "=== Stopped. See the log above for the failing step.");
  succeeded_ = ok;
  running_ = false;
}

bool Pipeline::StepSource() {
  const ReleaseInfo& rel = BuiltRelease();
  if (!paths_.managed_source) {
    SetStep(0, StepState::kSkipped, "building the source tree beside the launcher");
    return true;
  }
  const std::string have = InstalledSourceVersion(paths_.root);
  if (have == rel.version && fs::exists(paths_.project_dir / "CMakeLists.txt")) {
    SetStep(0, StepState::kSkipped, "v" + have + " installed");
    return true;
  }
  Log(have.empty() ? "  Downloading the v" + rel.version + " source (about 140 MB)."
                   : "  Updating the source from v" + have + " to v" + rel.version + ".");
  auto log = [this](const std::string& l) { Log(l); };
  const fs::path zip = paths_.work / "download" / ("source-v" + rel.version + ".zip");
  if (Download(rel.source_url, zip, log, &cancel_) != 0) return false;
  if (!rel.source_sha256.empty()) {
    const std::string got = Sha256File(zip);
    if (got != rel.source_sha256) {
      Log("  ! the download does not match this release (SHA-256 " + got + ", expected " + rel.source_sha256 + ")");
      return false;
    }
    Log("  SHA-256 matches");
  }
  const fs::path staging = paths_.work / "new";  // short: Windows paths stop at 260 characters
  std::error_code ec;
  fs::remove_all(staging, ec);
  if (!Extract(zip, staging)) return false;
  // The zip holds one top folder; its contents become the install folder's.
  fs::path top = staging;
  int dirs = 0, others = 0;
  for (auto& e : fs::directory_iterator(staging, ec)) (e.is_directory() ? dirs : others)++, top = e.path();
  if (dirs != 1 || others != 0) top = staging;
  if (!fs::exists(top / "project" / "CMakeLists.txt")) {
    Log("  ! the download is not an N+ Overclocked source tree");
    return false;
  }
  if (!ApplySourceTree(top, paths_.root, rel.version, log, &cancel_)) return false;
  fs::remove_all(staging, ec);
  fs::remove(zip, ec);
  SetStep(0, StepState::kRunning, "v" + rel.version);
  return true;
}

bool Pipeline::StepTools(bool install) {
  Tools t = CheckTools();
#if defined(_WIN32)
  if (!t.ok && install && (t.vs.empty() || t.clang.empty() || t.problems.find("Clang") != std::string::npos ||
                           t.cmake.empty() || t.ninja.empty())) {
    int rc = InstallBuildTools(paths_.work, [this](const std::string& l) { Log(l); }, &cancel_);
    if (rc != 0 && rc != 3010) {
      SetStep(1, StepState::kFailed, "Build Tools install failed");
      return false;
    }
    t = CheckTools();
  }
#else
  (void)install;
#endif
  for (auto* v : {&t.vs, &t.clang, &t.cmake, &t.ninja, &t.unzip})
    if (!v->empty()) Log("  " + *v);
  if (!t.ok) {
    std::stringstream ss(t.problems);
    std::string l;
    while (std::getline(ss, l)) Log("  ! " + l);
  }
  SetStep(1, t.ok ? StepState::kRunning : StepState::kFailed, t.ok ? t.clang : "missing tools");
  return t.ok;
}

bool Pipeline::StepInputs() {
  auto games = ZipsIn(paths_.game_dir);
  if (games.empty()) {
    Log("  ! Choose your N+ XBLA zip on the Setup tab (it is copied to " + paths_.game_dir.string() + ")");
    SetStep(2, StepState::kFailed, "no game zip");
    return false;
  }
  if (games.size() > 1) Log("  more than one zip in game/; using " + games.front().filename().string());
  auto dlcs = ZipsIn(paths_.dlc_dir);
  SetStep(2, StepState::kRunning, std::to_string(dlcs.size()) + " DLC zip(s)");
  Log("  game: " + games.front().filename().string());
  for (auto& d : dlcs) Log("  dlc:  " + d.filename().string());
  return true;
}

bool Pipeline::StepUnpack() {
  auto games = ZipsIn(paths_.game_dir);
  fs::path out = paths_.work / "unpack" / "game";
  std::error_code ec;
  fs::remove_all(out, ec);
  if (!Extract(games.front(), out)) return false;
  game_package_ = FindPackage(out, kContentArcadeTitle);
  if (game_package_.empty()) {
    Log("  ! No Xbox Live Arcade package (content type 000D0000) inside " + games.front().filename().string());
    return false;
  }
  PackageInfo info = ReadPackageInfo(game_package_);
  Log("  package: " + info.magic + " \"" + info.display_name + "\" title " + Hex(info.title_id, 8));
  if (info.title_id != kNPlusTitleId) {
    Log("  ! Title ID " + Hex(info.title_id, 8) + " is not N+ (5841085C)");
    return false;
  }
  SetStep(3, StepState::kRunning, info.display_name);
  return true;
}

bool Pipeline::StepDlc() {
  dlc_packages_.clear();
  fs::path dest = paths_.user_root / "0000000000000000" / Hex(kNPlusTitleId, 8) / "00000002";
  fs::create_directories(dest);
  int installed = 0;
  for (auto& zip : ZipsIn(paths_.dlc_dir)) {
    fs::path out = paths_.work / "unpack" / ("dlc_" + zip.stem().string());
    std::error_code ec;
    fs::remove_all(out, ec);
    if (!Extract(zip, out)) return false;
    fs::path pkg = FindPackage(out, kContentMarketplace);
    if (pkg.empty()) {
      Log("  ! " + zip.filename().string() + " holds no marketplace content package; skipped");
      continue;
    }
    PackageInfo info = ReadPackageInfo(pkg);
    if (info.title_id != kNPlusTitleId) {
      Log("  ! " + zip.filename().string() + " is for title " + Hex(info.title_id, 8) + "; skipped");
      continue;
    }
    // ReXGlue mounts marketplace packages stored as files, read-only, by name.
    fs::copy_file(pkg, dest / pkg.filename(), fs::copy_options::overwrite_existing, ec);
    if (ec) {
      Log("  ! copy failed: " + ec.message());
      return false;
    }
    Log("  installed \"" + info.display_name + "\" as " + pkg.filename().string());
    ++installed;
  }
  SetStep(4, StepState::kRunning, std::to_string(installed) + " installed");
  if (installed == 0) SetStep(4, StepState::kSkipped, "no DLC");
  return true;
}

bool Pipeline::StepSdk(bool force) {
  // NPLUS_PATCHES.txt lists the project's changes to the SDK; a copy beside the
  // install marks which set it was built with, so new patches rebuild it.
  const fs::path patches = paths_.sdk_dir / "NPLUS_PATCHES.txt";
  const fs::path stamp = paths_.sdk_install / "NPLUS_PATCHES.txt";
  auto read_all = [](const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  };
  const bool patches_current = read_all(patches) == read_all(stamp);
  if (!force && fs::exists(paths_.rexglue_tool) && patches_current) {
    SetStep(5, StepState::kSkipped, "already built");
    return true;
  }
  if (!force && fs::exists(paths_.rexglue_tool)) Log("  The project's SDK patches changed; rebuilding the SDK.");
  Log("  Building the SDK takes a while the first time (FFmpeg, SDL3, the Xenos runtime ...).");
  if (Exec(cmake_, {"--preset", paths_.preset}, paths_.sdk_dir) != 0) return false;
  fs::path build = paths_.sdk_dir / "out" / "build" / paths_.preset;
  if (Exec(cmake_, {"--build", build.string(), "--config", "Release", "--target", "install"}, paths_.sdk_dir) != 0)
    return false;
  std::error_code ec;
  fs::copy_file(patches, stamp, fs::copy_options::overwrite_existing, ec);
  return true;
}

bool Pipeline::StepDumpGame() {
  std::error_code ec;
  fs::create_directories(paths_.assets);
  // Keep the folder clean so stale files from another dump don't linger.
  for (auto& e : fs::directory_iterator(paths_.assets, ec)) fs::remove_all(e.path(), ec);
  if (Exec(paths_.rexglue_tool, {"vfs", "dump", game_package_.string(), paths_.assets.string()}, paths_.project_dir) != 0)
    return false;
  fs::path xex = paths_.assets / "default.xex";
  if (!fs::exists(xex)) {
    Log("  ! default.xex is missing from the package");
    return false;
  }
  uint64_t size = 0;
  uint64_t hash = HashFile(xex, &size);
  if (size != kExpectedXexSize || hash != kExpectedXexFnv1a) {
    Log("  ! default.xex differs from the build this project targets (size " + std::to_string(size) + ", hash " +
        Hex(hash, 16) + "). Codegen may need manifest entries and the hook addresses will not match.");
    SetStep(6, StepState::kRunning, "unknown default.xex build");
  } else {
    SetStep(6, StepState::kRunning, "default.xex v0.0.1.4 (matches)");
  }
  return true;
}

bool Pipeline::StepConfigure(bool clean, bool fallback) {
  std::error_code ec;
  if (clean) {
    Log("  removing " + paths_.project_build.string());
    fs::remove_all(paths_.project_build, ec);
    fs::remove_all(paths_.project_dir / "generated", ec);
  }
  return Exec(cmake_, {"--preset", paths_.preset, std::string("-DNPLUS_XENOS_FALLBACK=") + (fallback ? "ON" : "OFF")},
              paths_.project_dir) == 0;
}

bool Pipeline::StepShaders() {
  if (Exec(cmake_, {"--build", paths_.project_build.string(), "--config", "Release", "--target", "fxconv"},
           paths_.project_dir) != 0)
    return false;
  fs::path data0 = paths_.work / "data0";
  std::error_code ec;
  fs::remove_all(data0, ec);
  fs::path zip = paths_.assets / "Data0.zip";
  if (!fs::exists(zip)) {
    Log("  ! Data0.zip is missing from the game files");
    return false;
  }
  if (!Extract(zip, data0)) return false;
  fs::path shaders;
  for (auto& e : fs::directory_iterator(data0, ec))
    if (e.is_directory() && Lower(e.path().filename().string()) == "shaders") shaders = e.path();
  if (shaders.empty()) {
    Log("  ! no Shaders folder in Data0.zip");
    return false;
  }
  fs::remove_all(paths_.shaders_out, ec);
  int rc = Exec(paths_.fxconv_tool, {"--data", data0.string(), "--out", paths_.shaders_out.string(), "--dxc",
                                     paths_.dxc.string(), "--all", shaders.string()},
                paths_.project_dir);
  if (rc != 0) Log("  ! some effects failed to convert; the native renderer will skip them");
  return fs::exists(paths_.shaders_out / "index.json");
}

bool Pipeline::StepBuildGame() {
  Log("  The first build recompiles the whole game (about 200 generated C++ files).");
  return Exec(cmake_, {"--build", "--preset", paths_.preset + "-release"}, paths_.project_dir) == 0 &&
         fs::exists(paths_.game_exe);
}

bool Pipeline::StepWriteConfig(const Config& config) {
  fs::path cfg = paths_.game_exe.parent_path() / "nplus.toml";
  bool ok = config.WriteGameConfig(cfg, paths_.assets, paths_.user_root, 0, 0);
  Log(ok ? "  wrote " + cfg.string() : "  ! could not write " + cfg.string());
  return ok;
}

}  // namespace launcher
