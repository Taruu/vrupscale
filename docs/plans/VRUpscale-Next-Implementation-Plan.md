# VRUpscale Next — implementation handoff

## Goal and first delivery

Render fewer pixels per eye, restore the requested output dimensions in SteamVR, and reduce jagged edges and shimmer without increasing trails on moving objects. Compare **total GPU frame time for both eyes** and actual headset output against upstream. A faster shader alone does not establish a win.

Start from [Zakhazerd/vrupscale main, 85d758a](https://github.com/Zakhazerd/vrupscale/tree/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2). Keep upstream history, MIT attribution, licenses, Windows x64, D3D11, HLSL, the native GUI and existing tests. No game hooks, game files, Unity packages, avatar shaders, pose jitter driver or streaming codec changes.

**First delivery — complete Track A.** Ship a working FSR 1 default, an opt-in tuned Hybrid preset, per-game resolution management, simple controls, diagnostic exports and benchmark results. **Track B — prototype both FSR 2 and DLSS Super Resolution using only low-resolution stereo color frames for scene data.** Keep these independent experiments outside the default build. Do not postpone Track A for either SDK.

### GPU priorities

**NVIDIA GeForce RTX is the primary target.** Develop, profile and validate both tracks on RTX first. Keep FSR 1 as the default even on RTX. In Track B, test both DLSS Super Resolution and FSR 2 on RTX. Enable NVIDIA acceleration only when the active compositor adapter and installed runtimes support it.

**AMD Radeon is a secondary compatibility target.** Preserve the portable D3D11 path and test Radeon hardware when available. AMD validation does not block the first NVIDIA release. Mark untested combinations as unverified.

| Path | NVIDIA RTX, primary | AMD Radeon, secondary |
|---|---|---|
| Standard upscaling | FSR 1, Temporal, Hybrid | Same shader paths |
| Experimental upscaling | DLSS SR or FSR 2 | FSR 2 if validated |
| Stereo depth | HLSL StereoBM or optional TensorRT/CUDA | HLSL StereoBM |
| Motion estimation | Shader flow or optional NVIDIA Optical Flow | Shader flow |

Detect capabilities on the D3D11 device actually rendering the eye textures. On Radeon, skip loading NVIDIA libraries and disable NVIDIA-only controls with a short explanation. If a saved profile requests an unavailable upscaler, use FSR 1 for that session and preserve the saved choice. Show the effective backend and reason in Diagnostics.

### One reconstruction method per frame

| Selected mode | Processing | Never run alongside it |
|---|---|---|
| FSR 1, default | Existing spatial EASU with optional RCAS | Temporal history, depth, optical flow, vendor temporal SDKs |
| Hybrid | Existing Temporal path tuned for reliable history and spatial rejection | Stereo matching, NVOFA, FSR 2 or DLSS |
| FSR 2, experimental | Image-derived inputs → FSR 2 once per eye | Hybrid accumulation, FXAA, FSR 1 or DLSS |
| DLSS SR, experimental | Same input preparation → DLSS once per eye | Hybrid accumulation, FXAA, FSR 1 or FSR 2 |

Keep original Temporal, Bilinear and passthrough available as controls. FSR 1 remains the safe fallback. Never execute a second full upscaler on successful output. Disable extra sharpening and separate AA for the experimental modes. Never wait for a future frame or generate synthetic frames.

## Track A — improve the existing renderer

### A1. Baseline, profiles and resolution

1. Build unchanged upstream, run the packaged immediate and deferred D3D11 tests and save the baseline. Reuse its shader build, proxy texture handling, texture classification, repeated-frame detection, GPU timers and control channel. Isolate fork settings, logs, shared memory and installer ownership. Disable upstream auto-update and auto-publish. Refuse to overwrite an unrelated proxy. Include uninstall and emergency restoration.
2. Replace VRChat-specific activation with the active OpenVR scene process and application key. New applications start in passthrough. Enable only opted-in games, with one profile per key. Ignore dashboard, overlays and unidentified processes. Clear per-eye state on app change, device reset, resolution change, discontinuity or backend switch. Preserve ordinary swapchain rotation.
3. Default enabled profiles to FSR 1 Ultra Quality, factor 1.30, RCAS 0.30, central 60% per axis, Catmull-Rom outside, FXAA off. Set GUI, compositor, missing/invalid settings and reset defaults consistently. Preserve explicit saved choices and numeric mode IDs. At 1×, describe FSR 1 as sharpening only. It has no temporal AA.
4. Save global resolution and Auto/Custom state durably before an automatic change. Keep the existing per-game multiplier. Request original global scale divided by the square of the selected per-axis factor. Verify actual submitted dimensions for both eyes before claiming a reduction. Never compound scale changes. Restore on disable, exit, game switch or uninstall. Recover interrupted changes on next launch, preserve independent user edits and report conflicts. If the game ignores changes, restore, show the measured result and return to passthrough. Keep manual mode available.
5. Test Native, 1.30× and 1.50× first. These request 100%, 59.2% and 44.4% of original pixels. Use the actual SteamVR recommended target. For a 2160 × 2160 example, inputs are approximately 2160 × 2160, 1662 × 1662 and 1440 × 1440 per eye. Preserve upstream's other presets. Respect vendor-supported dimensions in Track B.

### A2. Tune Hybrid before changing shaders

Build Hybrid as a named configuration of upstream Temporal. Do not add a separate frame-history engine. The [existing temporal shader](https://github.com/Zakhazerd/vrupscale/blob/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2/shaders/temporal.hlsl) already estimates global and local motion, reuses previous flow, tests confidence, clips history and rejects implausible samples.

1. Establish matched baselines for original Temporal, FSR 1 and the new preset. Start Hybrid with history strength 1.0, Moving objects 0.35, motion tolerance 1.0, central area 60%, Sharp history off, RCAS 0.20 and FXAA off. These are starting values to test.
2. Sweep Moving objects at 0, 0.35, 0.7 and 1.0, then tolerance at 0.75, 1.0 and 1.5. Keep scale, scene, sharpening and area fixed. Test 60% and full-frame processing separately. Select the least trailing preset that improves stationary-edge stability over FSR 1 and preserves legibility. Keep upstream Temporal available unchanged.
3. Only if the sweep leaves visible trails, refine the existing confidence and rejection logic. Reduce history on inconsistent motion, newly revealed surfaces and unstable silhouettes. Use current-frame spatial samples when confidence collapses. Preserve reliable history on thin static detail. Avoid a second full-image spatial pass. Add debug views for accepted history, rejection and motion confidence.
4. Track each eye independently, update only on a new real frame and reuse output on repeats. Retain the existing previous-flow predictor. Defer three-frame analysis and lookahead.

### A3. Simple GUI and debug mode

- Keep one native window with Upscaling, Profiles and Diagnostics tabs. Show current app, enable switch, algorithm, factor, original/input/output sizes per eye, automatic resolution, processing area, sharpness and instant comparison. Collapse advanced controls. Show requested mode, active mode and fallback reason separately.
- Store settings and profiles under %LOCALAPPDATA%\\VRUpscaleNext. Share validation across the GUI, CLI and compositor. Preserve --set and --status-file. Add --trace-seconds, --export-report, --restore-resolution and --reset-history. Version any shared-memory layout change. Fail safely on an incompatible controller.
- Extend the existing bounded asynchronous logger with Error, Info, Debug and Trace. Default to Info, summarize once per second and stop Trace after 60 seconds by default. Write application and compositor logs, performance CSV and frame-level JSONL. Rotate text logs at 16 MiB, keep five per source and count dropped records. No blocking disk writes, synchronous GPU queries, eye images or account information in logs.
- Log build, GPU, driver, runtime, refresh rate, profile, setting changes and recovery. Trace frame/eye IDs, texture size/format/slice, decisions, repeats, actual dispatches, history resets, memory, fallbacks and asynchronous GPU stage timings. Export a local sanitized ZIP on request. Show median, P95 and P99, both-eye processing cost, actual new frames and missed deadlines. Use N/A for unavailable measurements.

### A4. Fixed and gaze-tracked foveated upscaling

**Gaze-only mode.** Render the entire field of view once at reduced resolution. Keep the low-resolution image for peripheral vision. Extract one small patch per eye around the gaze point. Only the processing patch and its required search margins enter the selected reconstruction pipeline. See A5 for the moving-window algorithm and B6 for SDK recovery. No separate upscaling pass for peripheral pixels. Keep upstream's existing two-filter implementation as a comparison mode.

**Independent controls.** Use SteamVR pixel-count percentages for the whole-eye render setting. Test 50% and 70% of the original pixel count, equivalent to about 71% and 84% per axis. The gaze patch size is a separate percentage of each output axis. For a 2160 × 2160 target, 50% pixels gives roughly 1527 × 1527 input. A 40% × 40% gaze patch takes about 611 × 611 source pixels to 864 × 864 output before padding. Preserve field of view and use measured dimensions, including any runtime rounding. Keep the existing 1.30× preset as the standard mode default.

**Presentation feasibility comes first.** [Upstream swaps one texture for a full-size proxy](https://github.com/Zakhazerd/vrupscale/blob/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2/src/upscaler.cpp#L1-L11). Test whether the final compositor or streaming path can sample both the original texture and a separate high-resolution patch at the correct point before distortion and encoding. Use original UVs outside, patch-local UVs inside and a feathered transition inside the patch edge. Never leave the rest of a proxy uninitialized. Where a single full-size eye texture is mandatory, offer a clearly labeled compatibility mode with one fused composition pass that samples the original directly outside the patch. Count and disclose this full-frame cost. If the route cannot combine the two images, disable gaze-only mode for that route.

1. Reuse [upstream gaze tracking](https://github.com/Zakhazerd/vrupscale/blob/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2/src/gaze.cpp), per-eye projection, calibration, region placement, debug tint, blend band and history tracking. Keep the existing Bigscreen Beyond 2e provider. Add other providers independently only when a reliable PC-side gaze feed is available. GPU vendor alone does not determine headset support.
2. Expose **Full frame**, **Fixed center** (default) and **Follow gaze** per profile. Offer **Gaze-only patch** independently of upstream peripheral filtering. Use 60% of each axis when fixed and start with 40% when tracking. Retain the upstream 2% dead zone. Let users widen the region for streaming latency or visible peripheral blur. Keep the standard PICO 4 and Quest 2 on Fixed center unless a compatible external tracker supplies valid samples. Show actual mode, provider, sample age, calibration and fallback reason.
3. For FSR 1, run EASU and optional RCAS in the selected region. For Hybrid, keep motion analysis, history and accumulation local with the existing search margin. In gaze-only mode skip the upstream OUTER pass, peripheral sharpening and full-screen FXAA. Use the presentation path above. Do not compute a full expensive pass and mask pixels afterwards.
4. Sample the latest valid gaze once per real stereo frame. Map it separately into each eye's active content rectangle. Clamp at edges. On movement reuse history only in overlapping regions and initialize new strips from current color. Avoid rebuilding resources on every gaze movement. Hold the last position through brief blinks. After 0.5 seconds of missing or invalid data, return both eyes to Fixed center. Resume after stable valid samples. Log validity and timing without storing raw gaze coordinates.
5. Test synthetic gaze sweeps, rapid jumps, edge clamping, blinks, stale data, reconnects and repeated frames. Compare full, fixed and tracked processing at identical render resolution. A 40% × 40% rectangle covers 16% of output pixels before margins. Verify dispatch sizes and GPU captures show no peripheral reconstruction. Measure the presentation cost and inspect seams. Check text sharpness immediately after gaze shifts inside the streamed headset.

### A5. Preserve temporal detail as the gaze patch moves

**Cost goal.** Keep the expensive work local even during fast eye movements. Use the existing per-eye history machinery in Hybrid and apply the same placement rules to Track B through B5. FSR 1 is spatial and needs no history buffers. This option changes where reconstruction happens, independently of the game's render scale.

| Region | Width × height relative to one eye | Example at 2160 × 2160 |
|---|---|---|
| Visible high-quality patch | 40% × 40% | 864 × 864 |
| Temporal processing patch including margin | 50% × 50% | 1080 × 1080 |
| History margin on each side when centered | 5% per side | 108 pixels |
| Outside the temporal patch | 75% of image area | Original low-resolution source during composition |

Use these starting sizes for Follow gaze. Expose visible size and processing size under Advanced, enforce visible ≤ processing, and display the effective aligned sizes. Account separately for filter taps, motion search, stereo disparity margins and composition. The 25% processing footprint is a pixel count, not a frame-time prediction.

1. **Keep the processing window stable.** Move the visible region with calibrated gaze. Keep the larger work rectangle stationary while the visible rectangle fits within it. Recenter the work rectangle when the visible region would leave it. Align to shader tiles and clamp the origin at display edges, keeping dimensions unchanged. Use per-eye origins and one shared stereo frame ID. Never resize or recreate contexts during ordinary gaze motion.
2. **Retain valid overlap.** Save the last real frame's work origin and valid extent per eye. Reproject each current pixel into the previous work rectangle using scene motion and the origin shift exactly once. Reuse history only if the previous sample and filter footprint are inside valid bounds, correspondence is reliable and the surface was visible. Initialize uncovered strips and newly revealed surfaces from current spatial samples. Never stretch old patch content across a new region.
3. **Keep a small input cache.** For tracked temporal modes, retain up to two previous low-resolution full-eye input frames per eye in a GPU ring, independent of the current output patch. Use existing stable resources or store luminance only where sufficient. Copy before a source surface is recycled. Use the latest previous input for local motion after a shift. Consult the older input only for ambiguous matches and benchmark its incremental value. Never run full-eye flow, depth or temporal reconstruction to populate this cache. No CPU readback, future-frame wait or extra accumulation pass. Do not retain these frames for spatial mode. For two prior 1527 × 1527 frames per eye, R8 costs about 8.9 MiB total, RGBA8 about 35.6 MiB, excluding alignment and other buffers.
4. **Recover from a sudden jump.** If the new visible region lacks usable history, immediately show current-frame detail there. Hybrid rejects invalid samples locally. For vendor backends use B5. Do not display stale content at the new fixation or wait for history to accumulate. Clip the transition inside the visible patch. Normal eye movements must not force a full-frame reconstruction.
5. **Protect continuity.** Repeated compositor frames never advance the input ring or accumulation. On tracking loss follow A4. On game switch, device reset, render-size change or frame discontinuity invalidate both eyes and the input cache. Keep one valid stereo pair on screen during recovery.

## Track B — one image-only experiment with two backends

### B1. Establish what the images can supply

Use only the current undistorted left/right color textures and previous real color textures for scene information. Allow frame identity, timing, viewport bounds and static headset calibration for eye geometry. Do not use game depth, engine motion vectors, camera matrices from game memory, dynamic tracking input or injected jitter. No dependency on an exposed game API. If calibration is unavailable, skip metric-depth claims and record the limitation.

**The main risk is sampling quality.** The compositor cannot reliably recover the game's exact render jitter, exposure, hidden geometry or true object motion. Final eye images may already contain game AA, sharpening, text and post-processing. The fork can skip its own AA passes. It cannot remove GPU work the game has already done. If the game exposes an AA switch, benchmark AA off and on separately and label both runs. Do not modify the game's settings automatically.

### B2. Test the two integrations independently

1. Add optional, separately buildable D3D11 test adapters for AMD FSR 2.2 and NVIDIA DLSS Super Resolution (the DLSS 2 upscaling feature only). No frame generation or ray reconstruction. Use one context per eye. Keep the standard package free of vendor SDK/runtime requirements. Record exact SDK, runtime and model versions.
2. AMD provides D3D12 and Vulkan backends for FSR 2. Evaluate the linked community D3D11 port in an isolated harness after reviewing its license, shader requirements and correctness. If unsuitable, keep FSR 2 in the harness and record the blocker. Do not migrate SteamVR to a new graphics API. Test NVIDIA's D3D11 NGX path independently on supported RTX hardware.
3. In the synthetic test renderer only, establish a reference with known camera jitter, depth and motion. Repeat with those inputs withheld, deriving all scene information from the rendered images. Include a truly unjittered run. This isolates integration errors from estimation errors. Do not use reference buffers in live operation.

### B3. Prepare the minimum inputs once on the GPU

    Reduced-resolution left/right colors + previous eye colors
                ├─ Same instant, opposite eyes → StereoBM (HLSL or TensorRT/CUDA) → depth + validity
                └─ Same eye, adjacent frames → shader flow OR NVOFA → motion + confidence
                                    ↓
                     Validate and convert to SDK conventions
                                    ↓
                         FSR 2 OR DLSS SR per eye
                                    ↓
                       SteamVR output → existing streamer

1. Match same-frame eyes before lens distortion. Handle separate textures, array slices and side-by-side bounds using existing view classification. Verify both eyes are available before the first required compositor draw. If the second eye arrives too late, skip that pair. Do not stall, pair unrelated frames or delay output by one frame.
2. Build shared luminance pyramids on the GPU. Rectify the pair with verified stereo geometry. Start the selected StereoBM backend at one-quarter width and height **of the submitted input**, use a coarse disparity search and refine near the best match. Reject ambiguous matches and occlusions with uniqueness and left/right checks. Use edge-aware depth upsampling, validate disparity sign and scale per eye and convert into each backend's depth convention. Keep confidence separate from estimated values.
3. Reuse upstream motion analysis without its accumulation, resolve, AA or sharpening passes. Estimate full camera-plus-object displacement from current to previous color per eye. On supported NVIDIA GPUs, benchmark NVOFA instead of shader flow at quarter and half input dimensions. Do not run both by default. Use matching cost or forward/backward disagreement for validation. Avoid adding head motion twice. Keep shader flow available on non-NVIDIA GPUs.
4. Use one common per-eye record with frame ID, viewport, input/output dimensions, color, depth, validity, current-to-previous vectors in input pixels, motion confidence, frame delta, exposure policy, jitter status and reset flag. Convert direction, units, depth range and masks inside each adapter. Use documented exposure handling. Use SDK-supported reactive or current-color masks only where applicable.
5. Treat jitter as unknown in the live image-only path. Test zero reported jitter as an explicitly labeled approximation. Compare against known jitter in the test harness. Never invent a sequence or shift already rendered images and report it as genuine subpixel sampling. Keep the live path experimental if this limits quality.
6. Dispatch exactly one selected temporal upscaler per eye at full output coverage for the baseline. B5 tests a separate regional path. It owns anti-aliasing. Skip FXAA, upstream temporal accumulation, FSR 1, extra TAA, post-sharpening and additional history filters on successful frames. Preserve and restore D3D11 state. Keep resources GPU-resident and avoid rendering-thread waits.
7. Validate both eyes before publishing processed surfaces. On invalid inputs, unavailable runtime, SDK error or repeated GPU budget violations, reset both contexts and select FSR 1 for the pair. If a safe paired replacement is unavailable, preserve the original pair. Log the reason and release unused backend resources. Avoid repeating a failed initialization each frame.

### B4. StereoBM on TensorRT — optional NVIDIA depth backend

- **Selection.** Add a Depth backend selector to experimental FSR 2 and DLSS only. Default to HLSL StereoBM. Offer TensorRT StereoBM on compatible NVIDIA GPUs, including when FSR 2 is selected. Run one stereo matcher per frame pair. Do not initialize CUDA or TensorRT in FSR 1, Hybrid or passthrough.
- **Implementation.** Use a separately built TensorRT IPluginV3 operator backed by a CUDA block-matching kernel. No learned weights or training are required. Pass rectified luminance pairs into the engine and return disparity and confidence for each eye. Match the HLSL search range, block size, costs, coordinate convention and invalid-pixel handling. Reuse common depth conversion and validation. Optical flow remains a separate motion estimator.
- **Scheduling.** Initialize the optional runtime and warm the engine away from the render thread. Reuse GPU buffers and execute on the supplied CUDA stream. Include D3D11/CUDA resource sharing, conversion and synchronization in measurements. Never read eye images back to the CPU. If initialization or interoperability fails, log the reason and switch to HLSL for both eyes. If no valid depth path remains, use FSR 1.
- **Evidence.** Compare HLSL, the same CUDA kernel alone in the test harness, and the TensorRT plugin at matched dimensions. Measure disparity error, invalid pixels, memory, stereo stage cost and whole-frame P95 with each upscaler. A custom CUDA kernel does not automatically use Tensor Cores. Only report Tensor Core use when a profiler confirms it. Keep HLSL as default unless the alternative improves whole-frame results without degrading stereo accuracy.

### B5. Experimental foveated FSR 2 and DLSS SR

Start only after each full-frame backend works. Keep these SDK paths full-frame by default. Gaze is optional placement metadata. Continue deriving scene depth and motion from the submitted color images alone.

1. Test a fixed central crop first, then a moving crop independently for each SDK. Require a supported constant input/output extent, valid per-eye coordinates, and a way to handle previous crop position correctly. Keep contexts and allocation sizes stable. Disable regional dispatch for any backend that cannot maintain valid history or meet its size limits.
2. Use padded low-resolution input crops and corresponding high-resolution output regions. Include a search margin for temporal motion and a stereo disparity margin in the opposite eye. Align color, depth, exposure, jitter convention and vectors in region coordinates. For current-to-previous motion expressed in input pixels, add the current crop origin minus the previous crop origin when converting full-image vectors to local coordinates. Reset on non-overlap and reject newly revealed history where supported.
3. Run only the chosen vendor upscaler in the padded region. Restrict luminance pyramids, StereoBM, optical flow, confidence, depth refinement and vendor dispatch to the patch and required search margins. Use the original texture outside via A4. If a hardware path requires full-frame analysis, disable it for this mode. Do not stack a second AA pass or full-frame FSR 1. Keep the upstream full-frame path available for comparison. On tracking loss switch to a fixed patch. For unsupported crops or unstable history, use the spatial FSR 1 patch or passthrough. Never silently switch to full-frame vendor processing.
4. Include crop preparation, matching, context updates, presentation and blending in total GPU timings. Compare against full-frame vendor mode and tracked Hybrid. Only expose the experimental option for a backend that reduces whole-frame P95 without visible seams, trails, stereo mismatches or distracting blur after fast gaze shifts.

### B6. Vendor history after gaze shifts

Apply A5 to FSR 2 and DLSS independently. The stored low-resolution inputs help estimate local motion. They cannot populate or restore an SDK's private high-resolution history.

- **Inside the margin:** use the unchanged processing window, normal scene motion and the same per-eye context. Move only the visible selection at composition.
- **Partial overlap:** apply B5's origin conversion once. Validate reprojection with a static checkerboard and scripted crop translation. Only reuse SDK history when newly exposed pixels are handled correctly. If the backend cannot do this reliably, reset the affected stereo pair on work-window movement.
- **Large jump or invalid history:** reset both eye contexts. Prefer the SDK's current-frame reset output if stable. Otherwise display a local spatial patch on the jump frame and start a fresh temporal evaluation on the next genuinely new pair. Never run an extra full-frame upscaler, fabricate past SDK history or buffer a future frame. If repeated resets prevent useful accumulation, disable moving crops for that backend and retain fixed-region or spatial mode.
- **Acceptance test:** compare 40% visible with 40%, 50% and 60% processing extents, plus fixed-center and full-frame controls. Replay small gaze drift, large alternating fixations, moving objects at boundaries, blinks and tracking loss. Log processed pixels including search margins, valid overlap fraction, reset and fallback counts, real frames to regain stable detail, GPU cache-copy cost, memory, composition and whole-frame P95. Inspect both eyes for stale imagery, flashing seams and double images. Select the smallest margin that preserves stable detail and improves measured whole-frame cost. Report per headset and backend. Keep raw gaze coordinates out of exported logs.

## Verification and release decisions

- **GPU coverage.** Run the full benchmark suite on RTX first. Test the standard package with NVIDIA SDKs absent. When Radeon hardware is available, check FSR 1, Hybrid, experimental FSR 2 where supported, and fallback from an RTX profile. Verify zero NVIDIA runtime loads on Radeon. Record results by adapter, driver, headset and streaming route.

- **Automated regression suite.** Extend the fake compositor and OpenVR stubs. Test clean defaults, explicit profiles, unknown games, restoration after crash, user overrides, mode changes, lost connection, device reset, incomplete stereo pairs, repeated frames, dynamic resolution, queue overflow and missing SDKs. Test immediate and deferred contexts. Assert through dispatch counts that FSR 1 and Hybrid never start stereo matching, TensorRT or NVOFA and that successful FSR 2/DLSS frames never run a separate AA or spatial upscale pass.
- **Image quality.** Use paired ground-truth scenes with diagonal railings, avatar hair, cables, small UI text, mirrors, transparent effects, moving hands, sudden reversals, camera motion and a moving object at constant depth. Compare static detail, temporal edge variance, trailing error behind silhouettes, invalid disparity rate and left/right inconsistency. Repeat on the compressed headset output because the encoder may hide or amplify differences.
- **Performance.** For each backend and scale, repeat the same scene three times for 60 seconds after warm-up. Keep headset, game settings, output size, codec, bitrate and refresh rate fixed. Compare native, passthrough, reduced-resolution bilinear, FSR 1, upstream Temporal, Hybrid, FSR 2 and DLSS where available. Report game CPU/GPU time, preprocessing, texture copies, synchronization, upscaling, both-eye cost, total frame time, P95/P99, actual game FPS, reprojection and missed deadlines. Use whole-frame measurements to account for overlapping GPU work. At 90 Hz the interval is 11.11 ms and at 72 Hz it is 13.89 ms. Never call GPU time measured motion-to-photon latency.
- **Hardware checks.** Test PICO 4 with PICO Connect and Steam Link, Quest 2 with Steam Link, then Virtual Desktop in SteamVR mode. Verify tint on both eyes in the headset, dashboard exclusion, reconnects and restoration. Record verified, failed or untested per route. Test VRChat, Beat Saber and a dynamic-resolution game. Use an external camera when measuring controller response.
- **Decision.** Promote a tuned preset only if it improves the intended quality metric without introducing stereo faults or increasing missed deadlines against its matched baseline. Report native-to-reduced-resolution frame savings after all processing. If FSR 2 or DLSS fails to improve quality over Hybrid at matched frame cost, or cannot operate safely from color alone, keep that adapter experimental. Do not silently relax the image-only constraint.
- **Delivery.** Provide fork source, build instructions, Windows x64 package, tests, recovery script, example diagnostic export, benchmark table and compatibility matrix. Keep separate experimental build instructions and explicit assumptions. No automatic publishing. TensorRT is confined to the optional StereoBM experiment. Learned depth models and future-frame buffering remain outside this plan.

## References

- [Upstream implementation](https://github.com/Zakhazerd/vrupscale/tree/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2)
- [AMD FSR 2 anti-aliasing and required buffers](https://gpuopen.com/fidelityfx-superresolution-2/)
- [AMD FSR 2 jitter and backend design](https://gpuopen.com/manuals/fidelityfx_sdk/techniques/super-resolution-temporal/)
- [Community FSR 2 D3D11 candidate for evaluation](https://github.com/gameplug-labs/FidelityFX-FSR2-DX11)
- [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) and [input and jitter guidance](https://developer.nvidia.com/rtx/streamline/get-started)
- [NVIDIA Optical Flow programming guide](https://docs.nvidia.com/video-technologies/optical-flow-sdk/nvofa-programming-guide/index.html)
- [NVIDIA TensorRT custom operators](https://docs.nvidia.com/deeplearning/tensorrt/latest/inference-library/extending-custom-layers.html) and [Tensor Core optimization](https://docs.nvidia.com/deeplearning/tensorrt/latest/performance/optimization.html)
