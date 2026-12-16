# Project review and questions for future agents

Reviewed 15–16 December 2026 against [0.7.2 at 1a23e87](https://github.com/Taruu/vrupscale/commit/1a23e874fb3bacfa6da24dff21fb62942d9c63e5). Use the [main roadmap](../ROADMAP.md) for priorities and the [hardware record](2026-12-15-hardware-follow-up.md) for the actual headset observations. Preserve the [original plan](VRUpscale-Next-Implementation-Plan.md) as supplied.

Use UTC (UTC+00:00) for all notes, reports, log timestamps and dated filenames. Convert external timestamps using the source offset and preserve original logs. Keep measured durations and monotonic ticks unchanged.

## Start here · 16 December 2026 · 17:42 UTC

**Next step belongs to the tester.** They chose to start SteamVR themselves. The [PICO experiment dd4958d](https://github.com/Taruu/vrupscale/commit/dd4958d302e7e3487366e4debf3fcbe4fc1a193d) is built and checked offline. SteamVR stayed closed. The separate launcher leaves the installed PICO driver and normal registration in place. Keep 0.7.5 installed. See the [results and limits](2026-12-16-fsr1.md#pico-direct-mode-experiment), [next headset test](2026-12-16-fsr1.md#next-user-test) and [launcher guide](../../experimental/PICO.md).

- **Passed in VRChat on Steam Link.** Live 25% and FSR 1 at 2.00× measured 1176² → 2352², centered in both eyes. Stream fit preserves the active range. The 90% game multiplier stays independent of Live.
- **Still failing on normal PICO Connect.** Real render changed visibly and restored. VRChat produced zero proxy FSR passes. Automatic still lacks verified stereo on both routes.
- **PICO lab only.** 429 software layer checks, 429 GPU layer checks and 637 mock-driver checks passed. The stable and experimental packages rebuilt identically from extracted source. No actual PICO adapter session or game pass has been observed.
- **Next.** Run `Pico-Check.cmd`, then `Pico-Standalone.cmd`, then the standard **FSR1ProxyCheck.cmd** with the dashboard and VR View closed. Require two centered grid intervals in both eyes and increasing driver `stereoPairs`. Save only relevant UTC readings. Use a separate Games session only after both checks pass. A normal SteamVR launch returns to the installed PICO driver.

## Earlier 0.7.5 tests on 16 December UTC

Read the [game and framebuffer investigation](2026-12-16-fsr1.md#074-game-sessions--16161623-utc) and [live request test](../HARDWARE.md#testing-the-live-request). The app now offers a per-game Live SteamVR request, separate from verified Automatic resolution. Its opt-in is off by default. Game input, FSR image, work buffer and stream allocation have different meanings. The padded 1052/2900 GPU replay passed. The matching layout 10 controller and proxy were installed. In [VRChat on PICO Connect](2026-12-16-fsr1.md#pico-connect-with-vrchat--165653165715-utc) the 25% request visibly softened the scene and restoration returned it to normal. The proxy executed zero FSR 1 passes. Global returned to 100% manual, the game multiplier stayed at 90% and the profile hash matched the backup. A 25% relative request needs at least 80% global. The [Steam Link VRChat test](2026-12-16-fsr1.md#steam-link-with-vrchat--17011707-utc) measured 1176² active pixels at 25%, reconstructed to 2352², fitted back into the original range. The profile returned to its prior 20% Live, 1.00× setting. The tester saw all four edges centered in both eyes. The proxy still lacked stereo labels. Standby interrupted sustained timing measurements.

## Earlier 0.7.4 observations

The Steam Link VRChat test exposed upper-left zoom and a padded texture reporting bug. The [0.7.4 software checks](2026-12-16-fsr1.md) passed for a fixed pixel range. Check headset framing with the 0.7.4 proxy using the [hardware guide](../HARDWARE.md). The fitted output has the original submitted dimensions. Higher working resolutions do not imply higher encoder resolution. The PICO bypass remains unresolved.

## Earlier 0.7.3 observations

The controller now stores an independent `renderPercent` in the profile. Zero preserves linked scaling. The idle GUI previews an example only. Private SteamVR tests confirmed 25% input stayed at 600 × 650 when changing output from 900 × 975 to 1200 × 1300. Hardware game verification is still pending. The previous ZIP hash in the headset report predates these GUI changes.

The two-pass Steam Link reproduction and the PICO no-draw control are in [the stub](../../test/stub/scene.cpp) and [the scene suite](../../test/stereo_check.py). See [the software results](2026-12-16-fsr1.md). Read the [hardware guide](../HARDWARE.md) before the next test. Keep the existing 0.7.2 headset observations separate.

1. **FSR1Check.cmd passed on PICO Connect and Steam Link** at 1.30× and 1.50×. The tester confirmed both intervals in both eyes and the return to clear output on PICO Connect and on the Steam Link repeat. This path reconstructs only the test scene before OpenVR submission.
   **FSR1Compare.cmd** also passed visually on Steam Link at 2× and experimental 4×. The tester saw smoother output in both eyes. A PICO Connect comparison is still available without a proxy update.
2. With the 0.7.3 proxy installed, try **FSR1ProxyCheck.cmd** on Steam Link first. A working grid plus matching bindings is useful spatial evidence even if live stereo assignment remains inconclusive. The PICO no-draw path needs a supported driver-side integration for game inputs. Neither launcher writes resolution settings.
3. For automatic reduction, find a live per-eye signal independent of draw order, texture size and target identity. The two full-view observations are interchangeable under an eye swap. Test with equal-size independent inputs, reversed order, missing sides, conflicting evidence and target reuse. Keep automatic reduction paused without a reliable signal and never promote diagnostic aliases to a game profile.

### Evidence to inspect

| Source | Finding and follow-up question |
|---|---|
| [Layout classifier](../../src/stereo.h) and [draw collection](../../src/upscaler.cpp) | `StereoLayout::Identify` recognizes halves, enabled scissor halves and individual stereo slices. A separate full target is ambiguous. Can a later draw supply evidence even when the spatial job has already run? Keep measurement independent of job deduplication. |
| [Eye accounting](../../src/control.cpp) and [stereo tests](../../test/stereo.inc) | `NoteEye` rejects overlapping source ranges and incompatible geometry. Can the proposed signal survive target rotation while rejecting mono reuse and stale peer data? Test immediate and deferred contexts. |
| [Marker replay](../../app/check_layout.h) and [replay tests](../../test/check_layout.cpp) | Offline replay grouped 712 steady draws per eye in one trace. Live pairing was 0/57. The aliases are local to the capture. Verify new targets and mixed inputs invalidate replay. |
| [Standalone check](../../app/stereo_check.cpp) | The process can exit successfully with `INCONCLUSIVE`. Read the actual outcome, measured pairs, job counts and paired GPU samples. Headset visibility needs a separate observation with VR View closed. |

## Full Frame · Can the application prove real savings?

- [StereoCheck](../../app/stereo_check.cpp) allocates preset sizes and controls its own session. Keep it as a routing diagnostic. How can a separate scale-responsive scene follow SteamVR recommendations, resize its submissions and let the controller own the resolution change? Include a scene that ignores the request to verify rollback.
- [Controller](../../app/controller.cpp) functions `Fresh`, `VerifiedPair` and `Controller::Send` check timing, scale and dimensions. Each sample must be at most 700 ms old with less than 120 ms between eyes. The per-app percentage is an area fraction. Check the square root is applied once and the original dimensions remain the baseline. Verify both reconstructed axes within the current 16-pixel tolerance.
- Trace a successful request and a rejected one through [resolution management](../../app/gameres.cpp) and [integration tests](../../test/integration.py). What happens on a scene switch, focus loss, mirror opening, external setting edit or controller crash? Record the global scale, Auto/Custom state and per-app multiplier before and after each trial. Follow [recovery guidance](../RECOVERY.md).

## Circular · Where can the change lose pixels or waste GPU time?

1. **Shape and settings.** [The UI](../../app/main.cpp) currently selects Full frame, Fixed center or Follow gaze. [Profile code](../../app/core.cpp) and [validation](../../src/settings.h) use per-axis fractions. Add an explicit shape choice without reinterpreting existing rectangular profiles. Define radius relative to half the shorter visible dimension and blend width inside the radius. Test save, reload, invalid values and resets. If the [shared layout](../../src/control_shared.h) changes, update the v8 mapping and layout version together and test mismatched components.
2. **Pixel coverage.** [PlaceSpatialArea](../../src/temporal.cpp) computes rectangles in content space even for FSR 1. [The spatial shader](../../shaders/upscale.hlsl) uses `CentreWeight` for the blend. The outer and patch passes skip the entire inner rectangle. If the expensive pass skips the circle’s corners, which pass writes those pixels? Test an odd-sized, cropped, non-square target with a sentinel background. Check center, feather, boundary and all four corners for both slices, with sharpening on and off.
3. **Cost.** Start with a radial blend over a bounded rectangle and measure it. [The dispatch code](../../src/upscaler.cpp) rounds work to tiles and reports rectangular extents. Count the expensive work actually executed. Compare bilinear and Catmull-Rom edges, include composition time and verify that any tile skipping preserves filter margins. A circular tint is insufficient evidence of reduced work.
4. **Build.** Rebuild the embedded shader pack after HLSL changes using the [build guide](../BUILD.md). Which regressions cover old Fixed center, Full Frame, FXAA, patch composition and both D3D11 context types?

## PICO Connect, performance and shutdown

- **PICO Connect** — [Resource opens](../../src/hooks.cpp) occurred without any matching draw or substitution. Does a supported pre-encode path sample the processed image? Compare effective recommendations and settings before connection, while streaming and after exit. No override was established. Keep the no-draw stub case inconclusive. A working desktop mirror is insufficient.
- **Measurements** — [Trial templates](../../tools/hardware_trials.py) currently use 60% Fixed for FSR 1 in quick and standard trials. Patch trials use other pixel fractions. Add explicit Full Frame and Circular cases at 59.17% and 44.44%, reduced bypass and Native. Extend [trial tests](../../test/hardware_trials.py) for radius, blend, filter and repeat consistency. Can three matched runs show a whole-frame gain after the extra passes? Report measured latency separately from GPU time.
- **Shutdown** — The [0xBE incident](2026-12-15-shutdown.md) remains unresolved. Test with VRChat closed. End the scene before SteamVR. If another stop occurs, pause hardware trials and compare the events privately. Do not infer the cause from a driver name. Keep raw dumps, traces and user settings out of Git.

### PICO Connect update · 16 December, 15:55 UTC

The installed 0.7.3 proxy matched the new package during the [VRChat session](2026-12-16-fsr1.md). After loading, Tint appeared briefly at dashboard transitions. A non-interactive overlay appeared twice with zero substitutions and no grid. The normal gameplay path still needs a way to process the scene before the PICO driver streams it. Do not treat the dashboard bursts as sustained FSR 1. Compare Steam Link separately at Native.

## Later questions in priority order

1. **FSR 2** — Can the [D3D11 adapter](../../experimental/fsr2_adapter.cpp) match known-input controls using only estimated depth and motion, with no reliable game jitter? Check eye separation, resets, moving text, ghosting and preprocessing cost against FSR 1 and the existing Hybrid preset.
2. **DLSS Super Resolution** — Can the [NGX adapter](../../experimental/dlss_adapter.cpp) run with two real feature handles on supported hardware and fall back cleanly elsewhere? Keep simulated results labeled. Follow the [lab guide](../EXPERIMENTS.md) and evaluate full frames first.
3. **Eye tracking last** — [The existing provider](../../src/gaze.cpp) reads Beyond 2e data with a 0.5-second stale threshold. Which other routes expose a valid timestamped PC-side gaze feed? Verify per-eye projection, calibration, loss, re-centering and reconnects. Confirm fixed Circular stays usable with no provider.

## Verification and handoff format

From the repository root with the [Windows toolchain](../BUILD.md), select checks covering the edited paths. These commands exercise software or private stubs before a live session.

```powershell
python tools/build.py --tests
python test/stereo_check.py
python test/integration.py
python test/integration.py --deferred
python test/reports.py
python test/hardware_trials.py
```

For shader changes use `python tools/build.py --shaders --tests` in place of the first command. For a release candidate run the package and GPU checks in the build guide. Keep synthetic benchmarks separate from live results.

End each work session with the commit, changed behavior, tests run and failures, evidence source (stub, replay or headset), remaining uncertainty and the next smallest test that could resolve it. For headset results include route, VR View state, per-eye input and output sizes, paired timing count, visible result and restoration outcome.
