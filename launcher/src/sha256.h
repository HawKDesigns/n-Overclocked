// SHA-256, for checking downloaded release files against the hash built into the launcher.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace launcher {

class Sha256 {
 public:
  Sha256();
  void Update(const void* data, size_t size);
  std::string HexDigest();  // lowercase, 64 characters; ends the hash

 private:
  void Block(const uint8_t* p);
  uint32_t h_[8];
  uint8_t buf_[64];
  size_t used_ = 0;
  uint64_t total_ = 0;
};

// Empty if the file cannot be read.
std::string Sha256File(const std::filesystem::path& file);

}  // namespace launcher
