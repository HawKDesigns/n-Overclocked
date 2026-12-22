// Edits the game's own data files as they are read out of Data0/Data1.zip,
// so new menu rows and strings appear without changing the files on disk.
//
// Every loader asks FSManager (0x822A1C40) for a zip entry and copies the
// bytes it gets back. The hook hands out an edited copy for the entries
// below; everything else passes through untouched.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nplus::mods {

// String IDs this project adds to localize.dat (unused by the game).
inline constexpr uint32_t kStrTrail = 3950;           // "TRAIL"
inline constexpr uint32_t kStrTrailFirstOption = 3951;  // one per TrailStyle (3951-3993)
inline constexpr uint32_t kStrTrailHelp = 10390;      // help bar text
inline constexpr uint32_t kStrAchievementsHelp = 10391;
inline constexpr uint32_t kStrLevelColours = 4050;             // "LEVEL COLORS"
inline constexpr uint32_t kStrLevelColoursFirstOption = 4051;  // one per scheme (4051-4081)
inline constexpr uint32_t kStrLevelColoursHelp = 10392;
inline constexpr uint32_t kStrAchievementUnlocked = 10393;
inline constexpr uint32_t kStrDeath = 4100;             // "DEATH"
inline constexpr uint32_t kStrDeathFirstOption = 4101;  // one per DeathStyle (4101-4122)
inline constexpr uint32_t kStrDeathHelp = 10397;
// Help & Options: the pages this project adds, and their help-bar text.
inline constexpr uint32_t kStrGraphicsSettings = 4085, kStrDisplaySettings = 4086, kStrControlSettings = 4087;
inline constexpr uint32_t kStrGraphicsHelp = 10394, kStrDisplayHelp = 10395, kStrControlSettingsHelp = 10396;
// Menu icons painted into ButtonIcons.png (cells of 47 x 32, ten to a row).
inline constexpr uint32_t kIconGraphics = 26, kIconDisplay = 27, kIconControlSettings = 28;

// Pure transforms (also used by the unit check in tools/): return false to
// leave the file as it is.
bool PatchSettingsScreen(std::vector<uint8_t>& data);
bool PatchLocalization(std::vector<uint8_t>& data);
bool PatchHelpInfo(std::vector<uint8_t>& data);
bool PatchCostumes(std::vector<uint8_t>& data);
bool PatchHelpAndOptionsScreen(std::vector<uint8_t>& data);
bool PatchButtonIcons(std::vector<uint8_t>& data);

// Picks the transform for a DATA: path (case-insensitive).
bool PatchDataFile(const std::string& path, std::vector<uint8_t>& data);

}  // namespace nplus::mods
