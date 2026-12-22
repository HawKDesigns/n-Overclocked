#include "mods/press_start.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <rex/logging/log_category.h>

#include "fx/effect_library.h"
#include "gfx/renderer.h"
#include "mods/costumes.h"
#include "mods/deaths.h"
#include "mods/level_colours.h"
#include "mods/trails.h"

namespace nplus::mods {

namespace {

constexpr const char* kFiles[] = {
    "Loc\\English\\uni 05_53_s24.font",          "Loc\\English\\uni 05_53_s24_0.png",
    "Loc\\English\\uni 05_53_s12.font",          "Loc\\English\\uni 05_53_s12_0.png",
    "Textures\\UserInterface\\N+Logo.png",       "Textures\\UserInterface\\StartBox.png",
    "Textures\\UserInterface\\Background.png",
    "Textures\\CustomGlyphs.png",
};

// Timeline, in seconds from the screen showing.
constexpr double kFadeIn = 0.6;
constexpr double kRevealEnd = 3.4;  // everything in place; a press before this skips to it
constexpr double kLeave = 0.45;     // the fade through black into the menu
constexpr double kMenuFade = 0.4;

constexpr uint16_t kPadStart = 0x0010, kPadA = 0x1000;

float Clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
float Phase01(double t, double start, double length) { return Clamp01(float((t - start) / length)); }
float EaseOut(float x) { return 1 - (1 - x) * (1 - x) * (1 - x); }
float EaseOutBack(float x) {
  const float c1 = 1.70158f, c3 = c1 + 1;
  return 1 + c3 * std::pow(x - 1, 3.0f) + c1 * std::pow(x - 1, 2.0f);
}
float EaseOutBounce(float x) {
  const float n = 7.5625f, d = 2.75f;
  if (x < 1 / d) return n * x * x;
  if (x < 2 / d) return x -= 1.5f / d, n * x * x + 0.75f;
  if (x < 2.5f / d) return x -= 2.25f / d, n * x * x + 0.9375f;
  return x -= 2.625f / d, n * x * x + 0.984375f;
}
Colour WithAlpha(Colour c, float a) { return {c.r, c.g, c.b, c.a * a}; }
Colour Mix(Colour a, Colour b, float t) {
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

// A filled quadrilateral, corners in order.
void Quad(Ui& ui, float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, Colour c) {
  ui.Tri(x0, y0, x1, y1, x2, y2, c);
  ui.Tri(x0, y0, x2, y2, x3, y3, c);
}
// A line of width w (square ends).
void Line(Ui& ui, float x0, float y0, float x1, float y1, float w, Colour c) {
  float dx = x1 - x0, dy = y1 - y0;
  const float len = std::sqrt(dx * dx + dy * dy);
  if (len < 1e-3f) return;
  dx /= len, dy /= len;
  const float nx = -dy * w * 0.5f, ny = dx * w * 0.5f, ex = dx * w * 0.5f, ey = dy * w * 0.5f;
  Quad(ui, x0 + nx - ex, y0 + ny - ey, x1 + nx + ex, y1 + ny + ey, x1 - nx + ex, y1 - ny + ey, x0 - nx - ex, y0 - ny - ey, c);
}

// The logo, in N+Logo.png's pixels (128 x 128, strokes 16 wide). The "n"
// and the "+" are cut from the game's own texture; the brackets and the
// hash between them are drawn in the same stroke. The "+" moves right to
// make room.
struct TexRect { float x0, y0, x1, y1; };
constexpr TexRect kNTop = {10, 44, 60, 62}, kNLegs = {10, 62, 76, 112};
constexpr TexRect kPlusBar = {70, 44, 122, 62}, kPlusTop = {86, 30, 106, 44}, kPlusBottom = {86, 62, 106, 80};
constexpr float kOpenX = 80, kHashX = 112, kCloseX = 172, kPlusShift = 130;  // in texture pixels
constexpr float kLogoLeft = 12, kLogoRight = 120 + kPlusShift, kLogoTop = 30, kLogoBottom = 112;

// Layout. The menu's column of demos moves to the right of the screen, with
// a sidebar each side; a large demo's right edge meets the right one.
constexpr float kSide = 18;             // a sidebar's width
constexpr float kColumnX = 1280 - kSide - 480;  // the column's left edge (the menu's is at 100)
constexpr double kZoomTime = 1.3;       // the whole door sequence
constexpr double kFirstColumn = 2.5, kColumnTime = 6.5;  // in the column before (another) large demo
constexpr float kReturnTop = 520;       // the large demo goes once its panel's top is this far down
// Parts of the door sequence, from its progress s (0: the column, 1: open).
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float SmoothStep(float x) { return x * x * (3 - 2 * x); }
float ColumnAway(float s) { return SmoothStep(Clamp01((s - 0.08f) / 0.38f)); }   // slid off to the right
float DoorOpen(float s) { return EaseOut(Clamp01((s - 0.35f) / 0.46f)); }       // the large demo in place
float BigGlitch(float s) { return Clamp01(s / 0.27f); }                          // 1: the big title gone
float SmallGlitch(float s) { return 1 - Clamp01((s - 0.65f) / 0.31f); }          // 1: the small one gone

// A polyline, in screen pixels.
struct Path {
  std::vector<std::pair<float, float>> p;
  float Length() const {
    float len = 0;
    for (size_t i = 1; i < p.size(); ++i) len += std::hypot(p[i].first - p[i - 1].first, p[i].second - p[i - 1].second);
    return len;
  }
  // The point d along it, and its direction there.
  void At(float d, float& x, float& y, float& dx, float& dy) const {
    for (size_t i = 1; i < p.size(); ++i) {
      const float ex = p[i].first - p[i - 1].first, ey = p[i].second - p[i - 1].second, seg = std::hypot(ex, ey);
      if (seg <= 0) continue;
      if (d <= seg || i + 1 == p.size()) {
        const float f = std::clamp(d / seg, 0.0f, 1.0f);
        x = p[i - 1].first + ex * f, y = p[i - 1].second + ey * f, dx = ex / seg, dy = ey / seg;
        return;
      }
      d -= seg;
    }
    x = p.back().first, y = p.back().second, dx = 1, dy = 0;
  }
  // The stretch from d0 to d1, stroked w wide; joints filled with squares.
  void Stroke(Ui& ui, float d0, float d1, float w, Colour c) const {
    float done = 0;
    for (size_t i = 1; i < p.size() && done < d1; ++i) {
      const float ex = p[i].first - p[i - 1].first, ey = p[i].second - p[i - 1].second, seg = std::hypot(ex, ey);
      const float a = std::max(d0, done), b = std::min(d1, done + seg);
      if (b > a && seg > 0) {
        const float fa = (a - done) / seg, fb = (b - done) / seg;
        const float x0 = p[i - 1].first + ex * fa, y0 = p[i - 1].second + ey * fa;
        const float x1 = p[i - 1].first + ex * fb, y1 = p[i - 1].second + ey * fb;
        // Square-ended at the joints so bends close; mitred to 45 degrees by the overlap.
        float ux = ex / seg, uy = ey / seg, nx = -uy * w * 0.5f, ny = ux * w * 0.5f;
        const float ext0 = a > done + 0.01f ? 0 : (i > 1 ? w * 0.21f : 0), ext1 = b < done + seg - 0.01f ? 0 : (i + 1 < p.size() ? w * 0.21f : 0);
        Quad(ui, x0 + nx - ux * ext0, y0 + ny - uy * ext0, x1 + nx + ux * ext1, y1 + ny + uy * ext1,
             x1 - nx + ux * ext1, y1 - ny + uy * ext1, x0 - nx - ux * ext0, y0 - ny - uy * ext0, c);
      }
      done += seg;
    }
  }
};

// An arrowhead in the menu's style: a chevron of two bars cut square to the
// shaft, its point at (x, y), pointing along (dx, dy); h its half height, w the
// bars' thickness along the shaft.
void Chevron(Ui& ui, float x, float y, float dx, float dy, float h, float w, Colour c) {
  const float nx = -dy, ny = dx;
  auto P = [&](float along, float side, float& px, float& py) { px = x + dx * along + nx * side, py = y + dy * along + ny * side; };
  float ax, ay, bx, by, qx, qy, rx, ry;
  P(0, 0, ax, ay), P(-h, h, bx, by), P(-h - w, h, qx, qy), P(-w, 0, rx, ry);
  Quad(ui, ax, ay, bx, by, qx, qy, rx, ry, c);
  P(-h, -h, bx, by), P(-h - w, -h, qx, qy);
  Quad(ui, ax, ay, rx, ry, qx, qy, bx, by, c);
}

}  // namespace

PressStart& PressStart::Get() {
  static PressStart instance;
  return instance;
}

float PressStart::Rand() {
  rng_ ^= rng_ << 13, rng_ ^= rng_ >> 17, rng_ ^= rng_ << 5;
  return float(rng_ >> 8) / float(1u << 24);
}

// ---------------------------------------------------------------- game thread

void PressStart::LoadFiles(const std::function<std::vector<uint8_t>(const std::string&)>& read_file) {
  std::lock_guard lock(mutex_);
  if (files_loaded_) return;
  // The game's archives mount after the first controller reads: try every second until they are there.
  const double now = Now();
  if (now - files_tried_ < 1.0) return;
  files_tried_ = now;
  std::vector<std::pair<const char*, std::vector<uint8_t>>> found;
  for (const char* f : kFiles)
    if (auto data = read_file(std::string("DATA:") + f); !data.empty()) found.emplace_back(f, std::move(data));
  if (found.empty()) return;
  for (const char* f : kFiles)
    if (std::none_of(found.begin(), found.end(), [&](const auto& e) { return e.first == f; }))
      REXLOG_WARN("nplus mods: {} not found for the press start screen", f);
  for (auto& [f, data] : found) ui_.AddFile(f, std::move(data));
  files_loaded_ = true;
  rng_ ^= uint32_t(std::chrono::steady_clock::now().time_since_epoch().count());
  if (!rng_) rng_ = 0x2545F491u;
  REXLOG_INFO("nplus mods: press start screen: {} of {} files", found.size(), std::size(kFiles));
}

bool PressStart::OnPad(uint16_t buttons) {
  std::lock_guard lock(mutex_);
  const uint16_t pressed = buttons & ~last_buttons_;
  last_buttons_ = buttons;
  switch (phase_) {
    case Phase::kWaiting:
      return false;
    case Phase::kShowing: {
      // A button still held from the splash screens counts once let go.
      if (!released_) {
        released_ = buttons == 0;
        return true;
      }
      if (pressed & (kPadA | kPadStart)) {
        const double t = Now() - shown_at_;
        if (t < kRevealEnd) shown_at_ = Now() - kRevealEnd;  // first press: the reveal finishes
        else phase_ = Phase::kLeaving, leave_at_ = Now();
      }
      return true;
    }
    case Phase::kLeaving:
      return true;
    case Phase::kDone:
      // The press that left stays away from the menu until it is let go.
      if (!released_) released_ = buttons == 0;
      return !released_;
  }
  return false;
}

// ---------------------------------------------------------------- render thread

PressStart::Look PressStart::NewLook() {
  // Different from the looks on show and waiting.
  auto taken = [&](auto pick) {
    for (const Tracked& p : panels_) if (pick(p.look)) return true;
    for (const Look& l : upcoming_) if (pick(l)) return true;
    return false;
  };
  const auto& costumes = ExtraCostumes();
  Look l;
  for (int tries = 0; tries < 12; ++tries) {
    l.scheme = std::min(uint32_t(Rand() * kLevelSchemeCount), kLevelSchemeCount - 1);
    if (!taken([&](const Look& o) { return o.scheme == l.scheme; })) break;
  }
  for (int tries = 0; tries < 12 && !costumes.empty(); ++tries) {
    l.costume = std::min(uint32_t(Rand() * costumes.size()), uint32_t(costumes.size() - 1));
    if (!taken([&](const Look& o) { return o.costume == l.costume; })) break;
  }
  do l.trail = 1 + std::min(uint32_t(Rand() * (kTrailStyleCount - 1)), kTrailStyleCount - 2);  // not OFF
  while (TrailStyle(l.trail) == TrailStyle::kMatchSkin);  // nor MATCH SKIN (no themed skin on show)
  l.death = 1 + std::min(uint32_t(Rand() * (kDeathStyleCount - 2)), kDeathStyleCount - 3);  // not CLASSIC or RANDOM
  return l;
}

// The next panel's look, and another painted ahead for the one after.
PressStart::Look PressStart::TakeLook() {
  while (upcoming_.size() < 2) upcoming_.push_back(NewLook()), LevelColours::Get().Prepare(upcoming_.back().scheme);
  const Look l = upcoming_.front();
  upcoming_.erase(upcoming_.begin());
  upcoming_.push_back(NewLook());
  LevelColours::Get().Prepare(upcoming_.back().scheme);
  const auto& costumes = ExtraCostumes();
  REXLOG_INFO("nplus mods: press start demo look: {} / {} / {} / {}", LevelSchemeAt(l.scheme).name,
              costumes.empty() ? "-" : costumes[l.costume].name, TrailStyleName(TrailStyle(l.trail)),
              DeathStyleName(DeathStyle(l.death)));
  return l;
}

void PressStart::Finish() {
  phase_ = Phase::kDone;
  done_at_ = Now();
  released_ = last_buttons_ == 0;
  LevelColours::Get().EndTemporaryScheme();
  Trails::Get().EndTemporaryStyle();
  Deaths::Get().EndTemporaryStyle();
  REXLOG_INFO("nplus mods: press start screen done; the main menu");
}

namespace {
// The menu's demo panels are 480 x 360 and scroll down the screen, clipped
// by the screen's edges; their scissor rectangles show where. Where a panel's
// top is, from its (clipped) rectangle. The bottom of one above the screen
// comes through wrapped around 32768.
constexpr float kPanelW = 480, kPanelH = 360;
float PanelTop(const int32_t rect[4]) {
  int32_t y1 = rect[3];
  if (y1 > 16384) y1 -= 32768;
  return rect[1] > 0 ? float(rect[1]) : float(y1) - kPanelH;
}
// The first 4x4 matrix of a draw's constants: its world-view-projection.
const float* FirstMatrix(const gfx::DrawCall& dc) {
  for (const fx::Param& p : dc.effect->params)
    if (p.cls == fx::ParamClass::kMatrix && p.rows == 4 && p.cols == 4 && p.offset + 64 <= dc.effect->cbuffer_size)
      return reinterpret_cast<const float*>(dc.constants + p.offset);
  return nullptr;
}
}  // namespace

float PressStart::ZoomNow() const {
  const float f = Clamp01(float((Now() - zoom_at_) / kZoomTime));
  return Lerp(zoom_from_, zoom_to_, f);  // each part of the sequence eases itself
}

// One value for a whole frame, so the replays and the sidebars drawn at its
// end move together.
float PressStart::FrameZoom() {
  if (zoom_frame_ != frame_) zoom_frame_ = frame_, frame_zoom_ = ZoomNow();
  return frame_zoom_;
}

void PressStart::StartZoom(float to) {
  zoom_from_ = ZoomNow(), zoom_to_ = to, zoom_at_ = Now();
}

float PressStart::LargeLeft(float door) const {
  const float open = 1280 - kSide - fit_w_;
  return open + (1 - door) * (fit_w_ + 2 * kSide);
}

void PressStart::Follow(int id) {
  following_ = id;
  bounds_[0] = bounds_[1] = 1e30f, bounds_[2] = bounds_[3] = -1e30f;
  cam_frame_ = ~0ull;
  cam_vel_[0] = cam_vel_[1] = 0;
  followed_at_ = frame_;
}

// The large demo's camera, as early in the frame as can be had. Its first
// draw is the level's background: the camera moved to the background's
// corner, so with that offset (learnt when the tiles come later in a frame)
// it gives this frame's camera before any piece of the level is drawn. The
// tiles' own matrix is the camera itself.
void PressStart::TrackFollowed(const gfx::DrawCall& dc, float top, bool tiles) {
  const float* m = FirstMatrix(dc);
  auto set_camera = [&](float m0, float m5, float m12, float m13) {
    if (cam_frame_ != frame_ && cam_frame_ != ~0ull && frame_ > cam_frame_)
      cam_vel_[0] = (m12 - cam_[2]) / float(frame_ - cam_frame_), cam_vel_[1] = (m13 - cam_[3]) / float(frame_ - cam_frame_);
    cam_[0] = m0, cam_[1] = m5, cam_[2] = m12, cam_[3] = m13;
    cam_frame_ = frame_;
  };
  if (m && dc.effect->name == "BackgroundEffect" && std::fabs(m[0]) > 1e-6f && std::fabs(m[5]) > 1e-6f) {
    bg_[0] = m[12], bg_[1] = m[13], bg_frame_ = frame_;
    if (bg_known_) set_camera(m[0], m[5], m[12] - bg_off_[0] * m[0], m[13] - bg_off_[1] * m[5]);
  }
  if (tiles && m && std::fabs(m[0]) > 1e-6f && std::fabs(m[5]) > 1e-6f) {
    if (bg_frame_ == frame_) bg_off_[0] = (bg_[0] - m[12]) / m[0], bg_off_[1] = (bg_[1] - m[13]) / m[5], bg_known_ = true;
    set_camera(m[0], m[5], m[12], m[13]);
    const float* v = static_cast<const float*>(dc.vertices);
    const uint32_t stride = dc.vertex_stride / 4;
    if (v && stride >= 2)
      for (uint32_t i = 0; i < dc.vertex_count; ++i) {
        const float* q = v + size_t(i) * stride;
        bounds_[0] = std::min(bounds_[0], q[0]), bounds_[1] = std::min(bounds_[1], q[1]);
        bounds_[2] = std::max(bounds_[2], q[0]), bounds_[3] = std::max(bounds_[3], q[1]);
      }
  }
  (void)top;
}

int PressStart::FilterDraw(gfx::DrawCall& dc, bool scissor, const int32_t rect[4], bool& out_scissor,
                           int32_t out_rect[4]) {
  const Phase ph = phase_;
  if (ph == Phase::kDone) return kPass;
  const bool panel = scissor && std::abs(rect[2] - rect[0] - int32_t(kPanelW)) <= 2;
  const bool tiles = panel && LevelColours::IsTilePass(dc);
  std::lock_guard lock(mutex_);
  current_known_ = false;
  const float top = panel ? PanelTop(rect) : 0;
  if (tiles) candidates_.push_back(top);
  if (ph == Phase::kWaiting) {
    // The main menu: the first level drawn into its demo column.
    if (!tiles) return kPass;
    phase_ = Phase::kShowing;
    shown_at_ = Now();
    released_ = last_buttons_ == 0;
    view_ = View::kColumn, view_at_ = shown_at_;
    REXLOG_INFO("nplus mods: press start screen (the menu's demo column at x {})", rect[0]);
  }
  if (!panel || !dc.effect || !dc.constants) return kSkip;

  // Which panel: the one expected here (moved on by the scroll since its
  // tiles were last seen), or one new to the screen with a look of its own.
  Tracked* p = nullptr;
  for (Tracked& o : panels_)
    if (std::fabs(top - (o.top + speed_ * float(frame_ - o.seen))) <= 24) p = &o;
  if (!p) {
    Tracked n;
    n.id = next_id_++, n.top = top, n.seen = frame_, n.look = TakeLook();
    panels_.push_back(n);
    p = &panels_.back();
  }
  if (tiles) {
    if (p->seen + 1 == frame_) speed_ = top - p->top;
    p->top = top, p->seen = frame_;
  }
  current_look_ = p->look, current_known_ = true;
  LevelColours::Get().SetTemporaryScheme(p->look.scheme);  // for this draw (Apply comes next)

  const float s = FrameZoom();
  const bool followed = p->id == following_;
  if (followed) TrackFollowed(dc, top, tiles);
  float sx = 1, ox = 0, sy = 1, oy = 0, r[4];
  bool use_scissor = true;
  if (followed && (s > 0 || view_ == View::kFull)) {
    // The large demo: the whole level (its tiles' extent) at the screen's
    // height, its right edge on the right sidebar, slid in from the right:
    // clip' = clip * D, in this frame's camera.
    if (cam_frame_ == ~0ull || bounds_[2] <= bounds_[0] || bounds_[3] <= bounds_[1]) return kSkip;
    const float door = DoorOpen(s);
    float c0 = cam_[0], c5 = cam_[1], c12 = cam_[2], c13 = cam_[3];
    if (cam_frame_ != frame_) c12 += cam_vel_[0] * float(frame_ - cam_frame_), c13 += cam_vel_[1] * float(frame_ - cam_frame_);
    const float bw = bounds_[2] - bounds_[0], bh = bounds_[3] - bounds_[1];
    fit_w_ = std::min(1280.0f - 300, 720.0f * bw / bh);
    const float left = LargeLeft(door);
    if (left >= 1280) return kSkip;
    const float ay = (c5 > 0 ? 1.0f : -1.0f) * 2.0f / bh;
    const float ax = (c0 > 0 ? 1.0f : -1.0f) * std::fabs(ay) * 9.0f / 16.0f;  // square level units
    const float cx = (left + fit_w_ * 0.5f) / 640.0f - 1;
    const float bx = cx - ax * (bounds_[0] + bounds_[2]) * 0.5f, by = -ay * (bounds_[1] + bounds_[3]) * 0.5f;
    sx = ax / c0, ox = bx - sx * c12, sy = ay / c5, oy = by - sy * c13;
    r[0] = left, r[1] = 0, r[2] = std::min(1280.0f, left + fit_w_), r[3] = 720;
    if (door >= 0.999f) use_scissor = false;  // in place: the playfield (trails, death styles)
  } else {
    // The column, moved right, as the menu draws it; away to the right while a demo is large.
    const float dx = kColumnX - float(rect[0]) + ColumnAway(s) * (kPanelW + 2 * kSide + 40);
    if (float(rect[0]) + dx >= 1280) return kSkip;
    ox = dx / 640.0f;
    r[0] = float(rect[0]) + dx, r[1] = float(rect[1]), r[2] = std::min(1280.0f, float(rect[2]) + dx), r[3] = float(rect[3]);
  }
  out_scissor = use_scissor;
  for (int i = 0; i < 4; ++i) out_rect[i] = int32_t(r[i]);

  constants_.assign(dc.constants, dc.constants + dc.effect->cbuffer_size);
  for (const fx::Param& prm : dc.effect->params) {
    if (prm.cls != fx::ParamClass::kMatrix || prm.rows != 4 || prm.cols != 4 || prm.offset + 64 > constants_.size()) continue;
    float m[16];
    std::memcpy(m, constants_.data() + prm.offset, 64);
    for (int i = 0; i < 4; ++i) {
      m[i * 4 + 0] = sx * m[i * 4 + 0] + ox * m[i * 4 + 3];
      m[i * 4 + 1] = sy * m[i * 4 + 1] + oy * m[i * 4 + 3];
    }
    std::memcpy(constants_.data() + prm.offset, m, 64);
  }
  dc.constants = constants_.data();
  if (backdrop_frame_ != frame_) {
    backdrop_frame_ = frame_;
    return kShowBackdrop;
  }
  return kShow;
}

void PressStart::Recolour(const gfx::DrawCall& dc, float* verts, uint32_t pos, int32_t col) {
  if (col < 0 || !dc.effect || dc.vertex_count < 40 || dc.vertex_count > 2048) return;
  const uint32_t stride = dc.vertex_stride / 4;
  auto is = [](const float* c, int r, int g, int b) {
    return std::fabs(c[0] * 255 - r) < 0.6f && std::fabs(c[1] * 255 - g) < 0.6f && std::fabs(c[2] * 255 - b) < 0.6f;
  };
  // The demo ninja: the default costume's colours (a red headband, a black
  // outfit, a grey vest), within a ninja's size.
  uint32_t red = 0, black = 0;
  float mnx = 1e30f, mxx = -1e30f, mny = 1e30f, mxy = -1e30f;
  for (uint32_t v = 0; v < dc.vertex_count; ++v) {
    const float* c = verts + size_t(v) * stride + col;
    red += is(c, 255, 0, 0), black += is(c, 0, 0, 0);
    const float* p = verts + size_t(v) * stride + pos;
    mnx = std::min(mnx, p[0]), mxx = std::max(mxx, p[0]), mny = std::min(mny, p[1]), mxy = std::max(mxy, p[1]);
  }
  if (red < 9 || black < 30 || mxx - mnx > 3 || mxy - mny > 3) return;
  std::lock_guard lock(mutex_);
  const auto& costumes = ExtraCostumes();
  if (!Showing() || !current_known_ || costumes.empty() || current_look_.costume >= costumes.size()) return;
  const CostumeDef& def = costumes[current_look_.costume];
  float hb[3], of[3], vs[3];
  auto set = [](float* out, const uint8_t* rgb, int part, PartFx fx) {
    if (fx != PartFx::kNone) out[0] = 250 / 255.0f, out[1] = part / 255.0f, out[2] = float(uint8_t(fx)) / 255.0f;
    else for (int i = 0; i < 3; ++i) out[i] = rgb[i] / 255.0f;
  };
  set(hb, def.headband, 1, def.headband_fx);
  set(of, def.outfit, 2, def.outfit_fx);
  set(vs, def.vest, 0, PartFx::kNone);
  for (uint32_t v = 0; v < dc.vertex_count; ++v) {
    float* c = verts + size_t(v) * stride + col;
    const float* to = is(c, 255, 0, 0) ? hb : is(c, 0, 0, 0) ? of : is(c, 160, 160, 160) ? vs : nullptr;
    if (to) c[0] = to[0], c[1] = to[1], c[2] = to[2];
  }
}

void PressStart::OnFrame() {
  std::lock_guard lock(mutex_);
  ++frame_;
  std::vector<float> candidates;
  candidates.swap(candidates_);
  const Phase ph = phase_;
  if (ph == Phase::kDone) return;
  LevelColours::Get().Pump();  // backgrounds painted ahead, from the splash screens on
  if (ph == Phase::kWaiting) {
    if (files_loaded_ && upcoming_.size() < 4) {  // the first panels' looks, ready when the menu comes
      upcoming_.push_back(NewLook());
      LevelColours::Get().Prepare(upcoming_.back().scheme);
    }
    return;
  }
  const double now = Now();
  // Panels gone (off the bottom, or back at the top with another level).
  panels_.erase(std::remove_if(panels_.begin(), panels_.end(), [&](const Tracked& p) { return p.seen + 6 < frame_; }),
                panels_.end());
  const Tracked* followed = nullptr;
  for (const Tracked& p : panels_) if (p.id == following_) followed = &p;
  switch (view_) {
    case View::kColumn: {
      // Now and then the panel just coming in at the top is picked to show large.
      const double wait = zooms_ == 0 ? kFirstColumn : kColumnTime;
      if (now - shown_at_ < kRevealEnd || now - view_at_ < wait) break;
      const Tracked* newest = nullptr;
      for (const Tracked& p : panels_)
        if (p.seen == frame_ - 1 && (!newest || p.top < newest->top)) newest = &p;
      if (!newest || newest->top < -kPanelH - 30 || newest->top > -kPanelH * 0.4f) break;
      Follow(newest->id);
      view_ = View::kPicked, view_at_ = now;
      break;
    }
    case View::kPicked:
      // A few frames to learn its level, then the door opens.
      if (!followed || now - view_at_ > 3) {
        following_ = 0, view_ = View::kColumn, view_at_ = now;
      } else if (frame_ >= followed_at_ + 4 && cam_frame_ != ~0ull && bg_known_ && bounds_[2] > bounds_[0]) {
        Trails::Get().SetTemporaryStyle(TrailStyle(followed->look.trail));
        Deaths::Get().SetTemporaryStyle(DeathStyle(followed->look.death));
        Deaths::Get().ClearEffects();
        StartZoom(1);
        ++zooms_;
        view_ = View::kFull, view_at_ = now;
      }
      break;
    case View::kFull:
      if (!followed || followed->top >= kReturnTop) {
        StartZoom(0);
        view_ = View::kReturning, view_at_ = now;
      }
      break;
    case View::kReturning:
      if (now - zoom_at_ >= kZoomTime) {
        Deaths::Get().ClearEffects();  // nothing left over for the column, which has no level camera
        following_ = 0, view_ = View::kColumn, view_at_ = now;
      }
      break;
  }
  if (ph == Phase::kLeaving && now - leave_at_ > kLeave) Finish();
}

// ---------------------------------------------------------------- the screen

void PressStart::DrawBackdropLocked(Ui& ui) {
  if (const Image* bg = ui.GetImage("Textures\\UserInterface\\Background.png")) ui.Sprite(bg, 0, 0, 1280, 720);
  else ui.Rect(0, 0, 1280, 720, palette::kBody);
  // Arrows in the menu's style run in from the bottom left, along 45-degree
  // and level stretches, and on into the replays (under them).
  struct Arrow {
    Path path;
    float w, head, length, speed, delay, period;
    Colour c;
  };
  static const std::vector<Arrow> arrows = [] {
    std::vector<Arrow> a;
    const Colour dark = palette::kDark, light = Colour::Rgb(81, 74, 71);
    // A big one with two thin ones beside it, as on the level select.
    a.push_back({{{{-120, 900}, {300, 480}, {1100, 480}}}, 26, 40, 430, 330, 0.0f, 5.2f, dark});
    a.push_back({{{{-40, 900}, {378, 482}, {1100, 482}}}, 7, 14, 230, 380, 0.35f, 5.2f, dark});
    a.push_back({{{{-180, 900}, {262, 458}, {1100, 458}}}, 7, 14, 180, 360, 0.6f, 5.2f, dark});
    // A long thin one, down from the top left like Arrow.png.
    a.push_back({{{{-80, 180}, {360, 620}, {1100, 620}}}, 12, 22, 300, 300, 2.2f, 6.1f, dark});
    // Fainter ones further back.
    a.push_back({{{{-200, 820}, {120, 500}, {1100, 500}}}, 18, 30, 360, 250, 3.4f, 7.3f, light});
    a.push_back({{{{40, 760}, {200, 600}, {1100, 600}}}, 5, 11, 160, 420, 1.4f, 4.3f, light});
    return a;
  }();
  const float t = float(Now() - shown_at_);
  for (const Arrow& a : arrows) {
    const float total = a.path.Length();
    const float run = (total + a.length) / a.speed;  // seconds to cross
    const float u = float(std::fmod(std::max(0.0f, t - a.delay), a.period));
    if (t < a.delay || u > run) continue;
    const float head = u * a.speed, tail = head - a.length;
    const float tip = std::min(head, total);
    a.path.Stroke(ui, std::max(0.0f, tail), tip - a.w * 0.5f, a.w, a.c);
    if (head <= total) {
      float x, y, dx, dy;
      a.path.At(tip, x, y, dx, dy);
      Chevron(ui, x, y, dx, dy, a.head, a.w * 1.15f, a.c);
    }
  }
}

void PressStart::DrawBackdrop() {
  std::lock_guard lock(mutex_);
  ui_.Begin();
  DrawBackdropLocked(ui_);
  ui_.Flush();
}

// A sidebar at a replay's edge: a dark rail with lit chevrons pulsing along
// it (in the direction given; faster as it moves), status lights, and its
// ends cut at 45 degrees.
void PressStart::DrawSidebar(Ui& ui, float x, float t, float dir_x, float dir_y, float speed) {
  const float w = kSide;
  const Colour rail = Colour::Rgb(81, 74, 71), dark = palette::kDark;
  ui.Rect(x, 0, w, 720, dark);
  ui.Rect(x + 3, 0, 2, 720, rail), ui.Rect(x + w - 5, 0, 2, 720, rail);
  const float pitch = 24, cx = x + w * 0.5f;
  const float flow = float(t) * 70 * speed;  // pixels the pulses have run
  for (float y = std::fmod(flow * (dir_y < 0 ? -1.0f : 1.0f), pitch) - pitch; y < 720 + pitch; y += pitch) {
    // A pulse every few chevrons, running down (or along) the rail.
    const float phase = (y - flow) / (pitch * 7);
    const float k = std::pow(std::max(0.0f, std::cos(phase * 6.2831853f)), 8.0f);
    const Colour c = Mix(Colour::Rgb(96, 82, 30), palette::kYellow, k);
    if (dir_y != 0) Chevron(ui, cx, y + (dir_y > 0 ? 4 : -4), 0, dir_y, 5, 3, c);
    else Chevron(ui, cx + dir_x * 4, y, dir_x, 0, 5, 3, c);
  }
  // Status lights.
  for (int i = 0; i < 6; ++i) {
    const float ly = 60 + i * 120.0f;
    const bool on = std::fmod(t * (0.7 + i * 0.13) + i * 0.37, 1.0) < 0.5;
    ui.Rect(x + 1, ly, 3, 6, on ? palette::kBright : rail);
  }
}

void PressStart::DrawLogo(Ui& ui, float t, float centre, float S, float logo_y, float gdx) {
  const Image* logo = ui.GetImage("Textures\\UserInterface\\N+Logo.png");
  const float ox = centre - (kLogoLeft + kLogoRight) * 0.5f * S + gdx, oy = logo_y - kLogoTop * S;
  auto X = [&](float u) { return ox + u * S; };
  auto Y = [&](float v) { return oy + v * S; };
  // A piece of the texture at its place, moved by (dx, dy) texture pixels;
  // `reveal` shows the bottom part of it only (0..1).
  auto piece = [&](const TexRect& r, float dx, float dy, float alpha, float reveal = 1) {
    if (alpha <= 0 || reveal <= 0) return;
    const float top = r.y1 - (r.y1 - r.y0) * reveal;
    if (logo)
      ui.Sprite(logo, X(r.x0 + dx), Y(top + dy), (r.x1 - r.x0) * S, (r.y1 - top) * S, {1, 1, 1, alpha}, r.x0 / 128,
                top / 128, r.x1 / 128, r.y1 / 128);
    else
      ui.Rect(X(r.x0 + dx), Y(top + dy), (r.x1 - r.x0) * S, (r.y1 - top) * S, WithAlpha(palette::kYellow, alpha));
  };
  auto block = [&](float x0, float y0, float x1, float y1, Colour c) {
    ui.Rect(X(x0), Y(y0), (x1 - x0) * S, (y1 - y0) * S, c);
  };

  // The "n": its legs rise, then its top slides in.
  const float legs = EaseOut(Phase01(t, 0.35, 0.4));
  const float top = EaseOut(Phase01(t, 0.6, 0.3));
  piece(kNLegs, 0, 0, legs > 0 ? 1.0f : 0.0f, legs);
  piece(kNTop, -(1 - top) * 30, 0, top);

  // The brackets: out from where the hash goes.
  const float br = Phase01(t, 0.85, 0.45);
  if (br > 0) {
    const float e = EaseOutBack(br), a = Clamp01(br * 3);
    const float mid = kHashX + 24;
    const float lx = mid - 11 + (kOpenX - (mid - 11)) * e, rx = mid - 11 + (kCloseX - (mid - 11)) * e;
    const Colour y = WithAlpha(palette::kYellow, a);
    // "(" : a bar with its caps stepped out; ")" the same, mirrored.
    block(lx + 8, 30, lx + 22, 44, y), block(lx, 40, lx + 14, 102, y), block(lx + 8, 98, lx + 22, 112, y);
    block(rx, 30, rx + 14, 44, y), block(rx + 8, 40, rx + 22, 102, y), block(rx, 98, rx + 14, 112, y);
  }

  // The hash: a glitchy pop in, and now and then a flicker after.
  const float hp = Phase01(t, 1.1, 0.35);
  if (hp > 0) {
    const double tick = std::floor(t * 30);
    uint32_t seed = uint32_t(tick) * 2654435761u;
    auto jitter = [&]() { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return float(seed % 1000) / 500.0f - 1; };
    const double idle = std::fmod(t - kRevealEnd, 3.7);
    const bool glitch = hp < 1 || (t > kRevealEnd && idle > 0 && idle < 0.18);
    const float s = 1 + (1 - EaseOut(hp)) * 0.9f;
    const float cx = kHashX + 24, cy = 78;
    auto hash = [&](float dx, float dy, Colour c) {
      // Two slanted uprights, two bars; strokes 10.
      auto P = [&](float u, float v, float& x, float& y) { x = X(cx + (u - 24) * s + dx), y = Y(cy + (v - 32) * s + dy); };
      float ax, ay, bx, by, qx, qy, dx2, dy2;
      for (float u : {12.0f, 30.0f}) {
        P(u + 6, 0, ax, ay), P(u + 16, 0, bx, by), P(u + 6, 64, qx, qy), P(u - 4, 64, dx2, dy2);
        Quad(ui, ax, ay, bx, by, qx, qy, dx2, dy2, c);
      }
      for (float v : {16.0f, 38.0f}) {
        P(0, v, ax, ay), P(48, v + 10, qx, qy);
        ui.Rect(ax, ay, qx - ax, qy - ay, c);
      }
    };
    const float a = Clamp01(hp * 4);
    if (glitch) {
      hash(jitter() * 3 - 2, jitter() * 2, {0.0f, 0.85f, 1.0f, 0.55f * a});
      hash(jitter() * 3 + 2, jitter() * 2, {1.0f, 0.2f, 0.6f, 0.55f * a});
      hash(jitter() * 1.5f, 0, WithAlpha(palette::kBright, a));
    } else {
      hash(0, 0, palette::kBright);
    }
  }

  // The "+": drops in from above, bouncing.
  const float pp = Phase01(t, 1.35, 0.55);
  if (pp > 0) {
    const float dy = -(1 - EaseOutBounce(pp)) * 150;
    piece(kPlusTop, kPlusShift, dy, 1), piece(kPlusBar, kPlusShift, dy, 1), piece(kPlusBottom, kPlusShift, dy, 1);
  }
}

// The circuitry: buses of parallel traces out of OVERCLOCKED's ends (when
// there is room) and down to the start box, bent at 45 degrees, ending in
// pads; drawn out after the word types, then pulses (with fading tails) run
// along them and light the pads they reach.
void PressStart::DrawCircuit(Ui& ui, float t, const TitleLayout& L, float wl, float wr, float box_w, float gdx) {
  const float grow = EaseOut(Phase01(t, 2.5, 0.8));
  if (grow <= 0) return;
  wl += gdx, wr += gdx;
  const float centre = L.centre + gdx;
  const float y = L.word_y - 12 * L.word_scale / 1.8f;
  const Colour gold = palette::kYellow, dim = Colour::Rgb(150, 122, 20), pad_dark = palette::kDark;
  struct Trace { Path path; float w; Colour c; float speed, phase; };
  std::vector<Trace> traces;
  for (float side : {-1.0f, 1.0f}) {
    const float ex = side < 0 ? wl - 12 : wr + 12;
    auto X = [&](float d) { return ex + side * d; };
    const float R = L.reach;
    if (R >= 60) {
      // Upper bus: three traces, out level, up 45 degrees, out again.
      for (int i = 0; i < 3; ++i) {
        const float o = float(i) * 9;
        Path p;
        p.p = {{X(0), y - o}, {X(R * 0.22f + o * 0.4f), y - o}, {X(R * 0.22f + o * 0.4f + 26), y - o - 26},
               {X(R * (0.62f + 0.13f * i)), y - o - 26}};
        traces.push_back({p, i == 1 ? 4.0f : 3.0f, i == 1 ? gold : dim, 210.0f + 30 * i, 0.4f * i + (side > 0 ? 0.9f : 0)});
      }
      // Lower bus: two traces, out, down 45 degrees, out to the edge.
      for (int i = 0; i < 2; ++i) {
        const float o = float(i) * 10;
        Path p;
        p.p = {{X(0), y + 12 + o}, {X(R * 0.35f - o), y + 12 + o}, {X(R * 0.35f - o + 40 + o), y + 52 + o * 2},
               {X(R * (0.8f + 0.2f * i)), y + 52 + o * 2}};
        traces.push_back({p, 3, i == 0 ? gold : dim, 260.0f - 40 * i, 1.3f + 0.5f * i + (side > 0 ? 0.3f : 0)});
      }
    }
    // Down to the start box: from under the word to the box's header.
    {
      const float bx = centre + side * (box_w * 0.5f - 46 * L.box_scale);
      const float sx = L.small ? (side < 0 ? wl + 16 : wr - 16) : centre + side * 120;
      const float y0 = y + 26 * L.word_scale / 1.8f;
      Path p;
      const float drop = std::max(20.0f, L.box_y - y0 - 6);
      const float jog = std::min(std::fabs(bx - sx), drop * 0.5f) * (bx > sx ? 1.0f : -1.0f) * side;
      p.p = {{sx, y0}, {sx, y0 + (drop - std::fabs(jog)) * 0.5f}, {sx + side * jog, y0 + (drop - std::fabs(jog)) * 0.5f + std::fabs(jog)},
             {sx + side * jog, L.box_y - 4}};
      traces.push_back({p, 3, gold, 180, 0.7f + (side > 0 ? 0.45f : 0)});
    }
  }
  {  // An underline joining them.
    Path p;
    p.p = {{wl - 12, y + 20 * L.word_scale / 1.8f}, {wr + 12, y + 20 * L.word_scale / 1.8f}};
    traces.push_back({p, 2, dim, 0, 0});
  }
  const float live = float(t - 3.3);
  for (const Trace& tr : traces) tr.path.Stroke(ui, 0, tr.path.Length() * grow, tr.w, tr.c);
  for (const Trace& tr : traces) {
    if (tr.speed <= 0) continue;
    const float total = tr.path.Length();
    float x, y2, dx, dy;
    tr.path.At(total * grow, x, y2, dx, dy);
    // The pad at the end: lit as a pulse arrives.
    const float cycle = total / tr.speed + 1.4f;
    const float u = live > 0 ? float(std::fmod(live + tr.phase * cycle, cycle)) : -1;
    const float lit = u >= 0 ? Clamp01(1 - std::fabs(u - total / tr.speed) / 0.25f) : 0;
    if (grow >= 1) {
      ui.Rect(x - 7, y2 - 7, 14, 14, Mix(tr.c, palette::kBright, lit));
      ui.Rect(x - 3, y2 - 3, 6, 6, Mix(pad_dark, palette::kYellow, lit));
    }
    // The pulse and its tail.
    if (grow >= 1 && u >= 0 && u * tr.speed <= total) {
      for (int k = 3; k >= 0; --k) {
        float px, py, ddx, ddy;
        if (u * tr.speed - k * 9.0f < 0) continue;
        tr.path.At(u * tr.speed - k * 9.0f, px, py, ddx, ddy);
        const float sz = k == 0 ? 8 : 6 - k;
        ui.Rect(px - sz * 0.5f, py - sz * 0.5f, sz, sz, WithAlpha(k == 0 ? palette::kBright : palette::kYellow, 1 - k * 0.25f));
      }
    }
  }
  if (grow > 0.15f && L.reach >= 60)  // pads where the buses leave the word
    for (float side : {-1.0f, 1.0f}) {
      const float ex = side < 0 ? wl - 12 : wr + 12;
      ui.Rect(ex - 5, y - 23, 10, 38, palette::kDark);
      ui.Rect(ex - 3, y - 21, 6, 34, dim);
    }
}

// The title: logo, OVERCLOCKED, circuitry and the start box, moved by dx
// (a glitch's band).
void PressStart::DrawTitle(Ui& ui, float t, const TitleLayout& L, float dx) {
  const Font* big = ui.GetFont("Loc\\English\\uni 05_53_s24", -2.0f);
  const Font* small = ui.GetFont("Loc\\English\\uni 05_53_s12", -1.0f);
  DrawLogo(ui, t, L.centre, L.logo_scale, L.logo_y, dx);

  // OVERCLOCKED, typed out under the logo, letter by letter.
  constexpr const char* kWord = "OVERCLOCKED";
  constexpr int kLetters = 11;
  float word_w = 0;
  if (big) {
    for (int i = 0; i < kLetters; ++i) word_w += big->Measure(std::string_view(kWord + i, 1), L.word_scale) + L.word_track;
    word_w -= L.word_track;
  }
  const float wl = L.centre - word_w * 0.5f, wr = L.centre + word_w * 0.5f;
  const double type_at = 1.9, per = 0.065;
  if (big && t > type_at) {
    float x = wl + dx;
    const int shown = std::min(kLetters, int((t - type_at) / per) + 1);
    for (int i = 0; i < shown; ++i) {
      const float age = float(t - type_at - i * per);
      const Colour c = Mix(palette::kYellow, palette::kBright, Clamp01(age / 0.35f));
      ui.Text(big, std::string_view(kWord + i, 1), x, L.word_y, c, 0, L.word_scale);
      x += big->Measure(std::string_view(kWord + i, 1), L.word_scale) + L.word_track;
    }
    // A cursor while it types, gone once the traces are out.
    if (t < kRevealEnd && std::fmod(t, 0.3) < 0.18) ui.Rect(x + 2, L.word_y - 4, 22, 6, palette::kYellow);
  }

  // PRESS START, in the game's start box; it rises in, then blinks.
  const float box_w = 517 * L.box_scale, box_h = 120 * L.box_scale;
  DrawCircuit(ui, t, L, wl, wr, box_w, dx);
  const float sb = Phase01(t, 2.9, 0.45);
  if (sb > 0) {
    const Image* box = ui.GetImage("Textures\\UserInterface\\StartBox.png");
    const Image* glyphs = ui.GetImage("Textures\\CustomGlyphs.png");
    const float bx = L.centre - box_w * 0.5f + dx, by = L.box_y + (1 - EaseOutBack(sb)) * 320;
    if (box) ui.Sprite(box, bx, by, box_w, box_h);
    else ui.Rect(bx, by, box_w, box_h, palette::kDark);
    if (small && !L.small) ui.Text(small, "PLAYER ONE", bx + 44, by + 24, palette::kText);
    const bool on = t < kRevealEnd || std::fmod(t - kRevealEnd, 1.1) < 0.8;
    if (big && on) {
      const float ts = L.small ? 0.95f : 1.6f;
      const float tw = big->Measure("PRESS START", ts), gw = L.small ? 26 : 40, total = gw + 10 + tw;
      const float body = 37 * L.box_scale, gx = L.centre + dx - total * 0.5f, gy = by + body + (box_h - body - 5 * L.box_scale - gw) * 0.5f;
      if (glyphs)
        ui.Sprite(glyphs, gx, gy, gw, gw, {1, 1, 1, 1}, 0, 0, 24.0f / glyphs->width, 24.0f / glyphs->height);
      ui.Text(big, "PRESS START", gx + gw + 10, gy + gw * 0.5f + 12 * ts, palette::kYellow, 0, ts);
    }
  }
}

// Glitching a group in or out: horizontal bands of it torn sideways (drawn
// each through its own scissor), some missing, colour noise over it, and now
// and then the whole of it dropping out for a moment. amount: 0 whole, 1 gone.
void PressStart::Glitch(Ui& ui, float amount, float t, const float b[4], const std::function<void(float)>& draw) {
  if (amount >= 1) return;
  if (amount <= 0) { draw(0); return; }
  uint32_t seed = (uint32_t(std::floor(t * 24)) + 1) * 2654435761u ^ uint32_t(b[0] * 31);
  auto rnd = [&]() { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return float(seed % 10000) / 10000.0f; };
  auto& r = gfx::Renderer::Get();
  if (rnd() >= amount * 0.4f) {
    for (float y = b[1]; y < b[3];) {
      const float h = 5 + rnd() * 38;
      const float tear = rnd() < 0.6f ? (rnd() - 0.5f) * 2 * amount * 110 : (rnd() - 0.5f) * 8 * amount;
      if (rnd() >= amount * 0.55f) {
        ui.Flush();
        const int32_t rect[4] = {0, int32_t(y), 1280, int32_t(std::min(b[3], y + h))};
        r.SetViewport(0, 0, 1280, 720, 0, 1, rect);
        draw(tear);
      }
      y += h;
    }
    ui.Flush();
    r.SetViewport(0, 0, 1280, 720);
  }
  const Colour noise[] = {palette::kYellow, palette::kBright, {0.0f, 0.85f, 1.0f, 1}, {1.0f, 0.2f, 0.6f, 1}, palette::kDark};
  const int n = int(4 + amount * 22);
  for (int i = 0; i < n; ++i) {
    const float x = b[0] + rnd() * (b[2] - b[0]), y = b[1] + rnd() * (b[3] - b[1]);
    const float w = 6 + rnd() * 90 * (0.4f + amount), h = 2 + rnd() * 9;
    ui.Rect(x - w * 0.5f, y, w, h, WithAlpha(noise[std::min(4, int(rnd() * 5))], 0.85f));
  }
}

void PressStart::Draw() {
  std::lock_guard lock(mutex_);
  const Phase ph = phase_;
  if (ph == Phase::kWaiting) return;
  auto& r = gfx::Renderer::Get();
  const double now = Now();
  if (ph == Phase::kDone) {  // the menu, out of black
    const float fade = 1 - float((now - done_at_) / kMenuFade);
    if (fade <= 0) return;
    r.SetRenderTarget(nullptr);
    r.SetViewport(0, 0, 1280, 720);
    ui_.Begin();
    ui_.Rect(0, 0, 1280, 720, {0, 0, 0, fade});
    ui_.Flush();
    return;
  }
  r.SetRenderTarget(nullptr);
  r.SetViewport(0, 0, 1280, 720);
  Ui& ui = ui_;
  ui.Begin();
  if (backdrop_frame_ != frame_) DrawBackdropLocked(ui);  // no demo drawn this frame
  const float t = float(now - shown_at_);
  const float s = FrameZoom();
  const float away = ColumnAway(s), door = DoorOpen(s);
  const bool moving = now - zoom_at_ < kZoomTime;
  const Font* small = ui.GetFont("Loc\\English\\uni 05_53_s12", -1.0f);

  // The column's left sidebar slides with it; the large demo's door edge with
  // it; the right one is the frame both close against.
  const float column_left = kColumnX - kSide + away * (kPanelW + 2 * kSide + 40);
  if (column_left < 1280) DrawSidebar(ui, column_left, t, 0, 1, moving && s < 0.5f ? 3.0f : 1.0f);
  const float door_left = LargeLeft(door) - kSide;
  if (door_left < 1280 && (s > 0 || view_ == View::kFull)) DrawSidebar(ui, door_left, t, -1, 0, moving ? 3.0f : 1.0f);
  DrawSidebar(ui, 1280 - kSide, t, 0, 1, 1);
  for (int i = 0; i < 10; ++i) ui.Rect(0, 720 - (i + 1) * 18.0f, 1280, 18, {0, 0, 0, 0.3f * (1 - i / 10.0f)});

  // The big title, at the left of the column; the small one at the left of a large demo.
  const float big_area = kColumnX - kSide, small_area = std::max(200.0f, LargeLeft(1) - kSide);
  const TitleLayout big_title = {big_area * 0.5f, 2.2f, 52, 1.8f, 9, 52 + 82 * 2.2f + 58, 418, 1.0f, 150, false};
  const float ss = std::min(1.05f, (small_area - 30) / 238.0f);
  const TitleLayout small_title = {small_area * 0.5f, ss, 64, 0.9f, 4, 64 + 82 * ss + 40, 616, std::min(0.52f, (small_area - 24) / 517.0f), 0, true};
  const float bg = BigGlitch(s), sg = SmallGlitch(s);
  if (bg < 1) {
    // Its band: dark, soft above and below.
    const float a = 0.86f * EaseOut(Phase01(t, 0.15, 0.5)) * (1 - bg);
    const float y0 = 30, y1 = big_title.word_y + 84, bw = big_area;
    ui.Rect(0, y0, bw, y1 - y0, WithAlpha(palette::kDark, a));
    for (int i = 0; i < 8; ++i) {
      const float f = a * (1 - (i + 1) / 9.0f);
      ui.Rect(0, y0 - (i + 1) * 4.0f, bw, 4, WithAlpha(palette::kDark, f));
      ui.Rect(0, y1 + i * 4.0f, bw, 4, WithAlpha(palette::kDark, f));
    }
    const float bounds[4] = {0, 20, big_area, 560};
    Glitch(ui, bg, t, bounds, [&](float dx) { DrawTitle(ui, t, big_title, dx); });
    if (small && t > kRevealEnd - 0.4 && bg <= 0)
      ui.Text(small, "STATICALLY RECOMPILED FOR PC", big_area - 20, 708, WithAlpha(palette::kText, Phase01(t, kRevealEnd - 0.4, 0.6)), 2);
  }
  if (sg < 1) {
    // Its plate: the strip at the left of the large demo, darkened.
    ui.Rect(0, 0, small_area, 720, WithAlpha(palette::kDark, 0.72f * (1 - sg)));
    const float bounds[4] = {0, 30, small_area, 700};
    Glitch(ui, sg, t + 0.5f, bounds, [&](float dx) { DrawTitle(ui, std::max(t, 6.0f), small_title, dx); });
    if (small && sg <= 0) ui.Text(small, "RECOMPILED FOR PC", small_area * 0.5f, 708, palette::kText, 1);
  }

  // In from black; out through black.
  if (t < kFadeIn) ui.Rect(0, 0, 1280, 720, {0, 0, 0, 1 - float(t / kFadeIn)});
  if (ph == Phase::kLeaving) ui.Rect(0, 0, 1280, 720, {0, 0, 0, Clamp01(float((now - leave_at_) / kLeave))});
  ui.Flush();
}

}  // namespace nplus::mods
