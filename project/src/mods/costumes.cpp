#include "mods/costumes.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "fx/effect_library.h"
#include "gfx/renderer.h"
#include "mods/trail_sprites.h"
#include "mods/trails.h"

namespace nplus::mods {

namespace {

constexpr uint8_t kMarker = 250;  // red channel of a marked part; green = part, blue = effect

struct Rgb {
  float r, g, b;
};

Rgb Hsv(float h, float s, float v) {
  h = h - std::floor(h);
  const float i = std::floor(h * 6), f = h * 6 - i, p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
  switch (int(i) % 6) {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
  }
}
Rgb Mix(Rgb a, Rgb b, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}
Rgb Scale(Rgb a, float k) { return {std::min(1.0f, a.r * k), std::min(1.0f, a.g * k), std::min(1.0f, a.b * k)}; }
float Hash(uint32_t x) {
  x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
  return float(x & 0xFFFFFF) / float(0xFFFFFF);
}
float Frac(float x) { return x - std::floor(x); }

bool Glows(PartFx fx) {
  switch (fx) {
    case PartFx::kFlame: case PartFx::kNeon: case PartFx::kToxic: case PartFx::kEmber:
    case PartFx::kWhiteGlow: case PartFx::kSpirit: case PartFx::kLightning: return true;
    default: return false;
  }
}

// Colour of an animated part. u runs 0..1 along it (headband: knot to tail;
// outfit: top to bottom), i is the vertex's index in the part.
Rgb FxColour(PartFx fx, float u, uint32_t i, float t) {
  switch (fx) {
    case PartFx::kRainbow: return Hsv(u * 0.9f - t * 0.8f, 0.9f, 1.0f);
    case PartFx::kFlame: {
      const float flick = 0.85f + 0.15f * std::sin(t * 23 + u * 9);
      return Scale(u < 0.5f ? Mix({1.0f, 0.92f, 0.35f}, {1.0f, 0.5f, 0.05f}, u * 2) : Mix({1.0f, 0.5f, 0.05f}, {0.8f, 0.08f, 0.02f}, u * 2 - 1), flick);
    }
    case PartFx::kIce: {
      const float band = std::max(0.0f, 1 - std::fabs(Frac(u - t * 0.7f) - 0.5f) * 6);
      return Mix({0.45f, 0.78f, 1.0f}, {1, 1, 1}, band);
    }
    case PartFx::kGold: {
      const float band = std::max(0.0f, 1 - std::fabs(Frac(u * 0.8f - t * 0.6f) - 0.5f) * 5);
      return Mix({0.82f, 0.6f, 0.12f}, {1.0f, 0.95f, 0.65f}, band);
    }
    case PartFx::kNeon: return Scale({1.0f, 0.12f, 0.8f}, 0.75f + 0.25f * std::sin(t * 5));
    case PartFx::kToxic: return Scale({0.45f, 1.0f, 0.1f}, 0.7f + 0.3f * std::sin(t * 3.3f + u * 4));
    case PartFx::kCandy: return (int(std::floor(u * 8 + t * 2.5f)) & 1) ? Rgb{0.95f, 0.1f, 0.15f} : Rgb{1, 1, 1};
    case PartFx::kPolice: {
      const bool phase = std::fmod(t * 3.0f, 1.0f) < 0.5f;
      return (u < 0.5f) == phase ? Rgb{1.0f, 0.08f, 0.08f} : Rgb{0.12f, 0.3f, 1.0f};
    }
    case PartFx::kGalaxy:
      return Hash(i * 7919u + uint32_t(t * 6) * 104729u) > 0.82f ? Rgb{1, 1, 1}
                                                              : Mix({0.22f, 0.08f, 0.42f}, {0.1f, 0.15f, 0.5f}, u);
    case PartFx::kEmber: {
      const float n = Hash(i * 31u + uint32_t(t * 12) * 977u);
      return Mix({0.45f, 0.04f, 0.0f}, {1.0f, 0.55f, 0.1f}, 0.35f + 0.65f * n * (1 - u * 0.5f));
    }
    case PartFx::kLava: return Mix({0.6f, 0.05f, 0.0f}, {1.0f, 0.65f, 0.1f}, 0.5f + 0.5f * std::sin(u * 12 - t * 4));
    case PartFx::kOcean: return Mix({0.0f, 0.32f, 0.7f}, {0.55f, 0.92f, 1.0f}, 0.5f + 0.5f * std::sin(u * 10 - t * 3));
    case PartFx::kSunset: {
      const float s = Frac(u * 0.6f + t * 0.08f);
      return s < 0.5f ? Mix({1.0f, 0.62f, 0.1f}, {1.0f, 0.3f, 0.5f}, s * 2) : Mix({1.0f, 0.3f, 0.5f}, {0.5f, 0.2f, 0.75f}, s * 2 - 1);
    }
    case PartFx::kHornet: return (int(std::floor(u * 6)) & 1) ? Rgb{0.08f, 0.08f, 0.08f} : Rgb{1.0f, 0.82f, 0.0f};
    case PartFx::kWhiteGlow: return {1, 1, 1};
    case PartFx::kHeartbeat: {
      const float ph = std::fmod(t * 1.2f, 1.0f);
      const float beat = std::max(std::exp(-ph * 30), 0.7f * std::exp(-std::fabs(ph - 0.22f) * 30));
      return Mix({0.45f, 0.02f, 0.05f}, {1.0f, 0.2f, 0.25f}, beat);
    }
    case PartFx::kStatic: {
      const float n = Hash(i * 2654435761u + uint32_t(t * 30) * 40503u);
      return n > 0.93f ? Hsv(Hash(i + uint32_t(t * 30)), 0.8f, 1.0f) : Rgb{n, n, n};
    }
    case PartFx::kSpirit: return Scale({0.65f, 0.95f, 1.0f}, 0.75f + 0.25f * std::sin(t * 2.2f + u * 3));
    case PartFx::kLightning: {
      const bool flash = Hash(uint32_t(t * 10) * 9176u) > 0.7f;
      return flash ? Rgb{1, 1, 1} : Mix({0.55f, 0.8f, 1.0f}, {0.85f, 0.95f, 1.0f}, Hash(i + uint32_t(t * 20)));
    }
    case PartFx::kChameleon: return Hsv(t * 0.07f, 0.65f, 0.72f);
    case PartFx::kPrism: return Hsv(u * 0.8f + t * 0.3f, 0.75f, 0.95f);
    default: return {1, 1, 1};
  }
}

}  // namespace

const std::vector<CostumeDef>& ExtraCostumes() {
  // Original designs. Parts with an effect keep a base colour for the
  // Xenos fallback, which shows the marker colour as-is (a near-red).
  static const std::vector<CostumeDef> costumes = {
      {"Spectrum", {255, 0, 0}, {20, 20, 24}, {235, 235, 235}, PartFx::kRainbow},
      {"Wildfire", {255, 120, 0}, {40, 36, 34}, {200, 90, 20}, PartFx::kFlame},
      {"Frostbite", {120, 200, 255}, {25, 45, 95}, {225, 240, 255}, PartFx::kIce},
      {"Midas", {210, 160, 40}, {15, 15, 15}, {205, 160, 45}, PartFx::kGold},
      {"Neon Nights", {255, 30, 200}, {45, 15, 70}, {0, 200, 220}, PartFx::kNeon},
      {"Toxic Waste", {120, 255, 30}, {55, 60, 55}, {130, 205, 25}, PartFx::kToxic},
      {"Peppermint", {240, 30, 40}, {185, 25, 35}, {245, 245, 245}, PartFx::kCandy},
      {"Night Patrol", {255, 20, 20}, {20, 30, 70}, {15, 15, 15}, PartFx::kPolice},
      {"Stargazer", {60, 25, 110}, {30, 12, 55}, {70, 45, 130}, PartFx::kGalaxy},
      {"Ember", {230, 90, 20}, {12, 10, 10}, {110, 25, 12}, PartFx::kEmber},
      {"Magma", {255, 90, 0}, {95, 18, 10}, {25, 20, 20}, PartFx::kLava},
      {"Riptide", {40, 160, 230}, {0, 105, 115}, {235, 245, 245}, PartFx::kOcean},
      {"Dusk", {255, 120, 90}, {85, 40, 110}, {235, 130, 50}, PartFx::kSunset},
      {"Hornet", {255, 210, 0}, {230, 185, 0}, {20, 20, 20}, PartFx::kHornet},
      {"Chameleon", {40, 170, 60}, {60, 160, 90}, {20, 20, 20}, PartFx::kNone, PartFx::kChameleon},
      {"Prism", {255, 255, 255}, {200, 120, 220}, {240, 240, 240}, PartFx::kWhiteGlow, PartFx::kPrism},
      {"Heartbeat", {220, 20, 40}, {20, 20, 20}, {170, 20, 40}, PartFx::kHeartbeat},
      {"Static", {160, 160, 160}, {95, 95, 100}, {25, 25, 25}, PartFx::kStatic},
      {"Spirit", {170, 240, 255}, {215, 225, 240}, {170, 185, 210}, PartFx::kSpirit},
      {"Thunderhead", {200, 230, 255}, {60, 65, 80}, {210, 200, 60}, PartFx::kLightning},
      {"Cherry Blossom", {255, 150, 190}, {240, 236, 236}, {225, 110, 155}},
      {"Desert Wind", {40, 195, 185}, {190, 160, 110}, {110, 80, 50}},
      {"Arctic Fox", {140, 205, 255}, {245, 245, 248}, {185, 190, 200}},
      {"Royal Guard", {200, 25, 35}, {25, 45, 140}, {215, 175, 45}},
      {"Verdigris", {0, 165, 150}, {165, 95, 45}, {55, 42, 36}},
  };
  return costumes;
}

std::string ExtraCostumesText() {
  std::string out = "\r\n--NPlusRecomp costumes\r\n";
  const auto& list = ExtraCostumes();
  for (size_t i = 0; i < list.size(); ++i) {
    const CostumeDef& c = list[i];
    uint8_t hb[3] = {c.headband[0], c.headband[1], c.headband[2]};
    uint8_t of[3] = {c.outfit[0], c.outfit[1], c.outfit[2]};
    if (c.headband_fx != PartFx::kNone) hb[0] = kMarker, hb[1] = 1, hb[2] = uint8_t(c.headband_fx);
    if (c.outfit_fx != PartFx::kNone) of[0] = kMarker, of[1] = 2, of[2] = uint8_t(c.outfit_fx);
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "--Codename: %s\r\n{\r\n\tid=%u\r\n\tname=%u\r\n\tchar=\"DATA:Characters/Ninja.nchar\"\r\n"
                  "\theadband_r=%u\r\n\theadband_g=%u\r\n\theadband_b=%u\r\n"
                  "\toutfit_r=%u\r\n\toutfit_g=%u\r\n\toutfit_b=%u\r\n"
                  "\tvest_r=%u\r\n\tvest_g=%u\r\n\tvest_b=%u\r\n}\r\n\r\n",
                  c.name, unsigned(kCostumeFirstId + i), unsigned(kStrCostumeFirstName + i), hb[0], hb[1], hb[2],
                  of[0], of[1], of[2], c.vest[0], c.vest[1], c.vest[2]);
    out += buf;
  }
  return out;
}

