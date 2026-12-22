#include "gfx/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <rex/logging/log_category.h>

#if defined(_WIN32)
#include "fullscreen_vs.dxil.h"
#include "present_ps.dxil.h"
#include "fxaa_ps.dxil.h"
#include "cas_ps.dxil.h"
#endif
#include "fullscreen_vs.spirv.h"
#include "present_ps.spirv.h"
#include "fxaa_ps.spirv.h"
#include "cas_ps.spirv.h"

namespace plume {
#if defined(_WIN32)
extern std::unique_ptr<RenderInterface> CreateD3D12Interface();
#endif
extern std::unique_ptr<RenderInterface> CreateVulkanInterface();
}  // namespace plume

namespace nplus::gfx {

using namespace plume;

namespace {

constexpr uint64_t kUploadBytes = 32ull << 20;  // per frame
constexpr uint64_t kConstantBytes = 1024;        // largest effect constant buffer, rounded up
constexpr uint32_t kTextureBase = 16;
constexpr uint32_t kSamplerBase = 32;
constexpr uint32_t kSlots = 16;

struct PostConstants {
  float src_size[4];
  float dst_rect[4];
  float params[4];
};

uint64_t Mix(uint64_t h, uint64_t v) {
  h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
  return h;
}

RenderSampleCounts ToSampleCount(uint32_t n) {
  switch (n) {
    case 2: return RenderSampleCount::COUNT_2;
    case 4: return RenderSampleCount::COUNT_4;
    case 8: return RenderSampleCount::COUNT_8;
    default: return RenderSampleCount::COUNT_1;
  }
}

RenderFormat AttributeFormat(uint32_t components) {
  switch (components) {
    case 1: return RenderFormat::R32_FLOAT;
    case 2: return RenderFormat::R32G32_FLOAT;
    case 3: return RenderFormat::R32G32B32_FLOAT;
    default: return RenderFormat::R32G32B32A32_FLOAT;
  }
}

}  // namespace

uint64_t SamplerState::Key() const {
  uint64_t k = uint64_t(min) | (uint64_t(mag) << 4) | (uint64_t(mip) << 8) | (uint64_t(u) << 12) |
               (uint64_t(v) << 16) | (uint64_t(w) << 20) | (uint64_t(anisotropic) << 24);
  return k;
}

Renderer& Renderer::Get() {
  static Renderer renderer;
  return renderer;
}

bool Renderer::Initialize(const rex::NativeWindow& window, const RendererConfig& config,
                          const std::filesystem::path& effect_dir) {
  config_ = config;
  config_.msaa = std::clamp<uint32_t>(config_.msaa, 1, 8);
  requested_msaa_ = config_.msaa;
  REXLOG_INFO("nplus: renderer init: {} MSAA {}x, internal scale {:.2f}, vsync {}, adapter '{}'", config_.api,
              config_.msaa, config_.internal_scale, config_.vsync, config_.adapter);
  if (!CreateDevice(window)) return false;
  REXLOG_INFO("nplus: renderer init: device {} ready, swap chain {}x{}", device_->getDescription().name,
              swapchain_->getWidth(), swapchain_->getHeight());

  // Pipeline layout for the game's effects: b0, t16..t31, s32..s47 in set 0.
  // One binding per register: the converted shaders declare each texture and
  // sampler as its own binding ([[vk::binding(16 + n)]]), and in Vulkan a
  // 16-element array at binding 16 is not the same thing (bindings 17..31 would
  // be undeclared, which AMD's driver does not forgive). Descriptor indices stay
  // 1..16 for textures and 17..32 for samplers.
  game_set_builder_.begin();
  game_set_builder_.addConstantBuffer(0);
  for (uint32_t i = 0; i < kSlots; ++i) game_set_builder_.addTexture(kTextureBase + i);
  for (uint32_t i = 0; i < kSlots; ++i) game_set_builder_.addSampler(kSamplerBase + i);
  game_set_builder_.end();
  RenderPipelineLayoutBuilder gl;
  gl.begin(false, true);
  gl.addDescriptorSet(game_set_builder_);
  gl.end();
  game_layout_ = gl.create(device_.get());

  // Post chain layout: b0, t16, s32 (linear), s33 (point).
  linear_clamp_ = [&] {
    RenderSamplerDesc d;
    d.minFilter = d.magFilter = RenderFilter::LINEAR;
    d.mipmapMode = RenderMipmapMode::NEAREST;
    d.addressU = d.addressV = d.addressW = RenderTextureAddressMode::CLAMP;
    return device_->createSampler(d);
  }();
  point_clamp_ = [&] {
    RenderSamplerDesc d;
    d.minFilter = d.magFilter = RenderFilter::NEAREST;
    d.mipmapMode = RenderMipmapMode::NEAREST;
    d.addressU = d.addressV = d.addressW = RenderTextureAddressMode::CLAMP;
    return device_->createSampler(d);
  }();
  post_set_builder_.begin();
  post_set_builder_.addConstantBuffer(0);
  post_set_builder_.addTexture(kTextureBase);
  post_set_builder_.addImmutableSampler(kSamplerBase, linear_clamp_.get());
  post_set_builder_.addImmutableSampler(kSamplerBase + 1, point_clamp_.get());
  post_set_builder_.end();
  RenderPipelineLayoutBuilder pl;
  pl.begin(false, false);
  pl.addDescriptorSet(post_set_builder_);
  pl.end();
  post_layout_ = pl.create(device_.get());

  // A 1x1 transparent-black texture for texture slots the game leaves empty:
  // an unset Xenos fetch constant reads as zeros (Font.fx selects among six
  // pages, only some of which a given string binds).
  white_ = device_->createTexture(RenderTextureDesc::Texture2D(1, 1, 1, RenderFormat::R8G8B8A8_UNORM));

  if (!effects_.Load(effect_dir, device_.get(), shader_format_)) {
    REXLOG_ERROR("nplus: no converted effects in {}. Run the launcher's build step.", effect_dir.string());
  }

  REXLOG_INFO("nplus: renderer init: frame resources");
  for (auto& f : frames_) {
    f.commands = queue_->createCommandList();
    f.fence = device_->createCommandFence();
    f.acquire = device_->createCommandSemaphore();
    f.upload = device_->createBuffer(RenderBufferDesc::UploadBuffer(
        kUploadBytes, RenderBufferFlag::VERTEX | RenderBufferFlag::INDEX | RenderBufferFlag::CONSTANT));
    f.upload_ptr = static_cast<uint8_t*>(f.upload->map());
  }

  REXLOG_INFO("nplus: renderer init: post-process pipelines");
  CreatePostPipelines();
  REXLOG_INFO("nplus: renderer init: scene targets");
  CreateSceneTargets();
  REXLOG_INFO("nplus: renderer init: scene {}x{}, MSAA {}x; first texture upload", scene_w_, scene_h_, config_.msaa);

  // Fill the empty-slot texture once.
  {
    uint32_t px = 0x00000000u;
    Texture tmp;
    tmp.texture = std::move(white_);
    tmp.width = tmp.height = 1;
    tmp.format = RenderFormat::R8G8B8A8_UNORM;
    UploadTexture(&tmp, 0, &px, 4, 1);
    white_ = std::move(tmp.texture);
  }

  REXLOG_INFO("nplus: native renderer ready ({}, {}), scene {}x{}, MSAA {}x", config_.api,
              device_->getDescription().name, scene_w_, scene_h_, config_.msaa);
  return true;
}

bool Renderer::CreateDevice(const rex::NativeWindow& window) {
#if defined(_WIN32)
  if (config_.api == "vulkan") interface_ = CreateVulkanInterface();
  else interface_ = CreateD3D12Interface();
  RenderWindow render_window = static_cast<HWND>(window.window);
#else
  interface_ = CreateVulkanInterface();
  RenderWindow render_window{};
  render_window.display = static_cast<Display*>(window.display);
  render_window.window = static_cast<Window>(reinterpret_cast<uintptr_t>(window.window));
#endif
  if (!interface_) {
    REXLOG_ERROR("nplus: could not create the {} interface", config_.api);
    return false;
  }
  device_ = interface_->createDevice(config_.adapter);
  if (!device_) {
    REXLOG_ERROR("nplus: no usable GPU for {}", config_.api);
    return false;
  }
  shader_format_ = interface_->getCapabilities().shaderFormat;
  queue_ = device_->createCommandQueue(RenderCommandListType::DIRECT);
  swap_format_ = config_.hdr ? RenderFormat::R16G16B16A16_FLOAT : RenderFormat::B8G8R8A8_UNORM;
  swapchain_ = queue_->createSwapChain(RenderSwapChainDesc(render_window, swap_format_, 3, false, config_.frame_latency));
  if (!swapchain_) {
    REXLOG_ERROR("nplus: swap chain creation failed");
    return false;
  }
  swapchain_->setVsyncEnabled(config_.vsync);
  swapchain_->resize();
  OnResize();
  return true;
}

void Renderer::OnResize() {
  swap_framebuffers_.clear();
  for (uint32_t i = 0; i < swapchain_->getTextureCount(); ++i) {
    const RenderTexture* tex = swapchain_->getTexture(i);
    RenderFramebufferDesc fb;
    fb.colorAttachments = &tex;
    fb.colorAttachmentsCount = 1;
    swap_framebuffers_.push_back(device_->createFramebuffer(fb));
  }
  while (release_.size() < swapchain_->getTextureCount()) release_.push_back(device_->createCommandSemaphore());
}

void Renderer::ComputeOutputRect(uint32_t ww, uint32_t wh, float rect[4]) const {
  float w = float(ww), h = float(wh);
  if (!config_.keep_aspect) {
    rect[0] = rect[1] = 0.0f;
    rect[2] = w;
    rect[3] = h;
    return;
  }
  const float aspect = float(config_.game_width) / float(config_.game_height);
  float dw = w, dh = std::floor(w / aspect);
  if (dh > h) dh = h, dw = std::floor(h * aspect);
  if (config_.scale_filter == "integer") {
    // Largest whole multiple of the scene that fits.
    float k = std::max(1.0f, std::floor(std::min(w / float(scene_w_), h / float(scene_h_))));
    dw = float(scene_w_) * k;
    dh = float(scene_h_) * k;
  }
  rect[0] = std::floor((w - dw) * 0.5f);
  rect[1] = std::floor((h - dh) * 0.5f);
  rect[2] = dw;
  rect[3] = dh;
}

void Renderer::CreateSceneTargets() {
  float rect[4];
  uint32_t ww = std::max(1u, swapchain_->getWidth()), wh = std::max(1u, swapchain_->getHeight());
  // Scene size: the 16:9 area of the window times the internal scale.
  const float aspect = float(config_.game_width) / float(config_.game_height);
  float dw = float(ww), dh = std::floor(float(ww) / aspect);
  if (dh > wh) dh = float(wh), dw = std::floor(float(wh) * aspect);
  // Internal scale is relative to the window, which is already well above the
  // game's 720p; more than 2x the window (or 8K) only costs memory and time.
  double s = config_.internal_scale > 0.0 ? config_.internal_scale : 1.0;
  if (s > 2.0) {
    REXLOG_WARN("nplus: internal scale {:.2f} limited to 2.00", s);
    s = 2.0;
  }
  if (dw * s > 7680.0 || dh * s > 4320.0) s = std::min(7680.0 / dw, 4320.0 / dh);
  scene_w_ = std::max(64u, uint32_t(std::lround(dw * s)));
  scene_h_ = std::max(36u, uint32_t(std::lround(dh * s)));
  (void)rect;
  // Stay inside the 16384 texel limit of D3D12/Vulkan.
  if (scene_w_ > 16384 || scene_h_ > 16384) {
    const double f = 16384.0 / std::max(scene_w_, scene_h_);
    scene_w_ = uint32_t(scene_w_ * f), scene_h_ = uint32_t(scene_h_ * f);
    REXLOG_WARN("nplus: internal resolution capped to {}x{} (GPU texture size limit)", scene_w_, scene_h_);
  }

  // MSAA support for the scene format.
  RenderSampleCounts supported = device_->getSampleCountsSupported(scene_format_);
  while (config_.msaa > 1 && !(supported & ToSampleCount(config_.msaa))) config_.msaa >>= 1;
  // Colour + depth samples at 4 bytes each; keep the MSAA targets under ~1.5 GB.
  const uint64_t kSampleBudget = (1536ull << 20) / 8;
  while (config_.msaa > 1 && uint64_t(scene_w_) * scene_h_ * config_.msaa > kSampleBudget) {
    config_.msaa >>= 1;
    REXLOG_WARN("nplus: MSAA lowered to {}x for a {}x{} scene", config_.msaa, scene_w_, scene_h_);
  }

  auto make_color = [&](Texture& t, uint32_t w, uint32_t h, uint32_t samples) {
    t = Texture{};
    t.width = w;
    t.height = h;
    t.format = scene_format_;
    t.render_target = true;
    RenderClearValue clear = RenderClearValue::Color(RenderColor(0, 0, 0, 1), scene_format_);
    t.texture = device_->createTexture(RenderTextureDesc::ColorTarget(w, h, scene_format_, RenderMultisampling(), &clear));
    if (samples > 1)
      t.msaa = device_->createTexture(RenderTextureDesc::ColorTarget(w, h, scene_format_, RenderMultisampling(ToSampleCount(samples)), &clear));
    t.layout = RenderTextureLayout::UNKNOWN;
  };
  make_color(scene_, scene_w_, scene_h_, config_.msaa);
  make_color(scene_resolved_, scene_w_, scene_h_, 1);
  make_color(post_a_, scene_w_, scene_h_, 1);
  scene_depth_ = device_->createTexture(RenderTextureDesc::DepthTarget(
      scene_w_, scene_h_, RenderFormat::D32_FLOAT, RenderMultisampling(ToSampleCount(config_.msaa))));

  RenderFramebufferDesc fb;
  const RenderTexture* color = scene_.msaa ? scene_.msaa.get() : scene_.texture.get();
  fb.colorAttachments = &color;
  fb.colorAttachmentsCount = 1;
  fb.depthAttachment = scene_depth_.get();
  scene_.framebuffer = device_->createFramebuffer(fb);
  for (Texture* t : {&scene_resolved_, &post_a_}) {
    const RenderTexture* c = t->texture.get();
    RenderFramebufferDesc d;
    d.colorAttachments = &c;
    d.colorAttachmentsCount = 1;
    t->framebuffer = device_->createFramebuffer(d);
  }
  pipelines_.clear();  // sample count may have changed
}

void Renderer::CreatePostPipelines() {
  const bool dxil = shader_format_ == RenderShaderFormat::DXIL;
  auto make = [&](const unsigned char* dx, size_t dxs, const unsigned char* sp, size_t sps, const char* entry) {
    return dxil ? device_->createShader(dx, dxs, entry, shader_format_) : device_->createShader(sp, sps, entry, shader_format_);
  };
#if defined(_WIN32)
#define NPLUS_SHADER(n, e) make(k_##n##_dxil, sizeof(k_##n##_dxil), k_##n##_spirv, sizeof(k_##n##_spirv), e)
#else
#define NPLUS_SHADER(n, e) make(nullptr, 0, k_##n##_spirv, sizeof(k_##n##_spirv), e)
#endif
  fullscreen_vs_ = NPLUS_SHADER(fullscreen_vs, "VSMain");
  present_ps_ = NPLUS_SHADER(present_ps, "PSMain");
  fxaa_ps_ = NPLUS_SHADER(fxaa_ps, "PSMain");
  cas_ps_ = NPLUS_SHADER(cas_ps, "PSMain");
#undef NPLUS_SHADER
  auto pipeline = [&](RenderShader* ps, RenderFormat format) {
    RenderGraphicsPipelineDesc d;
    d.pipelineLayout = post_layout_.get();
    d.depthClipEnabled = true;  // valid without the depthClamp feature
    d.vertexShader = fullscreen_vs_.get();
    d.pixelShader = ps;
    d.renderTargetFormat[0] = format;
    d.renderTargetBlend[0] = RenderBlendDesc::Copy();
    d.renderTargetCount = 1;
    d.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
    return device_->createGraphicsPipeline(d);
  };
  present_pipeline_ = pipeline(present_ps_.get(), swap_format_);
  fxaa_pipeline_ = pipeline(fxaa_ps_.get(), scene_format_);
  cas_pipeline_ = pipeline(cas_ps_.get(), scene_format_);
}

void Renderer::Shutdown() {
  if (!device_) return;
  for (auto& f : frames_)
    if (f.submitted) queue_->waitForCommandFence(f.fence.get());
  for (auto& f : frames_) {
    if (f.upload) f.upload->unmap();
    f = FrameResources{};
  }
  pipelines_.clear();
  samplers_.clear();
  textures_.clear();
  effects_.Unload();
  fullscreen_vs_.reset();
  present_ps_.reset();
  fxaa_ps_.reset();
  cas_ps_.reset();
  scene_ = Texture{};
  scene_resolved_ = Texture{};
  post_a_ = Texture{};
  scene_depth_.reset();
  present_pipeline_.reset();
  fxaa_pipeline_.reset();
  cas_pipeline_.reset();
  swap_framebuffers_.clear();
  release_.clear();
  swapchain_.reset();
  queue_.reset();
  game_layout_.reset();
  post_layout_.reset();
  linear_clamp_.reset();
  point_clamp_.reset();
  white_.reset();
  device_.reset();
  interface_.reset();
}

Texture* Renderer::CreateTexture(uint32_t w, uint32_t h, uint32_t mips, RenderFormat format) {
  std::lock_guard lock(resource_mutex_);
  auto t = std::make_unique<Texture>();
  t->width = w;
  t->height = h;
  t->mips = std::max(1u, mips);
  t->format = format;
  t->texture = device_->createTexture(RenderTextureDesc::Texture2D(w, h, t->mips, format));
  textures_.push_back(std::move(t));
  return textures_.back().get();
}

Texture* Renderer::CreateRenderTarget(uint32_t gw, uint32_t gh, RenderFormat format, bool scale) {
  std::lock_guard lock(resource_mutex_);
  auto t = std::make_unique<Texture>();
  const double sx = scale ? double(scene_w_) / double(config_.game_width) : 1.0;
  const double sy = scale ? double(scene_h_) / double(config_.game_height) : 1.0;
  t->width = std::clamp(uint32_t(std::lround(gw * sx)), 1u, 8192u);
  t->height = std::clamp(uint32_t(std::lround(gh * sy)), 1u, 8192u);
  t->game_width = gw;
  t->game_height = gh;
  t->scaled = scale;
  t->format = format;
  t->render_target = true;
  t->texture = device_->createTexture(RenderTextureDesc::ColorTarget(t->width, t->height, format));
  const RenderTexture* c = t->texture.get();
  RenderFramebufferDesc d;
  d.colorAttachments = &c;
  d.colorAttachmentsCount = 1;
  t->framebuffer = device_->createFramebuffer(d);
  textures_.push_back(std::move(t));
  return textures_.back().get();
}

void Renderer::DestroyTexture(Texture* texture) {
  std::lock_guard lock(resource_mutex_);
  // Draws already recorded in the current frame (and frames still on the GPU)
  // may use it: retire it into the current frame slot, which is released only
  // after that slot's fence has passed.
  auto it = std::find_if(textures_.begin(), textures_.end(), [&](auto& p) { return p.get() == texture; });
  if (it == textures_.end()) return;
  frames_[frame_].retired.push_back(std::move(*it));
  textures_.erase(it);
}

void Renderer::UploadTexture(Texture* t, uint32_t mip, const void* data, uint32_t row_pitch, uint32_t rows) {
  // Copy through a staging buffer on a one-off command list; textures are
  // created at load time, so this is not on the per-frame path.
  // D3D12 needs a 256-byte aligned row pitch in the staging buffer; Vulkan is
  // fine with it too, so rows are always padded.
  const uint32_t pitch = (row_pitch + 255u) & ~255u;
  const uint64_t size = uint64_t(pitch) * rows;
  auto staging = device_->createBuffer(RenderBufferDesc::UploadBuffer(size));
  auto* dst = static_cast<uint8_t*>(staging->map());
  if (!dst) {
    REXLOG_ERROR("nplus: texture upload: could not map a {} byte staging buffer", size);
    return;
  }
  for (uint32_t r = 0; r < rows; ++r)
    std::memcpy(dst + size_t(r) * pitch, static_cast<const uint8_t*>(data) + size_t(r) * row_pitch, row_pitch);
  staging->unmap();
  row_pitch = pitch;
  uint32_t w = std::max(1u, t->width >> mip), h = std::max(1u, t->height >> mip);
  // Row width in texels for the footprint (block formats count blocks * 4).
  uint32_t row_texels = w;
  switch (t->format) {
    case RenderFormat::BC1_UNORM: row_texels = row_pitch / 8 * 4; break;
    case RenderFormat::BC2_UNORM:
    case RenderFormat::BC3_UNORM: row_texels = row_pitch / 16 * 4; break;
    case RenderFormat::R8_UNORM: row_texels = row_pitch; break;
    case RenderFormat::R8G8_UNORM: row_texels = row_pitch / 2; break;
    case RenderFormat::R16G16B16A16_FLOAT:
    case RenderFormat::R16G16B16A16_UNORM:
    case RenderFormat::R32G32_FLOAT: row_texels = row_pitch / 8; break;
    case RenderFormat::R32G32B32A32_FLOAT: row_texels = row_pitch / 16; break;
    default: row_texels = row_pitch / 4; break;
  }
  auto list = queue_->createCommandList();
  auto fence = device_->createCommandFence();
  list->begin();
  list->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(t->texture.get(), RenderTextureLayout::COPY_DEST));
  list->copyTextureRegion(RenderTextureCopyLocation::Subresource(t->texture.get(), mip),
                          RenderTextureCopyLocation::PlacedFootprint(staging.get(), t->format, w, h, 1, row_texels));
  list->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(t->texture.get(), RenderTextureLayout::SHADER_READ));
  list->end();
  const RenderCommandList* l = list.get();
  queue_->executeCommandLists(&l, 1, nullptr, 0, nullptr, 0, fence.get());
  queue_->waitForCommandFence(fence.get());
  t->layout = RenderTextureLayout::SHADER_READ;
}

