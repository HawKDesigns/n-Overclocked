// Identifies Xbox 360 content packages (STFS: LIVE / PIRS / CON).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace launcher {

constexpr uint32_t kNPlusTitleId = 0x5841085C;
constexpr uint32_t kContentArcadeTitle = 0x000D0000;
constexpr uint32_t kContentMarketplace = 0x00000002;

// The default.xex this project was analysed against (N+ XBLA v0.0.1.4).
constexpr uint64_t kExpectedXexSize = 2891776;
constexpr uint64_t kExpectedXexFnv1a = 0x370fe2d25b177331ull;

struct PackageInfo {
  bool valid = false;
  std::string magic;  // LIVE, PIRS, CON
  uint32_t title_id = 0;
  uint32_t content_type = 0;
  std::string display_name;
};

PackageInfo ReadPackageInfo(const std::filesystem::path& file);

// Finds the first STFS package below dir (the zips hold <title>/<type>/<hash>).
std::filesystem::path FindPackage(const std::filesystem::path& dir, uint32_t content_type);

uint64_t HashFile(const std::filesystem::path& file, uint64_t* size_out);

}  // namespace launcher
