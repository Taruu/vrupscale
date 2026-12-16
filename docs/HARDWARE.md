# Hardware debugging checklist

Record dates and times in UTC. New controller and compositor log lines use ISO 8601 with a trailing Z. StereoCheck uses the same UTC instant inside the note and in its filename. Older files without a zone may use the machine’s local clock. The December 15–16 headset records were converted from UTC+03:00. Performance ticks measure uptime.

**PICO Connect and Steam Link passed the standalone FSR 1 check on 16 December 2026.** The tester saw both grid intervals in both eyes with VR View closed. The SteamVR scene summaries recorded 2,243 presents on PICO Connect and 2,235 on the confirmed Steam Link repeat, each with zero drops or reprojections. Game proxy stereo validation remains pending on both routes. Start game checks at Native 1.00×. The [earlier hardware handoff](https://github.com/Taruu/vrupscale/blob/codex/vrupscale-next/docs/plans/2026-12-15-hardware-follow-up.md) describes the proxy tests.

## Game rendering and driver direct mode

A game can choose its own size, including a smaller active picture inside a larger texture. [OpenVR supplies a recommended render target](https://github.com/ValveSoftware/openvr/wiki/IVRSystem%3A%3AGetRecommendedRenderTargetSize). SteamVR’s global scale and the per-game percentage affect that recommendation. Neither forces the application to reallocate a swapchain.

The original [VRChat controller](https://github.com/Zakhazerd/vrupscale/blob/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2/app/main.cpp#L433-L470) used the manual global setting or 100% in Auto, divided it by the square of the upscale factor and clamped the result to 20–500% while VRChat ran. This fork uses the readable SteamVR global scale, keeps the Auto flag for restoration, and rejects an out-of-range request. It selects the current eligible OpenVR scene. Automatic mode requires independent eye labels. Live SteamVR request uses the selected game’s profile to make a reversible global request without those labels. The controller does not change the game’s per-app multiplier.

SteamVR identified both headset routes as driver direct mode during the December 16 sessions. Valve’s [driver interface](https://github.com/ValveSoftware/openvr/blob/master/docs/Driver_API_Documentation.md#ivrdriverdirectmodecomponent) delivers each eye’s textures and bounds to the active driver. The controller has no documented way to register as an intervening filter in another driver. The D3D11 proxy can process only the draws it sees. Steam Link exposed spatial passes without reliable eye labels. PICO Connect sometimes exposed the scene only during dashboard transitions. A standalone scene can run FSR before submitting either eye, which explains how that test can pass on both routes.

## Testing the live request

1. Install the matching controller and proxy as described below. Keep the SteamVR dashboard and VR View closed during measurements. Start with one game profile, Full frame, FSR 1, FXAA off and 1.00×. Record the initial global setting, Auto flag, per-game multiplier and input size if visible.
2. On Upscaling, close Advanced, choose **Live SteamVR request** and enable the game. With a 100% global baseline, select 25% Real render, then 2.00×. This should request 25% global, leaving the game’s own multiplier unchanged. A baseline below 80% cannot support this example within the controller’s 20% lower bound. Keep 100% Real render if the baseline is already 20%.
3. Compare the estimated request with the observed active picture. A 2160 × 2160 starting picture should fall to approximately 1080 × 1080 even if the game texture remains large. If a smaller picture is observed, check both eyes and framing in the headset. Use Tint briefly. Switch it off and compare **Bypass upscaling** at the same requested input. Record both game and compositor frame times.
4. If the original-size input is still visible, the game may ignore a live change or read the setting only on launch. If there is no matching input, check for a driver bypass or a different game render size. SteamVR accepting a setting alone establishes neither the game size nor successful FSR. Stop the test if framing moves, one eye differs or performance suffers.
5. Turn off Live SteamVR request and confirm the original global setting and Auto flag return. Disable the profile when finished. A saved live request can resume on the next visit to the game. Keep raw logs private. Export a diagnostics ZIP for a redacted check.

## Checking the 0.7.5 stream fit

Install the matching 0.7.5 proxy with the game, controller and SteamVR closed. Reconnect Steam Link first. Keep the dashboard and VR View closed. Test **FSR1ProxyCheck.cmd** before a game. The yellow frame should remain complete and the target should stay centered during both grid intervals. Compare the rings with Native for changes in framing. An upper-left crop that gets worse at higher factors fails this test even if Tint is visible.

For a separate manual game comparison leave Automatic resolution and Live SteamVR request off, select Full frame, and start with 1.00× and FXAA off. With Tint on, compare 1.30×, 1.50× and 2.00× one at a time. Stop if framing shifts or performance suffers. Compare FXAA before and after separately with Tint off. Return to 1.00× and turn Tint off after the check. The render percentage does not apply in manual mode.

The working dimensions in diagnostics describe the internal FSR pass. The fitted texture retains the original allocation and padding. SteamVR may scale that surface again for streaming. These numbers cannot establish the encoded size or prove that both eyes were displayed. PICO Connect still requires a matching compositor draw.

## Full Frame FSR 1 on streamed headsets

Use the extracted 0.7.5 package. Start SteamVR using the desired headset connection. Keep VRChat and the controller closed, dismiss the dashboard and close VR View. Use one launcher at a time. Esc stops the current test and leaves SteamVR running. Finish the scene before stopping SteamVR.

1. Run **FSR1Check.cmd** (`StereoCheck.exe --fsr`). The scene owns the left and right textures, runs EASU and submits the full recommended dimensions. This works independently of whether SteamVR draws the submitted views. The proxy stays idle. A visible result establishes a path for this cooperative scene only.
2. With the matching proxy installed, run **FSR1ProxyCheck.cmd** (`StereoCheck.exe --proxy-fsr`). Install or update while SteamVR is closed. This time the scene submits the reduced dimensions and the proxy requests full output. Only the proxy can supply the grid. A route without matching draws should show no grid.
3. Record the route, whether both grid intervals appeared in each eye, clarity of the rings and line pairs during movement, any flicker and the return to Native. Keep the two results separate. Both checks save `stereo-*.txt` under `%LOCALAPPDATA%\VRUpscaleNext`. Neither changes the SteamVR scale, game profiles or PICO settings.

| Seconds | Scene render size per axis | Intended display |
|---|---|---|
| 0–3 | Original recommendation | Native |
| 3–6 | Original ÷ 1.30 | FSR 1 with grid |
| 6–12 | Original ÷ 1.30 | FSR 1 with RCAS 0.30 |
| 12–15 | Original ÷ 1.50 | FSR 1 with grid |
| 15–22 | Original ÷ 1.50 | FSR 1 with RCAS 0.30 |
| 22–25 | Original recommendation | Native |

Each axis is rounded independently. The test accepts recommendations from 256 to 4096 pixels per axis. The first launcher records asynchronous GPU timings for the two clean FSR dispatches together. These exclude rendering, encoding and transport. The second counts recent matching texture bindings with spatial job activity. A binding can be shared by multiple draws and a requested job can be skipped for unchanged content. Only independently labeled inputs with the expected dimensions and paired timings can pass its stereo check. A zero exit code alone says only that the scene finished. Never use these results to trigger automatic scaling.

OpenVR exposes the eye to the submitting application. In [driver direct mode](https://github.com/ValveSoftware/openvr/blob/master/docs/Driver_API_Documentation.md#ivrdriverdirectmodecomponent), the driver can receive per-eye texture handles and present layers itself. Opening a shared texture in the compositor does not mean the driver will sample a substituted compositor view. No general pre-encode extension for PICO Connect was verified.

## Pixel comparison

Run **FSR1Compare.cmd** (`StereoCheck.exe --compare`) with the same precautions as FSR1Check. The scene renders both eyes at the same reduced dimensions for each pair and submits the original recommendation throughout. Compare the edges of the rings and the finest line pairs in both eyes. Head tracking stays active. No grid appears.

| Seconds | Input per axis | Bar above the target | Processing |
|---|---|---|---|
| 0–3 | Native | None | Native |
| 3–7 | Half | Orange | Nearest neighbor |
| 7–12 | Half | Green | FSR 1 + RCAS 0.30 |
| 12–16 | Quarter | Orange | Nearest neighbor |
| 16–22 | Quarter | Green | FSR 1 + RCAS 0.30 |
| 22–25 | Native | None | Native |

The 4× phase deliberately goes beyond the normal presets. It makes pixel edges easier to see. Smoother edges can still lose detail. The timings cover only the two FSR dispatches and exclude rendering, encoding, transport and display. The test does not measure game speedup.

## Standalone stereo check

Start with Steam Link and no game. Use **Install / update** from this package with SteamVR closed. Close `vrupscale.exe` before the check, including any copy launched at SteamVR startup. Keep the SteamVR dashboard and **VR View** closed. Launch `StereoCheck.cmd` after SteamVR connects. The check keeps SteamVR running when it ends. To cancel, press Esc on the PC.

The SteamVR dashboard is the floating menu inside the headset. On the tested PICO setup, one short press of the left system button toggles it. The startup prompt gives you 90 seconds and reports whether it is waiting for the dashboard, the active scene, focus or headset tracking. Run `StereoCheck.exe --probe` to read dashboard, connection and tracking status in an already running session without submitting frames.

| Time | What to see in the headset | What the test submits |
|---|---|---|
| 0–3 s | Circular target, warm and blue panels, no cyan grid | 1488² left, 1584² right |
| 3–7 s | Yellow frame and cyan grid in both eyes | Same unequal sizes to identify the two input paths in the trace |
| 7–22 s | Same continuous grid | Two independent 1728² textures |
| 22–25 s | Target returns to normal | Same 1728² inputs, passthrough |

The test draws the room and target using a tracked pose. Only the proxy supplies the grid. The renderer sets the submitted sizes for this scene alone. Native refers to a 1.00× proxy factor. The test does not write SteamVR resolution or game profiles. Surface sizes in the first seven seconds are intentional and do not count as a verified pair.

**INCONCLUSIVE** means the test could not verify stereo processing, even if the room rendered smoothly. Record what each eye saw, whether the grid stayed on and whether the target returned to normal. Keep automatic scaling off if either eye is missing, flickering, or unmeasured. The check writes `stereo-*.txt` under `%LOCALAPPDATA%\VRUpscaleNext` and requests a 12-second numeric trace in `frames.jsonl`. No eye images, poses or texture addresses go into the trace. Layout values are 0 unknown, 1 horizontal halves, 2 vertical halves, 3 output slice, 4 input slice, 5 horizontal scissor, 6 vertical scissor and 7 conflicting evidence. A valid layout is still subject to the scene size and independent-input checks. A desktop mirror alone cannot prove headset processing.

Steam Link may send each eye to a separate full-size render target. StereoCheck can use this run’s unequal markers to group subsequent 1728² draws offline. This comparison is diagnostic only. Target aliases are temporary and do not authorize automatic resolution changes.

`StereoCheck.exe --plain` runs the scene without controlling the proxy. The `--offline` and `--offline-gpu` switches test the target on WARP or D3D11 without calling OpenVR. Use the complete extracted package in each case.

## Compatibility matrix

| Adapter and route | Standard | Experimental | Outstanding check |
|---|---|---|---|
| GeForce RTX 3080, driver 621.01, synthetic D3D11 | See [software results](BENCHMARKS.md) | [Lab results](EXPERIMENTS.md) | Live SteamVR composition and encoding |
| PICO 4, PICO Connect, SteamVR | Untested | Lab only | Verify both eyes on this model |
| PICO 4 Pro, PICO Connect 10.6.6 | Standalone pre-submit FSR 1 passed at both scales. Earlier proxy test had zero jobs. | Untested | Find a supported processing point for games |
| PICO 4 Pro, Steam Link | Standalone pre-submit FSR 1 passed at both scales. Earlier Native proxy grid visible. | Untested | Verify proxy reconstruction and live pairing on separate targets |
| PICO 4, Steam Link | Untested | Lab only | Verify both eyes and compression |
| Quest 2, Steam Link | Untested | Lab only | Verify both eyes and compression |
| Virtual Desktop, SteamVR mode | Untested | Lab only | Check that the selected route passes through SteamVR |
| Beyond 2e, PC tracking client | Synthetic provider only | Lab only | Calibration, blinks, gaze latency, reconnects |
| Radeon, D3D11 | Untested | Untested | Portable paths, requested DLSS fallback and zero NVIDIA library loads |

| Scene | Status | Test emphasis |
|---|---|---|
| VRChat | PICO 4 Pro route check started | UI, avatars, hair, mirrors, moving hands, world changes |
| Beat Saber | Untested | Reversals, fine edges, fast controller motion |
| A title with dynamic resolution | Untested | Size drift, automatic rollback, manual mode |
| SteamVR dashboard or overlay | Stub tested | Real exclusion and safe return to the game |

## PICO 4 Pro headset check

On 15 December 2026, VRUpscale Next 0.7.1 ran VRChat at Native 1.00× with FSR 1 and Tint on an RTX 3080 under SteamVR 2.19.7 at 90 Hz.

**PICO Connect 10.6.6.** The yellow frame and cyan grid stayed visible in the PC's SteamVR VR View. The tester saw the grid in the headset for about one second. During the mirror close and reopen test, the proxy went from 360 substitutions per second to zero for two full one-second samples, then back to 360. Tint stayed enabled. The PICO driver reported 89.73 FPS throughout both zero-substitution samples. Substitutions count draw calls, not headset frames.

The likely explanation is that PICO's direct-mode driver continued presenting game frames over a path that skipped the draws VRUpscale modified for the mirror. The cause of the brief appearance is unknown. SteamVR also created a 3312×3312 system layer that VRUpscale sometimes counted as both eyes alongside 2564×2564 game textures. The eye count alone cannot verify headset delivery.

**Steam Link comparison.** SteamVR loaded the vrlink driver and VRUpscale selected the VRChat profile at Native with Tint enabled. SteamVR also reported direct mode on this connection. The tester saw the same grid in the headset as in the desktop mirror and reported that it stayed visible for more than 10 seconds after closing VR View. This passes the Native visibility check for this session. The direct mode label alone cannot predict whether the grid reaches the headset.

**Stereo measurement remains open.** From 19:30:30 through 19:31:24 UTC, all 55 one-second spatial records showed 2880×2880 processing. The controller reported one active texture pool and zero paired GPU samples. Its two eye readouts still showed 1344×1344 after draws at that size stopped. A single pool does not establish that only one eye received an image. Verify fresh, correctly assigned eye measurements before automatic scaling. Tint was switched off at 19:31:25 UTC with Native FSR 1 still active.

**Follow-up trace.** Two automatic measurement attempts reported `missing_pair`. A five-second Native FSR 1 trace starting at 19:34:07 UTC with Tint back on captured 1,640 single-slice draws at 2880×2880. Every draw had `eye=-1` (unknown side). The trace recorded 820 spatial jobs and no paired GPU samples. The viewport test in `CollectJobs` did not distinguish left from right. Keep the resolution at Native until stereo assignment is verified.

## Before installing

1. Preserve the package and `Restore.cmd` in a known writable folder. With SteamVR and the controller closed, run `Preflight.cmd`. Resolve any flagged items before installing. The check reads local file metadata and process state. A pass cannot establish write access or headset compatibility. Run both packaged self-tests. Record the version, adapter and driver.
2. Record the headset, route, refresh, codec, bitrate, headset target size, original resolution mode and scale, per-game multiplier, game AA and quality settings. Leave the game settings unchanged between matched trials.
3. Close SteamVR. Do not replace a proxy owned by another tool. Use **Profiles → Install / update** only for the chosen SteamVR installation. Have the [recovery instructions](RECOVERY.md) accessible outside VR.
4. Use Fixed center on PICO 4 and Quest 2 unless an external provider has been independently verified. Start seated and stop if the two eyes diverge, the image freezes or motion becomes uncomfortable.

## Prove the route before tuning

- Check passthrough before enabling the scene. The controller must report its correct app key. Start with Native and FSR 1. Briefly enable Tint (yellow frame with a cyan 3x3 grid) and verify *both eyes inside the headset*. Check the dashboard and an overlay. A change only in the desktop mirror is insufficient.
- Open the dashboard and switch to another scene. Confirm immediate passthrough and original global resolution. Close the dashboard, reconnect, then disable and exit. Check original Auto/Custom mode, original scale and unchanged multiplier after each transition.
- Try 1.30× and 1.50×. Confirm each measured input and output dimension, the original target and the pixel percentage. If either eye is missing, sizes drift, or the game ignores the request, verify rollback and use manual resolution. Avoid a second automatic scale reduction.
- Check normal controller exit, interrupted controller recovery, SteamVR restart and removal. Save a local report from **Diagnostics**. Keep the untouched baseline available.

## First-session troubleshooting

| What you see | Next check |
|---|---|
| Waiting for the compositor | In Profiles, verify the SteamVR folder and installed version. If the runtime was already open, close it before checking the installation again. |
| Dashboard, overlay or unidentified game | Close the dashboard and focus the running scene. Wait for its application key. Leave a rejected scene disabled. |
| Tint missing from either eye at Native | Turn Tint off and disable the profile. Record the route and export Diagnostics. Check whether the runtime is using the SteamVR compositor before changing any render scale. |
| Could not identify both eyes | The controller allows about seven seconds to observe the original pair. It leaves resolution unchanged if either eye is missing. Capture a trace in Native and check the measured eye sizes. |
| Unverified input or asymmetric eyes | The controller allows about six seconds after the reduction request to confirm both eyes. Save a report while paused, verify restoration and check for dynamic resolution. Switch to manual mode only after confirming the original settings. |
| External edit or recovery pending | Stop automatic testing. Preserve the current values and follow [recovery](RECOVERY.md). |

## Review a local export

Use **Diagnostics → Trace 60 seconds** for a short run. Stop the trace, wait a moment for pending GPU records, then use **Export ZIP**. An export from the GUI includes the current controller snapshot. Keep separate notes about the headset and scene. A paused controller records the reason and the last observed eye sizes when available. The ZIP intentionally omits the game key, paths and images.

For an offline check, the source distribution includes a Python 3 reader. It reads the ZIP directly and produces a text summary. It never writes to the runtime or contacts a service.

```powershell
python tools/review_report.py docs/results/example-report.zip --require-stereo --require-trace
```

Use the report from the actual session in place of the example. For a profile with automatic reduction add `--require-reduction`. This requires a verified controller snapshot, original dimensions and matching input and output in both eyes. For a patch run add `--require-patch` to check for a bounded patch and measured local work with a larger composition. Export while the profile is active. The example uses a synthetic Hybrid patch at 1.30×. An additional `example-rollback.zip` in the source package shows an ignored request and is expected to flag a problem. Exit code 0 means the supplied fields passed the selected consistency checks. Code 1 flags an inconsistency or missing requested evidence. Code 2 means the file could not be read as a supported report. A current status snapshot can describe a different mode from the retained trace. Treat the results as diagnostic clues. Verify the physical picture and actual timing separately.

## Capture matched trials

Warm up first. For each configuration, record three 60-second trials of the same view sequence at fixed refresh, codec, bitrate and output size. Interleave the order to detect clock drift. Repeat source AA off and on only where the game exposes a switch. Use the same camera track and subject speed.

1. Compare native, reduced passthrough, Bilinear, FSR 1, Temporal and Hybrid. Record original and measured eye sizes. Compare upstream only in a separate clean session with its own installer.
2. Compare full, fixed and tracked areas at identical input resolution. Test 50% and 70% pixels independently of patch size. Use 40% visible and 40%, 50%, 60% processing. Measure the compatibility composition cost.
3. Check text, thin rails, diagonal cables, hair, translucent effects, mirrors, hands and a constant-depth moving object. Watch both eyes after sudden reversals, camera pans, gaze jumps, edge clamping, blinks longer than half a second and reconnects. Reject stale imagery, seams, doubled highlights or inconsistent depth.
4. Use a short frame trace for dispatch and history validation. Use a GPU capture for shader dispatch extents, resource transitions, copy/compose cost and memory. Run normal timing trials with trace off. Never include captured eye images in the diagnostic ZIP.
5. Collect game CPU/GPU, submission and synchronization, preprocessing, upscaling for both eyes, total frame time, P95/P99, actual game FPS, reprojection and missed deadlines from the appropriate game/runtime tools. Leave unavailable fields as N/A. At 90 Hz the interval is 11.11 ms and at 72 Hz it is 13.89 ms. Only an external camera test can establish controller-to-display response here.

Use a separate row for each repetition and configuration.

```text
date,build,gpu,driver,headset,route,refresh_hz,codec,bitrate,game,scene,source_aa,mode,region,visible_pct,work_pct,original_l,original_r,input_l,input_r,output_l,output_r,rep,game_cpu_ms,game_gpu_ms,copy_ms,sync_ms,preprocess_ms,upscale_both_ms,compose_ms,total_median_ms,total_p95_ms,total_p99_ms,fps,reprojected,missed,stereo_ok,detail_ok,trails_ok,restore_ok,notes
```

Promote a preset only after matched trials show the intended quality improvement without a stereo regression or an increase in missed deadlines. A regional vendor mode also needs lower whole-frame P95 and acceptable shifted history. Image-only SDK experiments have no live integration in this package.
