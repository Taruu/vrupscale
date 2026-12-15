# VRUpscale Next roadmap

**First usable release** — Steam Link with Full Frame and fixed Circular FSR 1, adjustable sharpening and verified automatic resolution reduction. Both modes must work without an eye tracker. Start with the PICO 4 Pro and RTX 3080. Measure the effect on the entire frame before recommending a preset.

This is the active work order. The [original plan](https://github.com/Taruu/vrupscale/blob/codex/vrupscale-next/docs/plans/VRUpscale-Next-Implementation-Plan.md) remains the design reference. See the [agent handoff](https://github.com/Taruu/vrupscale/blob/codex/vrupscale-next/docs/plans/AGENT-HANDOFF.md) for code locations, open questions and tests.

## Starting point

In 0.7.2 the Steam Link grid reached the headset with VR View closed. Live measurement identified both eyes in **0 of 57** steady samples. On PICO Connect the grid was absent and the proxy ran zero jobs. Neither route has demonstrated automatic reduction in the headset. Keep both at Native 1.00× until the relevant route passes stereo validation.

Stereo detection determines which image belongs to each eye. Eye tracking determines where the user is looking. Only the first is needed for automatic scaling.

## Iteration 1 · Usable FSR 1

| Order | Work | Evidence required |
|---|---|---|
| 1 | Fix live Steam Link stereo measurement. | Distinguish two independent, equal-size inputs across repeated draws and rotating targets. Verify left and right against the standalone markers, then sustain live pairs and paired GPU timings at Native. Ambiguity must leave resolution unchanged. |
| 2 | Validate Full Frame FSR 1 first. | Use a scene that follows resolution changes. Test 1.30× and then 1.50×. Confirm smaller submissions and original output dimensions for both eyes. Verify adjustable sharpening, readable text and stable moving edges. Restore the original settings after each run. |
| 3 | Add fixed Circular FSR 1. | Center a high-quality circle in each eye with adjustable radius, edge blend and peripheral filter. Check roundness on non-square images, seamless transitions during head motion, complete corners and consistent appearance in both eyes. Keep existing rectangular profiles usable. |
| 4 | Investigate PICO Connect separately. | Find a supported point where processing reaches the stream. Check the headset with VR View closed and repeat steps 1–3 on that route before claiming compatibility. A blocked PICO route does not delay a verified Steam Link release. |
| 5 | Optimize and measure. | Compare native passthrough, reduced input without FSR, Full Frame and Circular under matched scene and stream settings. Report both-eye GPU cost, total frame time, P95/P99, FPS, missed deadlines, reprojection, latency when measured and headset image quality. |
| 6 | Verify installation and recovery. | Test install, update, uninstall, profile and mode switches, interruption, restoration and clean SteamVR shutdown. Preserve per-app settings and external edits. Keep the [shutdown investigation](https://github.com/Taruu/vrupscale/blob/codex/vrupscale-next/docs/plans/2026-12-15-shutdown.md) separate. |

### How to judge the result

- Run [software checks](BUILD.md) before [headset trials](HARDWARE.md). Keep VRChat closed during isolated diagnostics. StereoCheck uses fixed input sizes and can verify routing only. A successful scene exit can still mean inconclusive processing.
- At 1.30× expect about **59.17%** of original input pixels. At 1.50× expect **44.44%**. These are area fractions. Validate the observed widths, heights and outputs in both eyes. A changed slider alone proves nothing about the submitted images.
- Use three matched runs per case and report the spread. Require repeatable total frame-time savings over Native without a stereo regression or more missed deadlines. Recommend Circular for speed only if it also improves whole-frame P95 over Full Frame at the same scale. Include the cost of peripheral filtering and full-size composition. Report unavailable measurements as N/A.
- Record each route, build, headset, runtime and tested scene. Publish which checks passed, failed or remain untested. Keep the preview designation if no preset meets the performance and recovery checks.

## Iteration 2 · Temporal upscaling

Reuse verified routing, resolution control, diagnostics, recovery and benchmark scenes. Keep FSR 1 as the fallback. Use the existing Hybrid preset as a comparison and defer further tuning until the spatial baseline is established.

1. **FSR 2** — Start with the [existing D3D11 experiments](EXPERIMENTS.md). Two SDK contexts have run on synthetic inputs. Compare image-derived depth and motion with known inputs and quantify the effect of unavailable camera jitter. Verify independent eye histories, resets, ghosting and full preprocessing cost.
2. **DLSS Super Resolution (DLSS 2)** — Validate real NGX execution on RTX independently of FSR 2. Current tests use a simulated runtime. Check capability detection, both eyes, output quality, cost and fallback. Frame generation is outside this target.

Evaluate full-frame quality first. Consider circular temporal processing only after each backend proves reliable with the inputs the proxy actually receives. Keep experimental backends out of the standard build until validated.

## Final iteration · Eye tracking

Extend the existing Beyond 2e support to move the validated circular region independently for each eye. Verify each additional headset and connection route exposes a usable gaze feed before advertising support. Test calibration, motion, blinks, stale data and reconnects. Fall back to the fixed circle on tracking loss. Full Frame and fixed Circular must continue to work without a tracker.
