// Progress saves right away.
//
// N+ keeps its progress (levels, times, settings) in the profile's three
// title settings, written by PlayerProfile::SaveSettings. Following the
// Xbox 360's rule that a title may write the profile at most once every five
// minutes, that function only writes when five minutes have passed since its
// last write, counted on the console's uptime clock; otherwise it queues the
// request ("last save time was N seconds ago, queueing request") for later.
//
// Here the uptime clock starts with the process, so for the first five
// minutes of every session nothing was written, and whatever was queued was
// lost when the window closed. Writing the profile costs nothing on a PC, so
// before each call the last-write time is moved back past the limit and the
// save goes through at once.
#include <cstdint>

#include <rex/logging/log_category.h>

#include "mods/guest.h"

namespace {
using namespace nplus::mods;

constexpr uint32_t kTimestampBundle = 0x8200076C;  // pointer to KeTimeStampBundle (its tick count at +16)
constexpr uint32_t kProfileData = 144;             // PlayerProfile: its settings block
constexpr uint32_t kLastWrite = 216;               // settings block: tick of the last write
constexpr uint32_t kMinInterval = 300000;          // five minutes, in ms
}  // namespace

REX_EXTERN(__imp__sub_82226470);

// PlayerProfile::SaveSettings (this).
REX_HOOK_RAW(sub_82226470) {
  const uint32_t self = ctx.r3.u32;
  const uint32_t bundle = self ? Ld32(base, kTimestampBundle) : 0;
  const uint32_t data = self ? Ld32(base, self + kProfileData) : 0;
  if (bundle && data) {
    const uint32_t now = Ld32(base, bundle + 16);
    St32(base, data + kLastWrite, now - kMinInterval - 1);  // unsigned: works before five minutes of uptime too
  }
  __imp__sub_82226470(ctx, base);
}
