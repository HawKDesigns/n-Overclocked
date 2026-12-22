#include "stfs_package.h"

#include <fstream>
#include <vector>

namespace launcher {

namespace fs = std::filesystem;

namespace {

uint32_t Be32(const unsigned char* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

}  // namespace

PackageInfo ReadPackageInfo(const fs::path& file) {
  PackageInfo info;
  std::ifstream f(file, std::ios::binary);
  if (!f) return info;
  std::vector<unsigned char> h(0x1000);
  f.read(reinterpret_cast<char*>(h.data()), std::streamsize(h.size()));
  if (f.gcount() < 0x500) return info;
  std::string magic(reinterpret_cast<char*>(h.data()), 4);
  if (magic != "LIVE" && magic != "PIRS" && magic != "CON ") return info;
  info.magic = magic == "CON " ? "CON" : magic;
  info.content_type = Be32(&h[0x344]);
  info.title_id = Be32(&h[0x360]);
  // Display name: UTF-16BE at 0x411.
  for (size_t i = 0x411; i + 1 < 0x411 + 0x80; i += 2) {
    char16_t c = char16_t((h[i] << 8) | h[i + 1]);
    if (!c) break;
    info.display_name += c < 0x80 ? char(c) : '?';
  }
  info.valid = true;
  return info;
}

fs::path FindPackage(const fs::path& dir, uint32_t content_type) {
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file()) continue;
    PackageInfo p = ReadPackageInfo(it->path());
    if (p.valid && p.content_type == content_type) return it->path();
  }
  return {};
}

uint64_t HashFile(const fs::path& file, uint64_t* size_out) {
  std::ifstream f(file, std::ios::binary);
  uint64_t h = 0xcbf29ce484222325ull, n = 0;
  char buf[1 << 16];
  while (f) {
    f.read(buf, sizeof(buf));
    std::streamsize got = f.gcount();
    for (std::streamsize i = 0; i < got; ++i) {
      h ^= static_cast<unsigned char>(buf[i]);
      h *= 0x100000001b3ull;
    }
    n += uint64_t(got);
  }
  if (size_out) *size_out = n;
  return h;
}

}  // namespace launcher
