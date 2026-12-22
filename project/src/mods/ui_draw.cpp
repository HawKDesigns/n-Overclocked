#include "mods/ui_draw.h"

#include <utility>

#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"

#include <rex/logging/log_category.h>

#include "fx/effect_library.h"
#include "gfx/renderer.h"

namespace nplus::mods {

namespace {

constexpr float kWidth = 1280.0f, kHeight = 720.0f;

uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
float BeF(const uint8_t* p) {
  const uint32_t v = Be32(p);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

gfx::Texture* Upload(const uint8_t* rgba, uint32_t w, uint32_t h) {
  auto& r = gfx::Renderer::Get();
  gfx::Texture* t = r.CreateTexture(w, h, 1, plume::RenderFormat::R8G8B8A8_UNORM);
  r.UploadTexture(t, 0, rgba, w * 4, h);
  return t;
}

}  // namespace

bool Font::Parse(const std::vector<uint8_t>& d) {
  if (d.size() < 12) return false;
  size = float(Be32(&d[4]));
  const uint32_t count = Be32(&d[8]);
  constexpr size_t kRecord = 15 * 4;
  if (12 + size_t(count) * kRecord > d.size()) return false;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* r = &d[12 + i * kRecord];
    Glyph g;
    g.u0 = BeF(r + 8), g.v0 = BeF(r + 12);    // top-left corner
    g.u1 = BeF(r + 32), g.v1 = BeF(r + 36);   // bottom-right corner
    g.x_offset = BeF(r + 40), g.y_offset = BeF(r + 44);
    g.width = float(Be32(r + 48)), g.height = float(Be32(r + 52));
    g.advance = BeF(r + 56);
    glyphs[Be32(r)] = g;
  }
  return !glyphs.empty();
}

float Font::Measure(std::string_view text, float scale) const {
  float w = 0;
  for (unsigned char ch : text) {
    auto it = glyphs.find(ch);
    if (it != glyphs.end()) w += (it->second.advance + spacing) * scale;
  }
  return w;
}

bool DecodePng(const std::vector<uint8_t>& png, int channels, std::vector<uint8_t>& pixels, uint32_t& width,
               uint32_t& height) {
  int w = 0, h = 0, n = 0;
  stbi_uc* px = stbi_load_from_memory(png.data(), int(png.size()), &w, &h, &n, channels);
  if (!px) return false;
  pixels.assign(px, px + size_t(w) * size_t(h) * size_t(channels));
  width = uint32_t(w), height = uint32_t(h);
  stbi_image_free(px);
  return true;
}

std::vector<uint8_t> EncodePng(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height) {
  // RGBA8, stored (uncompressed) deflate blocks: simple and exact.
  static uint32_t crc_table[256];
  if (!crc_table[1])
    for (uint32_t n = 0; n < 256; ++n) {
      uint32_t c = n;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      crc_table[n] = c;
    }
  std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  auto put32 = [](std::vector<uint8_t>& v, uint32_t x) {
    v.insert(v.end(), {uint8_t(x >> 24), uint8_t(x >> 16), uint8_t(x >> 8), uint8_t(x)});
  };
  auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
    put32(out, uint32_t(data.size()));
    const size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = start; i < out.size(); ++i) c = crc_table[(c ^ out[i]) & 0xFF] ^ (c >> 8);
    put32(out, c ^ 0xFFFFFFFFu);
  };
  std::vector<uint8_t> ihdr;
  put32(ihdr, width), put32(ihdr, height);
  ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
  chunk("IHDR", ihdr);
  std::vector<uint8_t> raw;
  raw.reserve(size_t(height) * (size_t(width) * 4 + 1));
  for (uint32_t y = 0; y < height; ++y) {
    raw.push_back(0);
    raw.insert(raw.end(), rgba.begin() + ptrdiff_t(size_t(y) * width * 4), rgba.begin() + ptrdiff_t(size_t(y + 1) * width * 4));
  }
  std::vector<uint8_t> z = {0x78, 0x01};
  uint32_t a = 1, b = 0;
  for (uint8_t v : raw) a = (a + v) % 65521, b = (b + a) % 65521;
  for (size_t at = 0; at < raw.size() || at == 0;) {
    const size_t n = std::min<size_t>(65535, raw.size() - at);
    const bool last = at + n >= raw.size();
    z.push_back(last ? 1 : 0);
    z.insert(z.end(), {uint8_t(n), uint8_t(n >> 8), uint8_t(~n), uint8_t(~n >> 8)});
    z.insert(z.end(), raw.begin() + ptrdiff_t(at), raw.begin() + ptrdiff_t(at + n));
    at += n;
    if (last) break;
  }
  put32(z, b << 16 | a);
  chunk("IDAT", z);
  chunk("IEND", {});
  return out;
}

