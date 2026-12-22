#include "mods/achievements_page.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

#include <rex/filesystem/xdbf.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/xam/achievement_manager.h>

#include "d3d/engine_bridge.h"
#include "gfx/renderer.h"
#include "mods/data_patch.h"
#include "mods/guest.h"
#include "mods/press_start.h"
#include "mods/replays.h"
#include "mods/settings_pages.h"
#include "mods/trailer_mode.h"

namespace nplus::mods {

namespace {

// Layout, in the game's 1280x720 UI space (the Settings panel's proportions).
constexpr float kPanelX = 210, kPanelY = 46, kPanelW = 860, kPanelH = 556;
constexpr float kHeaderH = 36, kBorder = 4;
constexpr float kRowH = 76, kRowGap = 6;
constexpr int kRowsVisible = 6;
constexpr float kListX = kPanelX + kBorder + 16, kListY = kPanelY + kHeaderH + 14;
constexpr float kListW = kPanelW - 2 * kBorder - 32 - 16;  // room for the scroll bar

// Controller buttons (XINPUT_GAMEPAD).
constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kBack = 0x0020, kB = 0x2000;

// Cells in ButtonIcons.png (the main menu's item icons, 47 x 32 grid).
struct Cell { float x, y, w, h; };
constexpr Cell kIconTrophy = {189, 0, 45, 31}, kIconLock = {424, 0, 45, 31}, kIconCheck = {1, 32, 45, 31};
// Controller glyphs in CustomGlyphs.png.
constexpr Cell kGlyphB = {25, 0, 24, 24}, kGlyphLS = {151, 0, 23, 24};

std::string Date(uint64_t filetime) {
  if (!filetime) return {};
  const time_t t = time_t(filetime / 10000000ull - 11644473600ull);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
  return buf;
}

std::string Upper(std::string s) {
  for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

AchievementsPage& AchievementsPage::Get() {
  static AchievementsPage page;
  return page;
}

void AchievementsPage::LoadEntries() {
  std::vector<Entry> entries;
  if (title_) {
    auto& manager = title_->GetAchievementManager();
    const auto xdbf = title_->GetTitleXDBF();
    for (const auto& a : manager.ListAchievements()) {
      Entry e;
      e.name = a.label;
      e.unlocked = manager.IsUnlocked(a.id);
      e.description = e.unlocked || a.unachieved_description.empty() ? a.description : a.unachieved_description;
      e.gamerscore = a.gamerscore;
      e.unlock_time = manager.GetUnlockTime(a.id).value_or(0);
      if (xdbf && xdbf->IsValid() && a.image_id) {
        e.icon = "achievement_" + std::to_string(a.image_id);
        std::lock_guard lock(mutex_);
        if (!ui_.HasFile(e.icon)) {
          const auto block = xdbf->GetEntry(rex::filesystem::XDBFSection::kImage, a.image_id);
          if (block) ui_.AddFile(e.icon, std::vector<uint8_t>(block.buffer, block.buffer + block.size));
          else e.icon.clear();
        }
      }
      entries.push_back(std::move(e));
    }
  }
  std::lock_guard lock(mutex_);
  entries_ = std::move(entries);
}

void AchievementsPage::Move(int delta) {
  if (entries_.empty()) return;
  selected_ = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
  if (selected_ < scroll_) scroll_ = selected_;
  if (selected_ >= scroll_ + kRowsVisible) scroll_ = selected_ - kRowsVisible + 1;
}

bool AchievementsPage::OnPadState(uint16_t buttons, int16_t stick_y) {
  std::lock_guard lock(mutex_);
  if (!open_) {
    // After closing, keep the pad idle for the game until B is let go, so the
    // press that closed the page does not also back out of the main menu.
    if (close_guard_) {
      if (buttons & (kB | kBack)) return true;
      close_guard_ = 0;
    }
    return false;
  }
  const uint16_t pressed = buttons & ~held_;
  held_ = buttons;
  if (pressed & (kB | kBack)) {
    open_ = false;
    close_guard_ = 1;
    return true;
  }
  int dir = 0;
  if ((buttons & kUp) || stick_y > 16000) dir = -1;
  if ((buttons & kDown) || stick_y < -16000) dir = 1;
  if (dir == 0) {
    repeat_dir_ = 0;
  } else if (dir != repeat_dir_) {
    repeat_dir_ = dir, repeat_ticks_ = 0;
    Move(dir);
  } else if (++repeat_ticks_ > 18 && repeat_ticks_ % 5 == 0) {
    Move(dir);  // held: repeat after a short delay, like the game's lists
  }
  return true;
}

void AchievementsPage::Draw() {
  std::lock_guard lock(mutex_);
  if (!open_) return;
  auto& r = gfx::Renderer::Get();
  r.SetRenderTarget(nullptr);
  r.SetViewport(0, 0, 1280, 720);

  Ui& ui = ui_;
  const Font* big = ui.GetFont("Loc\\English\\uni 05_53_s24", -2.0f);
  const Font* small = ui.GetFont("Loc\\English\\uni 05_53_s12", -1.0f);
  const Image* icons = ui.GetImage("Textures\\UserInterface\\ButtonIcons.png");
  const Image* glyphs = ui.GetImage("Textures\\CustomGlyphs.png");
  const Image* logo = ui.GetImage("Textures\\UserInterface\\N+Logo.png");
  auto cell = [&](const Image* img, const Cell& c, float x, float y, float w, float h, Colour tint) {
    if (!img) return;
    ui.Sprite(img, x, y, w, h, tint, c.x / img->width, c.y / img->height, (c.x + c.w) / img->width,
              (c.y + c.h) / img->height);
  };

  ui.Begin();
  // Dim the menu behind, as the game's dialogs do.
  ui.Rect(0, 0, 1280, 720, {0, 0, 0, 0.55f});

  // Panel: dark frame and header, lighter body.
  // The game's panel, with its header art.
  DrawGamePanel(ui, ui.GetImage("Textures\\UserInterface\\PanelTop.png"), big, kPanelX, kPanelY, kPanelW, kPanelH,
                "ACHIEVEMENTS");

  uint32_t unlocked = 0, score = 0, total = 0;
  for (const Entry& e : entries_) {
    total += e.gamerscore;
    if (e.unlocked) ++unlocked, score += e.gamerscore;
  }
  char summary[64];
  std::snprintf(summary, sizeof(summary), "%u/%zu   %u/%uG", unlocked, entries_.size(), score, total);
  ui.Text(big, summary, kPanelX + kPanelW - 236, kPanelY + 29, palette::kText, 2);

  if (entries_.empty()) {
    ui.Text(big, "No achievements found.", 640, kListY + 60, palette::kText, 1);
  }
  for (int i = 0; i < kRowsVisible && scroll_ + i < int(entries_.size()); ++i) {
    const Entry& e = entries_[size_t(scroll_ + i)];
    const bool sel = scroll_ + i == selected_;
    const float y = kListY + i * (kRowH + kRowGap);
    const Colour bg = sel ? palette::kYellow : palette::kDark;
    const Colour title = sel ? palette::kBody : (e.unlocked ? palette::kBright : palette::kText);
    const Colour body = sel ? palette::kDark : palette::kText;
    ui.Rect(kListX, y, kListW, kRowH, bg);
    // Icon, dimmed while locked.
    const Image* icon = e.icon.empty() ? nullptr : ui.GetImage(e.icon);
    if (icon) {
      ui.Sprite(icon, kListX + 6, y + 6, 64, 64, e.unlocked ? Colour{1, 1, 1, 1} : Colour{0.45f, 0.45f, 0.45f, 1});
    } else {
      cell(icons, kIconTrophy, kListX + 16, y + 22, 45, 31, {1, 1, 1, 1});
    }
    const float tx = kListX + 84, right = kListX + kListW - 14;
    char gs[16];
    std::snprintf(gs, sizeof(gs), "%uG", e.gamerscore);
    ui.Text(big, gs, right, y + 32, title, 2);
    const float name_room = right - tx - big->Measure(gs) - 24;
    std::string name = Upper(e.name);
    while (!name.empty() && big && big->Measure(name) > name_room) name.pop_back();
    ui.Text(big, name, tx, y + 32, title);
    // Description, then the unlock date or a lock on the right.
    const std::string status = e.unlocked ? Date(e.unlock_time) : std::string();
    const float status_w = e.unlocked ? (small ? small->Measure(status) : 0) + 50 : 52;
    ui.TextWrapped(big, e.description, tx, y + 64, right - tx - status_w, 30, body, 1);
    if (e.unlocked) {
      cell(icons, kIconCheck, right - 34, y + 42, 34, 24, {1, 1, 1, 1});
      if (!status.empty()) ui.Text(small, status, right - 42, y + 61, body, 2);
    } else {
      cell(icons, kIconLock, right - 34, y + 42, 34, 24, {1, 1, 1, 1});
    }
  }

  // Scroll bar.
  if (int(entries_.size()) > kRowsVisible) {
    const float track_x = kPanelX + kPanelW - kBorder - 22, track_y = kListY, track_h = kRowsVisible * (kRowH + kRowGap) - kRowGap;
    ui.Rect(track_x, track_y, 8, track_h, palette::kDark);
    const float frac = float(kRowsVisible) / float(entries_.size());
    const float pos = float(scroll_) / float(entries_.size() - kRowsVisible);
    ui.Rect(track_x, track_y + (track_h - track_h * frac) * pos, 8, track_h * frac, palette::kText);
  }

  // Help bar, as on every screen: logo, help text, button hints.
  ui.Rect(0, 612, 1280, 108, palette::kDark);
  if (logo) ui.Sprite(logo, 59, 597, 102.4f, 102.4f);
  ui.Text(big, "Scroll through your achievements.", 170, 645, palette::kText);
  cell(glyphs, kGlyphLS, 980, 618, 34, 34, {1, 1, 1, 1});
  ui.Text(big, "Scroll", 1028, 645, palette::kText);
  cell(glyphs, kGlyphB, 980, 652, 34, 34, {1, 1, 1, 1});
  ui.Text(big, "Back", 1028, 679, palette::kText);
  ui.Flush();
}

}  // namespace nplus::mods

// ---------------------------------------------------------------- hooks

namespace {
using namespace nplus::mods;
}

REX_EXTERN(sub_822A1C40);  // FSManager: zip entry lookup (this, path, &data, &size)
REX_EXTERN(__imp__sub_82313188);
REX_EXTERN(__imp__sub_823147C0);

// XShowAchievementsUI(user): open the page (native renderer only; the Xenos
// fallback keeps the original, which does nothing here).
REX_HOOK_RAW(sub_82313188) {
  if (!nplus::d3d::EngineBridge::Get().Native()) {
    __imp__sub_82313188(ctx, base);
    return;
  }
  {
    GuestCall call(ctx, base, 512);
    const uint32_t scratch = call.Scratch();
    const uint32_t fsmgr = Ld32(base, 0x8277A8CC);
    AchievementsPage::Get().Open([&](const std::string& path) {
      std::vector<uint8_t> out;
      if (!fsmgr || path.size() > 400) return out;
      std::memcpy(base + scratch + 16, path.c_str(), path.size() + 1);
      St32(base, scratch, 0), St32(base, scratch + 4, 0);
      const uint32_t ok = call.Call(sub_822A1C40, fsmgr, scratch + 16, scratch, scratch + 4);
      const uint32_t data = Ld32(base, scratch), size = Ld32(base, scratch + 4);
      if ((ok & 0xFF) && data && size && size < (16u << 20)) out.assign(base + data, base + data + size);
      else REXLOG_WARN("nplus mods: {} not found for the achievements page", path);
      return out;
    });
  }
  ctx.r3.u64 = 0;  // ERROR_SUCCESS
}

// XInputGetState(user, state): the page takes the controller while it is open.
REX_HOOK_RAW(sub_823147C0) {
  const uint32_t state = ctx.r4.u32;
  __imp__sub_823147C0(ctx, base);
  if (ctx.r3.u32 != 0 || !state) return;
  // X_INPUT_STATE: u32 packet, then XINPUT_GAMEPAD (u16 buttons, u8 LT, u8 RT, s16 LX, LY, RX, RY).
  const uint32_t w0 = Ld32(base, state + 4), w1 = Ld32(base, state + 8), w2 = Ld32(base, state + 12);
  nplus::mods::PadReading pad;
  pad.buttons = uint16_t(w0 >> 16);
  pad.left_trigger = uint8_t(w0 >> 8), pad.right_trigger = uint8_t(w0);
  pad.lx = int16_t(w1 >> 16), pad.ly = int16_t(w1 & 0xFFFF);
  pad.rx = int16_t(w2 >> 16), pad.ry = int16_t(w2 & 0xFFFF);
  // The press start screen: its files (read here, on the game thread), and the controller while it shows.
  auto& press_start = nplus::mods::PressStart::Get();
  auto& trailer = nplus::mods::TrailerMode::Get();
  const bool press_files = press_start.WantsFiles(), trailer_files = trailer.WantsFiles();
  if ((press_files || trailer_files) && nplus::d3d::EngineBridge::Get().Native()) {
    const uint32_t fsmgr = Ld32(base, 0x8277A8CC);
    if (fsmgr) {
      GuestCall call(ctx, base, 512);
      const uint32_t scratch = call.Scratch();
      auto read_file = [&](const std::string& path) {
        std::vector<uint8_t> out;
        if (path.size() > 400) return out;
        std::memcpy(base + scratch + 16, path.c_str(), path.size() + 1);
        St32(base, scratch, 0), St32(base, scratch + 4, 0);
        const uint32_t ok = call.Call(sub_822A1C40, fsmgr, scratch + 16, scratch, scratch + 4);
        const uint32_t data = Ld32(base, scratch), size = Ld32(base, scratch + 4);
        if ((ok & 0xFF) && data && size && size < (16u << 20)) out.assign(base + data, base + data + size);
        return out;
      };
      if (press_files) press_start.LoadFiles(read_file);
      if (trailer_files) trailer.LoadFiles(read_file);
    }
  }
  if (press_start.OnPad(pad.buttons)) {
    std::memset(base + state + 4, 0, 12);
    return;
  }
  // Trailer mode (Dev Options): the triggers switch looks instead of jumping (trailer_mode.cpp).
  if (trailer.OnPad(ctx, base, pad.buttons, pad.left_trigger, pad.right_trigger)) base[state + 6] = base[state + 7] = 0;
  nplus::mods::Replays::Get().OnPadButtons(pad.buttons);  // Y on "level complete": the replay (replays.cpp)
  // The settings pages and the achievements page take the controller while they are open.
  if (nplus::mods::SettingsPages::Get().OnPadState(pad) || AchievementsPage::Get().OnPadState(pad.buttons, pad.ly))
    std::memset(base + state + 4, 0, 12);
}