uint64_t Renderer::Allocate(uint64_t size, uint64_t align, void** cpu) {
  FrameResources& f = frames_[frame_];
  uint64_t off = (f.upload_used + align - 1) & ~(align - 1);
  if (off + size > kUploadBytes) {
    static bool warned = false;
    if (!warned) REXLOG_WARN("nplus: per-frame upload buffer is full; draws are being dropped");
    warned = true;
    return UINT64_MAX;
  }
  f.upload_used = off + size;
  *cpu = f.upload_ptr + off;
  return off;
}

RenderBuffer* Renderer::NextConstantBuffer(void** cpu) {
  // Plume binds constant buffers whole (no offset on Vulkan), so each draw gets
  // its own small persistently mapped buffer from a per-frame pool.
  FrameResources& f = frames_[frame_];
  if (f.cbuffers_used == f.cbuffers.size()) {
    f.cbuffers.push_back(device_->createBuffer(RenderBufferDesc::UploadBuffer(kConstantBytes, RenderBufferFlag::CONSTANT)));
    f.cbuffer_ptrs.push_back(static_cast<uint8_t*>(f.cbuffers.back()->map()));
  }
  *cpu = f.cbuffer_ptrs[f.cbuffers_used];
  return f.cbuffers[f.cbuffers_used++].get();
}