const Image* Ui::GetImage(const std::string& name) {
  if (auto it = images_.find(name); it != images_.end()) return it->second.texture ? &it->second : nullptr;
  Image& img = images_[name];
  auto f = files_.find(name);
  if (f == files_.end()) return nullptr;
  int w = 0, h = 0, n = 0;
  stbi_uc* px = stbi_load_from_memory(f->second.data(), int(f->second.size()), &w, &h, &n, 4);
  if (!px) {
    REXLOG_WARN("nplus mods: could not decode {}", name);
    return nullptr;
  }
  img.texture = Upload(px, uint32_t(w), uint32_t(h));
  img.width = uint32_t(w), img.height = uint32_t(h);
  stbi_image_free(px);
  return &img;
}

const Font* Ui::GetFont(const std::string& name, float spacing) {
  if (auto it = fonts_.find(name); it != fonts_.end()) return it->second.texture ? &it->second : nullptr;
  Font& font = fonts_[name];
  auto f = files_.find(name + ".font");
  const Image* page = GetImage(name + "_0.png");
  if (f == files_.end() || !page || !font.Parse(f->second)) {
    REXLOG_WARN("nplus mods: font {} is not available", name);
    return nullptr;
  }
  font.spacing = spacing;
  font.texture = page->texture;
  return &font;
}

gfx::Texture* Ui::White() {
  if (!white_) {
    const uint8_t px[4] = {255, 255, 255, 255};
    white_ = Upload(px, 1, 1);
  }
  return white_;
}

void Ui::Begin() {
  verts_.clear();
  batch_texture_ = nullptr;
}

void Ui::Quad(gfx::Texture* tex, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
              Colour c) {
  if (!tex) return;
  if (batch_texture_ && tex != batch_texture_) Flush();
  batch_texture_ = tex;
  auto v = [&](float x, float y, float u, float w) {
    verts_.insert(verts_.end(), {x, y, 0.0f, 1.0f, c.r, c.g, c.b, c.a, u, w, 0.0f, 0.0f});
  };
  v(x0, y0, u0, v0), v(x1, y0, u1, v0), v(x1, y1, u1, v1);
  v(x0, y0, u0, v0), v(x1, y1, u1, v1), v(x0, y1, u0, v1);
}

void Ui::Rect(float x, float y, float w, float h, Colour c) { Quad(White(), x, y, x + w, y + h, 0, 0, 1, 1, c); }

void Ui::Tri(float x0, float y0, float x1, float y1, float x2, float y2, Colour c) {
  gfx::Texture* tex = White();
  if (!tex) return;
  if (batch_texture_ && tex != batch_texture_) Flush();
  batch_texture_ = tex;
  for (auto [x, y] : {std::pair{x0, y0}, std::pair{x1, y1}, std::pair{x2, y2}})
    verts_.insert(verts_.end(), {x, y, 0.0f, 1.0f, c.r, c.g, c.b, c.a, 0.5f, 0.5f, 0.0f, 0.0f});
}

void Ui::Sprite(const Image* image, float x, float y, float w, float h, Colour tint, float u0, float v0, float u1,
                float v1) {
  if (image) Quad(image->texture, x, y, x + w, y + h, u0, v0, u1, v1, tint);
}

void Ui::Text(const Font* font, std::string_view text, float x, float y, Colour c, int align, float scale) {
  if (!font) return;
  if (align) x -= font->Measure(text, scale) * (align == 1 ? 0.5f : 1.0f);
  x = std::round(x);
  for (unsigned char ch : text) {
    auto it = font->glyphs.find(ch);
    if (it == font->glyphs.end()) continue;
    const Font::Glyph& g = it->second;
    const float gx = x + g.x_offset * scale, gy = std::round(y + g.y_offset * scale);
    Quad(font->texture, gx, gy, gx + g.width * scale, gy + g.height * scale, g.u0, g.v0, g.u1, g.v1, c);
    x += (g.advance + font->spacing) * scale;
  }
}

