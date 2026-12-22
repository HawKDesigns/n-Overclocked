// Settings changed from inside the game (the GRAPHICS, DISPLAY and CONTROL
// SETTINGS pages): applied at once, and kept in nplus_overrides.toml next to
// the executable.
//
// nplus.toml is rewritten by the launcher on every launch, so in-game changes
// live in their own file. It is read at start-up at the command-line layer,
// above nplus.toml; the launcher reads it too, takes over the values it has
// options for (and deletes them from the file), and leaves the rest, such as
// key bindings, for the game.
#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

namespace rex { class ISettingsRegistry; }

namespace nplus::mods {

// Start-up (OnConfigure): applies the saved values. Settings registered later
// (the UI's and input's) pick their values up when they register.
void LoadSettingOverrides(rex::ISettingsRegistry& registry);

// A setting's current value as text, empty when there is no such setting.
std::string GetSettingText(std::string_view name);
// Sets a setting for this session (the runtime layer). Returns false when
// the setting refuses the value.
bool SetSettingText(std::string_view name, std::string_view text);
// Writes the current values of the given settings to the overrides file.
void SaveSettingOverrides(std::initializer_list<std::string_view> names);
// Takes settings out of the overrides file (they are at their defaults).
void RemoveSettingOverrides(std::initializer_list<std::string_view> names);
}  // namespace nplus::mods