RenderDescriptorSet* Renderer::NextSet(bool post) {
  FrameResources& f = frames_[frame_];
  auto& pool = post ? f.post_sets : f.game_sets;
  size_t& used = post ? f.post_sets_used : f.game_sets_used;
  if (used == pool.size())
    pool.push_back(post ? post_set_builder_.create(device_.get()) : game_set_builder_.create(device_.get()));
  return pool[used++].get();
}

void Renderer::Transition(Texture& t, RenderTextureLayout layout) {
  if (t.layout == layout) return;
  frames_[frame_].commands->barriers(RenderBarrierStage::GRAPHICS | RenderBarrierStage::COPY,
                                     RenderTextureBarrier(t.texture.get(), layout));
  t.layout = layout;
}

void Renderer::Reconfigure(const RendererConfig& config) {
  std::lock_guard lock(pending_mutex_);
  pending_config_ = config;
}

void Renderer::ApplyPendingConfig() {
  RendererConfig want;
  {
    std::lock_guard lock(pending_mutex_);
    if (!pending_config_) return;
    want = *pending_config_;
    pending_config_.reset();
  }
  // Fixed for the life of the device.
  want.api = config_.api, want.adapter = config_.adapter, want.hdr = config_.hdr, want.debug = config_.debug;
  want.game_width = config_.game_width, want.game_height = config_.game_height;
  want.msaa = std::clamp<uint32_t>(want.msaa, 1, 8);
  // config_.msaa may have been lowered to what the GPU supports; compare with what was asked.
  const bool targets = want.msaa != requested_msaa_ || want.internal_scale != config_.internal_scale;
  const bool samplers = want.anisotropy != config_.anisotropy;
  if (targets || samplers)
    for (auto& fr : frames_)
      if (fr.submitted) queue_->waitForCommandFence(fr.fence.get()), fr.submitted = false;
  if (want.vsync != config_.vsync) swapchain_->setVsyncEnabled(want.vsync);
  requested_msaa_ = want.msaa;
  config_ = want;
  if (samplers) samplers_.clear();
  if (targets) CreateSceneTargets();
  REXLOG_INFO("nplus: renderer options: MSAA {}x, internal scale {:.2f}, fxaa {}, sharpen {:.2f}, aniso {}, {}, vsync {}",
              config_.msaa, config_.internal_scale, config_.fxaa, config_.sharpen, config_.anisotropy,
              config_.scale_filter, config_.vsync);
}

