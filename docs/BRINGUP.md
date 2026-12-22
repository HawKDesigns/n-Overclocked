# Native renderer bring-up

This page records what has been verified so far, what the native renderer does today, and
what is left before the Xenos fallback can be dropped.

## Verified

Checked against `default.xex` v0.0.1.4 (2007-12-26, FNV-1a `370fe2d25b177331`):

- **Codegen** validates with an empty manifest: every function is reachable from `.pdata` and the
  call graph. No `[entrypoint.functions]` entries are needed.
- **The whole game compiles and links** with the hooks and the Plume renderer
  (tested with Clang 20 on Linux and Plume's Vulkan backend).
- **The game boots**, mounts its data and loads all 12 effects. The trace hook on
  `EffectsManager::LoadEffect` logged every effect path at runtime, e.g.
  `r4="DATA:shaders\levelshader.fx"`.
- **All 12 game effects convert**: `fxconv` turns them into SM6 HLSL, and DXC compiles every
  entry point to both DXIL and SPIR-V with no errors.
- **The main menu renders natively** (see below).

## What the native renderer does

The game ships its shaders as **HLSL effect source** (`Data0.zip/Shaders/*.fx`) and compiles them on
the console at load time with the XDK's FXL ("effects lite") compiler linked into the XEX. So no
Xenos microcode is translated anywhere:

1. `fxconv` (launcher build step) turns each `.fx` into SM6 HLSL with one `packoffset` constant
   buffer, compiles every entry point to DXIL and SPIR-V with DXC, and records parameters,
   samplers, techniques, passes and render states as JSON.
2. At runtime the bridge (`project/src/d3d/engine_bridge.cpp`) hooks the engine's FXL and D3D calls.
   Each hook runs the original recompiled function as well, so the guest's own state stays intact.
3. Every guest draw becomes a `gfx::Renderer::Draw`: the converted effect pass, constants read from
   the FXL parameter block, textures converted from guest memory (cached by fetch constant), and the
   vertices decoded from the guest vertex declaration into 4×float attributes.
4. End of frame: MSAA resolve → FXAA-style pass → optional sharpening → scaled into the swap chain.

**Verified (Vulkan/lavapipe on Linux):** the main menu renders entirely through this path:
background art, menu panels, icons, the live level preview (tiles, ninja, drones, gold) and the
pixel font. About 110,000 draws per 600 frames, none dropped. Compared against a Xenos-renderer
capture of the same screen.

### How a draw is reconstructed

| Piece | Source |
|---|---|
| Effect | `Effect::LoadEffect` (`822F6340`): FXL effect pointer ↔ converted effect by file name |
| Pass | FXL `BeginPass` internals (`822F5618`): pass pointer → index into FXL's pass array (+528, 20-byte stride) |
| Constants | port of FXL `GetParameterHandle` (`822F5AD8`); data address as `SetVector`/`SetMatrix` compute it; matrices are stored one column per register and transposed back |
| Textures | `Effect::SetTexture` (`822F6570`) stores the D3D texture in the **sampler** parameter's data slot (sampler name from the engine's texture→sampler table). Samplers bound only by register (Font.fx) come from tracking `D3DDevice_SetTexture` (`8227DDB0`) |
| Vertices | `BeginVertices` (`8226A110`, inline vertices: read at the next hooked call) and `DrawVertices` (`8226AB78`, stream 0 via `SetStreamSource` `82270940`); declaration at device+11812 |
| Viewport/scissor | read from the device per draw: viewport floats at +12640, window scissor registers at +10436/+10440 |
| Clears | `ClearF` (`822918B0`) |
| Frame | D3D swap (`82285E68`) ends the host frame and begins the next |

### Things that differ from stock D3D9 and why the bridge handles them

- **Sticky fetch constants.** `D3DDevice_SetTexture` only rewrites a sampler's fetch constant when the
  texture is non-null. FXL's Commit binds null for Font's register-only samplers right after the font
  renderer binds its glyph pages, so the GPU keeps the glyph page. The bridge mirrors that.
