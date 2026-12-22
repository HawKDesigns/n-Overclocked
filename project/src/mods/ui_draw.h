// A small 2D drawer for pages this project adds to the game (the achievements
// page). It draws in the game's 1280x720 UI space with the game's own UI.fx
// effect, its font and its UI textures, loaded from the player's game data at
// run time, so the page matches the game's menus.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nplus::gfx { struct Texture; }

namespace nplus::mods {

struct Colour {
  float r, g, b, a;
  static constexpr Colour Rgb(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) {
    return {r / 255.0f, g / 255.0f, b / 255.0f, a};
  }
};

// The palette of the game's menus (sampled from its Settings screen).
namespace palette {
inline constexpr Colour kDark = Colour::Rgb(56, 51, 48);
inline constexpr Colour kBody = Colour::Rgb(102, 93, 88);
inline constexpr Colour kText = Colour::Rgb(160, 151, 144);
inline constexpr Colour kBright = Colour::Rgb(214, 207, 200);
inline constexpr Colour kYellow = Colour::Rgb(255, 208, 0);
}  // namespace palette

// One page of the game's bitmap font (Loc\<language>\*.font + its _0.png).
// Records are big-endian: u32 version, u32 size, u32 count, then per glyph
// u32 code, u32 pad, 4 x (u, v) corners, f32 x offset, f32 y offset,
// u32 width, u32 height, f32 advance.
struct Font {
  struct Glyph {
    float u0, v0, u1, v1;
    float x_offset, y_offset, width, height, advance;
  };
  std::unordered_map<uint32_t, Glyph> glyphs;
  float size = 0;
  float spacing = 0;  // added to every advance (the game uses -1 / -2)
  gfx::Texture* texture = nullptr;

  bool Parse(const std::vector<uint8_t>& data);
  float Measure(std::string_view text, float scale = 1.0f) const;
};

// Decodes a PNG to 8-bit pixels with `channels` per pixel (1 grey ... 4 RGBA).
bool DecodePng(const std::vector<uint8_t>& png, int channels, std::vector<uint8_t>& pixels, uint32_t& width,
               uint32_t& height);

// Encodes RGBA8 pixels as a PNG (uncompressed).
std::vector<uint8_t> EncodePng(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height);

struct Image {
  gfx::Texture* texture = nullptr;
  uint32_t width = 0, height = 0;
};

class Ui {
 public:
  // Host copies of game files; decoded and uploaded on first use (render thread).
  void AddFile(const std::string& name, std::vector<uint8_t> data) { files_[name] = std::move(data); }
  bool HasFile(const std::string& name) const { return files_.count(name) != 0; }

  const Image* GetImage(const std::string& name);  // a PNG added with AddFile
  const Font* GetFont(const std::string& name, float spacing);  // name of the .font; the page is name_0.png
  gfx::Texture* White();

  // Drawing, in 1280x720 game pixels. Flush() submits the batch.
  void Begin();
  void Rect(float x, float y, float w, float h, Colour c);
  void Tri(float x0, float y0, float x1, float y1, float x2, float y2, Colour c);
  void Sprite(const Image* image, float x, float y, float w, float h, Colour tint = {1, 1, 1, 1},
              float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1);
  // Text with its baseline at y. align: 0 left, 1 centre, 2 right of x.
  void Text(const Font* font, std::string_view text, float x, float y, Colour c, int align = 0, float scale = 1.0f);
  // Wraps at max_width; returns the number of lines drawn.
  int TextWrapped(const Font* font, std::string_view text, float x, float y, float max_width, float line_height,
                  Colour c, int max_lines);
  void Flush();

 private:
  void Quad(gfx::Texture* tex, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Colour c);

  std::unordered_map<std::string, std::vector<uint8_t>> files_;
  std::unordered_map<std::string, Image> images_;
  std::unordered_map<std::string, Font> fonts_;
  gfx::Texture* white_ = nullptr;
  gfx::Texture* batch_texture_ = nullptr;
  std::vector<float> verts_;
};

// The game's panel: the header strip from PanelTop.png (its yellow +, the
// circuit lines and the cut corner at the right, stretched in between), a dark
// frame and the lighter body. The header is 36 px tall; the title sits on it.
void DrawGamePanel(Ui& ui, const Image* panel_top, const Font* font, float x, float y, float w, float h,
                   std::string_view title);

}  // namespace nplus::mods
