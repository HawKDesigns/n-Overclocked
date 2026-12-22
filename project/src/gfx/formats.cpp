#include "gfx/formats.h"

#include <cstring>

namespace nplus::gfx {

using plume::RenderFormat;

HostTextureFormat MapTextureFormat(uint32_t f) {
  // Values follow rex::xenos::TextureFormat.
  switch (f) {
    case 2:  // k_8
      return {RenderFormat::R8_UNORM, 1, 1};
    case 4:  // k_5_6_5
      return {RenderFormat::R8G8B8A8_UNORM, 1, 2, false, true};
    case 6:  // k_8_8_8_8
      return {RenderFormat::R8G8B8A8_UNORM, 1, 4, true};
    case 10:  // k_8_8
      return {RenderFormat::R8G8_UNORM, 1, 2};
    case 18:  // k_DXT1
      return {RenderFormat::BC1_UNORM, 4, 8};
    case 19:  // k_DXT2_3
      return {RenderFormat::BC2_UNORM, 4, 16};
    case 20:  // k_DXT4_5
      return {RenderFormat::BC3_UNORM, 4, 16};
    case 24:  // k_16_16
      return {RenderFormat::R16G16_UNORM, 1, 4};
    case 26:  // k_16_16_16_16
      return {RenderFormat::R16G16B16A16_UNORM, 1, 8};
    case 31:  // k_16_16_FLOAT
      return {RenderFormat::R16G16_FLOAT, 1, 4};
    case 32:  // k_16_16_16_16_FLOAT
      return {RenderFormat::R16G16B16A16_FLOAT, 1, 8};
    case 36:  // k_32_FLOAT
      return {RenderFormat::R32_FLOAT, 1, 4};
    case 37:  // k_32_32_FLOAT
      return {RenderFormat::R32G32_FLOAT, 1, 8};
    case 38:  // k_32_32_32_32_FLOAT
      return {RenderFormat::R32G32B32A32_FLOAT, 1, 16};
    default:
      return {};
  }
}

uint32_t DeclTypeSize(DeclType t) {
  switch (t) {
    case DeclType::kFloat1: return 4;
    case DeclType::kFloat2: return 8;
    case DeclType::kFloat3: return 12;
    case DeclType::kFloat4: return 16;
    case DeclType::kD3DColor:
    case DeclType::kUByte4:
    case DeclType::kUByte4N:
    case DeclType::kShort2:
    case DeclType::kShort2N:
    case DeclType::kUShort2N:
    case DeclType::kFloat16x2: return 4;
    case DeclType::kShort4:
    case DeclType::kShort4N:
    case DeclType::kUShort4N:
    case DeclType::kFloat16x4: return 8;
    default: return 0;
  }
}

uint32_t DeclTypeComponents(DeclType t) {
  switch (t) {
    case DeclType::kFloat1: return 1;
    case DeclType::kFloat2:
    case DeclType::kShort2:
    case DeclType::kShort2N:
    case DeclType::kUShort2N:
    case DeclType::kFloat16x2: return 2;
    case DeclType::kFloat3: return 3;
    default: return 4;
  }
}

namespace {

inline uint32_t Be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
inline uint16_t Be16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
inline float BeF32(const uint8_t* p) {
  uint32_t v = Be32(p);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
float Half(uint16_t h) {
  uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 0x1F, man = h & 0x3FF;
  uint32_t bits;
  if (exp == 0) {
    if (man == 0) {
      bits = sign << 31;
    } else {
      exp = 127 - 15 + 1;
      while (!(man & 0x400)) man <<= 1, --exp;
      man &= 0x3FF;
      bits = (sign << 31) | (exp << 23) | (man << 13);
    }
  } else if (exp == 31) {
    bits = (sign << 31) | 0x7F800000 | (man << 13);
  } else {
    bits = (sign << 31) | ((exp - 15 + 127) << 23) | (man << 13);
  }
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

}  // namespace

void ConvertAttribute(DeclType t, const uint8_t* s, float o[4]) {
  o[0] = o[1] = o[2] = 0.0f;
  o[3] = 1.0f;
  switch (t) {
    case DeclType::kFloat4: o[3] = BeF32(s + 12); [[fallthrough]];
    case DeclType::kFloat3: o[2] = BeF32(s + 8); [[fallthrough]];
    case DeclType::kFloat2: o[1] = BeF32(s + 4); [[fallthrough]];
    case DeclType::kFloat1: o[0] = BeF32(s); break;
    case DeclType::kD3DColor: {
      // ARGB in a big-endian dword -> RGBA floats.
      uint32_t v = Be32(s);
      o[0] = ((v >> 16) & 0xFF) / 255.0f;
      o[1] = ((v >> 8) & 0xFF) / 255.0f;
      o[2] = (v & 0xFF) / 255.0f;
      o[3] = ((v >> 24) & 0xFF) / 255.0f;
      break;
    }
    case DeclType::kUByte4:
      for (int i = 0; i < 4; ++i) o[i] = float(s[i]);
      break;
    case DeclType::kUByte4N:
      for (int i = 0; i < 4; ++i) o[i] = s[i] / 255.0f;
      break;
    case DeclType::kShort2:
      o[0] = float(int16_t(Be16(s)));
      o[1] = float(int16_t(Be16(s + 2)));
      break;
    case DeclType::kShort4:
      for (int i = 0; i < 4; ++i) o[i] = float(int16_t(Be16(s + i * 2)));
      break;
    case DeclType::kShort2N:
      for (int i = 0; i < 2; ++i) o[i] = float(int16_t(Be16(s + i * 2))) / 32767.0f;
      break;
    case DeclType::kShort4N:
      for (int i = 0; i < 4; ++i) o[i] = float(int16_t(Be16(s + i * 2))) / 32767.0f;
      break;
    case DeclType::kUShort2N:
      for (int i = 0; i < 2; ++i) o[i] = Be16(s + i * 2) / 65535.0f;
      break;
    case DeclType::kUShort4N:
      for (int i = 0; i < 4; ++i) o[i] = Be16(s + i * 2) / 65535.0f;
      break;
    case DeclType::kFloat16x2:
      o[0] = Half(Be16(s));
      o[1] = Half(Be16(s + 2));
      break;
    case DeclType::kFloat16x4:
      for (int i = 0; i < 4; ++i) o[i] = Half(Be16(s + i * 2));
      break;
    default:
      break;
  }
}

}  // namespace nplus::gfx