- **Depth.** N+ clears depth with z = 0 through an engine-specific `ClearF`, yet every pass tests
  `LESS_EQUAL` and none writes depth. The native depth buffer is cleared to the far plane, which
  gives the same result as the hardware.
- **One descriptor binding per register.** The converted shaders bind every texture and sampler on its
  own (`[[vk::binding(16 + n)]]`). The pipeline layout once declared them as one 16-element array per
  type: the same thing to D3D12, but on Vulkan bindings 17..31 and 33..47 were undeclared. Lavapipe
  coped; AMD dropped Font (six glyph pages), i.e. all text. Runs now pass the Khronos validation
  layer with no errors (`VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`).
- **Depth clipping.** Pipelines clip against the near and far planes like Xenos. Plume's default turns
  clipping off (depth *clamp* on Vulkan), which needs a device feature Plume never enables; lavapipe
  ignored that, but AMD drew geometry crossing the camera plane as screen-sized wedges.
- **Depth test.** Passes test depth but none writes it, so the native pipelines skip the test unless a
  pass also writes depth: with z at the far plane the outcome would hang on GPU rounding.
- **Sampler defaults.** Samplers without a `sampler_state` use D3D's defaults (point filtering), which
  keeps the pixel font crisp. Empty slots read as transparent black, like an unset fetch constant.
- **0xE0000000 addresses.** Vertex and texture fetch constants keep the full 32-bit address. In the
  0xE0000000 range (4 KB pages) physical memory is 4 KB further along, as `MmGetPhysicalAddress`
  reports it. The level geometry, the menu's side panel, the font pages and the splash images live
  there; reading them 4 KB early rotated textures sideways and emptied the level.
- **Recycled textures.** The game reuses texture objects and memory, so the texture cache checks the
  whole fetch constant plus a sample of the texels once per frame. Replaced textures are released
  only after the GPU has finished the frames that used them.
- **No half-pixel shift.** Tested: the 2D lines up with D3D12/Vulkan pixel centres as is.

## Hook map (`project/src/d3d/hook_map.h`)

Engine functions were identified by their error strings; FXL and D3D functions by their code and by
runtime traces (the discovery build logged one frame of calls with arguments).

| Address | Function |
|---|---|
| `822D7BF8` | `EffectsManager::LoadEffect` (trace only) |
| `822F6340` | `Effect::LoadEffect` (this, path): FXL effect pointer at this+0 |
| `822F6570` | `Effect::SetTexture` (this, name, texture ref) |
| `822F5AD8` / `822F5D28` / `822F5DE8` | FXL `GetParameterHandle` / `SetVector` / `SetMatrix` |
| `822F5618` / `822F6050` | FXL `BeginPass` internals / `EndPass` |
| `8248F848` | FXL `Commit` |
| `8227DDB0` | `D3DDevice_SetTexture` (device, sampler, texture, dirty mask) |
| `8226A110` / `8226AB78` | `BeginVertices` / `DrawVertices` |
| `82270940` | `SetStreamSource` |
| `82270BB8` / `82270F20` | `SetRenderTarget` / `SetDepthStencilSurface` |
| `8226DF68` | `SetViewport` (floats in f1–f6, stored at device+12640) |
| `82270760` | `SetScissorRect` (also writes the hardware window scissor) |
| `822918B0` | `ClearF` |
| `82291C58` | `Resolve` (only from `RenderFrame`, into the front buffer) |
| `82285E68` | D3D swap |
| `822E3738` | `GraphicsEngine::RenderFrame`; its `SetRenderTarget` call site `822E3894` identifies the main target |
| `82294B88` | D3D Clear with a packed colour (r7), used by the render-to-texture helper |
| `8228D3C0` | D3D Resolve (dest texture in r6); `82291C58` is RenderFrame's front-buffer wrapper |

## What is left

