#include "mods/achievement_toast.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>

#include <rex/filesystem/xdbf.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/utility.h>
#include <rex/xam/achievement_manager.h>

#include "gfx/renderer.h"

namespace nplus::mods {

namespace {

// Layout, in the game's 1280x720 UI space: bottom centre, clear of the
// help bar's text.
constexpr float kW = 600, kH = 100, kX = (1280 - kW) / 2, kRestY = 720 - 34 - kH;
constexpr float kHeaderH = 34, kBorder = 4, kCut = 18;
// Timing, in seconds: slide in, stay, slide out.
constexpr float kIn = 0.4f, kHold = 5.0f, kOut = 0.3f;

// The trophy in ButtonIcons.png (the main menu's ACHIEVEMENTS icon).
constexpr float kTrophyX = 189, kTrophyY = 0, kTrophyW = 45, kTrophyH = 31;

std::string Upper(std::string s) {
  for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

// Shortens text with "..." to fit a width.
std::string Fit(const Font* font, std::string text, float width) {
  if (!font || font->Measure(text) <= width) return text;
  while (!text.empty() && font->Measure(text + "...") > width) text.pop_back();
  while (!text.empty() && text.back() == ' ') text.pop_back();
  return text + "...";
}

// Overshoots a little, then settles (an easing curve).
float EaseOutBack(float t) {
  const float c1 = 1.4f, c3 = c1 + 1;
  return 1 + c3 * std::pow(t - 1, 3.0f) + c1 * std::pow(t - 1, 2.0f);
}

rex::ScopeGuard* g_registration = nullptr;  // kept for the life of the process

}  // namespace

AchievementToast& AchievementToast::Get() {
  static AchievementToast toast;
  return toast;
}

void AchievementToast::Start(rex::kernel::TitleRuntime* title) {
  title_ = title;
  if (!title || g_registration) return;
  g_registration = new rex::ScopeGuard(title->GetAchievementManager().RegisterNotificationCallback(
      [this](const rex::xam::AchievementEvent& event) {
        const auto& a = event.achievement;
        Show(a.label, a.description, a.gamerscore, a.image_id);
      }));
}

void AchievementToast::AddFile(const std::string& name, std::vector<uint8_t> data) {
  std::lock_guard lock(mutex_);
  ui_.AddFile(name, std::move(data));
}

void AchievementToast::Show(const std::string& name, const std::string& description, uint32_t gamerscore,
                            uint32_t image_id) {
  Toast t;
  t.name = name, t.description = description, t.gamerscore = gamerscore;
  // The achievement's picture, from the title's own data.
  if (title_ && image_id) {
    const std::string icon = "achievement_" + std::to_string(image_id);
    bool have = false;
    {
      std::lock_guard lock(mutex_);
      have = ui_.HasFile(icon);
    }
    if (!have) {
      const auto xdbf = title_->GetTitleXDBF();
      if (xdbf && xdbf->IsValid()) {
        const auto block = xdbf->GetEntry(rex::filesystem::XDBFSection::kImage, image_id);
        if (block) {
          std::lock_guard lock(mutex_);
          ui_.AddFile(icon, std::vector<uint8_t>(block.buffer, block.buffer + block.size));
          have = true;
        }
      }
    }
    if (have) t.icon = icon;
  }
  REXLOG_INFO("nplus mods: achievement pop-up: {}", name);
  std::lock_guard lock(mutex_);
  queue_.push_back(std::move(t));
}

void AchievementToast::Draw() {
  std::lock_guard lock(mutex_);
  if (queue_.empty()) return;
  const auto now = Clock::now();
  if (!showing_) showing_ = true, shown_at_ = now;
  const float t = std::chrono::duration<float>(now - shown_at_).count();
  if (t > kIn + kHold + kOut) {
    queue_.pop_front();
    showing_ = false;  // the next one starts on the next frame
    return;
  }
  float y = kRestY;
  if (t < kIn) y = 720 + (kRestY - 720) * EaseOutBack(t / kIn);
  else if (t > kIn + kHold) y = kRestY + (720 - kRestY) * std::pow((t - kIn - kHold) / kOut, 2.0f);
  const Toast& toast = queue_.front();

  auto& r = gfx::Renderer::Get();
  r.SetRenderTarget(nullptr);
  r.SetViewport(0, 0, 1280, 720);
  Ui& ui = ui_;
  const Font* big = ui.GetFont("Loc\\English\\uni 05_53_s24", -2.0f);
  const Font* small = ui.GetFont("Loc\\English\\uni 05_53_s12", -1.0f);
  const Image* icons = ui.GetImage("Textures\\UserInterface\\ButtonIcons.png");
  const Image* icon = toast.icon.empty() ? nullptr : ui.GetImage(toast.icon);

  ui.Begin();
  // Shadow, then the frame with the game's cut top-right corner.
  ui.Rect(kX + 6, y + 6, kW - kCut, kH, {0, 0, 0, 0.3f});
  ui.Rect(kX + kW - kCut + 6, y + kCut + 6, kCut, kH - kCut, {0, 0, 0, 0.3f});
  ui.Rect(kX, y, kW - kCut, kH, palette::kDark);
  ui.Rect(kX + kW - kCut, y + kCut, kCut, kH - kCut, palette::kDark);
  ui.Tri(kX + kW - kCut, y, kX + kW, y + kCut, kX + kW - kCut, y + kCut, palette::kDark);

  // Header: the game's yellow "+", the title, the gamerscore with a trophy.
  const float pulse = 0.75f + 0.25f * std::cos(t * 6.0f);
  ui.Text(big, "+", kX + 12, y + 26, {palette::kYellow.r, palette::kYellow.g, palette::kYellow.b, pulse});
  ui.Text(big, "ACHIEVEMENT UNLOCKED", kX + 36, y + 26, palette::kText);
  char gs[16];
  std::snprintf(gs, sizeof(gs), "%uG", toast.gamerscore);
  const float gs_w = big ? big->Measure(gs) : 0;
  ui.Text(big, gs, kX + kW - 24, y + 26, palette::kYellow, 2);
  if (icons)
    ui.Sprite(icons, kX + kW - 24 - gs_w - 40, y + 5, 33, 23, {1, 1, 1, 1}, kTrophyX / icons->width,
              kTrophyY / icons->height, (kTrophyX + kTrophyW) / icons->width, (kTrophyY + kTrophyH) / icons->height);

  // Body: a yellow edge like a selected row, the icon in a frame, the name
  // and the description.
  const float by = y + kHeaderH, bh = kH - kHeaderH - kBorder, bx = kX + kBorder, bw = kW - 2 * kBorder;
  ui.Rect(bx, by, bw, bh, palette::kBody);
  ui.Rect(bx, by, 6, bh, palette::kYellow);
  const float is = bh - 10, ix = bx + 16, iy = by + 5;
  ui.Rect(ix - 2, iy - 2, is + 4, is + 4, palette::kDark);
  if (icon) {
    ui.Sprite(icon, ix, iy, is, is);
  } else if (icons) {
    ui.Rect(ix, iy, is, is, palette::kText);
    ui.Sprite(icons, ix + (is - 40) / 2, iy + (is - 28) / 2, 40, 28, {1, 1, 1, 1}, kTrophyX / icons->width,
              kTrophyY / icons->height, (kTrophyX + kTrophyW) / icons->width, (kTrophyY + kTrophyH) / icons->height);
  }
  const float tx = ix + is + 16, room = bx + bw - 14 - tx;
  ui.Text(big, Fit(big, Upper(toast.name), room), tx, by + 30, palette::kBright);
  ui.Text(small, Fit(small, toast.description, room), tx, by + 50, palette::kDark);

  // A glint sweeps across the body once it has arrived.
  const float sweep = (t - kIn) / 0.7f;
  if (sweep > 0 && sweep < 1) {
    const float cx = bx + (bw + 160) * sweep - 80, x0 = std::max(bx + 6, cx - 30), x1 = std::min(bx + bw, cx + 30);
    if (x1 > x0) ui.Rect(x0, by, x1 - x0, bh, {1, 1, 1, 0.14f * std::sin(sweep * 3.14159f)});
  }
  ui.Flush();
}

}  // namespace nplus::mods
