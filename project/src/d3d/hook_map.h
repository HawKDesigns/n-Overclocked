// Guest addresses in N+ (XBLA, title 5841085C, default.xex v0.0.1.4,
// built 2007-12-26) that the native renderer hooks.
//
// Found by static analysis of the decrypted image (tools/re) and confirmed
// with a discovery build that traced every function of the XDK D3D library
// while the game ran (see docs/BRINGUP.md). A different build of default.xex
// moves every address; the launcher checks the XEX before building.

#pragma once

#include <cstdint>

namespace nplus::hooks {

// ---------------------------------------------------------------- engine (Slick Entertainment)
inline constexpr uint32_t kEffectsManager_LoadEffect = 0x822D7BF8;   // logs its name
inline constexpr uint32_t kEffectsManager_GetTextureSampler = 0x822D7FF0;
inline constexpr uint32_t kGraphicsEngine_BeginScene = 0x822E1B60;
inline constexpr uint32_t kGraphicsEngine_SetRenderCallback = 0x822E2648;
inline constexpr uint32_t kGraphicsEngine_DoWorkItem = 0x822E3048;
inline constexpr uint32_t kGraphicsEngine_RenderFrame = 0x822E3738;  // RT, clear, scenes, resolve, swap
inline constexpr uint32_t kTextureManager_LoadTexture = 0x822D1308;
inline constexpr uint32_t kTextureManager_CreateRenderTarget = 0x822D1678;
inline constexpr uint32_t kTextureManager_LoadPTCTexture = 0x822D1E38;

// Engine Effect class wrapping an FXL effect (engine Effect* -> +0 FXLEffect*).
inline constexpr uint32_t kEffect_LoadEffect = 0x822F6340;     // (this, path, pool): FXL compile + create
inline constexpr uint32_t kEffect_BeginPass = 0x822F67C0;      // (this, pass index)

// ---------------------------------------------------------------- XDK FXL (statically linked, out-of-line copies)
inline constexpr uint32_t kFXL_GetParameterHandle = 0x822F5AD8;  // (fxl, name) -> handle
inline constexpr uint32_t kFXL_SetVector = 0x822F5D28;           // (fxl, handle, float4*)
inline constexpr uint32_t kFXL_SetMatrix = 0x822F5DE8;           // (fxl, handle, float4x4*) stores transposed
inline constexpr uint32_t kFXL_BeginPassInternal = 0x822F5618;   // (fxl, pass*) sets VS/PS + states
inline constexpr uint32_t kFXL_EndPass = 0x822F6050;             // (fxl)
inline constexpr uint32_t kFXL_Commit = 0x8248F848;              // (fxl)

// FXL effect layout (from GetParameterHandle / SetVector / SetMatrix).
inline constexpr uint32_t kFxlLocalEntries = 264;    // u32 ptr: local parameter entries
inline constexpr uint32_t kFxlSharedEntriesPP = 268; // u32 ptr -> u32 ptr: shared (pool) entries
inline constexpr uint32_t kFxlLocalCount = 272;      // u32: local parameter count
inline constexpr uint32_t kFxlSharedCount = 276;     // u32: shared parameter count
inline constexpr uint32_t kFxlLocalData = 296;       // u32 ptr: local parameter data (16-byte rows)
inline constexpr uint32_t kFxlSharedDataPP = 300;    // u32 ptr -> u32 ptr: shared parameter data
inline constexpr uint32_t kFxlPasses = 528;          // u32 ptr: pass array, 20 bytes per pass
inline constexpr uint32_t kFxlLocalNames = 648;      // u32 ptr: local names, NUL separated
inline constexpr uint32_t kFxlSharedNamesPP = 656;   // u32 ptr -> u32 ptr: shared names
inline constexpr uint32_t kFxlPassStride = 20;

// ---------------------------------------------------------------- XDK D3D (statically linked)
inline constexpr uint32_t kD3D_SetFVF = 0x822603A8;            // (fvf, decl cache)
inline constexpr uint32_t kD3D_SetVertexShader = 0x82261868;   // (device, shader)
inline constexpr uint32_t kD3D_SetPixelShader = 0x82261408;    // (device, shader)
inline constexpr uint32_t kD3D_BeginVertices = 0x8226A110;     // (device, prim, count, stride) -> write ptr
inline constexpr uint32_t kD3D_DrawVertices = 0x8226AB78;      // (device, prim, start, count)
inline constexpr uint32_t kD3D_SetViewport = 0x8226DF68;       // (device, f1..f6 = x, y, w, h, min_z, max_z)
inline constexpr uint32_t kD3D_SetScissorRect = 0x82270760;    // (device, RECT*)
inline constexpr uint32_t kD3D_SetStreamSource = 0x82270940;   // (device, stream, vb, offset, stride)
inline constexpr uint32_t kD3D_SetRenderTarget = 0x82270BB8;   // (device, index, surface)
inline constexpr uint32_t kD3D_SetDepthStencil = 0x82270F20;   // (device, surface)
inline constexpr uint32_t kD3D_ClearF = 0x822918B0;            // (device, flags?, count, rects, float4* color, f1 = z)
inline constexpr uint32_t kD3D_ResolveFront = 0x82291C58;      // front-buffer wrapper around kD3D_Resolve
// The only caller of the kernel's VdSwap: one call per presented frame.
inline constexpr uint32_t kD3DDevice_Swap = 0x82285E68;
// Return address of the main frame's SetRenderTarget call (inside kGraphicsEngine_RenderFrame):
// the surface it sets is the back buffer.
inline constexpr uint32_t kMainRenderTargetCallSite = 0x822E3894;

// D3D device layout.
inline constexpr uint32_t kDeviceViewport = 12640;           // f32 x, y, w, h, min_z, max_z (SetViewport 0x8226DF68)
// PA_SC_WINDOW_SCISSOR_TL / _BR as SetScissorRect (0x82270760) computes them:
// the viewport, intersected with the scissor rect while scissor test is on.
// x in bits 0-14, y in bits 16-30. SetViewport re-runs SetScissorRect.
inline constexpr uint32_t kDeviceWindowScissorTL = 10436;
inline constexpr uint32_t kDeviceWindowScissorBR = 10440;
inline constexpr uint32_t kD3D_SetTexture = 0x8227DDB0;        // (device, sampler, texture, dirty mask)
// Offscreen targets. The engine's render-to-texture helper (0x822F81B0 /
// 0x822F82B8, used for the level previews) binds a surface, clears it with
// the packed-colour Clear below, draws, then Resolves into a texture.
inline constexpr uint32_t kD3D_ClearPacked = 0x82294B88;       // (device, ..., D3DCOLOR in r7)
inline constexpr uint32_t kD3D_Resolve = 0x8228D3C0;           // (device, flags, rects, dest texture in r6, ...)
inline constexpr uint32_t kSurfaceSize = 36;    // D3DSurface: (width-1) << 18 | (height-1) << 3
inline constexpr uint32_t kSurfaceFormat = 40;  // D3DSurface: D3DFORMAT, low 6 bits = GPU texture format
inline constexpr uint32_t kDeviceVertexDeclaration = 11812;  // u32 ptr: current vertex declaration
// Vertex declaration: u32 count at +24, D3DVERTEXELEMENT9 (12 bytes) array at +52.
inline constexpr uint32_t kDeclCount = 24;
inline constexpr uint32_t kDeclElements = 52;
// Vertex buffer: GPU vertex fetch constant at +0x18 (dword0 = physical address | type).
inline constexpr uint32_t kVertexBufferFetch = 0x18;

// Byte offset of the GPU texture fetch constant inside a guest D3D texture
// header. The bridge confirms it on the first textures it sees and searches
// nearby offsets if the fetch type does not match.
inline constexpr uint32_t kTextureFetchOffset = 0x1C;

}  // namespace nplus::hooks