bool Renderer::BeginFrame() {
  if (!device_ || in_frame_) return in_frame_;
  if (frames_[frame_].submitted) {
    queue_->waitForCommandFence(frames_[frame_].fence.get());
    frames_[frame_].submitted = false;
  }
  ApplyPendingConfig();
  FrameResources& f = frames_[frame_];
  if (f.submitted) {
    queue_->waitForCommandFence(f.fence.get());
    f.submitted = false;
  }
  f.retired.clear();
  f.upload_used = 0;
  f.game_sets_used = f.post_sets_used = 0;
  f.cbuffers_used = 0;
  f.staging.clear();

  if (swapchain_->needsResize()) {
    for (auto& fr : frames_)
      if (fr.submitted) queue_->waitForCommandFence(fr.fence.get()), fr.submitted = false;
    swap_framebuffers_.clear();
    swapchain_->resize();
    OnResize();
    CreateSceneTargets();
  }
  if (swapchain_->isEmpty()) return false;  // minimized
  if (!swapchain_->acquireTexture(f.acquire.get(), &swap_index_)) return false;

  f.commands->begin();
  in_frame_ = true;
  target_ = nullptr;
  BindTarget();
  return true;
}

void Renderer::BindTarget() {
  auto& cl = *frames_[frame_].commands;
  if (!target_) {
    RenderTexture* color = scene_.msaa ? scene_.msaa.get() : scene_.texture.get();
    cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(color, RenderTextureLayout::COLOR_WRITE));
    cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(scene_depth_.get(), RenderTextureLayout::DEPTH_WRITE));
    cl.setFramebuffer(scene_.framebuffer.get());
    target_scale_x_ = float(scene_w_) / float(config_.game_width);
    target_scale_y_ = float(scene_h_) / float(config_.game_height);
  } else {
    Transition(*target_, RenderTextureLayout::COLOR_WRITE);
    cl.setFramebuffer(target_->framebuffer.get());
    target_scale_x_ = target_->game_width ? float(target_->width) / float(target_->game_width) : 1.0f;
    target_scale_y_ = target_->game_height ? float(target_->height) / float(target_->game_height) : 1.0f;
  }
  uint32_t w = target_ ? target_->width : scene_w_, h = target_ ? target_->height : scene_h_;
  cl.setViewports(RenderViewport(0, 0, float(w), float(h)));
  cl.setScissors(RenderRect(0, 0, int32_t(w), int32_t(h)));
}

