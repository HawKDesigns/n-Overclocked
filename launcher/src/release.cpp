#include "release.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace launcher {

namespace fs = std::filesystem;

#ifndef NPLUS_VERSION
#define NPLUS_VERSION "dev"
#endif
#ifndef NPLUS_REPO
#define NPLUS_REPO "HawKDesigns/n-Overclocked"
#endif
#ifndef NPLUS_SOURCE_URL
#define NPLUS_SOURCE_URL ""
#endif
#ifndef NPLUS_SOURCE_SHA256
#define NPLUS_SOURCE_SHA256 ""
#endif

const ReleaseInfo& BuiltRelease() {
  static const ReleaseInfo info{NPLUS_VERSION, NPLUS_REPO, NPLUS_SOURCE_URL, NPLUS_SOURCE_SHA256};
  return info;
}

namespace {

constexpr const char* kStampFile = ".nplus_source";          // installed version
constexpr const char* kManifestFile = ".nplus_source_files";  // files it installed

fs::path DataHome() {
#if defined(_WIN32)
  if (const char* local = std::getenv("LOCALAPPDATA")) return fs::path(local);
  if (const char* profile = std::getenv("USERPROFILE")) return fs::path(profile) / "AppData" / "Local";
  return fs::current_path();
#else
  if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) return fs::path(xdg);
  if (const char* home = std::getenv("HOME")) return fs::path(home) / ".local" / "share";
  return fs::current_path();
#endif
}

fs::path LocationFile() { return DataHome() / "NPlusOverclocked" / "install_location.txt"; }

std::string ReadFirstLine(const fs::path& p) {
  std::ifstream f(p);
  std::string l;
  std::getline(f, l);
  while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
  return l;
}

bool SameContents(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  if (!fs::is_regular_file(b, ec)) return false;
  if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
  std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
  std::vector<char> ba(1 << 16), bb(1 << 16);
  while (fa && fb) {
    fa.read(ba.data(), std::streamsize(ba.size()));
    fb.read(bb.data(), std::streamsize(bb.size()));
    if (fa.gcount() != fb.gcount()) return false;
    if (!std::equal(ba.begin(), ba.begin() + fa.gcount(), bb.begin())) return false;
  }
  return true;
}

fs::path CurlPath() {
#if defined(_WIN32)
  const char* sysroot = std::getenv("SystemRoot");
  return fs::path(sysroot ? sysroot : "C:\\Windows") / "System32" / "curl.exe";
#else
  fs::path p = FindInPath("curl", CurrentEnvironment());
  return p.empty() ? fs::path("curl") : p;
#endif
}

std::vector<int> VersionParts(std::string v) {
  if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
  std::vector<int> out;
  std::stringstream ss(v);
  std::string part;
  while (std::getline(ss, part, '.')) out.push_back(std::atoi(part.c_str()));
  return out;
}

}  // namespace

fs::path DefaultInstallDir() { return DataHome() / "NPlusOverclocked"; }

fs::path SavedInstallDir() {
  std::string l = ReadFirstLine(LocationFile());
  return l.empty() ? fs::path() : Utf8Path(l);
}

void SaveInstallDir(const fs::path& dir) {
  std::error_code ec;
  fs::create_directories(LocationFile().parent_path(), ec);
  std::ofstream f(LocationFile());
  f << PathUtf8(dir) << "\n";
}

std::string InstalledSourceVersion(const fs::path& root) { return ReadFirstLine(root / kStampFile); }

bool ApplySourceTree(const fs::path& from, const fs::path& root, const std::string& version, const LineSink& log,
                     std::atomic<bool>* cancel) {
  std::error_code ec;
  std::vector<std::string> files;
  for (auto it = fs::recursive_directory_iterator(from, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_regular_file(ec)) files.push_back(GenericUtf8(fs::relative(it->path(), from, ec)));
  }
  if (ec || files.empty()) {
    log("  ! could not read the unpacked source (" + ec.message() + ")");
    return false;
  }
  std::sort(files.begin(), files.end());

  size_t changed = 0, done = 0;
  for (auto& rel : files) {
    if (cancel && *cancel) return false;
    const fs::path src = from / Utf8Path(rel), dst = root / Utf8Path(rel);
    if (!SameContents(src, dst)) {
      fs::create_directories(dst.parent_path(), ec);
      fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
      if (ec) {
        log("  ! could not write " + PathUtf8(dst) + ": " + ec.message());
        return false;
      }
      ++changed;
    }
    if (++done % 4000 == 0) log("  " + std::to_string(done) + " / " + std::to_string(files.size()) + " files");
  }

  // Remove what the previous version installed and this one dropped.
  const std::set<std::string> now(files.begin(), files.end());
  size_t removed = 0;
  std::ifstream old(root / kManifestFile);
  for (std::string rel; std::getline(old, rel);) {
    if (rel.empty() || now.count(rel)) continue;
    if (fs::remove(root / Utf8Path(rel), ec)) ++removed;
  }
  old.close();

  std::ofstream manifest(root / kManifestFile, std::ios::trunc);
  for (auto& rel : files) manifest << rel << "\n";
  manifest.close();
  std::ofstream(root / kStampFile, std::ios::trunc) << version << "\n";
  log("  " + std::to_string(files.size()) + " files: " + std::to_string(changed) + " new or changed, " +
      std::to_string(removed) + " removed");
  return true;
}

