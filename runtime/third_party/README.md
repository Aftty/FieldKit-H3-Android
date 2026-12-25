# Runtime dependencies

| Folder | What it is | Where it comes from | Licence |
|---|---|---|---|
| `fsr3/` | AMD FSR 3.1 shaders (GLSL): the upscaler (the "FSR 3.1" choice of the game's MetalFX upscaler), frame interpolation and optical flow (the "FSR 3.1" frame generation). Shaders only: `tools/build_fsr3_shaders.py` compiles them to SPIR-V (`runtime/graphics/metal/shaders/fsr3_*.spv.inc`, `fsr3fi_*.spv.inc`, `fsr3of_*.spv.inc`), which is compiled into `libmachlator.so`; the host code is our own (`metal_runtime_mtlfx.inl`, `mtlfx::fsr3`; `metal_runtime_mtlfx_fsrfg.inl`, `mtlfx::fsrfg`) | AMD FidelityFX SDK 1.1.4 (FSR 3.1.4), `sdk/include/FidelityFX/gpu` and `sdk/src/backends/vk/shaders/{fsr3upscaler,frameinterpolation,opticalflow}` | MIT (`fsr3/LICENSE.txt`) |
| `fsr4lite/` | The FSR 4 Lite engine: AMD's FSR 4.1.2 INT8 network as Vulkan compute passes, and the same network on Qualcomm's NPU through QNN (the "FSR 4 Lite" choice of the game's MetalFX upscaler) | `michaelisomer-cyber/Winlator-NeuralScale`, commit `6d102e3386093368311ae5a1592a44b04d535591`; `fsr4lite/data/`: AMD's shaders (SPIR-V) and weights | engine **GPL-3.0** (`fsr4lite/LICENSE`), AMD's data MIT (`fsr4lite/AMD-FidelityFX-SDK-MIT.txt`) |
| `sqlite3/` | SQLite 3.50.4 (amalgamation), built as `libmlr_sqlite3.so`: macOS's `/usr/lib/libsqlite3.dylib` for the games that use it (`sqlite3/README.md`) | sqlite.org, by way of the npm package better-sqlite3 12.4.1 | public domain |
| `ffx_api/` | FidelityFX API headers | AMD FidelityFX SDK | [License](ffx_api/LICENSE.md) |

## Changes from the original sources

- `fsr4lite/` (2026-12-19): only the Lite engine and its NPU part are taken. `fsr4lite_bridge.*` and `fsr4lite_port.h` are
  ours. In the engine: it is called with the game's images and records into the runtime's command buffer instead of
  being a Vulkan layer's pass; any output size (AMD's shaders take theirs from push data, rounded to four pixels);
  reversed and standard depth; it works without `VK_KHR_compute_shader_derivatives`; the QNN libraries come from a folder
  it is given; a failing NPU hands the network back to the GPU; messages go to the runtime's log.
- `fsr3/`: only shader files are taken (the GLSL ones of the upscaler, frame interpolation and optical flow; no HLSL,
  no debug view pass, no host library). Frame interpolation and optical flow (2026-12-08), changes marked "Machlator":
  - `fsr3/gpu/frameinterpolation/ffx_frameinterpolation_callbacks_glsl.h`: the game's depth and motion vectors are
    `texture2DArray`, read with coordinates clamped to the render size; standard depth is flipped by specialization
    constant 0; non-finite motion becomes 0; the sampler moved from binding 1000 to 20; the output image has a fixed
    format (`FFX_FRAMEINTERPOLATION_OUTPUT_FORMAT`: rgba8 or rgba16f, one permutation of the two storing passes each)
    instead of AMD's unformatted one; its three accessors swap red and blue when the constant buffer's spare word
    (AMD's `_pad1`) is set, for a frame that is then copied as raw bytes into a BGRA texture; the distortion field is
    read only where specialization constant 1 says there is one (2026-12-16); accessors of the interface mask
    (`r_mlr_hud_mask`, `rw_mlr_hud_mask`: `r8`, kept across frames; 2026-12-16);
  - `fsr3/passes/mlr_frameinterpolation_hud_mask_pass.glsl` is not AMD's but ours (MIT; 2026-12-16): for a frame that can
    only be had with its interface in it, it marks the pixels that stand still while the game's motion vectors say the
    scene there moves;
  - `fsr3/gpu/frameinterpolation/ffx_frameinterpolation_common.h`, `ffx_frameinterpolation.h`,
    `ffx_frameinterpolation_inpainting.h`, `fsr3/passes/ffx_frameinterpolation_pass.glsl` and
    `ffx_frameinterpolation_inpainting_pass.glsl` (2026-12-16): with the flag
    `FFX_FRAMEINTERPOLATION_DISPATCH_MLR_HUD_MASK` in `dispatchFlags` the marked pixels keep the current frame's colour,
    and neither the interpolation nor the inpainting takes the scene's colour from them (in place of an earlier guard);
  - `fsr3/gpu/frameinterpolation/ffx_frameinterpolation_inpainting.h`: with a frame without the interface
    (`HUDLess`) a translucent interface is put over the generated scene by the share of the scene seen through it;
  - `fsr3/gpu/opticalflow/ffx_opticalflow_compute_optical_flow_v5.h` and
    `fsr3/passes/ffx_opticalflow_compute_optical_flow_advanced_pass_v5.glsl`: `BlockSad64` and
    `SadMapMinReduction256` reduce over the work group through one shared word and atomics instead of subgroup (wave)
    operations (AMD's code is right only where a subgroup holds 32 or 64 invocations; phones differ), and the pass no
    longer defines `FFX_WAVE` or requires `GL_KHR_shader_subgroup_basic`;
  - `fsr3/gpu/frameinterpolation/ffx_frameinterpolation.h` (2026-12-16): `SampleTextureBilinear` is one sample through the
    linear sampler instead of four texel reads;
  - `fsr3/gpu/opticalflow/ffx_opticalflow_callbacks_glsl.h` and `ffx_opticalflow_prepare_luma.h` (2026-12-16): when the
    flow's size is below the frame's (the runtime's half-size motion search), the luma is the mean of 2x2 frame pixels.

  The upscaler's changed files are `fsr3/gpu/fsr3upscaler/ffx_fsr3upscaler_callbacks_glsl.h` and, for the last point,
  `ffx_fsr3upscaler_reproject.h` (changes marked "Machlator"):
  - colour, depth and motion vectors are `texture2DArray` (the game's textures only have 2D-array views), read with
    coordinates clamped to the render size;
  - standard (non-reversed) depth is flipped by specialization constant 0;
  - NaN/Inf in colour and motion vectors become 0, and colour is clamped to 65000;
  - the output is an `image2DArray`, written only inside the output size;
  - the two samplers moved from bindings 1000/1001 to 13/14;
  - the luma history is declared `rgba16f`, which matches its allocation;
  - (2026-12-16) the game's exposure and reactive mask are `texture2DArray` as well; a missing or unusable exposure counts
    as 1, and the value is multiplied by a new last word of the constant buffer (1 / pre-exposure); the reactive and the composition mask are read only where specialization constants 1 and 2 say the game gives
    them; the NaN/Inf test of the colour is one comparison;
  - (2026-12-16) with `FFX_FSR3UPSCALER_MLR_CUBIC_HISTORY` (the pass `accumulate_cubic`) the history is read by one sample
    through the device's cubic filter (`VK_EXT_filter_cubic`, sampler at binding 15) at a slightly moved position instead of
    sixteen texel reads with Lanczos weights; the clamp to the four nearest texels stays.