int Ui::TextWrapped(const Font* font, std::string_view text, float x, float y, float max_width, float line_height,
                    Colour c, int max_lines) {
  if (!font) return 0;
  int lines = 0;
  size_t start = 0;
  while (start < text.size() && lines < max_lines) {
    size_t end = start, last_break = std::string_view::npos;
    while (end < text.size() && font->Measure(text.substr(start, end - start + 1)) <= max_width) {
      if (text[end] == ' ') last_break = end;
      ++end;
    }
    if (end < text.size() && last_break != std::string_view::npos && last_break > start) end = last_break;
    std::string_view line = text.substr(start, end - start);
    if (lines == max_lines - 1 && end < text.size()) {
      std::string cut(line);
      while (!cut.empty() && font->Measure(cut + "...") > max_width) cut.pop_back();
      Text(font, cut + "...", x, y + lines * line_height, c);
    } else {
      Text(font, line, x, y + lines * line_height, c);
    }
    ++lines;
    start = end;
    while (start < text.size() && text[start] == ' ') ++start;
  }
  return lines;
}

void Ui::Flush() {
  if (verts_.empty() || !batch_texture_) return;
  static const fx::Effect* effect = gfx::Renderer::Get().Effects().FindByName("UI");
  const fx::Technique* tech = effect ? effect->FindTechnique("ONE") : nullptr;
  if (!tech || tech->passes.empty() || effect->cbuffer_size < 64) {
    verts_.clear();
    return;
  }
  // worldViewProj: game pixels to clip space (row vectors, as the effect's
  // shader multiplies them).
  const float m[16] = {2.0f / kWidth, 0, 0, 0,  0, -2.0f / kHeight, 0, 0,
                       0, 0, 1, 0,              -1, 1, 0, 1};
  gfx::DrawCall dc;
  dc.effect = effect;
  dc.pass = &tech->passes.front();
  dc.constants = reinterpret_cast<const uint8_t*>(m);
  dc.textures[0] = batch_texture_;
  dc.samplers[0].u = dc.samplers[0].v = plume::RenderTextureAddressMode::CLAMP;
  // The pixel font stays sharp with point sampling; pictures are filtered.
  bool font_page = false;
  for (const auto& [name, font] : fonts_) font_page |= font.texture == batch_texture_;
  dc.samplers[0].min = dc.samplers[0].mag = font_page ? plume::RenderFilter::NEAREST : plume::RenderFilter::LINEAR;
  dc.samplers[0].mip = plume::RenderMipmapMode::NEAREST;
  dc.samplers[0].anisotropic = false;
  dc.layout = {{"POSITION", 0, 0, 4}, {"COLOR", 0, 16, 4}, {"TEXCOORD", 0, 32, 4}};
  dc.vertices = verts_.data();
  dc.vertex_stride = 48;
  dc.vertex_count = uint32_t(verts_.size() / 12);
  dc.topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  gfx::Renderer::Get().Draw(dc);
  verts_.clear();
}

void DrawGamePanel(Ui& ui, const Image* top, const Font* font, float x, float y, float w, float h,
                   std::string_view title) {
  constexpr float kHeader = 36, kBorder = 4;
  if (top && top->width == 256) {
    // PanelTop.png, 256 x 32: x 0-32 holds the +, 32-256 the lines and the cut
    // corner; x 2-12 is plain and is stretched between them.
    const float tw = float(top->width);
    ui.Sprite(top, x, y, 32, kHeader, {1, 1, 1, 1}, 0, 0, 32 / tw, 1);
    ui.Sprite(top, x + 32, y, std::max(0.0f, w - 32 - 224), kHeader, {1, 1, 1, 1}, 2 / tw, 0, 12 / tw, 1);
    ui.Sprite(top, x + w - 224, y, 224, kHeader, {1, 1, 1, 1}, 32 / tw, 0, 1, 1);
  } else {
    ui.Rect(x, y, w, kHeader, palette::kDark);
    ui.Text(font, "+", x + 16, y + 29, palette::kYellow);
  }
  ui.Rect(x, y + kHeader, w, h - kHeader, palette::kDark);
  ui.Rect(x + kBorder, y + kHeader, w - 2 * kBorder, h - kHeader - kBorder, palette::kBody);
  ui.Text(font, title, x + 40, y + 29, palette::kBright);
}

}  // namespace nplus::mods
