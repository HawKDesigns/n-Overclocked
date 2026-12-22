// The project's own options (trail, level colours), kept in nplus_mods.ini
// next to the executable as key=value lines.
#pragma once

#include <string>

namespace nplus::mods {

// Reads a saved value; `fallback` when the key is missing.
std::string ModSetting(const std::string& key, const std::string& fallback = {});
// Saves a value, keeping the file's other keys.
void SetModSetting(const std::string& key, const std::string& value);

}  // namespace nplus::mods