void Renderer::SetRenderTarget(Texture* target) {
  if (!in_frame_ || target == target_) return;
  target_ = target;
  BindTarget();
}

void Renderer::SetViewport(float x, float y, float w, float h, float min_z, float max_z, const int32_t* scissor) {
  if (!in_frame_) return;
  auto& cl = *frames_[frame_].commands;
  // No half-pixel shift: N+ draws its 2D at integer coordinates and lines up
  // with D3D12/Vulkan pixel centres as is (checked against the Xenos path).
  x *= target_scale_x_, y *= target_scale_y_, w *= target_scale_x_, h *= target_scale_y_;
  RenderViewport vp(x, y, w, h, min_z, max_z);
  cl.setViewports(vp);
  int32_t l = int32_t(std::floor(x)), t = int32_t(std::floor(y));
  int32_t r = int32_t(std::ceil(x + w)), b = int32_t(std::ceil(y + h));
  if (scissor) {
    l = std::max(l, int32_t(std::floor(scissor[0] * target_scale_x_)));
    t = std::max(t, int32_t(std::floor(scissor[1] * target_scale_y_)));
    r = std::min(r, int32_t(std::ceil(scissor[2] * target_scale_x_)));
    b = std::min(b, int32_t(std::ceil(scissor[3] * target_scale_y_)));
  }
  const int32_t tw = int32_t(target_ ? target_->width : scene_w_), th = int32_t(target_ ? target_->height : scene_h_);
  l = std::clamp(l, 0, tw), r = std::clamp(r, l, tw), t = std::clamp(t, 0, th), b = std::clamp(b, t, th);
  cl.setScissors(RenderRect(l, t, r, b));
  scissor_px_ = {l, t, r, b};
}

