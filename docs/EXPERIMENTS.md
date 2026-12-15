# Image-only D3D11 experiments

**These programs run synthetic stereo scenes in a separate process.** They do not attach to SteamVR or a game. The Windows preview has no vendor temporal backend. It retains a saved FSR 2 or DLSS SR choice and uses FSR 1 in that session. There is no game hook, injected jitter, frame generation, ray reconstruction or change to a streaming encoder.

## What has run

| Path | Evidence before headset testing |
|---|---|
| FSR 1, Temporal, Hybrid, Bilinear | Standard proxy, plus a matched synthetic control executable |
| FSR 2.2.1 | D3D11 community port, SM5 shaders, two real SDK contexts on RTX 3080. Reference, withheld and unjittered inputs. Regional trials remain experimental. |
| DLSS Super Resolution | D3D11 NGX adapter and SDK header contract checks with a test double. No NGX runtime, model, image quality or performance result. |
| StereoBM | HLSL default. Separate CUDA driver implementation and optional TensorRT operator. No Tensor Core claim. |
| TensorRT | IPluginV3 header and mock stream tests only. No TensorRT engine result. |
| Motion | Shader flow and two NVIDIA Optical Flow resolutions on RTX 3080 |
| Other GPUs | Software WARP checks cover non-NVIDIA fallback. Radeon remains unverified. |

Use the raw trial data and lab analysis in the **source distribution** for measured values. The package's [standard benchmark](BENCHMARKS.md) uses a different scene. Its milliseconds cannot be subtracted from the lab results.

## Build the portable tests

Use the Windows toolchain in [BUILD.md](BUILD.md). Run commands from the source root. The lab executable loads the shader files copied to `build\experimental`. Its own composition, SDK output and synthetic sensor data never enter the standard installation. The comparison runner copies the tested standard proxy into an isolated folder next to a private `selftest.exe`. Never put `dxgi.dll` in the shared vendor lab folder.

```powershell
python tools/build.py --tests
python experimental/build.py check-geometry
python experimental/build.py control
python experimental/build.py inputs
python experimental/measure.py portable
python experimental/measure.py comparison --only bilinear130,fsr130,temporal130,hybrid130
```

The input harness evaluates stereo and motion independently. The control process receives only color. It verifies proxy substitutions and rejects mixed temporal and spatial jobs. Use `--passes` only on a separate Hybrid or Temporal control trial. That option collects developer timing counters once after the last submission.

## FSR 2

