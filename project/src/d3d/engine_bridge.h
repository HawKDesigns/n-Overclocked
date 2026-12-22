// Connects the recompiled game to the native renderer.
//
// The engine draws through FXL effects (the XDK's light effect library) and a
// handful of D3D calls. The bridge hooks those calls (see hook_map.h):
//
//   Effect::LoadEffect     -> remember which FXL effect is which .fx file
//   FXL BeginPass          -> current effect and pass
//   SetStreamSource        -> current vertex buffer
//   SetRenderTarget        -> back buffer or an offscreen surface
//   ClearF                 -> clears (viewport/scissor are read from the device per draw)
//   BeginVertices          -> user-pointer draws (data is copied in after the call)
//   DrawVertices           -> vertex-buffer draws
//   Swap                   -> present the native frame
//
// Constants and textures are read straight out of the FXL effect's parameter
// data in guest memory at draw time, so engine code that inlines its FXL
// setters is covered too.
#pragma once

#include <array>
#include <cstring>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "fx/effect_library.h"
#include "gfx/formats.h"
#include "gfx/renderer.h"

namespace nplus::d3d {

enum class RenderMode { kNative, kXenos };

// One guest FXL effect and its converted twin.
struct NativeEffect {
  uint32_t fxl = 0;
  std::string path;
  const fx::Effect* effect = nullptr;
  std::vector<uint32_t> param_handles;    // per effect->params, 0 = not in the FXL effect
  std::vector<uint32_t> texture_handles;  // per effect->samplers
  std::vector<std::pair<const fx::Technique*, const fx::Pass*>> passes;  // FXL global pass order
};

struct VertexElement {
  uint32_t offset = 0;
  uint32_t type = 0;  // Xbox 360 D3DDECLTYPE
  uint8_t usage = 0;
  uint8_t usage_index = 0;
};

class EngineBridge {
 public:
  static EngineBridge& Get();

  void Initialize(RenderMode mode, bool trace, uint8_t* guest_base);
  RenderMode Mode() const { return mode_; }
  // Native drawing needs the renderer; it is gone once the title starts exiting.
  bool Native() const { return mode_ == RenderMode::kNative && gfx::Renderer::Get().IsReady(); }
  bool Trace() const { return trace_; }
  void NoteGuestBase(uint8_t* base) {
    if (!guest_base_) guest_base_ = base;
  }

  // ---- hook entry points
  void OnEffectLoaded(uint32_t engine_effect, const std::string& path);
  void OnBeginPass(uint32_t fxl, uint32_t pass_ptr);
  void OnEndPass(uint32_t fxl);
  void OnSetStreamSource(uint32_t stream, uint32_t vb, uint32_t offset, uint32_t stride);
  void OnSetRenderTarget(uint32_t index, uint32_t surface, uint32_t call_site);
  void OnSetTexture(uint32_t sampler, uint32_t texture);
  void OnClear(uint32_t color_ptr, float z);
  void OnClearPacked(uint32_t argb);
  void OnResolve(uint32_t dest_texture);
  void OnBeginVertices(uint32_t device, uint32_t prim, uint32_t count, uint32_t stride, uint32_t write_ptr);
  void OnDrawVertices(uint32_t device, uint32_t prim, uint32_t start, uint32_t count);
  void OnSwap();
  void Flush();  // completes a pending BeginVertices draw

  void TraceCall(const char* name, uint32_t address, const uint64_t args[4]);

 private:
  // Viewport and scissor as the guest device holds them for a draw.
  struct ViewState {
    float viewport[6] = {};  // x, y, w, h, min_z, max_z
    bool scissor = false;
    int32_t rect[4] = {};
    bool operator==(const ViewState& o) const {
      return std::memcmp(viewport, o.viewport, sizeof(viewport)) == 0 && scissor == o.scissor &&
             (!scissor || std::memcmp(rect, o.rect, sizeof(rect)) == 0);
    }
  };