void Renderer::ClipTo(float x0, float y0, float x1, float y1) {
  if (!in_frame_) return;
  const int32_t l = std::max(scissor_px_[0], int32_t(std::floor(x0 * target_scale_x_)));
  const int32_t t = std::max(scissor_px_[1], int32_t(std::floor(y0 * target_scale_y_)));
  const int32_t r = std::max(l, std::min(scissor_px_[2], int32_t(std::ceil(x1 * target_scale_x_))));
  const int32_t b = std::max(t, std::min(scissor_px_[3], int32_t(std::ceil(y1 * target_scale_y_))));
  frames_[frame_].commands->setScissors(RenderRect(l, t, r, b));
}

void Renderer::Unclip() {
  if (!in_frame_) return;
  frames_[frame_].commands->setScissors(RenderRect(scissor_px_[0], scissor_px_[1], scissor_px_[2], scissor_px_[3]));
}

void Renderer::Clear(const float rgba[4], bool color, bool depth, float z) {
  if (!in_frame_) return;
  auto& cl = *frames_[frame_].commands;
  if (color) cl.clearColor(0, RenderColor(rgba[0], rgba[1], rgba[2], rgba[3]));
  if (depth && !target_) cl.clearDepth(true, z);
}

RenderSampler* Renderer::GetSampler(const SamplerState& s) {
  uint64_t key = s.Key();
  auto it = samplers_.find(key);
  if (it != samplers_.end()) return it->second.get();
  RenderSamplerDesc d;
  d.minFilter = s.min;
  d.magFilter = s.mag;
  d.mipmapMode = s.mip;
  d.addressU = s.u;
  d.addressV = s.v;
  d.addressW = s.w;
  d.anisotropyEnabled = s.anisotropic && config_.anisotropy > 1 && s.min == RenderFilter::LINEAR;
  d.maxAnisotropy = config_.anisotropy;
  auto smp = device_->createSampler(d);
  auto* raw = smp.get();
  samplers_[key] = std::move(smp);
  return raw;
}

RenderPipeline* Renderer::GetPipeline(const DrawCall& dc, RenderFormat rt_format, uint32_t samples, bool depth) {
  const fx::Pass& pass = *dc.pass;
  uint64_t key = reinterpret_cast<uintptr_t>(dc.pass);
  key = Mix(key, uint64_t(rt_format) | (uint64_t(samples) << 8) | (uint64_t(depth) << 12) | (uint64_t(dc.topology) << 16));
  key = Mix(key, dc.vertex_stride);
  for (auto& a : dc.layout) {
    key = Mix(key, a.offset | (a.components << 16) | (a.semantic_index << 20));
    for (char c : a.semantic_name) key = Mix(key, uint64_t(c));
  }
  auto it = pipelines_.find(key);
  if (it != pipelines_.end()) return it->second.get();

  const fx::Shader* vs = dc.effect->FindShader(pass.vs, "vs");
  const fx::Shader* ps = dc.effect->FindShader(pass.ps, "ps");
  if (!vs || !ps || !vs->shader || !ps->shader) {
    REXLOG_WARN("nplus: effect {} pass {} has no host shaders", dc.effect->name, pass.name);
    pipelines_[key] = nullptr;
    return nullptr;
  }

  // Input layout: every attribute the shader reads, found by semantic in the
  // stream the bridge built. Missing ones read a zero slot.
  std::vector<RenderInputElement> elements;
  std::vector<std::string> names;  // keep semantic strings alive
  names.reserve(vs->inputs.size());
  for (auto& in : vs->inputs) {
    const VertexAttribute* found = nullptr;
    for (auto& a : dc.layout)
      if (a.semantic_name == in.semantic_name && a.semantic_index == in.semantic_index) found = &a;
    names.push_back(in.semantic_name);
    uint32_t offset = found ? found->offset : 0;
    elements.emplace_back(names.back().c_str(), in.semantic_index, in.location,
                          AttributeFormat(found ? found->components : in.components), 0, offset);
  }
  RenderInputSlot slot(0, dc.vertex_stride);

  RenderGraphicsPipelineDesc d;
  d.pipelineLayout = game_layout_.get();
  d.vertexShader = vs->shader.get();
  d.pixelShader = ps->shader.get();
  d.inputSlots = &slot;
  d.inputSlotsCount = 1;
  d.inputElements = elements.data();
  d.inputElementsCount = uint32_t(elements.size());
  d.primitiveTopology = dc.topology == RenderPrimitiveTopology::TRIANGLE_FAN ? RenderPrimitiveTopology::TRIANGLE_LIST : dc.topology;
  // Clip against the near and far planes, like Xenos. Plume's default (false)
  // means depth *clamping* on Vulkan, which needs a device feature Plume does
  // not enable, and lets triangles crossing the camera plane explode across
  // the screen.
  d.depthClipEnabled = true;
  d.cullMode = pass.state.cull;
  d.frontFace = RenderFrontFace::CLOCKWISE;
  // N+ never writes depth (every pass has ZWRITEENABLE false), so a depth test
  // can only compare against the clear value; with z at the far plane the
  // result hangs on the GPU's rounding. Test only when the pass also writes.
  d.depthEnabled = depth && pass.state.depth_test && pass.state.depth_write;
  d.depthWriteEnabled = depth && pass.state.depth_write;
  d.depthFunction = pass.state.depth_func;
  d.depthTargetFormat = depth ? RenderFormat::D32_FLOAT : RenderFormat::UNKNOWN;
  d.multisampling = RenderMultisampling(ToSampleCount(samples));
  d.renderTargetFormat[0] = rt_format;
  d.renderTargetCount = 1;
  RenderBlendDesc b;
  b.blendEnabled = pass.state.blend;
  b.srcBlend = pass.state.src;
  b.dstBlend = pass.state.dst;
  b.blendOp = pass.state.op;
  b.srcBlendAlpha = pass.state.src;
  b.dstBlendAlpha = pass.state.dst;
  b.blendOpAlpha = pass.state.op;
  b.renderTargetWriteMask = pass.state.write_mask;
  d.renderTargetBlend[0] = b;
  // Logged before the driver compiles it, so a driver crash names the shader.
  REXLOG_INFO("nplus: building pipeline {}/{} (vs {}, ps {}, {} inputs, {}x MSAA)", dc.effect->name, pass.name, pass.vs,
              pass.ps, elements.size(), samples);
  auto p = device_->createGraphicsPipeline(d);
  auto* raw = p.get();
  pipelines_[key] = std::move(p);
  return raw;
}

