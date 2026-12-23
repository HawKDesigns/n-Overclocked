// Release builds of the launcher: the version they were built for, installing and
// updating the source tree they build from, Visual Studio Build Tools, and the
// check for a newer release.
#pragma once

#include <atomic>
#include <filesystem>
#include <string>

#include "proc_runner.h"

namespace launcher {

// UTF-8 text <-> paths (C++20 gives u8string its own char8_t type).
inline std::string PathUtf8(const std::filesystem::path& p) {
  auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
inline std::string GenericUtf8(const std::filesystem::path& p) {  // forward slashes
  auto s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}
inline std::filesystem::path Utf8Path(const std::string& s) {
  return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

// Values the release workflow builds in. A local build has version "dev" and
// no source URL, and builds the source tree it sits in.
struct ReleaseInfo {
  std::string version;        // "1.0" (no leading v), or "dev"
  std::string repo;           // "owner/name"
  std::string source_url;     // the release's source zip
  std::string source_sha256;  // its SHA-256, lowercase hex
  bool IsRelease() const { return !source_url.empty(); }
};
const ReleaseInfo& BuiltRelease();

// Where a release launcher keeps everything: the folder it was pointed at last,
// or %LOCALAPPDATA%\NPlusOverclocked (~/.local/share/NPlusOverclocked elsewhere).
std::filesystem::path DefaultInstallDir();
std::filesystem::path SavedInstallDir();  // empty if none was chosen
void SaveInstallDir(const std::filesystem::path& dir);

// The source version installed in root ("" if none).
std::string InstalledSourceVersion(const std::filesystem::path& root);

// Copies the source tree in `from` over `root`. Files whose contents are unchanged
// are left alone so their timestamps, and with them incremental builds, survive.
// Files the previous version installed and this one no longer has are removed.
// Build output, game files and saves are never touched: they are not in the list.
bool ApplySourceTree(const std::filesystem::path& from, const std::filesystem::path& root, const std::string& version,
                     const LineSink& log, std::atomic<bool>* cancel);

// Downloads url to file with curl (built into Windows 10 1803+). Returns curl's exit code.
int Download(const std::string& url, const std::filesystem::path& file, const LineSink& log, std::atomic<bool>* cancel);

// Installs, or adds the missing parts to, Visual Studio 2026 Build Tools with the C++
// workload and Clang. Shows Windows' admin prompt and the installer's own progress window.
// Returns 0 when done, 3010 when done but Windows wants a restart, anything else on failure.
int InstallBuildTools(const std::filesystem::path& scratch, const LineSink& log, std::atomic<bool>* cancel);

// Asks GitHub for the latest release. Fills tag ("v1.1") and page URL; false if offline.
bool LatestRelease(const std::string& repo, std::string* tag, std::string* url);

// True if tag ("v1.2") names a newer version than current ("1.1").
bool IsNewer(const std::string& tag, const std::string& current);

}  // namespace launcher