Use the [evaluated D3D11 port at 3bcfa11](https://github.com/gameplug-labs/FidelityFX-FSR2-DX11/tree/3bcfa119fd2429e5e4b4413143db6b973c8624c3). The port is separate from AMD's [official FSR 2 implementation](https://gpuopen.com/fidelityfx-superresolution-2/). Its source carries an MIT license. Keep its notice if using or distributing it. The source checkout and SDK binaries are excluded from both deliverables.

```powershell
git clone https://github.com/gameplug-labs/FidelityFX-FSR2-DX11.git build/sdk/FidelityFX-FSR2-DX11
git -C build/sdk/FidelityFX-FSR2-DX11 checkout --detach 3bcfa119fd2429e5e4b4413143db6b973c8624c3
python experimental/build.py check-fsr2
python experimental/build.py fsr2
python experimental/measure.py comparison regional checker layouts
python experimental/measure.py comparison regional --seconds 60
```

The build copies the API into a private staging tree. It removes debug naming calls, initializes D3D buffer descriptors, propagates failed shader creation and validates resource binding results in that copy. The build rejects unrecognized patch patterns. The adapter compiles SM5 shader permutations and uses D3D reflection to verify resources. It supplies positive D3D depth, input-pixel velocity, an uncertainty mask, explicit unit exposure and correct crop dimensions. Output sharpening stays off.

For a short CPU-only check with the software renderer, use the following command. Software timings are unsuitable for GPU comparisons.

```powershell
python experimental/measure.py comparison regional layouts --warp --size 960 --frames 8 --start-frame 86 --only hybrid130,fsr2130,known130,zero130,overlap50,partial-sbs
```

## Optional NVIDIA paths

Use separately obtained compatible SDKs and review their terms. Keep all SDK headers, runtime DLLs, model data and private libraries outside the source package.

- **DLSS SR** uses the [NVIDIA SDK headers at 9981c63](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689). `check-dlss` checks the C++ adapter with a mock NGX implementation. Real evaluation requires an x64 MSVC developer environment, an appropriate NGX static library and its compatible runtime. The harness has a distinct project GUID. It checks adapter vendor, availability, driver and supported Quality input range. Two distinct feature handles are mandatory. The API version and loaded runtime version are reported when available. Model selection remains with NGX. Regional DLSS is disabled pending a successful full-frame result.
- **Optical Flow** uses [NVIDIA Optical Flow SDK 5.0](https://docs.nvidia.com/video-technologies/optical-flow-sdk/nvofa-programming-guide/index.html) public D3D11 headers. The `--nvof-dir` folder needs `nvOpticalFlowCommon.h` and `nvOpticalFlowD3D11.h`. Each eye has its own driver session. The adapter checks formats, grid support and dimensions and uses the reported cost to qualify current-to-previous vectors. Its input is one quarter or one half of each submitted axis.
- **Direct CUDA** uses an original [PTX](https://docs.nvidia.com/cuda/parallel-thread-execution/index.html) kernel and [D3D11 interop](https://docs.nvidia.com/cuda/cuda-driver-api/group__CUDA__D3D11.html). `--cuda` enables the optional loader. Only an explicit CUDA or TensorRT request on the active NVIDIA device can initialize it. The program requires one unambiguous D3D11-to-CUDA device mapping. Interop uses reusable GPU buffers and a nonblocking stream. The timing includes packing, mapping, execution, unmapping and unpacking.
- **TensorRT StereoBM** uses the same kernel through a separate [IPluginV3](https://docs.nvidia.com/deeplearning/tensorrt/latest/inference-library/extending-custom-layers.html) operator. The tested [TensorRT 10.13 headers](https://github.com/NVIDIA/TensorRT/tree/b8db91e15be2cae4465ac17fab19e0f969e45407/include) can be supplied under `build\sdk\tensorrt`. The contract test uses opaque CUDA stubs and never builds an engine. The real companion DLL requires x64 MSVC, CUDA headers and an appropriate TensorRT runtime and import library. Keep its runtime dependencies beside the lab executable. Engine startup and warm-up finish before timing starts. This matcher has no learned parameters.

```powershell
python experimental/build.py check-dlss --dlss build/sdk/DLSS
python experimental/build.py check-trt --trt-dir build/sdk/tensorrt
python experimental/build.py inputs --nvof-dir build/sdk/nvof --cuda
python experimental/build.py fsr2 --nvof-dir build/sdk/nvof --cuda
python experimental/build.py depth --cuda
Push-Location build\experimental
.\depth.exe --warp
.\depth.exe --cuda
Pop-Location
python experimental/measure.py acceleration
```

The separate `depth.exe` accuracy fixture runs 65 cases across five eye sizes. `--warp` checks the portable HLSL matcher against analytic offsets and ambiguous inputs on the software device. `--cuda` compares the same HLSL results with a second implementation on the GPU. `--tensorrt` requires the companion DLL. Accelerated checks reject fallback. The comparator tests both eyes, all coarse disparities, half-level refinement in both directions, padding, low texture, ties and occlusion. It reports only aggregate counts. Candidate differences over 0.03125 input pixel or 0.002 confidence, or a change at the 0.15 validity threshold, count as mismatches. Strict cases allow none. The noisy occlusion case tolerates at most one mismatch in 10,000 cells. This checks matched implementations and synthetic translations. It does not measure real-world depth accuracy.

With separately supplied dependencies and an x64 MSVC shell, adapt the paths to the installed SDKs.

```powershell
python experimental/build.py trt --trt-dir "$env:TRT_ROOT\include" --trt-lib "$env:TRT_ROOT\lib\nvinfer_10.lib" --cuda-path "$env:CUDA_PATH"
python experimental/measure.py tensorrt
python experimental/build.py dlss --dlss build/sdk/DLSS --ngx-lib "$env:NGX_LIB"
python experimental/measure.py dlss
```

A missing depth accelerator falls back to HLSL. Missing optical flow falls back to shader flow. If hardware motion fails during execution, both eyes discard their vectors, both SDK histories reset, and the next pair uses shader flow. Exercise this with an active driver session from the `build\experimental` folder by running `.\fsr2.exe --checks --fail-right-motion --warmup 0 --frames 16 --motion nvof-half --size 2160 --factor 1.30`. The runner rejects unrequested substitutions in performance data. For a deliberate negative test use `--allow-fallback` and inspect the effective backend and log. Failed SDK initialization, invalid pairs, dispatch errors or three consecutive violations of an explicitly supplied `--budget-ms` threshold preserve the original pair. The lab has no safe paired FSR 1 replacement. A failed initialization is never retried every frame.

## What the tests measure

The renderer draws two parallel, rectified eyes with known static calibration into FP16 linear SDR textures. It simulates a camera pan, thin rails and wires, high-contrast digits, moving fingers and hair-like strands, reversals, reflected motion and transparency. The source AA option averages four synthetic samples. It does not change settings in any game.

- `reference` supplies known depth, motion and sampling offsets from the synthetic renderer. It tests SDK integration.
- `withheld` renders the same jittered input, withholds all three inputs, reconstructs from stereo color and reports zero jitter to the SDK. It tests the cost of missing scene information.
- `unjittered` renders with zero sample offsets and also reports zero. The SDK cannot recover missing subpixel samples from this assumption.

A single stereo match searches 0–8 disparities on a quarter-resolution luminance grid with a clipped 5 × 5 cost and refines around the winner at half resolution. Uniqueness, left/right agreement, local luminance and reprojection checks determine validity and confidence. The alternate motion paths share the input convention. The shader path uses upstream motion analysis alone. A synthetic focal length, 64 mm baseline and finite near and far planes are valid only for this fixture. There is no metric depth claim for an arbitrary headset.

Full-frame is the lab default. Regional FSR 2 uses 40% visible per axis, 40%, 50% or 60% processing, plus a common rectified analysis box with motion and disparity support. Array views, separate surfaces and padded side-by-side bounds share the same crop rules. Insufficient margins reject the configuration. Work origins stay fixed while the visible area fits. One prior low-resolution luminance image per eye supports re-estimation after movement. A crop delta enters local vectors once. The reset policy invalidates both histories at each work movement. The overlap experiment retains history for sufficiently overlapping moves and always resets on large jumps. The script includes short blinks, prolonged loss, recovery and edge clamps. More than 18 resets within a 90-frame monitoring block lock the trial to fixed center. Rows with `locked=1` contain a fallback and cannot count as successful tracking. `fixed_fallback_pairs` includes warm-up. The geometry tests cover 245,000 randomized single-axis placements and 432,000 synthetic stereo frames across 600 combinations. They check the crop transform, guard margins, dead zone, blink handling and fallback behavior without a D3D device. Neither trial can restore private SDK history from cached color.

The runner stages logs and results in a new `build\experimental\trials-*` folder. A completed row gets a checksum. After an interruption use the same command with `--resume trials-XXXX`, substituting the earlier folder name. The runner checks the options, binaries, shaders, completed rows and adapter before accepting a continuation. It leaves the old folder unchanged. It never schedules a restart. Use `--list` to see case names, `--only` to select cases and `--seconds 60` for three timed runs after 180 warm-up submissions. Untimed quality runs score every measured frame. Timed runs score every 29th frame by default. Eye images remain on the GPU. Only timestamps and aggregate scores are read. The common stereo presentation draw is included in total GPU time. The processing interval starts after the synthetic scene draw and covers all subsequent GPU stages through presentation. The CPU columns measure wall time spent submitting the scene or the whole frame through that final timestamp, excluding scoring, explicit flush and pacing. They do not measure game simulation or GPU completion. Quality scoring and reference rendering follow the final timestamp. Input-only rows have no upscaling or final display draw. The driver stops its own trial if SteamVR starts.

PSNR, newly uncovered background, small UI panels, binocular residual differences and consecutive-frame residual changes are reported in dB. Higher is better. The last two measure disagreement after accounting for the reference image. They do not prove stereo comfort or absence of shimmer. A negative sentinel means unavailable. Memory is the sum of explicit lab resource sizes, excluding opaque runtime allocations and allocator overhead. The private control's internal proxy timings are folded into its two eye draws. Tracked control positions are latched by wall time, so script-relative patch scores are withheld for those rows. Timing thresholds count synthetic GPU intervals and do not establish game FPS, dropped headset frames or end-to-end latency.

## Reproduce the lab comparison

The full command set below requires the optical flow and CUDA builds of `inputs` and `fsr2`, plus the separate standard control executable. Leave SteamVR closed. The runner checks for a live runtime before each trial and during long trials. It stops only its own renderer when SteamVR starts. Use `--only` to select a subset. Unsupported hardware paths are recorded as failures unless a negative test explicitly allows fallback.

```powershell
python experimental/check_records.py
python experimental/measure.py comparison regional checker layouts acceleration --frames 360
python experimental/measure.py comparison regional acceleration --seconds 60
python experimental/measure.py comparison regional --passes --only hybrid130,hybrid-fixed,hybrid-tracked40,hybrid-tracked50,hybrid-tracked60 --seconds 60
```

The first command tests report consistency and interrupted measurements with short WARP draws. For a deliberate missing-engine test with no TensorRT companion present run `python experimental/measure.py tensorrt --allow-fallback --frames 40`. The summary keeps these rows separate. Engine timings require a working engine. The summary validates repetition counts, dimensions, budget crossings, recorded sample counts, selected backends and local processing bounds. Run it on the `results.csv` files from the corresponding trial directories. It can also read the archived evidence in the source distribution when the full data set is available.

```powershell
python experimental/summary.py --quality docs/results/lab-quality.csv --timings docs/results/lab-timings.csv --passes docs/results/lab-passes.csv --fallback docs/results/lab-fallback.csv --report docs/results/LAB.md
```

Run `python experimental/verify.py` from the extracted source tree to check recorded rows against the saved checksums, compare the shader and proxy fingerprints and regenerate the tables in memory. Add `--require-timings` to require both complete timing runs. This works offline. Optional SDK binaries are excluded, so only their recorded hashes can be compared between runs.

Omit the timing, pass or fallback arguments when comparing only quality. A partial software smoke test can use `--smoke`. Those rows are unsuitable for release decisions.

Keep all SDK options isolated unless real inputs, reliable stereo publication, objective cost, visual stability and hardware-route checks all support promotion.