  struct Pending {
    bool active = false;
    ViewState view;
    uint32_t prim = 0, count = 0, stride = 0, data = 0;
    const NativeEffect* effect = nullptr;
    const fx::Pass* pass = nullptr;
    std::vector<uint8_t> constants;
    std::array<gfx::Texture*, 16> textures{};
    std::vector<VertexElement> decl;
  };

  // Guest memory.
  const uint8_t* Virt(uint32_t addr) const;
  const uint8_t* Phys(uint32_t addr) const;
  uint32_t Load32(uint32_t addr) const;

  // FXL.
  uint32_t FxlHandle(uint32_t fxl, const std::string& name) const;
  const uint8_t* FxlData(uint32_t fxl, uint32_t handle) const;
  void ReadConstants(const NativeEffect& e, std::vector<uint8_t>& out) const;
  void ReadTextures(const NativeEffect& e, std::array<gfx::Texture*, 16>& out);

  std::vector<VertexElement> CurrentDecl(uint32_t device) const;
  ViewState CurrentView(uint32_t device) const;
  void ApplyView(const ViewState& v);
  void Submit(const NativeEffect& e, const fx::Pass& pass, const std::vector<uint8_t>& constants,
              const std::array<gfx::Texture*, 16>& textures, const std::vector<VertexElement>& decl,
              uint32_t prim, const uint8_t* vertices, uint32_t stride, uint32_t count);
  gfx::Texture* TextureFromGuest(uint32_t guest_texture);
  bool TargetDrawable() const { return target_is_main_ || target_ != nullptr; }
  bool DrawsAllowed() const { return frame_open_ && TargetDrawable(); }
  void BindTarget();

  RenderMode mode_ = RenderMode::kXenos;
  bool trace_ = false;
  uint8_t* guest_base_ = nullptr;
  std::mutex mutex_;
  std::unordered_map<uint32_t, uint32_t> trace_counts_;

  std::unordered_map<uint32_t, std::unique_ptr<NativeEffect>> effects_;  // by FXL pointer
  const NativeEffect* cur_effect_ = nullptr;
  const fx::Pass* cur_pass_ = nullptr;
  uint32_t vb_ = 0, vb_offset_ = 0, vb_stride_ = 0;
  uint32_t main_surface_ = 0;
  bool target_is_main_ = true;
  // Offscreen surfaces the game draws into, each backed by a native render
  // target, and textures that a Resolve filled from one of them.
  struct Surface {
    gfx::Texture* rt = nullptr;
    uint32_t width = 0, height = 0, format = 0;
  };
  struct Resolved {
    gfx::Texture* rt = nullptr;
    uint32_t fetch[6] = {};
  };
  std::unordered_map<uint32_t, Surface> surfaces_;
  std::unordered_map<uint32_t, Resolved> resolved_;
  uint32_t surface_ = 0;            // bound offscreen surface (0: main or unsupported)
  gfx::Texture* target_ = nullptr;  // its native target
  std::array<uint32_t, 32> fetch_textures_{};  // what each sampler fetch constant points at
  ViewState applied_view_;
  ViewState tile_view_;  // the view the level's tiles were last drawn with (death styles draw over them)
  bool view_valid_ = false;
  bool frame_open_ = false;
  uint64_t frames_ = 0;
  static constexpr uint64_t kDumpFrame = 1800;  // ~30 s in; logged with trace on
  struct Stats {
    uint32_t drawn = 0, no_effect = 0, offscreen = 0, unsupported = 0;
  } stats_;
  Pending pending_;

  struct CachedTexture {
    gfx::Texture* texture = nullptr;
    uint32_t fetch[6] = {};
    uint64_t content = 0;      // sampled hash of the guest texels
    uint64_t checked_frame = ~0ull;
  };
  uint64_t SampleTexture(const uint32_t fetch[6]) const;
  std::unordered_map<uint32_t, CachedTexture> textures_;
  int texture_fetch_offset_ = -1;
  uint32_t unsupported_logged_ = 0;
  std::vector<float> scratch_;
  std::vector<uint32_t> index_scratch_;
};

}  // namespace nplus::d3d