void Renderer::Draw(const DrawCall& dc) {
  if (!in_frame_ || !dc.effect || !dc.pass || !dc.vertices || dc.vertex_count == 0) return;
  FrameResources& f = frames_[frame_];
  auto& cl = *f.commands;

  const bool to_scene = target_ == nullptr;
  RenderFormat rt_format = to_scene ? scene_format_ : target_->format;
  uint32_t samples = to_scene ? config_.msaa : 1;
  RenderPipeline* pipeline = GetPipeline(dc, rt_format, samples, to_scene);
  if (!pipeline) return;

  // Constants.
  void* cpu = nullptr;
  uint64_t cb_size = std::min<uint64_t>(kConstantBytes, (std::max<uint32_t>(dc.effect->cbuffer_size, 16) + 255) & ~255ull);
  RenderBuffer* cb = NextConstantBuffer(&cpu);
  std::memcpy(cpu, dc.constants ? dc.constants : dc.effect->defaults.data(),
              std::min<size_t>(cb_size, dc.effect->defaults.size()));

  // Vertices; fans are expanded to lists (Vulkan portability and D3D12 lack fans).
  std::vector<uint32_t> fan;
  const void* idx_src = dc.indices16 ? static_cast<const void*>(dc.indices16) : dc.indices32;
  uint32_t index_count = dc.index_count;
  bool idx32 = dc.indices32 != nullptr;
  if (dc.topology == RenderPrimitiveTopology::TRIANGLE_FAN) {
    uint32_t n = idx_src ? dc.index_count : dc.vertex_count;
    auto at = [&](uint32_t i) -> uint32_t {
      if (!idx_src) return i;
      return idx32 ? dc.indices32[i] : dc.indices16[i];
    };
    for (uint32_t i = 2; i < n; ++i) fan.insert(fan.end(), {at(0), at(i - 1), at(i)});
    idx_src = fan.data();
    index_count = uint32_t(fan.size());
    idx32 = true;
  }
  uint64_t vb_size = uint64_t(dc.vertex_stride) * dc.vertex_count;
  uint64_t vb_off = Allocate(vb_size, 16, &cpu);
  if (vb_off == UINT64_MAX) return;
  std::memcpy(cpu, dc.vertices, vb_size);
  uint64_t ib_off = 0;
  if (idx_src) {
    uint64_t ib_size = uint64_t(index_count) * (idx32 ? 4 : 2);
    ib_off = Allocate(ib_size, 4, &cpu);
    if (ib_off == UINT64_MAX) return;
    std::memcpy(cpu, idx_src, ib_size);
  }

  // Descriptors.
  RenderDescriptorSet* set = NextSet(false);
  set->setBuffer(0, cb, cb_size);
  for (uint32_t i = 0; i < kSlots; ++i) {
    Texture* t = dc.textures[i];
    if (t && t->texture) {
      if (t->render_target) Transition(*t, RenderTextureLayout::SHADER_READ);
      set->setTexture(1 + i, t->texture.get(), RenderTextureLayout::SHADER_READ);
    } else {
      set->setTexture(1 + i, white_.get(), RenderTextureLayout::SHADER_READ);
    }
    set->setSampler(1 + kSlots + i, GetSampler(dc.samplers[i]));
  }
  if (target_) Transition(*target_, RenderTextureLayout::COLOR_WRITE);

  cl.setGraphicsPipelineLayout(game_layout_.get());
  cl.setPipeline(pipeline);
  cl.setGraphicsDescriptorSet(set, 0);
  RenderVertexBufferView vbv(f.upload->at(vb_off), uint32_t(vb_size));
  RenderInputSlot slot(0, dc.vertex_stride);
  cl.setVertexBuffers(0, &vbv, 1, &slot);
  if (idx_src) {
    RenderIndexBufferView ibv(f.upload->at(ib_off), index_count * (idx32 ? 4 : 2),
                              idx32 ? RenderFormat::R32_UINT : RenderFormat::R16_UINT);
    cl.setIndexBuffer(&ibv);
    cl.drawIndexedInstanced(index_count, 1, 0, 0, 0);
  } else {
    cl.drawInstanced(dc.vertex_count, 1, 0, 0);
  }
}

