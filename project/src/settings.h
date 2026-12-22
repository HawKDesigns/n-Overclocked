// N+ recomp settings. The launcher writes them to nplus.toml under [nplus],
// next to the ReXGlue settings ([gpu], [ui], [kernel] ...) it also writes.

#pragma once

#include <string>

#include <rex/setting.h>

namespace nplus {

class NPlusSettings final : public rex::SettingOwner {
 public:
  NPlusSettings() : SettingOwner("nplus") {}

  // Which renderer draws the game.
  //   native - Plume (D3D12 or Vulkan) drawing the game's converted effects.
  //   xenos  - ReXGlue's Xenos GPU drivers (only when built with NPLUS_XENOS_FALLBACK).
  REX_SETTING(std::string, renderer, "native", "Renderer: native or xenos",
              rex::Allowed("native", "xenos"), rex::kRequiresRestart);

  // Native renderer options.
  REX_SETTING(std::string, graphics_api, "d3d12", "Native renderer API",
              rex::Allowed("d3d12", "vulkan"), rex::kRequiresRestart);
  REX_SETTING(std::string, adapter, "", "GPU name to prefer, empty for the default");
  REX_SETTING(f64, internal_scale, 0.0,
              "Internal resolution as a multiple of the output, 0 renders at the output size",
              rex::Range{0.0, 4.0});
  REX_SETTING(i32, msaa, 4, "MSAA sample count: 1, 2, 4 or 8", rex::Range{1, 8});
  REX_SETTING(std::string, post_aa, "fxaa", "Post-process anti-aliasing",
              rex::Allowed("none", "fxaa"));
  REX_SETTING(f64, sharpen, 0.0, "Contrast adaptive sharpening strength", rex::Range{0.0, 1.0});
  REX_SETTING(i32, anisotropy, 16, "Anisotropic filtering: 1 to 16", rex::Range{1, 16});
  REX_SETTING(std::string, scale_filter, "bilinear", "Filter for scaling to the window",
              rex::Allowed("bilinear", "sharp_bilinear", "integer", "nearest"));
  REX_SETTING(std::string, aspect, "16:9", "Aspect: 16:9 keeps the game's shape, stretch fills",
              rex::Allowed("16:9", "stretch"));
  REX_SETTING(bool, vsync, true, "Wait for vblank when presenting");
  REX_SETTING(i32, frame_latency, 1, "Maximum queued frames, 1 to 3", rex::Range{1, 3});
  REX_SETTING(bool, hdr, false, "HDR10 output (scRGB swap chain) when the display supports it",
              rex::kRequiresRestart);
  REX_SETTING(bool, debug_layer, false, "Enable the graphics API validation layer",
              rex::kRequiresRestart);

  // Bring-up: log every engine call the bridge receives during the first frames.
  REX_SETTING(bool, trace_bridge, false, "Log engine render calls");

  // Trailer mode (Dev Options): showcase switching for recording. RT cycles
  // the level colours (or the trails, B switches), LT the appearances, and
  // the death style moves on after every death or every X press.
  REX_SETTING(bool, trailer_mode, false, "Trailer mode: LT/RT cycle appearances, level colours and trails",
              rex::kRequiresRestart);
  REX_SETTING(std::string, trailer_death_cycle, "death", "Trailer mode: next death style after every death or X press",
              rex::Allowed("death", "x"));
  REX_SETTING(bool, trailer_notices, true, "Trailer mode: show what was switched to");
};

NPlusSettings& Settings();

}  // namespace nplus
