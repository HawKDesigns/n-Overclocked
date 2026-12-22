#include "mods/trailer_mode.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <rex/logging/log_category.h>

#include "gfx/renderer.h"
#include "mods/costumes.h"
#include "mods/deaths.h"
#include "mods/guest.h"
#include "mods/level_colours.h"
#include "mods/press_start.h"
#include "mods/skins.h"
#include "mods/trails.h"
#include "settings.h"

namespace nplus::mods {

namespace {

constexpr const char* kFiles[] = {"Loc\\English\\uni 05_53_s24.font", "Loc\\English\\uni 05_53_s24_0.png"};
constexpr uint8_t kTriggerThreshold = 30;  // XINPUT_GAMEPAD_TRIGGER_THRESHOLD
constexpr uint16_t kPadB = 0x2000, kPadX = 0x4000;
constexpr double kNoticeTime = 1.4;

// Themed skins with level colours that fit them (by name, both ways).
constexpr std::pair<const char*, const char*> kSkinSchemes[] = {
    {"Mummy", "SANDSTONE"},   {"Cowboy", "FRONTIER"},       {"Astronaut", "ORBIT"},  {"Pirate", "OCEAN"},
    {"Viking", "ARCTIC"},     {"Samurai", "SAKURA"},        {"Robot", "CIRCUIT BOARD"}, {"Deep-Sea Diver", "ABYSS"},
    {"Vampire", "MIDNIGHT"},  {"Scarecrow", "AUTUMN"},      {"Alien", "TOXIC"},      {"Punk Rocker", "NEON CITY"},
    {"Lumberjack", "JUNGLE"}, {"Wizard", "AURORA"},         {"Knight", "STORM"},
};

int SchemeByName(const char* name) {
  for (uint32_t i = 0; i < kLevelSchemeCount; ++i)
    if (std::strcmp(LevelSchemeAt(i).name, name) == 0) return int(i);
  return -1;
}

}  // namespace

TrailerMode& TrailerMode::Get() {
  static TrailerMode instance;
  return instance;
}

bool TrailerMode::Enabled() {
  if (enabled_ < 0) {
    enabled_ = nplus::Settings().trailer_mode.Get() ? 1 : 0;
    death_on_x_ = nplus::Settings().trailer_death_cycle.Get() == "x";
    notices_ = nplus::Settings().trailer_notices.Get();
    if (enabled_)
      REXLOG_INFO("nplus mods: trailer mode on (RT level colours/trails, LT appearances, death styles on {})",
                  death_on_x_ ? "X" : "each death");
  }
  return enabled_ == 1;
}

int TrailerMode::Cycler::Steps(uint8_t value, double dt) {
  if (value <= kTriggerThreshold) {
    held = false;
    return 0;
  }
  if (!held) {  // the press: a step at once
    held = true, acc = 0;
    return 1;
  }
  // One a second at the lightest press, four at a full one.
  const double k = double(value - kTriggerThreshold) / double(255 - kTriggerThreshold);
  acc += (1.0 + 3.0 * k) * std::min(dt, 0.25);
  int n = 0;
  while (acc >= 1.0) acc -= 1.0, ++n;
  return n;
}

// ---------------------------------------------------------------- the cycles

int TrailerMode::SkinCount() const { return int(ExtraCostumes().size() + ThemedSkins().size()); }

uint32_t TrailerMode::SkinId(int i) const {
  const int extra = int(ExtraCostumes().size());
  return i < extra ? kCostumeFirstId + uint32_t(i) : kThemedFirstId + uint32_t(i - extra);
}

std::string TrailerMode::SkinName(int i) const {
  if (i < 0) return "DEFAULT";
  const int extra = int(ExtraCostumes().size());
  std::string n = i < extra ? ExtraCostumes()[i].name : ThemedSkins()[i - extra].name;
  for (char& c : n) c = char(std::toupper(static_cast<unsigned char>(c)));
  return n;
}

void TrailerMode::StepScheme() {
  user_scheme_ = scheme_ = (scheme_ + 1) % kLevelSchemeCount;
  ++version_;
  Notice("LEVEL COLOURS", LevelSchemeAt(scheme_).name);
  // The next one, painted ahead.
  LevelColours::Get().Prepare((scheme_ + 1) % kLevelSchemeCount);
}

void TrailerMode::StepTrail() {
  do trail_ = (trail_ + 1) % kTrailStyleCount;
  while (TrailStyle(trail_) == TrailStyle::kMatchSkin);  // the skin's own comes with the skin
  user_trail_ = trail_;
  ++version_;
  Notice("TRAIL", TrailStyleName(TrailStyle(trail_)));
}

void TrailerMode::ApplySkinToSkin(int i) {
  const int extra = int(ExtraCostumes().size());
  if (i >= extra) {  // a themed skin: its own trail, and level colours if any fit
    const ThemedSkin& s = ThemedSkins()[i - extra];
    trail_ = uint32_t(s.trail);
    scheme_ = user_scheme_;
    for (const auto& [skin, scheme] : kSkinSchemes)
      if (std::strcmp(skin, s.name) == 0)
        if (const int k = SchemeByName(scheme); k >= 0) scheme_ = uint32_t(k);
  } else {  // a plain one: back to what RT last chose
    trail_ = user_trail_;
    scheme_ = user_scheme_;
  }
  ++version_;
}

void TrailerMode::StepSkin() {
  const int n = SkinCount();
  if (n == 0) return;
  skin_ = (skin_ + 1) % n;
  ApplySkinToSkin(skin_);
  skin_dirty_ = true;
  Notice("APPEARANCE", SkinName(skin_));
  // The next themed skin's level colours, painted ahead.
  const int next = (skin_ + 1) % n, extra = int(ExtraCostumes().size());
  if (next >= extra)
    for (const auto& [skin, scheme] : kSkinSchemes)
      if (std::strcmp(skin, ThemedSkins()[next - extra].name) == 0)
        if (const int k = SchemeByName(scheme); k >= 0) LevelColours::Get().Prepare(uint32_t(k));
}

void TrailerMode::Notice(const std::string& label, const std::string& value) {
  notice_label_ = label, notice_value_ = value, notice_at_ = Now();
  REXLOG_INFO("nplus mods: trailer mode: {} {}", label, value);
}

// ---------------------------------------------------------------- game thread

void TrailerMode::LoadFiles(const std::function<std::vector<uint8_t>(const std::string&)>& read_file) {
  std::lock_guard lock(mutex_);
  if (files_loaded_ || Now() - files_tried_ < 1.0) return;
  files_tried_ = Now();
  std::vector<std::pair<const char*, std::vector<uint8_t>>> found;
  for (const char* f : kFiles)
    if (auto data = read_file(std::string("DATA:") + f); !data.empty()) found.emplace_back(f, std::move(data));
  if (found.size() < std::size(kFiles)) return;  // the archives not mounted yet
  for (auto& [f, data] : found) ui_.AddFile(f, std::move(data));
  files_loaded_ = true;
}

REX_EXTERN(sub_8210A4E0);             // the costume table: the record with an id (table, id)
REX_EXTERN(__imp__sub_821920D8);      // puts a costume on a player's ninjas (manager, player, record)
constexpr uint32_t kCostumeTable = 0x8277A85C;

bool TrailerMode::OnPad(PPCContext& ctx, uint8_t* base, uint16_t buttons, uint8_t lt, uint8_t rt) {
  if (!Enabled()) return false;
  std::lock_guard lock(mutex_);
  const double now = Now();
  const double dt = last_pad_ < 0 ? 0 : now - last_pad_;
  last_pad_ = now;
  const uint16_t pressed = buttons & ~last_buttons_;
  last_buttons_ = buttons;
  if (PressStart::Get().Showing()) return false;  // the press start screen has its own looks

  if (pressed & kPadB) {
    rt_target_ = rt_target_ == RtTarget::kLevelColours ? RtTarget::kTrails : RtTarget::kLevelColours;
    rt_.held = false;
    Notice("RT CYCLES", rt_target_ == RtTarget::kLevelColours ? "LEVEL COLOURS" : "TRAILS");
  }
  for (int n = rt_.Steps(rt, dt); n > 0; --n) rt_target_ == RtTarget::kLevelColours ? StepScheme() : StepTrail();
  for (int n = lt_.Steps(lt, dt); n > 0; --n) StepSkin();
  if (death_on_x_ && (pressed & kPadX)) death_pending_ = true, died_at_ = now;

  // The appearance, on the player's ninjas, while a level is running.
  if (skin_dirty_ && manager_ && !players_.empty() && now - last_update_.load() < 0.5) {
    const uint32_t table = Ld32(base, kCostumeTable);
    if (table) {
      GuestCall call(ctx, base);
      const uint32_t record = skin_ < 0 ? 0 : call.Call(sub_8210A4E0, table, SkinId(skin_));
      if (record)
        for (uint32_t player : players_) call.Call(__imp__sub_821920D8, manager_, player, record);
    }
    skin_dirty_ = false;
  }
  return true;  // the triggers are the switches, not JUMP
}

uint32_t TrailerMode::OnSetCostume(PPCContext& ctx, uint8_t* base, uint32_t manager, uint32_t player) {
  if (!Enabled()) return 0;
  std::lock_guard lock(mutex_);
  if (manager != manager_) players_.clear(), manager_ = manager;
  if (std::find(players_.begin(), players_.end(), player) == players_.end()) players_.push_back(player);
  // The trailer's appearance stays on through restarts and new levels.
  if (skin_ < 0) return 0;
  const uint32_t table = Ld32(base, kCostumeTable);
  if (!table) return 0;
  GuestCall call(ctx, base);
  return call.Call(sub_8210A4E0, table, SkinId(skin_));
}

void TrailerMode::OnNinjaUpdate(uint32_t key) {
  if (!Enabled()) return;
  const double now = Now();
  // The player's ninja in a level (not a menu demo): appearances may be put on.
  if (Deaths::Get().OnPlayfield(key)) last_update_.store(now);
  std::lock_guard lock(mutex_);
  // Back after a death (or an X press): the next death style, for the next death.
  if (death_pending_ && now - died_at_ > 0.05) {
    death_pending_ = false;
    death_ = (death_ + 1) % (kDeathStyleCount - 1);  // CLASSIC .. the last style; RANDOM left out
    ++version_;
    Notice("DEATH", DeathStyleName(DeathStyle(death_)));
  }
}

void TrailerMode::OnDeath(uint32_t key) {
  if (!Enabled() || death_on_x_ || !Deaths::Get().OnPlayfield(key)) return;
  std::lock_guard lock(mutex_);
  death_pending_ = true, died_at_ = Now();
}

// ---------------------------------------------------------------- render thread

void TrailerMode::OnFrame() {
  if (!Enabled()) return;
  if (!painting_started_) {
    // Every scheme painted ahead and kept, in RT's order, so switching is instant once they are in.
    painting_started_ = true;
    LevelColours::Get().SetCacheSize(kLevelSchemeCount + 1);
    for (uint32_t i = 1; i < kLevelSchemeCount; ++i) LevelColours::Get().Prepare(i);
  }
  LevelColours::Get().Pump();  // the next level colours, painted ahead
  if (PressStart::Get().Showing()) return;
  uint32_t scheme, trail, death;
  {
    std::lock_guard lock(mutex_);
    if (applied_version_ == version_) return;
    applied_version_ = version_;
    scheme = scheme_, trail = trail_, death = death_;
  }
  LevelColours::Get().SetTemporaryScheme(scheme);
  Trails::Get().SetTemporaryStyle(TrailStyle(trail));
  Deaths::Get().SetTemporaryStyle(DeathStyle(death));
}

void TrailerMode::Draw() {
  if (!Enabled() || !notices_) return;
  std::lock_guard lock(mutex_);
  const double age = Now() - notice_at_;
  if (age > kNoticeTime || notice_label_.empty()) return;
  const Font* font = ui_.GetFont("Loc\\English\\uni 05_53_s24", -2.0f);
  if (!font) return;
  const float a = float(std::min(1.0, (kNoticeTime - age) / 0.3));
  auto& r = gfx::Renderer::Get();
  r.SetRenderTarget(nullptr);
  r.SetViewport(0, 0, 1280, 720);
  ui_.Begin();
  const float lw = font->Measure(notice_label_, 0.8f), vw = font->Measure(notice_value_, 1.0f);
  const float x = 24, y = 74, w = std::max(lw, vw) + 40, h = 58;  // under the game's timer bar
  ui_.Rect(x, y, w, h, {56 / 255.0f, 51 / 255.0f, 48 / 255.0f, 0.9f * a});
  ui_.Rect(x, y, 5, h, {1.0f, 208 / 255.0f, 0, a});
  ui_.Text(font, notice_label_, x + 20, y + 22, {160 / 255.0f, 151 / 255.0f, 144 / 255.0f, a}, 0, 0.8f);
  ui_.Text(font, notice_value_, x + 20, y + 47, {1.0f, 208 / 255.0f, 0, a}, 0, 1.0f);
  ui_.Flush();
}

}  // namespace nplus::mods

// The game puts a costume on a player's ninjas: (manager, player, record).
using namespace nplus::mods;
REX_HOOK_RAW(sub_821920D8) {
  if (const uint32_t record = TrailerMode::Get().OnSetCostume(ctx, base, ctx.r3.u32, ctx.r4.u32)) ctx.r5.u64 = record;
  __imp__sub_821920D8(ctx, base);
}
