#include "mods/nchar.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace nplus::mods {

namespace {

struct Reader {
  const std::vector<uint8_t>& d;
  size_t o = 0;
  bool ok = true;
  bool Need(size_t n) {
    if (o + n > d.size()) ok = false;
    return ok;
  }
  uint32_t U32() {
    if (!Need(4)) return 0;
    const uint32_t v = uint32_t(d[o]) << 24 | uint32_t(d[o + 1]) << 16 | uint32_t(d[o + 2]) << 8 | d[o + 3];
    o += 4;
    return v;
  }
  float F32() {
    const uint32_t v = U32();
    float f;
    std::memcpy(&f, &v, 4);
    return f;
  }
  std::string Str() {
    if (!Need(1)) return {};
    const size_t n = d[o++];
    if (!Need(n)) return {};
    std::string s(d.begin() + ptrdiff_t(o), d.begin() + ptrdiff_t(o + n));
    o += n;
    return s;
  }
};

struct Writer {
  std::vector<uint8_t>& d;
  void U32(uint32_t v) { d.insert(d.end(), {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)}); }
  void F32(float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    U32(v);
  }
  void Str(const std::string& s) {
    d.push_back(uint8_t(s.size()));
    d.insert(d.end(), s.begin(), s.end());
  }
};

// Parses the part list from o to the end of the file; false unless it ends exactly there.
bool ParseParts(const std::vector<uint8_t>& d, size_t o, std::vector<NcharPart>& out) {
  Reader r{d, o};
  const uint32_t count = r.U32();
  if (!r.ok || count == 0 || count > 256) return false;
  out.clear();
  for (uint32_t i = 0; i < count; ++i) {
    NcharPart p;
    if (r.U32() != 1) return false;
    for (float& f : p.xf) f = r.F32();
    p.bone = r.U32();
    if (!r.Need(4) || p.bone > 64) return false;
    std::copy(d.begin() + ptrdiff_t(r.o), d.begin() + ptrdiff_t(r.o + 4), p.flags.begin());
    r.o += 4;
    p.name = r.Str();
    const uint32_t np = r.U32();
    if (!r.ok || np > 4096) return false;
    p.points.resize(np);
    for (auto& v : p.points) v.x = r.F32(), v.y = r.F32();
    const uint32_t nt = r.U32();
    if (!r.ok || nt > 8192) return false;
    p.tris.resize(nt);
    for (auto& t : p.tris) {
      t.a = r.U32(), t.b = r.U32(), t.c = r.U32(), t.argb = r.U32();
      if (t.a >= np || t.b >= np || t.c >= np) return false;
    }
    if (!r.ok) return false;
    out.push_back(std::move(p));
  }
  return r.ok && r.o == d.size();
}

}  // namespace

Vec2 NcharPart::ToBone(Vec2 p) const {
  const float x = p.x * xf[6], y = p.y * xf[7];
  return {xf[0] * x + xf[1] * y + xf[4], xf[2] * x + xf[3] * y + xf[5]};
}

bool Nchar::Parse(const std::vector<uint8_t>& d) {
  if (d.size() < 16 || std::memcmp(d.data(), "CHAR", 4) != 0) return false;
  // Bones and the rest pose (lengths are what the skin builder needs).
  Reader r{d, 8};
  const uint32_t nb = r.U32();
  if (nb == 0 || nb > 64) return false;
  for (uint32_t b = 0; b < nb && r.ok; ++b) {
    r.U32();
    r.Str();
    const uint32_t nc = r.U32();
    r.o += size_t(nc) * 4;
  }
  if (r.U32() != nb) return false;
  bone_length.resize(nb);
  for (uint32_t b = 0; b < nb && r.ok; ++b) bone_length[b] = r.F32(), r.F32();
  if (!r.ok) return false;
  // The part list is the last thing in the file; find where it starts.
  const size_t lowest = d.size() > 0x20000 ? d.size() - 0x20000 : r.o;
  for (size_t o = d.size() - 8; o >= lowest; --o) {
    if (d[o] != 0 || d[o + 1] != 0 || d[o + 2] != 0 || d[o + 3] == 0) continue;
    if (d[o + 4] != 0 || d[o + 5] != 0 || d[o + 6] != 0 || d[o + 7] != 1) continue;  // first part starts with u32 1
    std::vector<NcharPart> found;
    if (ParseParts(d, o, found)) {
      parts = std::move(found);
      head_.assign(d.begin(), d.begin() + ptrdiff_t(o));
      return true;
    }
    if (o == 0) break;
  }
  return false;
}

std::vector<uint8_t> Nchar::Write() const {
  std::vector<uint8_t> out = head_;
  Writer w{out};
  w.U32(uint32_t(parts.size()));
  for (const NcharPart& p : parts) {
    w.U32(1);
    for (float f : p.xf) w.F32(f);
    w.U32(p.bone);
    out.insert(out.end(), p.flags.begin(), p.flags.end());
    w.Str(p.name);
    w.U32(uint32_t(p.points.size()));
    for (const Vec2& v : p.points) w.F32(v.x), w.F32(v.y);
    w.U32(uint32_t(p.tris.size()));
    for (const auto& t : p.tris) w.U32(t.a), w.U32(t.b), w.U32(t.c), w.U32(t.argb);
  }
  return out;
}

NcharPart* Nchar::Find(const std::string& name) {
  auto lower = [](std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  for (NcharPart& p : parts)
    if (lower(p.name) == lower(name)) return &p;
  return nullptr;
}

}  // namespace nplus::mods
