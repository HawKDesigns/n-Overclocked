// Small helpers for the gameplay/UI additions in src/mods: big-endian guest
// memory access and calls into recompiled game functions from a hook.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>

#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

namespace nplus::mods {

inline uint32_t Ld32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}
inline float LdF(const uint8_t* base, uint32_t a) {
  const uint32_t v = Ld32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
inline void St32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + a, &v, 4);
}
inline void StF(uint8_t* base, uint32_t a, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  St32(base, a, v);
}
inline std::string LdStr(const uint8_t* base, uint32_t a, size_t max = 260) {
  std::string s;
  if (!a) return s;
  for (size_t i = 0; i < max && base[a + i]; ++i) s.push_back(char(base[a + i]));
  return s;
}

// Calls recompiled game code from inside a hook. The caller's registers are
// restored afterwards; r1 is moved down so the callee's frame and our scratch
// space sit below whatever the hooked function was using.
class GuestCall {
 public:
  GuestCall(PPCContext& ctx, uint8_t* base, uint32_t scratch_bytes = 0)
      : ctx_(ctx), base_(base), saved_(ctx) {
    ctx_.r1.u64 = (saved_.r1.u32 - 256 - ((scratch_bytes + 15) & ~15u)) & ~15u;
    scratch_ = ctx_.r1.u32 + 128;  // above the callee's back chain and linkage area
  }
  ~GuestCall() { ctx_ = saved_; }
  GuestCall(const GuestCall&) = delete;
  GuestCall& operator=(const GuestCall&) = delete;

  uint32_t Scratch() const { return scratch_; }
  PPCContext& Ctx() { return ctx_; }

  // fn(ctx, base) with r3.. set from args; returns r3.
  template <typename Fn>
  uint32_t Call(Fn fn, uint32_t r3 = 0, uint32_t r4 = 0, uint32_t r5 = 0, uint32_t r6 = 0, uint32_t r7 = 0,
                uint32_t r8 = 0, double f1 = 0.0) {
    const uint64_t sp = ctx_.r1.u64;
    ctx_.r3.u64 = r3;
    ctx_.r4.u64 = r4;
    ctx_.r5.u64 = r5;
    ctx_.r6.u64 = r6;
    ctx_.r7.u64 = r7;
    ctx_.r8.u64 = r8;
    ctx_.f1.f64 = f1;
    fn(ctx_, base_);
    ctx_.r1.u64 = sp;
    return ctx_.r3.u32;
  }

 private:
  PPCContext& ctx_;
  uint8_t* base_;
  PPCContext saved_;
  uint32_t scratch_ = 0;
};

}  // namespace nplus::mods