Costumes& Costumes::Get() {
  static Costumes costumes;
  return costumes;
}

void Costumes::BeforeDraw(const gfx::DrawCall& dc, float* verts, uint32_t pos_off, int32_t col_off) {
  if (col_off < 0 || !dc.effect || dc.effect->name != "RenderBatchEffect" || dc.vertex_count == 0 ||
      dc.vertex_count > 4096)
    return;
  const uint32_t stride = dc.vertex_stride / 4;
  auto colour = [&](uint32_t v) { return verts + size_t(v) * stride + col_off; };
  auto is = [](float c, int value) { return std::fabs(c * 255.0f - float(value)) < 0.6f; };

  // Find marked vertices quickly; most draws have none.
  uint32_t first = ~0u;
  for (uint32_t v = 0; v < dc.vertex_count; ++v)
    if (is(colour(v)[0], kMarker) && (is(colour(v)[1], 1) || is(colour(v)[1], 2))) { first = v; break; }
  if (first == ~0u) return;

  const float t = std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch()).count();
  float mny = 1e30f, mxy = -1e30f;
  for (uint32_t v = 0; v < dc.vertex_count; ++v) {
    const float y = verts[size_t(v) * stride + pos_off + 1];
    mny = std::min(mny, y), mxy = std::max(mxy, y);
  }
  const float height = std::max(1e-4f, mxy - mny);

  glow_alpha_.clear();
  glow_add_.clear();
  for (int part = 1; part <= 2; ++part) {
    std::vector<uint32_t> idx;
    PartFx fx = PartFx::kNone;
    for (uint32_t v = first; v < dc.vertex_count; ++v) {
      const float* c = colour(v);
      if (is(c[0], kMarker) && is(c[1], part)) {
        idx.push_back(v);
        fx = PartFx(uint8_t(std::lround(c[2] * 255.0f)));
      }
    }
    if (idx.empty()) continue;
    for (size_t k = 0; k < idx.size(); ++k) {
      const float* p = verts + size_t(idx[k]) * stride + pos_off;
      const float u = part == 1 ? (idx.size() > 1 ? float(k) / float(idx.size() - 1) : 0.0f) : (p[1] - mny) / height;
      const Rgb rgb = FxColour(fx, u, uint32_t(k), t);
      float* c = colour(idx[k]);
      c[0] = rgb.r, c[1] = rgb.g, c[2] = rgb.b;
      if (Glows(fx)) {
        // Glow sprites at the headband: a coloured halo and a bright core.
        const SpriteUv uv = UvOf(Sprite::kGlow);
        auto quad = [&](std::vector<float>& out, float r, float a, Rgb col) {
          const float x0 = p[0] - r, x1 = p[0] + r, y0 = p[1] - r, y1 = p[1] + r;
          auto vtx = [&](float x, float y, float uu, float vv) {
            out.insert(out.end(), {x, y, 0.0f, 1.0f, col.r, col.g, col.b, a, uu, vv, 0.0f, 0.0f});
          };
          vtx(x0, y0, uv.u0, uv.v0), vtx(x1, y0, uv.u1, uv.v0), vtx(x1, y1, uv.u1, uv.v1);
          vtx(x0, y0, uv.u0, uv.v0), vtx(x1, y1, uv.u1, uv.v1), vtx(x0, y1, uv.u0, uv.v1);
        };
        quad(glow_alpha_, height * 0.14f, 0.16f, rgb);
        quad(glow_add_, height * 0.05f, 0.35f, rgb);
      }
    }
  }
  if (glow_alpha_.empty()) return;

  static const fx::Effect* effect = gfx::Renderer::Get().Effects().FindByName("RenderVisualEffectBatch");
  if (!effect || effect->cbuffer_size < 64) return;
  auto submit = [&](std::vector<float>& v, const char* technique) {
    const fx::Technique* tech = effect->FindTechnique(technique);
    if (v.empty() || !tech || tech->passes.empty()) return;
    gfx::DrawCall g;
    g.effect = effect;
    g.pass = &tech->passes.front();
    g.constants = dc.constants;  // the body's camera
    g.textures[0] = Trails::Get().Atlas();
    g.samplers[0].u = g.samplers[0].v = plume::RenderTextureAddressMode::CLAMP;
    g.samplers[0].anisotropic = false;
    g.layout = {{"POSITION", 0, 0, 4}, {"COLOR", 0, 16, 4}, {"TEXCOORD", 0, 32, 4}};
    g.vertices = v.data();
    g.vertex_stride = 48;
    g.vertex_count = uint32_t(v.size() / 12);
    g.topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    gfx::Renderer::Get().Draw(g);
  };
  submit(glow_alpha_, "AlphaBlended");
  submit(glow_add_, "Additive");
}

}  // namespace nplus::mods
