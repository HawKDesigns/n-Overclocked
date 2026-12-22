// Things that hang and swing on themed skins: capes, chap fringe, plumes,
// loose bandages, hoses, antennae.
//
// A themed skin's character file only carries an invisible marker triangle
// where each dangle is tied on (see SkinBuilder::Anchor): colour
// (250, 3, id), its corners at the root, a little along the bone and a
// little forward. In the ninja's body draw the marker gives the root's
// position, the bone's direction, which way the ninja faces and the scale;
// from there each dangle is a short verlet chain that follows the body,
// falls under gravity and springs back toward its rest shape. It is drawn
// with the body's own effect and camera: behind the body, or in front of it
// for the ones marked `front`. Works wherever the ninja is drawn.
#pragma once

#include <chrono>
#include <cstdint>
#include <vector>

namespace nplus::gfx { struct DrawCall; }

namespace nplus::mods {

class Dangles {
 public:
  static Dangles& Get();
  // Render thread, before a RenderBatchEffect draw is submitted / right after.
  void BeforeDraw(const gfx::DrawCall& dc, const float* vertices, uint32_t position_offset, int32_t colour_offset);
  void AfterDraw(const gfx::DrawCall& dc);
  void OnFrame();

 private:
  struct Chain {
    uint32_t id = 0;
    std::vector<float> x, y, px, py;  // nodes and their previous positions (node 0 is the root)
    uint64_t seen = 0;
    bool used = false;  // matched in the current draw
  };
  void Step(Chain& c, float rx, float ry, float ax, float ay, float fx, float fy, float scale, float dt);
  void Emit(const Chain& c, float ax, float ay, float scale, const float* tmpl, uint32_t stride, uint32_t pos_off,
            uint32_t col_off, float alpha, std::vector<float>& out);

  std::vector<Chain> chains_;
  std::vector<float> back_, front_;
  uint64_t frame_ = 1;
  double last_time_ = 0;
  float dt_ = 1.0f / 60.0f;
  std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

}  // namespace nplus::mods
