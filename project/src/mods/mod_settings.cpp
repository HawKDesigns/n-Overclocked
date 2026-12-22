#include "mods/mod_settings.h"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <utility>
#include <vector>

#include <rex/platform/file.h>

namespace nplus::mods {

namespace {

std::mutex g_mutex;

std::filesystem::path Path() { return rex::platform::GetExecutableFolder() / "nplus_mods.ini"; }

std::vector<std::pair<std::string, std::string>> Read() {
  std::vector<std::pair<std::string, std::string>> out;
  std::ifstream f(Path());
  std::string line;
  while (std::getline(f, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t eq = line.find('=');
    if (eq == std::string::npos || eq == 0) continue;
    out.emplace_back(line.substr(0, eq), line.substr(eq + 1));
  }
  return out;
}

}  // namespace

std::string ModSetting(const std::string& key, const std::string& fallback) {
  std::lock_guard lock(g_mutex);
  for (const auto& [k, v] : Read())
    if (k == key) return v;
  return fallback;
}

void SetModSetting(const std::string& key, const std::string& value) {
  std::lock_guard lock(g_mutex);
  auto entries = Read();
  bool found = false;
  for (auto& [k, v] : entries)
    if (k == key) v = value, found = true;
  if (!found) entries.emplace_back(key, value);
  std::ofstream f(Path(), std::ios::trunc);
  for (const auto& [k, v] : entries) f << k << '=' << v << '\n';
}

}  // namespace nplus::mods