void Renderer::RunPost(RenderTexture* src, uint32_t sw, uint32_t sh, RenderPipeline* pipeline,
                       RenderFramebuffer* dst, uint32_t dw, uint32_t dh, const float rect[4], float mode) {
  FrameResources& f = frames_[frame_];
  auto& cl = *f.commands;
  void* cpu = nullptr;
  RenderBuffer* cb = NextConstantBuffer(&cpu);
  PostConstants pc{};
  pc.src_size[0] = float(sw);
  pc.src_size[1] = float(sh);
  pc.src_size[2] = 1.0f / float(sw);
  pc.src_size[3] = 1.0f / float(sh);
  std::memcpy(pc.dst_rect, rect, sizeof(pc.dst_rect));
  pc.params[0] = config_.sharpen;
  pc.params[1] = mode;
  std::memcpy(cpu, &pc, sizeof(pc));
  RenderDescriptorSet* set = NextSet(true);
  set->setBuffer(0, cb, 256);
  set->setTexture(1, src, RenderTextureLayout::SHADER_READ);
  cl.setFramebuffer(dst);
  cl.setViewports(RenderViewport(rect[0], rect[1], rect[2], rect[3]));
  cl.setScissors(RenderRect(int32_t(rect[0]), int32_t(rect[1]), int32_t(rect[0] + rect[2]), int32_t(rect[1] + rect[3])));
  cl.setGraphicsPipelineLayout(post_layout_.get());
  cl.setPipeline(pipeline);
  cl.setGraphicsDescriptorSet(set, 0);
  cl.drawInstanced(3, 1, 0, 0);
  (void)dw;
  (void)dh;
}

void Renderer::EndFrame() {
  if (!in_frame_) return;
  FrameResources& f = frames_[frame_];
  auto& cl = *f.commands;

  // Resolve MSAA.
  RenderTexture* scene_out;
  if (scene_.msaa) {
    cl.barriers(RenderBarrierStage::COPY, RenderTextureBarrier(scene_.msaa.get(), RenderTextureLayout::RESOLVE_SOURCE));
    cl.barriers(RenderBarrierStage::COPY, RenderTextureBarrier(scene_resolved_.texture.get(), RenderTextureLayout::RESOLVE_DEST));
    cl.resolveTexture(scene_resolved_.texture.get(), scene_.msaa.get());
    scene_out = scene_resolved_.texture.get();
  } else {
    scene_out = scene_.texture.get();
  }
  cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(scene_out, RenderTextureLayout::SHADER_READ));

  const float full[4] = {0, 0, float(scene_w_), float(scene_h_)};
  // Edge AA into post_a_, then optional sharpening back into the resolved target.
  RenderTexture* current = scene_out;
  if (config_.fxaa) {
    cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(post_a_.texture.get(), RenderTextureLayout::COLOR_WRITE));
    RunPost(current, scene_w_, scene_h_, fxaa_pipeline_.get(), post_a_.framebuffer.get(), scene_w_, scene_h_, full, 0);
    cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(post_a_.texture.get(), RenderTextureLayout::SHADER_READ));
    current = post_a_.texture.get();
  }
  if (config_.sharpen > 0.0f) {
    Texture& dst = current == post_a_.texture.get() ? scene_resolved_ : post_a_;
    cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(dst.texture.get(), RenderTextureLayout::COLOR_WRITE));
    RunPost(current, scene_w_, scene_h_, cas_pipeline_.get(), dst.framebuffer.get(), scene_w_, scene_h_, full, 0);
    cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(dst.texture.get(), RenderTextureLayout::SHADER_READ));
    current = dst.texture.get();
  }

  // Scale into the swap chain.
  RenderTexture* back = swapchain_->getTexture(swap_index_);
  cl.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(back, RenderTextureLayout::COLOR_WRITE));
  cl.setFramebuffer(swap_framebuffers_[swap_index_].get());
  uint32_t ww = swapchain_->getWidth(), wh = swapchain_->getHeight();
  cl.setViewports(RenderViewport(0, 0, float(ww), float(wh)));
  cl.setScissors(RenderRect(0, 0, int32_t(ww), int32_t(wh)));
  cl.clearColor(0, RenderColor(0, 0, 0, 1));
  float rect[4];
  ComputeOutputRect(ww, wh, rect);
  float mode = config_.scale_filter == "sharp_bilinear" ? 1.0f
             : (config_.scale_filter == "integer" || config_.scale_filter == "nearest") ? 2.0f : 0.0f;
  RunPost(current, scene_w_, scene_h_, present_pipeline_.get(), swap_framebuffers_[swap_index_].get(), ww, wh, rect, mode);
  cl.barriers(RenderBarrierStage::NONE, RenderTextureBarrier(back, RenderTextureLayout::PRESENT));
  cl.end();

  // The scene targets start the next frame in a known state.
  scene_.layout = scene_resolved_.layout = post_a_.layout = RenderTextureLayout::UNKNOWN;

  const RenderCommandList* list = f.commands.get();
  RenderCommandSemaphore* wait = f.acquire.get();
  RenderCommandSemaphore* signal = release_[swap_index_].get();
  queue_->executeCommandLists(&list, 1, &wait, 1, &signal, 1, f.fence.get());
  f.submitted = true;
  swapchain_->present(swap_index_, &signal, 1);
  // "Max queued frames = 1": finish this frame on the GPU before the CPU
  // starts the next one (no CPU/GPU overlap at all).
  if (config_.frame_latency <= 1) {
    queue_->waitForCommandFence(f.fence.get());
    f.submitted = false;
  }
  in_frame_ = false;
  frame_ = (frame_ + 1) % kFrames;
}

}  // namespace nplus::gfx
