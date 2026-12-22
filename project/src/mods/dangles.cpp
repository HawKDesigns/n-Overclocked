#include "mods/dangles.h"

#include <algorithm>
#include <cmath>

#include "gfx/renderer.h"
#include "mods/skins.h"

namespace nplus::mods {

namespace {

bool Is(float c, int value) { return std::fabs(c * 255.0f - float(value)) < 0.6f; }

struct Root {
  uint32_t id;
  float px, py;  // root
  float ax, ay;  // along the bone (unit)
  float fx, fy;  // forward (unit)
  float scale;   // world units per bone-space unit
  uint32_t vertex;
};

}  // namespace

Dangles& Dangles::Get() {
  static Dangles d;
  return d;
}

void Dangles::OnFrame() {
  ++frame_;
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
  dt_ = float(std::clamp(now - last_time_, 1.0 / 240.0, 1.0 / 10.0));
  last_time_ = now;
  chains_.erase(std::remove_if(chains_.begin(), chains_.end(), [&](const Chain& c) { return c.seen + 30 < frame_; }),
                chains_.end());
}

void Dangles::Step(Chain& c, float rx, float ry, float ax, float ay, float fx, float fy, float scale, float dt) {
  const DangleSpec* d = DangleFor(c.id);
  const size_t n = d->segments;
  const float seg = d->length * scale / float(n);
  // Rest direction in the world: the spec's (along, forward) on this bone.
  float dx = ax * d->rest.x + fx * d->rest.y, dy = ay * d->rest.x + fy * d->rest.y;
  const float dl = std::max(1e-6f, std::sqrt(dx * dx + dy * dy));
  dx /= dl, dy /= dl;

  const bool fresh = c.x.size() != n + 1 || std::fabs(c.x[0] - rx) > 40 * seg || std::fabs(c.y[0] - ry) > 40 * seg;
  if (fresh) {
    c.x.resize(n + 1), c.y.resize(n + 1), c.px.resize(n + 1), c.py.resize(n + 1);
    for (size_t i = 0; i <= n; ++i) {
      c.x[i] = c.px[i] = rx + dx * seg * float(i);
      c.y[i] = c.py[i] = ry + dy * seg * float(i);
    }
    return;
  }
  // The level's y points up; gravity scaled to the character.
  const float g = 7.0f * scale * d->gravity;
  const int steps = std::max(1, int(std::ceil(dt * 120.0f)));
  const float h = dt / float(steps);
  const float keep = std::pow(d->drag, h * 60.0f), pull = 1.0f - std::pow(1.0f - d->stiffness, h * 60.0f);
  const float x0 = c.x[0], y0 = c.y[0];
  for (int s = 1; s <= steps; ++s) {
    // The root moves smoothly from where it was to where the body is now.
    const float t = float(s) / float(steps);
    c.x[0] = x0 + (rx - x0) * t, c.y[0] = y0 + (ry - y0) * t;
    for (size_t i = 1; i <= n; ++i) {
      const float vx = (c.x[i] - c.px[i]) * keep, vy = (c.y[i] - c.py[i]) * keep;
      c.px[i] = c.x[i], c.py[i] = c.y[i];
      c.x[i] += vx, c.y[i] += vy - g * h * h;
      const float tx = c.x[0] + dx * seg * float(i), ty = c.y[0] + dy * seg * float(i);
      c.x[i] += (tx - c.x[i]) * pull, c.y[i] += (ty - c.y[i]) * pull;
    }
    for (int it = 0; it < 3; ++it)
      for (size_t i = 1; i <= n; ++i) {
        const float ex = c.x[i] - c.x[i - 1], ey = c.y[i] - c.y[i - 1];
        const float len = std::max(1e-6f, std::sqrt(ex * ex + ey * ey));
        c.x[i] = c.x[i - 1] + ex / len * seg, c.y[i] = c.y[i - 1] + ey / len * seg;
      }
  }
}

void Dangles::Emit(const Chain& c, float /*ax*/, float /*ay*/, float scale, const float* tmpl, uint32_t stride,
                   uint32_t pos_off, uint32_t col_off, float alpha, std::vector<float>& out) {
  const DangleSpec* d = DangleFor(c.id);
  const size_t n = c.x.size() - 1;
  auto rgba = [&](uint32_t argb, float* o) {
    o[0] = float((argb >> 16) & 255) / 255.0f, o[1] = float((argb >> 8) & 255) / 255.0f, o[2] = float(argb & 255) / 255.0f;
    o[3] = alpha;
  };
  float c1[4], c2[4];
  rgba(d->colour, c1);
  rgba(d->colour2 ? d->colour2 : d->colour, c2);
  auto vert = [&](float x, float y, const float* col) {
    const size_t at = out.size();
    out.insert(out.end(), tmpl, tmpl + stride);
    out[at + pos_off] = x, out[at + pos_off + 1] = y;
    std::copy(col, col + 4, out.begin() + ptrdiff_t(at + col_off));
  };
  // Side offsets per node, from the averaged tangent.
  std::vector<float> nx(n + 1), ny(n + 1);
  for (size_t i = 0; i <= n; ++i) {
    const size_t a = i == 0 ? 0 : i - 1, b = i == n ? n : i + 1;
    float tx = c.x[b] - c.x[a], ty = c.y[b] - c.y[a];
    const float tl = std::max(1e-6f, std::sqrt(tx * tx + ty * ty));
    tx /= tl, ty /= tl;
    const float t = float(i) / float(n);
    const float w = (d->width0 + (d->width1 - d->width0) * t + d->bulge * std::sin(3.14159265f * t)) * scale * 0.5f;
    nx[i] = -ty * w, ny[i] = tx * w;
  }
  for (size_t i = 0; i < n; ++i) {
    const bool alt = d->bands ? (i % 2 == 1) : (d->colour2 && d->knob <= 0 && i + 1 == n);
    const float* col = alt ? c2 : c1;
    const float ax0 = c.x[i] + nx[i], ay0 = c.y[i] + ny[i], bx0 = c.x[i] - nx[i], by0 = c.y[i] - ny[i];
    const float ax1 = c.x[i + 1] + nx[i + 1], ay1 = c.y[i + 1] + ny[i + 1], bx1 = c.x[i + 1] - nx[i + 1],
                by1 = c.y[i + 1] - ny[i + 1];
    vert(ax0, ay0, col), vert(bx0, by0, col), vert(bx1, by1, col);
    vert(ax0, ay0, col), vert(bx1, by1, col), vert(ax1, ay1, col);
  }
  if (d->knob > 0) {
    const float r = d->knob * scale, kx = c.x[n], ky = c.y[n];
    constexpr int kSides = 10;
    for (int i = 0; i < kSides; ++i) {
      const float a0 = 6.2831853f * float(i) / kSides, a1 = 6.2831853f * float(i + 1) / kSides;
      vert(kx, ky, c2), vert(kx + std::cos(a0) * r, ky + std::sin(a0) * r, c2), vert(kx + std::cos(a1) * r, ky + std::sin(a1) * r, c2);
    }
  }
}

void Dangles::BeforeDraw(const gfx::DrawCall& dc, const float* verts, uint32_t pos_off, int32_t col_off) {
  front_.clear();
  if (col_off < 0 || dc.vertex_count < 3 || dc.vertex_count > 8192 || dc.vertex_stride < 32) return;
  const uint32_t stride = dc.vertex_stride / 4;
  auto colour = [&](uint32_t v) { return verts + size_t(v) * stride + uint32_t(col_off); };
  auto position = [&](uint32_t v) { return verts + size_t(v) * stride + pos_off; };
  auto marked = [&](uint32_t v) { return Is(colour(v)[0], kMarkerRed) && Is(colour(v)[1], kMarkerDangle); };
  uint32_t first = ~0u;
  for (uint32_t v = 0; v < dc.vertex_count; ++v)
    if (marked(v)) { first = v; break; }
  if (first == ~0u) return;

  // The body's own opacity (menus fade it), from its first visible vertex.
  float alpha = 1.0f;
  for (uint32_t v = 0; v < dc.vertex_count; ++v)
    if (colour(v)[3] > 0.0f) { alpha = colour(v)[3]; break; }

  // Roots: each marker is three consecutive vertices.
  std::vector<Root> roots;
  for (uint32_t v = first; v + 2 < dc.vertex_count;) {
    if (!marked(v) || !marked(v + 1) || !marked(v + 2)) { ++v; continue; }
    const uint32_t id = uint32_t(std::lround(colour(v)[2] * 255.0f));
    const float* p[3] = {position(v), position(v + 1), position(v + 2)};
    auto d2 = [](const float* a, const float* b) { const float x = a[0] - b[0], y = a[1] - b[1]; return x * x + y * y; };
    const float e[3] = {d2(p[1], p[2]), d2(p[0], p[2]), d2(p[0], p[1])};  // edge opposite each corner
    const int r = e[0] >= e[1] && e[0] >= e[2] ? 0 : (e[1] >= e[2] ? 1 : 2);
    const float* a = p[(r + 1) % 3];
    const float* b = p[(r + 2) % 3];
    if (d2(p[r], a) > d2(p[r], b)) std::swap(a, b);  // a: along (shorter), b: forward
    const float la = std::sqrt(d2(p[r], a)), lb = std::sqrt(d2(p[r], b));
    v += 3;
    if (la < 1e-6f || lb < 1e-6f || !DangleFor(id)) continue;
    roots.push_back({id, p[r][0], p[r][1], (a[0] - p[r][0]) / la, (a[1] - p[r][1]) / la, (b[0] - p[r][0]) / lb,
                     (b[1] - p[r][1]) / lb, la / kAnchorAlong, v - 3});
  }
  if (roots.empty()) return;

  for (Chain& c : chains_) c.used = false;
  back_.clear();
  for (const Root& r : roots) {
    // The chain this root had last frame: same id, nearest (a ninja can
    // cover a good distance between two slow frames).
    Chain* best = nullptr;
    float best_d = 3.0f;
    for (Chain& c : chains_) {
      if (c.used || c.id != r.id || c.x.empty()) continue;
      const float d = std::hypot(c.x[0] - r.px, c.y[0] - r.py);
      if (d < best_d) best_d = d, best = &c;
    }
    if (!best) {
      chains_.push_back({});
      best = &chains_.back();
      best->id = r.id;
    }
    best->used = true;
    if (best->seen != frame_) {
      Step(*best, r.px, r.py, r.ax, r.ay, r.fx, r.fy, r.scale, best->x.empty() ? 0.0f : dt_);
      best->seen = frame_;
    }
    const DangleSpec* d = DangleFor(r.id);
    Emit(*best, r.ax, r.ay, r.scale, verts + size_t(r.vertex) * stride, stride, pos_off, uint32_t(col_off), alpha,
         d->front ? front_ : back_);
  }
  if (back_.empty()) return;
  gfx::DrawCall g = dc;
  g.vertices = back_.data();
  g.vertex_count = uint32_t(back_.size() / stride);
  g.indices16 = nullptr, g.indices32 = nullptr, g.index_count = 0;
  g.topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  gfx::Renderer::Get().Draw(g);
}

void Dangles::AfterDraw(const gfx::DrawCall& dc) {
  if (front_.empty()) return;
  gfx::DrawCall g = dc;
  g.vertices = front_.data();
  g.vertex_count = uint32_t(front_.size() / (dc.vertex_stride / 4));
  g.indices16 = nullptr, g.indices32 = nullptr, g.index_count = 0;
  g.topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  gfx::Renderer::Get().Draw(g);
  front_.clear();
}

}  // namespace nplus::mods
