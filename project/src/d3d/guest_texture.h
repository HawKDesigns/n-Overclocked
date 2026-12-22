// Reads a texture the game created in guest memory (Xenos tiled, big-endian)
// and produces linear, host-ordered texel data ready to upload.
#pragma once

#include <cstdint>
#include <vector>

#include "gfx/formats.h"

namespace nplus::d3d {

struct HostTextureData {
  uint32_t width = 0, height = 0;
  gfx::HostTextureFormat format;
  struct Level {
    std::vector<uint8_t> data;
    uint32_t row_pitch = 0;  // bytes
    uint32_t rows = 0;       // block rows
  };
  std::vector<Level> levels;
  bool ok = false;
};

// fetch: the six fetch-constant dwords in host byte order (the guest stores
// them big-endian inside the D3D texture header).
// guest_base: host pointer to guest physical address 0 (the physical membase).
HostTextureData ReadGuestTexture(const uint32_t fetch[6], const uint8_t* guest_base, uint32_t max_levels = 16);

}  // namespace nplus::d3d