1. **Offscreen render targets.** Done for colour surfaces. Each guest surface bound with
   `SetRenderTarget` gets a native target sized from the surface header (`+36`: width-1 << 18,
   height-1 << 3; format in the D3DFORMAT at `+40`). 8888 surfaces follow the internal resolution, so
   the level previews (190x142 in the episode select, 825x625 behind the level intro card) are drawn
   sharp at high resolutions; float/data formats keep their exact size. The engine's render-to-texture
   helper (`822F81B0` begin / `822F82B8` end) clears with the packed-colour Clear `82294B88` and
   copies with `Resolve` `8228D3C0` (dest texture in r6). A resolve hands the native target to that
   texture (looked up before guest texels in `TextureFromGuest`, valid while its fetch constant is
   unchanged) and gives the surface the texture's previous target, so nothing is copied. Surfaces in
   other formats are still skipped and counted as "unsupported offscreen" in the draw summary.
2. **Windows bring-up.** The first Windows runs crashed during renderer init on both D3D12 and Vulkan.
   D3D12's 256-byte row pitch for uploads is now honoured, scene targets are capped to the GPU limits
   and a memory budget, and each init step is logged (`renderer init: ...`) to pin down any remaining
   failure.
3. ~~Missing `+` markers and dashes above spaces on the main menu~~: fixed (0xE0000000 texture
   addresses).
4. **Gameplay and D3D12.** Verified so far: the main menu on Vulkan. Gameplay screens and the
   Direct3D 12 backend still need a check on real hardware.
5. When those work, make `native` the default and build with `NPLUS_XENOS_FALLBACK=OFF`. In native mode
   the Xenos *null* driver still runs the D3D command stream for its fences; hooking the remaining
   D3D device functions would remove that too.

With trace on, frame 1800 (about 30 s in at 60 fps) is also dumped draw by draw (`nplus frame dump #N`:
effect/pass, primitive, decoded position bounds, viewport, scissor, texture bound, first constant row),
for comparing a real GPU against a known-good capture.

Every 600 frames (and at frame 600 always) the log gets a line like
`native draws over the last frames: N drawn, 0 outside an FXL pass, 0 to unsupported offscreen targets, 0 unsupported`.
Turn on **Game → Trace engine render calls** for that summary every 600 frames plus the first 64
calls of the traced engine functions.

`tools/re/` holds the scripts used to build the map: an STFS extractor, an xref/call-graph indexer for
the decrypted image, and query helpers (`strings_in`, `callers`, `callees`). The decrypted image comes
from ReXGlue's XEX loader (see `tools/re/README.md`).

## Fixed: image decoder crash (setjmp/longjmp)

The crash at guest `0x823DA8C8` (read of `0x1A4`, game thread `822F7398`) happened on both Linux and
Windows. The image decoders that D3DX uses to load the game's PNG textures report errors with
`setjmp`/`longjmp`. Codegen had no addresses for them, so the error handler "returned" into a null
decoder state. The manifest now names them:

| Function | Address | Identified by |
|---|---|---|
| `setjmp` | `0x824839D0` | saves f14–f31, r13–r31 and v-registers into `r3`; 12 callers, all in the decoders |
| `longjmp` | `0x824836B0` | restores the same layout from `r3` |

With them in place the game runs its frame loop (D3D swap each frame, level and batch rendering,
render target creation).

## Open: XAM crashes seen in the Linux sandbox

After the fix, two runs in the Linux sandbox crashed later inside ReXGlue's XAM code on the game's
network thread (`822F7398 → 82358470 → 82354C2C`): once in the `NetDll_sendto` error path, once in a
XAM heap allocation. That sandbox blocks outbound UDP, so these may not happen on a normal network.
Check them on Windows first.

### Testing menus without a controller

ReXGlue's keyboard-as-controller mode is off by default. Add this to `nplus.toml` to drive the menus from
the keyboard (Space = A, Backspace = B, W/A/S/D = left stick, Return = Start):

```toml
[hid]
mnk_mode = true
```
