#include "mods/setting_overrides.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>

namespace nplus::mods {

namespace {

std::mutex g_mutex;
std::map<std::string, std::string> g_saved;  // full name -> value as TOML text
bool g_loaded = false;

std::filesystem::path FilePath() { return rex::platform::GetExecutableFolder() / "nplus_overrides.toml"; }

// The file is written here, so it is read back with the same simple rules:
// [scope] headers and `name = value` lines.
void ReadFile() {
  g_saved.clear();
  std::ifstream f(FilePath());
  std::string line, scope;
  while (std::getline(f, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    if (line.front() == '[' && line.back() == ']') {
      scope = line.substr(1, line.size() - 2);
      continue;
    }
    const size_t eq = line.find(" = ");
    if (eq == std::string::npos || scope.empty()) continue;
    g_saved[scope + "." + line.substr(0, eq)] = line.substr(eq + 3);
  }
}

void WriteFile() {
  std::map<std::string, std::map<std::string, std::string>> scopes;
  for (const auto& [name, value] : g_saved) {
    const size_t dot = name.find('.');
    if (dot == std::string::npos) continue;
    scopes[name.substr(0, dot)][name.substr(dot + 1)] = value;
  }
  std::ostringstream out;
  out << "# Settings changed inside N+ (Help & Options). The launcher takes over the ones it has\n"
         "# options for; the rest (key bindings, controller layout) stay here.\n";
  for (const auto& [scope, values] : scopes) {
    out << "\n[" << scope << "]\n";
    for (const auto& [key, value] : values) out << key << " = " << value << "\n";
  }
  std::error_code ec;
  const auto tmp = FilePath().string() + ".tmp";
  {
    std::ofstream f(tmp, std::ios::trunc);
    f << out.str();
    if (!f) {
      REXLOG_WARN("nplus mods: could not write {}", tmp);
      return;
    }
  }
  std::filesystem::rename(tmp, FilePath(), ec);
  if (ec) REXLOG_WARN("nplus mods: could not save the settings, {}", ec.message());
}

std::string TomlValue(const rex::SettingBase& s) {
  const std::string text = s.GetText();
  switch (s.GetType()) {
    case rex::SettingType::kString:
    case rex::SettingType::kPath: {
      std::string q = "\"";
      for (char c : text) {
        if (c == '"' || c == '\\') q += '\\';
        q += c;
      }
      return q + "\"";
    }
    default:
      return text;
  }
}

}  // namespace

void LoadSettingOverrides(rex::ISettingsRegistry& registry) {
  std::lock_guard lock(g_mutex);
  g_loaded = true;
  std::error_code ec;
  if (!std::filesystem::exists(FilePath(), ec)) return;
  ReadFile();
  if (auto loaded = registry.Load(FilePath(), rex::SettingLayer::kCommandLine); !loaded)
    REXLOG_WARN("nplus mods: {} was not applied, {}", FilePath().string(), loaded.error().GetDescription());
  else
    REXLOG_INFO("nplus mods: {} settings from {}", g_saved.size(), FilePath().filename().string());
}

std::string GetSettingText(std::string_view name) {
  auto found = rex::GetSettingsRegistry().Find(name);
  return found && *found ? (*found)->GetText() : std::string();
}

bool SetSettingText(std::string_view name, std::string_view text) {
  auto found = rex::GetSettingsRegistry().Find(name);
  if (!found || !*found) {
    REXLOG_WARN("nplus mods: no setting {}", name);
    return false;
  }
  if ((*found)->GetText() == text) return true;
  if (auto set = (*found)->SetText(rex::SettingLayer::kRuntime, text); !set) {
    REXLOG_WARN("nplus mods: {} = {} refused, {}", name, text, set.error().GetDescription());
    return false;
  }
  return true;
}

void SaveSettingOverrides(std::initializer_list<std::string_view> names) {
  std::lock_guard lock(g_mutex);
  if (!g_loaded) ReadFile(), g_loaded = true;
  for (std::string_view name : names) {
    auto found = rex::GetSettingsRegistry().Find(name);
    if (found && *found) g_saved[std::string(name)] = TomlValue(**found);
  }
  WriteFile();
}

void RemoveSettingOverrides(std::initializer_list<std::string_view> names) {
  std::lock_guard lock(g_mutex);
  if (!g_loaded) ReadFile(), g_loaded = true;
  bool changed = false;
  for (std::string_view name : names) changed |= g_saved.erase(std::string(name)) != 0;
  if (changed) WriteFile();
}

}  // namespace nplus::mods