int Download(const std::string& url, const fs::path& file, const LineSink& log, std::atomic<bool>* cancel) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  fs::remove(file, ec);
  RunOptions o;
  o.cancel = cancel;
  log("  downloading " + url);
  int rc = Run(CurlPath(),
               {"-L", "--fail", "--silent", "--show-error", "--retry", "3", "--retry-delay", "2", "-o", file.string(), url},
               o, [&](const std::string& l) { log("  " + l); });
  if (rc != 0) log("  ! download failed (curl exit code " + std::to_string(rc) + ")");
  return rc;
}

#if defined(_WIN32)
namespace {

std::wstring Widen(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}

std::string Vswhere(const std::vector<std::string>& args) {
  const char* pf86 = std::getenv("ProgramFiles(x86)");
  fs::path vswhere = fs::path(pf86 ? pf86 : "C:\\Program Files (x86)") / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
  if (!fs::exists(vswhere)) return {};
  std::string first;
  RunOptions o;
  Run(vswhere, args, o, [&](const std::string& l) { if (first.empty() && !l.empty()) first = l; });
  return first;
}

}  // namespace

int InstallBuildTools(const fs::path& scratch, const LineSink& log, std::atomic<bool>* cancel) {
  const fs::path boot = scratch / "vs_buildtools.exe";
  if (Download("https://aka.ms/vs/18/stable/vs_buildtools.exe", boot, log, cancel) != 0) return -1;

  // Adding to an existing Visual Studio 2026 Build Tools install is a "modify";
  // anything else (nothing, Visual Studio 2022, a full IDE without Clang) gets a
  // Build Tools 2026 install beside it.
  const std::string existing = Vswhere({"-products", "Microsoft.VisualStudio.Product.BuildTools", "-version",
                                        "[18.0,19.0)", "-latest", "-property", "installationPath"});
  std::wstring params;
  if (!existing.empty()) {
    log("  adding the missing parts to " + existing);
    params = L"modify --installPath \"" + Widen(existing) + L"\" ";
  } else {
    log("  installing Visual Studio Build Tools 2026");
  }
  params += L"--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended "
            L"--add Microsoft.VisualStudio.Component.VC.Llvm.Clang "
            L"--passive --wait --norestart";
  log("  Windows will ask for permission, then the Visual Studio Installer shows its progress.");
  log("  This downloads a few GB and can take a while.");

  const std::wstring file = boot.wstring();
  SHELLEXECUTEINFOW sei{};
  sei.cbSize = sizeof(sei);
  sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
  sei.lpVerb = L"runas";
  sei.lpFile = file.c_str();
  sei.lpParameters = params.c_str();
  sei.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&sei) || !sei.hProcess) {
    DWORD err = GetLastError();
    log(err == ERROR_CANCELLED ? "  ! the admin prompt was declined"
                               : "  ! could not start the installer (error " + std::to_string(err) + ")");
    return -1;
  }
  while (WaitForSingleObject(sei.hProcess, 500) == WAIT_TIMEOUT) {
    if (cancel && *cancel) {
      log("  stopped waiting; the Visual Studio Installer keeps running on its own");
      CloseHandle(sei.hProcess);
      return -1;
    }
  }
  DWORD code = 1;
  GetExitCodeProcess(sei.hProcess, &code);
  CloseHandle(sei.hProcess);
  if (code == 0) log("  Build Tools installed");
  else if (code == 3010) log("  Build Tools installed; Windows wants a restart to finish (the build can carry on)");
  else log("  ! the Visual Studio Installer stopped with code " + std::to_string(code));
  return int(code);
}
#else
int InstallBuildTools(const fs::path&, const LineSink& log, std::atomic<bool>*) {
  log("  ! Visual Studio Build Tools are Windows only; install Clang 20+, CMake and Ninja with your package manager");
  return -1;
}
#endif

bool LatestRelease(const std::string& repo, std::string* tag, std::string* url) {
  std::string body;
  RunOptions o;
  int rc = Run(CurlPath(),
               {"-L", "--fail", "--silent", "--connect-timeout", "5", "--max-time", "10", "-H", "Accept: application/vnd.github+json",
                "https://api.github.com/repos/" + repo + "/releases/latest"},
               o, [&](const std::string& l) { body += l + "\n"; });
  if (rc != 0) return false;
  auto key = body.find("\"tag_name\"");
  if (key == std::string::npos) return false;
  auto q1 = body.find('"', body.find(':', key) + 1);
  auto q2 = q1 == std::string::npos ? q1 : body.find('"', q1 + 1);
  if (q2 == std::string::npos) return false;
  *tag = body.substr(q1 + 1, q2 - q1 - 1);
  *url = "https://github.com/" + repo + "/releases/tag/" + *tag;
  return !tag->empty();
}

bool IsNewer(const std::string& tag, const std::string& current) {
  auto a = VersionParts(tag), b = VersionParts(current);
  size_t n = std::max(a.size(), b.size());
  a.resize(n), b.resize(n);
  return a > b;
}

}  // namespace launcher
