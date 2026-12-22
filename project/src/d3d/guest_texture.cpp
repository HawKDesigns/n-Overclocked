#include "d3d/guest_texture.h"

#include <algorithm>
#include <cstring>

#include <rex/xenos/fetch.h>
#include <rex/xenos/texture.h>

namespace nplus::d3d {

namespace xenos = rex::xenos;

namespace {

uint32_t Log2Floor(uint32_t v) {
  uint32_t r = 0;
  while (v > 1) v >>= 1, ++r;
  return r;
}

// Expands B5G6R5 texels to RGBA8.
void Expand565(std::vector<uint8_t>& level, uint32_t texels_per_row, uint32_t rows) {
  std::vector<uint8_t> out(size_t(texels_per_row) * rows * 4);
  for (size_t i = 0; i < size_t(texels_per_row) * rows; ++i) {
    uint16_t v = uint16_t(level[i * 2] | (level[i * 2 + 1] << 8));
    out[i * 4 + 0] = uint8_t(((v >> 11) & 0x1F) * 255 / 31);
    out[i * 4 + 1] = uint8_t(((v >> 5) & 0x3F) * 255 / 63);
    out[i * 4 + 2] = uint8_t((v & 0x1F) * 255 / 31);
    out[i * 4 + 3] = 255;
  }
  level.swap(out);
}

}  // namespace

HostTextureData ReadGuestTexture(const uint32_t fetch_dwords[6], const uint8_t* guest_base, uint32_t max_levels) {
  HostTextureData out;
  xenos::TextureFetch fetch;
  std::memcpy(&fetch, fetch_dwords, sizeof(fetch));
  if (fetch.dimension != xenos::DataDimension::k2DOrStacked) return out;

  const auto* info = xenos::FormatInfo::Get(fetch.format);
  out.format = gfx::MapTextureFormat(static_cast<uint32_t>(fetch.format));
  if (!info || out.format.format == plume::RenderFormat::UNKNOWN) return out;

  out.width = fetch.size_2d.width + 1;
  out.height = fetch.size_2d.height + 1;
  const uint32_t bw = info->block_width, bh = info->block_height;
  const uint32_t bpb = info->GetBytesPerBlock();
  const uint32_t bpb_log2 = Log2Floor(bpb);
  const uint32_t max_level = std::min<uint32_t>(fetch.mip_max_level, max_levels - 1);

  auto layout = xenos::GetGuestTextureLayout(xenos::DataDimension::k2DOrStacked, fetch.pitch, out.width,
                                             out.height, 1, fetch.tiled, fetch.format, fetch.packed_mips,
                                             true, max_level);

  for (uint32_t level = 0; level <= layout.max_level; ++level) {
    const uint32_t lw = std::max(1u, out.width >> level), lh = std::max(1u, out.height >> level);
    const uint32_t bx = (lw + bw - 1) / bw, by = (lh + bh - 1) / bh;
    const uint32_t base_addr = level == 0 ? (fetch.base_address << 12) : (fetch.mip_address << 12);
    const uint32_t level_offset = level == 0 ? 0 : layout.mip_offsets_bytes[level];
    const auto& lv = level == 0 ? layout.base : layout.mips[level];
    // Packed mip tails sit at a block offset inside the tail.
    uint32_t ox = 0, oy = 0, oz = 0;
    if (level >= layout.packed_level)
      xenos::GetPackedMipOffset(out.width, out.height, 1, fetch.format, level, ox, oy, oz);
    const uint32_t pitch_blocks = lv.row_pitch_bytes / std::max(1u, bpb);

    HostTextureData::Level dst;
    dst.row_pitch = bx * bpb;
    dst.rows = by;
    dst.data.resize(size_t(dst.row_pitch) * by);
    // Fetch constants keep the full 32-bit address; guest_base is the physical
    // membase. Allocations in the 0xE0000000 range (4 KB pages) sit 4 KB
    // further along in physical memory (MmGetPhysicalAddress adds 0x1000).
    const uint32_t e_range = base_addr >= 0xE0000000u ? 0x1000u : 0u;
    const uint8_t* src = guest_base + ((base_addr + level_offset + e_range) & 0x1FFFFFFFu);
    for (uint32_t y = 0; y < by; ++y) {
      for (uint32_t x = 0; x < bx; ++x) {
        size_t s_off;
        if (fetch.tiled)
          s_off = size_t(xenos::GetTiledOffset2D(int32_t(x + ox), int32_t(y + oy), pitch_blocks, bpb_log2));
        else
          s_off = size_t(y + oy) * lv.row_pitch_bytes + size_t(x + ox) * bpb;
        xenos::CopySwapBlock(fetch.endianness, &dst.data[size_t(y) * dst.row_pitch + size_t(x) * bpb], src + s_off, bpb);
      }
    }
    if (out.format.swizzle_argb_to_rgba) {
      // Guest k_8_8_8_8 bytes after the endian swap are B,G,R,A in memory order
      // for D3DFMT_A8R8G8B8; reorder to R,G,B,A.
      for (size_t i = 0; i + 3 < dst.data.size(); i += 4) std::swap(dst.data[i], dst.data[i + 2]);
    }
    if (out.format.expand_565) {
      Expand565(dst.data, bx, by);
      dst.row_pitch = bx * 4;
    }
    out.levels.push_back(std::move(dst));
  }
  out.ok = !out.levels.empty();
  return out;
}

}  // namespace nplus::d3d
