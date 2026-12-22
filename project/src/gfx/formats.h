// Format helpers: Xenos texture formats and D3D9 vertex declaration types
// mapped to host formats.
#pragma once

#include <cstddef>
#include <cstdint>

#include "plume_render_interface.h"

namespace nplus::gfx {

struct HostTextureFormat {
  plume::RenderFormat format = plume::RenderFormat::UNKNOWN;
  uint32_t block_width = 1;   // texels per block (4 for BC formats)
  uint32_t bytes_per_block = 0;
  bool swizzle_argb_to_rgba = false;  // guest 8888 is stored ARGB in big-endian dwords
  bool expand_565 = false;            // converted to RGBA8 when the host lacks B5G6R5
};

// Maps a rex::xenos::TextureFormat value. Unsupported formats return UNKNOWN.
HostTextureFormat MapTextureFormat(uint32_t xenos_format);

// D3DDECLTYPE values of the Xbox 360 vertex declaration (the low byte of the
// packed declaration type, see D3DDECLTYPE in the XDK headers).
enum class DeclType : uint32_t {
  kFloat1,
  kFloat2,
  kFloat3,
  kFloat4,
  kD3DColor,
  kUByte4,
  kShort2,
  kShort4,
  kUByte4N,
  kShort2N,
  kShort4N,
  kUShort2N,
  kUShort4N,
  kFloat16x2,
  kFloat16x4,
  kUnknown,
};

uint32_t DeclTypeSize(DeclType type);
uint32_t DeclTypeComponents(DeclType type);

// Converts one big-endian guest vertex attribute into host floats (always 4
// components, missing ones filled with 0,0,0,1).
void ConvertAttribute(DeclType type, const uint8_t* src_be, float out[4]);

}  // namespace nplus::gfx
