// The Settings screen rows this project adds (TRAIL, LEVEL COLORS, DEATH): the
// screen file gets the controls (data_patch.cpp); here the screen's
// constructor fills them with options, and its input handler reads them back.
#include <cstdint>
#include <cstring>

#include <rex/logging/log_category.h>

#include "mods/data_patch.h"
#include "mods/deaths.h"
#include "mods/guest.h"
#include "mods/level_colours.h"
#include "mods/trails.h"

namespace {
using namespace nplus::mods;

struct Row {
  const char* control;  // name in Settings.nscr
  uint32_t first_string, count;
  uint32_t (*get)();
  void (*set)(uint32_t);
  uint32_t name_buffer = 0;  // guest copy of the name + an 8-byte binding
  uint32_t box = 0;          // the bound control on the open screen
};

Row g_rows[] = {
    {"SelectionBoxTrail", kStrTrailFirstOption, kTrailStyleCount, [] { return uint32_t(Trails::Get().Style()); },
     [](uint32_t v) { Trails::Get().SetStyle(TrailStyle(v)); }},
    {"SelectionBoxLevelColours", kStrLevelColoursFirstOption, kLevelSchemeCount, [] { return LevelColours::Get().Scheme(); },
     [](uint32_t v) { LevelColours::Get().SetScheme(v); }},
    {"SelectionBoxDeath", kStrDeathFirstOption, kDeathStyleCount, [] { return uint32_t(Deaths::Get().Style()); },
     [](uint32_t v) { Deaths::Get().SetStyle(DeathStyle(v)); }},
};
uint32_t g_settings_screen = 0;  // guest Settings object
}  // namespace

REX_EXTERN(sub_82385508);  // malloc
REX_EXTERN(sub_821493B8);  // bind a selection box by name (binding, scene, name)
REX_EXTERN(sub_8214A588);  // binding -> control
REX_EXTERN(sub_8229B9E0);  // localisation: string by id (loc, id)
REX_EXTERN(sub_82216238);  // selection box: add option (control, text, value)
REX_EXTERN(__imp__sub_821861C8);
REX_EXTERN(__imp__sub_821869F8);

// Settings screen constructor (this, scene): binds its controls by name.
REX_HOOK_RAW(sub_821861C8) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_821861C8(ctx, base);
  const uint32_t scene = Ld32(base, self + 4);
  GuestCall call(ctx, base);
  const uint32_t loc = Ld32(base, 0x8277A8C8);  // localisation table (the game reads it the same way)
  for (Row& row : g_rows) {
    row.box = 0;
    if (!row.name_buffer) {
      row.name_buffer = call.Call(sub_82385508, 64);
      if (!row.name_buffer) continue;
      std::memset(base + row.name_buffer, 0, 64);
      std::memcpy(base + row.name_buffer + 16, row.control, std::strlen(row.control) + 1);
    }
    St32(base, row.name_buffer, 0);
    St32(base, row.name_buffer + 4, 0);
    call.Call(sub_821493B8, row.name_buffer, scene, row.name_buffer + 16);
    const uint32_t control = call.Call(sub_8214A588, row.name_buffer);
    if (!control) {
      REXLOG_WARN("nplus mods: the Settings screen has no {}", row.control);
      continue;
    }
    for (uint32_t i = 0; i < row.count; ++i) call.Call(sub_82216238, control, call.Call(sub_8229B9E0, loc, row.first_string + i), i);
    St32(base, control + 104, row.get());
    row.box = control;
  }
  g_settings_screen = self;
}

// Settings screen input/event handler (this, event): a row's choice applies
// (and is saved) as soon as it changes.
REX_HOOK_RAW(sub_821869F8) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_821869F8(ctx, base);
  if (self != g_settings_screen) return;
  for (const Row& row : g_rows) {
    if (!row.box) continue;
    const uint32_t index = Ld32(base, row.box + 104);
    if (index < row.count && index != row.get()) row.set(index);
  }
}
