# VRUpscale Next hardware follow-up

15 December 2026 · Moscow time · VRUpscale 0.7.1 and 0.7.2 · SteamVR 2.19.7 · RTX 3080 · PICO 4 Pro · 90 Hz

This is an addendum to the [original handoff](VRUpscale-Next-Implementation-Plan.md). The reference copy matches the supplied file byte for byte. Its SHA-256 is `79c42b5736c677da752fced5416eae6ee5acac1797c21449e592888a24ac4550`. The [pre-fix checkpoint](https://github.com/Taruu/vrupscale/commit/6f7df72bbc3570d158b2d46eeface6aa3b55dc2a) preserves the tested code and earlier results. The [shutdown incident](2026-12-15-shutdown.md) has a separate timeline.

## Handoff for 0.7.2

**Keep both routes at Native 1.00×.** The headset comparison is complete. Repeat it only after the relevant processing or measurement code changes. A visible grid verifies that a processed image reached the headset. Automatic scaling also needs reliable live measurements of each eye.

| Completed check | Result | Remaining blocker |
|---|---|---|
| Software | 242 immediate and 245 deferred D3D11 checks passed. The mock scene measured 57/57 split-view pairs and rejected all 57 ambiguous views. | Synthetic views cannot validate the headset path. |
| Steam Link with VR View closed | The tester saw the grid. Offline marker replay identified 712 steady draws per eye. | Live detection found pairs in 0/57 snapshots. Separate rotating targets lack an independent eye label. |
| PICO Connect with VR View closed | The scene submitted 2,238 frames. The tester saw no grid. | Shared textures opened, but there were zero matching draws and 0/28 paired snapshots. No scale overwrite was observed. |

## Main target for the next iteration

The [active roadmap](../ROADMAP.md) takes priority for new work. Start with Steam Link stereo measurement, Full Frame FSR 1 and fixed Circular FSR 1. The [agent handoff](AGENT-HANDOFF.md) maps the unresolved questions to source files and tests. The observations below describe the 0.7.2 baseline.

### Route diagnostics and shutdown checks

1. **Steam Link** — Start in [StereoLayout::Identify](../../src/stereo.h) and [CollectJobs](../../src/upscaler.cpp). Find a live signal for left and right on separate full targets that works with equal-size game inputs. Keep [marker replay](../../app/check_layout.h) offline. Never infer the side from draw order, serial numbers or saved target aliases.
2. **Regression tests** — Extend [stereo tests](../../test/stereo.inc) and [trace replay](../../test/check_layout.cpp) with a shared cropped pass followed by rotating full targets. Cover repeated or reordered draws, missing eyes, stale pairs, target reuse and a mirror opening. Ambiguous cases must leave resolution unchanged and must not mix temporal history.
3. **Steam Link acceptance** — With VRChat closed, run the [standalone scene](../HARDWARE.md#standalone-stereo-check) at Native with VR View closed. Verify correct marker sides, sustained independent 1728² inputs, paired GPU timings and return to passthrough. Only after that passes, use a scale-responsive scene to test 1.30× and then 1.50×. Check both submitted sizes and restoration of the original dimensions, Auto/Custom mode, global scale and per-app override after each run.
4. **PICO Connect** — Investigate separately. Look for a supported point where the stream actually samples the submitted textures before encoding. Until processing is visible with VR View closed and live pairs are measured, report the limitation and keep automatic scale off. Compare effective settings before connection, during streaming and after exit without forcing a preset.
5. **Shutdown** — Keep the [0xBE incident](2026-12-15-shutdown.md) separate. The cause remains unresolved. End the standalone scene before SteamVR. If the stop recurs, pause hardware tests and compare the new event and dump privately.

## Initial headset observations on 0.7.1

| Observation | PICO Connect 10.6.6 | Steam Link |
|---|---|---|
| SteamVR driver recommendation per eye | 2208 × 2208 | 2480 × 2480 |
| SteamVR default application target | 2704 × 2704 | 3036 × 3036 |
| VRChat game textures observed | 2564 × 2564 | 2880 × 2880 |
| Other textures seen | 3312 × 3312 system layer | 2480 × 2480 system layer and 1344 × 1344 stream views |
| Desktop VR View | Yellow frame and cyan grid | Same grid |
| Inside headset | Grid visible for about a second | Grid persisted more than ten seconds with VR View closed |
| Conclusion | Sustained headset processing unverified | Native visibility passed. Stereo assignment and automatic reduction still need testing. |

At 22:23:51 and 22:23:52 PICO was presenting at 89.73 FPS while the enabled proxy recorded zero substitutions. Substitutions resumed when the PC mirror returned. The driver requested the OpenVR direct-mode interface. [Valve's driver documentation](https://github.com/ValveSoftware/openvr/blob/master/docs/Driver_API_Documentation.md#ivrdriverdirectmodecomponent) describes handing textures to the driver before composition. This fits a separate path for the PICO stream. Both routes reported driver direct mode, so that flag alone cannot predict visibility. The reason for the momentary grid is unknown.

## Did PICO change SteamVR settings?

The saved PICO preset was HD at 90 Hz, HEVC, with super resolution and ASW off. The observed SteamVR configuration had a 1.50 global scale value, VRChat at 90% and the default manual override off. The compositor logged auto scaling clamped to 1.50 during PICO startup. The different base sizes explain the observed game sizes within two pixels using `base × sqrt(1.50 × 0.90)`. The available logs do not establish that PICO overwrote SteamVR settings. They also cannot exclude a transient edit because a before-and-after configuration capture was unavailable. No PICO or SteamVR setting was changed during this investigation.

For a follow-up, compare the effective driver recommendation and global and app scale values before connection, after connection and on exit. Exclude account data and keep the original settings. A matching game size still requires a visual headset check with the mirror closed.

## Original findings and work order from 0.7.1

1. **Expire old measurements.** The 1344 × 1344 mirror readings survived after only 2880 × 2880 draws remained. An expired or mixed pair must never authorize a resolution change. Separate texture pools from independently observed eyes.
2. **Measure actual draw geometry.** The 22:34:07–22:34:12 trace recorded 1,640 draws at 2880 × 2880, all `eye=-1`, 820 spatial jobs and zero paired GPU samples. The existing code only used a smaller horizontal viewport. Record output size, viewport origin and extent, slice layout and repeated draws without images or raw resource addresses. A trace of input sizes alone cannot establish the output packing.
3. **Prove stereo without guessing draw order.** Test side-by-side, vertical, array and ambiguous surfaces, including repeated draws, one missing eye, rotating textures and overlays. Keep ambiguous input at Native. Prevent temporal histories from joining opposite eyes.
4. **Use an isolated test scene.** Start on Steam Link without VRChat. Check headset visibility, then independent eye assignment at Native before touching automatic scale. The scene must close independently of SteamVR. Capture enough local evidence to distinguish game, mirror and system surfaces.
5. **Only then test original Track A goals.** Confirm 1.30× and 1.50× reduce both submitted inputs and restore target dimensions, scale, Auto/Custom state and per-game multiplier. Confirm clean shutdown. No frame-time or image-quality gains are claimed from the grid test.

The original plan and the pre-fix benchmark evidence remain historical records. A successful software run cannot replace the next headset check.

## 0.7.2 changes and unresolved questions

The proxy now uses whole halves of a render target, enabled scissor halves and individual slices of stereo input or output arrays. Repeated draws have no intrinsic eye order. The measurement requires two independent input ranges, compatible output geometry and matching content sizes. It discards stale eyes after 700 ms and rejects cross-eye observations separated by 120 ms or more. A configuration change, passthrough or adapter change invalidates the paired timing history. The `eyes` status value now counts measured inputs. `eyePools` is the separate texture-pool count.

The controller recognizes `pico`, `picoxr` and `vrlink` without logging arbitrary device properties. It reads the runtime recommendation, per-game resolution percentage and VR View state. For those routes only, the expected content size is the recommended size times the square root of the per-game fraction. The controller checks within 16 pixels per dimension. For an automatic reduction it uses the original pair divided by the requested factor. This filter affects measurement only. It can reject a game that intentionally renders at another size. Manual mode remains available. When VR View is reported open, automatic mode pauses. No settings from PICO Connect are written.

`StereoCheck.cmd` launches a standalone OpenVR scene. Exit VRUpscale first, keep VRChat closed and connect with Steam Link. Close VR View and the dashboard. Look at the target. During the 25-second scene the proxy should add a yellow frame and cyan grid at three seconds and remove them at 22 seconds. The check leaves SteamVR running. The check's source materials and protocol are in the [hardware guide](../HARDWARE.md#standalone-stereo-check).

A short trace starts with unequal 1488² left and 1584² right textures, then uses two independent 1728² textures. Check the marker sizes against the reported layout and side before accepting the equal pair. Verify no reversed mapping. The unequal marker phase is deliberately excluded from the steady sample count. Without reliable output geometry, stay at Native and inspect the numeric `layout` records. Input numbers are per-session serials. Target numbers are approximate aliases and may be reused. Neither should be treated as an eye identifier on its own.

**Software evidence.** The real proxy running in a private mock scene observed both inputs on 57 of 57 steady snapshots when the target was split into halves. With ambiguous full views it observed 0 of 57, with zero paired timings. Both runs returned to passthrough. Tests also covered an occupied scene, an open mirror, dashboard takeover and a runtime quit. These are synthetic inputs. The live results below describe a different target layout on Steam Link.

## PICO Connect retest at Native, 0.7.2

The packaged proxy passed 242 immediate and 245 deferred D3D11 checks. The installer updated the existing proxy while SteamVR was closed. Preflight found the matching version, the installed SHA-256 matched the tested payload and the controller, game and SteamVR settings were byte-identical across the install. The 0.7.1 package remains available locally for rollback.

- At 23:33:15 the first scene timed out after 30 seconds with zero submissions. A subsequent background check found the SteamVR dashboard visible, the HMD connected and tracking valid. The old timeout message did not distinguish those conditions. The launcher now names the blocking condition, allows 90 seconds to dismiss the dashboard, and has a read-only `--probe` mode.
- At 23:36:09–23:36:34 StereoCheck finished 25 seconds and submitted 2,238 stereo frames. SteamVR counted 2,243 presents, zero dropped and zero reprojected. Presents and scene submissions are separate counters. The PICO driver reported a mean 89.77 FPS across 24 one-second readings.
- PICO created three 1488² and three 1584² shared textures, followed by six 1728² textures. The proxy logged the corresponding shared-resource opens. Processing switched on at 23:36:13.042 and off at 23:36:31.969. It recorded zero substitutions, zero spatial jobs, zero paired GPU samples, and zero measured pairs across 28 steady snapshots. The 12-second trace contained no new draw or layout events. The proxy's render thread went idle for over ten seconds while PICO continued presenting.
- The recommended size was 2704², scale 1.50, manual override off and mirror off before, during the startup snapshot and at the end. The saved per-game VRChat setting remained 90%. There is no observed scale overwrite in this check. These point-in-time measurements cannot exclude a transient edit.

**Outcome.** The scene and PICO presentation worked. The monitored D3D11 draw path did not process the submitted textures. Changing the eye classifier alone cannot repair a path that produces no candidate draws. The tester confirmed that the grid was absent inside the headset on PICO Connect. A completed scene with no jobs now reports inconclusive processing.

## Steam Link comparison at Native, 0.7.2

At 23:41:00–23:41:25 the tester saw the grid **inside the headset over Steam Link**. This observation is distinct from seeing a desktop mirror. StereoCheck recorded Steam Link and a closed mirror before the scene, at startup and at the end. The runtime recommendation was 3036², the scale 1.50 and manual override off. The scene submitted 2,222 stereo frames. The per-scene SteamVR summary reported 2,223 presents, one startup drop and zero reprojections. The last active snapshot had 3,334 spatial jobs. Live pair detection remained at 0 of 57 snapshots.

The 12-second trace contains 4,284 candidate layout records. Each input appeared in two passes. One shared 1344 × 2048 intermediate was cropped to the input height. The other pass filled one of six distinct 1344² output surfaces. The first pass triggered processing and the second draw was deduplicated. Both outputs used a single layer with no scissor split. A split-viewport classifier cannot distinguish these eyes.

| Input phase | Left markers | Right markers |
|---|---:|---:|
| Unequal inputs, 1488² left and 1584² right | 359 full-target draws | 359 full-target draws |
| Two independent 1728² inputs, grouped by the same output aliases | 712 full-target draws | 712 full-target draws |

Each marker size consistently used three different output targets. In this trace the left aliases were 2, 4 and 6, and the right aliases 3, 5 and 7. These values have no meaning outside this capture. The launcher can now summarize the mapping after a Steam Link run. The report rejects conflicts, missing markers, overlapping sources and new targets. This retrospective evidence cannot authorize a resolution change. No inference depends on draw order, odd/even IDs or cross-session identity.

**Next work.** Keep both routes at Native. Steam Link needs live, independent eye identification before enabling automatic reductions. PICO Connect needs a supported processing point on its streaming path. Another identical grid test is unnecessary.
