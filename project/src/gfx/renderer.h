// Native renderer for N+ built on Plume (D3D12 or Vulkan).
//
// The game draws into a "scene" target whose size follows the output window
// and the internal-resolution setting (not the Xbox 360's 1280x720), with MSAA.
// At the end of a frame the scene is resolved, run through the post chain
// (edge AA, sharpening) and scaled into the window.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "plume_render_interface.h"

#include <rex/platform/native_window.h>

#include "fx/effect_library.h"

namespace nplus::gfx {

struct RendererConfig {
  std::string api = "d3d12";      // d3d12 | vulkan
  std::string adapter;            // preferred device name
  double internal_scale = 0.0;    // 0 = output size, else multiple of output
  uint32_t msaa = 4;              // 1, 2, 4, 8
  bool fxaa = true;
  float sharpen = 0.0f;           // 0..1
  uint32_t anisotropy = 16;       // 1..16
  std::string scale_filter = "bilinear";
  bool keep_aspect = true;        // 16:9 pillar/letterbox
  bool vsync = true;
  uint32_t frame_latency = 1;
  bool hdr = false;
  bool debug = false;
  uint32_t game_width = 1280;     // logical size the game draws in
  uint32_t game_height = 720;
};

struct SamplerState {
  plume::RenderFilter min = plume::RenderFilter::LINEAR, mag = plume::RenderFilter::LINEAR;
  plume::RenderMipmapMode mip = plume::RenderMipmapMode::LINEAR;
  plume::RenderTextureAddressMode u = plume::RenderTextureAddressMode::WRAP;
  plume::RenderTextureAddressMode v = plume::RenderTextureAddressMode::WRAP;
  plume::RenderTextureAddressMode w = plume::RenderTextureAddressMode::WRAP;
  bool anisotropic = true;
  uint64_t Key() const;
};

// A texture the game created (uploaded from guest memory) or a render target it draws into.
struct Texture {
  std::unique_ptr<plume::RenderTexture> texture;
  std::unique_ptr<plume::RenderTexture> msaa;          // render targets with MSAA
  std::unique_ptr<plume::RenderFramebuffer> framebuffer;
  plume::RenderFormat format = plume::RenderFormat::UNKNOWN;
  uint32_t width = 0, height = 0, mips = 1;
  bool render_target = false;
  bool scaled = false;  // render targets that follow the internal resolution
  uint32_t game_width = 0, game_height = 0;  // render targets: size in game pixels
  plume::RenderTextureLayout layout = plume::RenderTextureLayout::UNKNOWN;
};

// One vertex attribute in the host vertex stream (always float components).
struct VertexAttribute {
  std::string semantic_name;  // POSITION, COLOR, TEXCOORD ...
  uint32_t semantic_index = 0;
  uint32_t offset = 0;        // bytes from the vertex start
  uint32_t components = 4;
};

struct DrawCall {
  const fx::Effect* effect = nullptr;
  const fx::Pass* pass = nullptr;
  const uint8_t* constants = nullptr;  // effect->cbuffer_size bytes
  std::array<Texture*, 16> textures{};
  std::array<SamplerState, 16> samplers{};
  const void* vertices = nullptr;      // host floats, laid out as `layout`
  uint32_t vertex_stride = 0;
  uint32_t vertex_count = 0;
  std::vector<VertexAttribute> layout;
  const uint16_t* indices16 = nullptr;
  const uint32_t* indices32 = nullptr;
  uint32_t index_count = 0;
  plume::RenderPrimitiveTopology topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
};

class Renderer {
 public:
  static Renderer& Get();

  bool Initialize(const rex::NativeWindow& window, const RendererConfig& config,
                  const std::filesystem::path& effect_dir);
  void Shutdown();
  bool IsReady() const { return device_ != nullptr; }

  const fx::EffectLibrary& Effects() const { return effects_; }
  const RendererConfig& Config() const { return config_; }

  // Resources. Thread-safe with respect to the render thread.
  Texture* CreateTexture(uint32_t width, uint32_t height, uint32_t mips, plume::RenderFormat format);
  // A render target the game draws into, sized in game pixels. With `scale`
  // it follows the internal resolution like the scene does (images such as the
  // level previews); without, it keeps the exact size (data grids).
  Texture* CreateRenderTarget(uint32_t game_width, uint32_t game_height, plume::RenderFormat format,
                              bool scale = true);
  void UploadTexture(Texture* texture, uint32_t mip, const void* data, uint32_t row_pitch, uint32_t rows);
  void DestroyTexture(Texture* texture);

  // Frame. All calls on the game's render thread.
  bool BeginFrame();
  void SetRenderTarget(Texture* target);  // nullptr: the scene (back buffer)
  void SetViewport(float x, float y, float w, float h, float min_z = 0.0f, float max_z = 1.0f,
                   const int32_t* scissor = nullptr);  // game pixels; scissor = left, top, right, bottom
  void Clear(const float rgba[4], bool color, bool depth, float z);
  // Narrows the scissor to a rectangle in game pixels until Unclip().
  void ClipTo(float x0, float y0, float x1, float y1);
  void Unclip();
  void Draw(const DrawCall& draw);
  void EndFrame();

  void OnResize();

  // Any thread: new options, applied at the start of the next frame. MSAA and
  // internal resolution rebuild the scene targets; HDR, the API and the GPU
  // only change on the next start.
  void Reconfigure(const RendererConfig& config);

 private:
  struct FrameResources {
    std::unique_ptr<plume::RenderCommandList> commands;
    std::unique_ptr<plume::RenderCommandFence> fence;
    std::unique_ptr<plume::RenderCommandSemaphore> acquire;
    std::unique_ptr<plume::RenderBuffer> upload;  // vertices, indices, constants
    uint8_t* upload_ptr = nullptr;
    uint64_t upload_used = 0;
    std::vector<std::unique_ptr<plume::RenderBuffer>> cbuffers;  // one per draw, reused
    std::vector<uint8_t*> cbuffer_ptrs;
    size_t cbuffers_used = 0;
    std::vector<std::unique_ptr<plume::RenderDescriptorSet>> game_sets, post_sets;
    std::vector<std::unique_ptr<Texture>> retired;  // freed once this frame's fence passes
    size_t game_sets_used = 0, post_sets_used = 0;
    std::vector<std::unique_ptr<plume::RenderBuffer>> staging;  // texture uploads in flight
    bool submitted = false;
  };

  bool CreateDevice(const rex::NativeWindow& window);
  void CreateSceneTargets();
  void CreatePostPipelines();
  plume::RenderSampler* GetSampler(const SamplerState& state);
  plume::RenderPipeline* GetPipeline(const DrawCall& draw, plume::RenderFormat rt_format,
                                     uint32_t samples, bool depth);
  uint64_t Allocate(uint64_t size, uint64_t align, void** cpu);
  plume::RenderBuffer* NextConstantBuffer(void** cpu);
  plume::RenderDescriptorSet* NextSet(bool post);
  void Transition(Texture& t, plume::RenderTextureLayout layout);
  void BindTarget();
  void RunPost(plume::RenderTexture* src, uint32_t sw, uint32_t sh, plume::RenderPipeline* pipeline,
               plume::RenderFramebuffer* dst, uint32_t dw, uint32_t dh, const float dst_rect[4],
               float mode);
  void ComputeOutputRect(uint32_t window_w, uint32_t window_h, float rect[4]) const;

  void ApplyPendingConfig();

  RendererConfig config_;
  std::mutex resource_mutex_;
  std::mutex pending_mutex_;
  std::optional<RendererConfig> pending_config_;
  uint32_t requested_msaa_ = 4;
  std::array<int32_t, 4> scissor_px_{0, 0, 0, 0};  // the last viewport's scissor, target pixels

  std::unique_ptr<plume::RenderInterface> interface_;
  std::unique_ptr<plume::RenderDevice> device_;
  std::unique_ptr<plume::RenderCommandQueue> queue_;
  std::unique_ptr<plume::RenderSwapChain> swapchain_;
  std::vector<std::unique_ptr<plume::RenderFramebuffer>> swap_framebuffers_;
  std::vector<std::unique_ptr<plume::RenderCommandSemaphore>> release_;
  plume::RenderShaderFormat shader_format_ = plume::RenderShaderFormat::UNKNOWN;
  plume::RenderFormat swap_format_ = plume::RenderFormat::B8G8R8A8_UNORM;

  static constexpr uint32_t kFrames = 2;
  std::array<FrameResources, kFrames> frames_;
  uint32_t frame_ = 0;
  uint32_t swap_index_ = 0;
  bool in_frame_ = false;

  // Scene targets.
  Texture scene_;           // MSAA color (or single sample when msaa = 1)
  Texture scene_resolved_;  // single sample, sampled by the post chain
  Texture post_a_;          // ping-pong for post effects
  std::unique_ptr<plume::RenderTexture> scene_depth_;
  uint32_t scene_w_ = 0, scene_h_ = 0;
  plume::RenderFormat scene_format_ = plume::RenderFormat::R8G8B8A8_UNORM;

  // Current target state.
  Texture* target_ = nullptr;
  float target_scale_x_ = 1.0f, target_scale_y_ = 1.0f;

  // Pipelines.
  std::unique_ptr<plume::RenderPipelineLayout> game_layout_;
  std::unique_ptr<plume::RenderPipelineLayout> post_layout_;
  plume::RenderDescriptorSetBuilder game_set_builder_;
  plume::RenderDescriptorSetBuilder post_set_builder_;
  std::unordered_map<uint64_t, std::unique_ptr<plume::RenderPipeline>> pipelines_;
  std::unordered_map<uint64_t, std::unique_ptr<plume::RenderSampler>> samplers_;
  std::unique_ptr<plume::RenderShader> fullscreen_vs_, present_ps_, fxaa_ps_, cas_ps_;
  std::unique_ptr<plume::RenderPipeline> present_pipeline_, fxaa_pipeline_, cas_pipeline_;
  std::unique_ptr<plume::RenderSampler> linear_clamp_, point_clamp_;
  std::unique_ptr<plume::RenderTexture> white_;  // bound for unset texture slots

  std::vector<std::unique_ptr<Texture>> textures_;
  fx::EffectLibrary effects_;
};

}  // namespace nplus::gfx
