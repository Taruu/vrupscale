# VRUpscale Next

Windows x64 • SteamVR • D3D11 • 0.7.5 preview

This fork of [Zakhazerd/vrupscale at 85d758a](https://github.com/Zakhazerd/vrupscale/tree/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2) reconstructs each eye before SteamVR presents it. Render savings require the game to draw fewer pixels. A smaller active image can share the original allocation. All games begin in passthrough. The standard package has no updater, vendor temporal runtime, game plug-in, codec change or pose driver.

**This build is ready for controlled hardware debugging.** Its automated results come from synthetic renderers and a private OpenVR stub. Headset output, streaming routes and specific games still require the [hardware checks](docs/HARDWARE.md). Review [measurements](docs/BENCHMARKS.md) and [recovery](docs/RECOVERY.md) first.

**Headset results on 16 December 2026 UTC.** The standalone test reached both eyes through Steam Link and PICO Connect. In VRChat, Steam Link sampled game textures without reliable eye labels. PICO Connect could bypass the proxy during play. See [the hardware checklist](docs/HARDWARE.md) before testing a game.

**[Main roadmap](docs/ROADMAP.md)** — First deliver Full Frame and fixed Circular FSR 1 on Steam Link without eye tracking. Evaluate FSR 2 and DLSS Super Resolution next. Extend eye tracking last. See the [project review and questions for agents](https://github.com/Taruu/vrupscale/blob/codex/vrupscale-next/docs/plans/AGENT-HANDOFF.md).

## Steam Link and PICO Connect · 0.7.5

Use the controller and proxy from the same package. Close the game, VRUpscale and SteamVR before updating the proxy. The controller and proxy use a new shared memory layout.

### Lower the game's render size

Choose **Real render** for the share of the original pixel count and **Upscale level** for the FSR factor on each axis. A 2.00× factor by itself keeps an explicit 100% render request at full cost. For a half-width, half-height test, use **25%** and **2.00×**.

| Resolution control | What happens |
|---|---|
| **Automatic resolution** | Waits for stable left and right measurements, then checks the reduced dimensions in both eyes. It can stop before requesting any change on streams with separate full-screen passes. |
| **Live SteamVR request** | Opt in per game on the main Upscaling page with Advanced closed. Temporarily changes the global SteamVR scale even without eye labels. Reports what SteamVR accepted and whether a matching input appeared. Stereo remains unverified. |
| **Both off** | SteamVR and the game control the input. Only the reconstruction settings apply. |

The first two controls are mutually exclusive. Both preserve the per-game multiplier and restore the previous global scale and Auto setting when the scene ends, the dashboard opens, the profile is disabled or the controller closes. The choice is saved for that game. Turn it off to prevent another request when the game returns. See [recovery](docs/RECOVERY.md) after an interruption.

The controller supports global results between 20% and 500%. For example, 100% global × 25% of original pixels requests 25% global. A 20% baseline × 25% would require 5%, so the app leaves SteamVR alone. With the global scale already at 20%, select 100% Real render to keep it there. Some games use their own resolution or keep the size selected at launch.

### What reaches the stream

For Steam Link and PICO Connect, FSR 1 reconstructs the active picture and fits it back into the original location in the submitted texture. After content detection, the work buffer covers the picture plus a small margin. The rest comes from the current input. For example, a 1052 × 1052 picture at the top left of a 2900 × 2900 texture uses a 2104 × 2104 working image at 2× and a 2200 × 2200 buffer including the margin. The 2900 × 2900 game surface still contains a 1052 × 1052 active area. FSR 1 and the fit cost GPU time. Neither changes the encoder resolution.

A live request can reduce game work even when a driver bypasses FSR. Check the observed picture, framing, both eyes and frame times separately. See [how driver direct mode affects this path](docs/HARDWARE.md#game-rendering-and-driver-direct-mode).

## Full Frame FSR 1 checks

With SteamVR running, close VRUpscale, VRChat, VR View and the dashboard. The following 25-second tests leave SteamVR settings and profiles alone. Both use the same embedded FSR 1 shaders. Look for a yellow frame and cyan grid in **both eyes at 3–6 seconds and 12–15 seconds**. Each grid is followed by an untinted interval with RCAS at 0.30.

| Launcher | What it checks |
|---|---|
| **FSR1Check.cmd** | The standalone scene renders fewer pixels and reconstructs each eye before OpenVR submission. Try this first on PICO Connect and Steam Link. No new proxy installation required. This only tests the included scene. |
| **FSR1ProxyCheck.cmd** | The scene submits smaller textures and the installed 0.7.5 compositor proxy attempts reconstruction. Use this to test the path available to games. Unlabeled draws or missing GPU pairs remain inconclusive. |

For a more visible comparison, run **FSR1Compare.cmd**. Watch the rings and fine lines. The orange bar marks nearest-neighbor enlargement and the green bar marks FSR 1 with sharpening. The first pair uses 2× scaling (25% of Native pixels). The second uses a 4× stress test (6.25%). Native returns at 22 seconds. This standalone check leaves the proxy idle.

On 16 December, **FSR1Check.cmd passed inside the headset on PICO Connect and Steam Link** at 1.30× and 1.50×. The tester confirmed both grid intervals in both eyes with VR View closed. The scene returned to Native. Keep automatic resolution off for games on both routes until the [game proxy checks](docs/HARDWARE.md) pass.

## Standalone headset check

Install the matching 0.7.5 proxy with SteamVR closed. Close the controller and start SteamVR through Steam Link without launching a game. Keep **VR View** and the dashboard closed. Run **StereoCheck.cmd** from this package. Look at the circular target with both eyes. The yellow frame and cyan grid should appear after 3 seconds, stay for 19 seconds, then disappear. The check exits after 25 seconds and leaves SteamVR running. Esc ends the check early.

This is a Native 1.00× check. It changes no SteamVR scale or game profile. Keep automatic scaling off until both the headset observation and the measurement log agree. See the [standalone test details](docs/HARDWARE.md#standalone-stereo-check).

## First session

1. Extract the complete Windows ZIP to a writable folder. Keep `payload` and `selftest` separate. With SteamVR and the controller closed, run `Preflight.cmd`. This checks installation readiness without opening SteamVR or changing its settings. Run `selftest\selftest.cmd` with SteamVR closed. It exercises immediate and deferred D3D11 contexts on the local GPU. Results go into `immediate.txt` and `deferred.txt` in the self-test folder.
2. With SteamVR closed, open `vrupscale.exe`. In **Profiles**, check the SteamVR location, then select **Install / update**. The only installed runtime file is `SteamVR\bin\win64\dxgi.dll`. If a different tool owns it, the installer refuses to replace it. The controller runs from the extracted folder.
3. Start SteamVR and open the intended scene. Check the application key on **Upscaling**. Choose **Match upscale** and **1.00× Native** first, enable that profile, and briefly check **Tint** under **Advanced** in both eyes. Look for a yellow square with a cyan 3x3 grid in each eye. A grid only in VR View confirms the mirror path alone. Turn Tint off after this check. The dashboard, internal tools and unidentified scenes are excluded.
4. Only on a route with verified stereo processing, choose **Ultra Quality** and enable **Automatic resolution**. Keep the controller open. Wait for verification of *both* eyes. Compare the original, input and output sizes. The default uses FSR 1, factor 1.30, RCAS 0.30, a fixed center 60% wide and high, Catmull-Rom outside and FXAA off.
5. Use **Bypass upscaling** for an immediate comparison at the same input resolution. Disable the profile or close the controller to restore the saved global resolution. For a true native comparison, restore the original resolution and confirm the game adopted it.

The controller saves settings in `%LOCALAPPDATA%\VRUpscaleNext` and a separate file per OpenVR application key under `profiles`. It never writes the game's own configuration. Automatic mode journals the global scale and Auto/Custom state, preserves the per-game multiplier and requests original scale × pixel fraction. Independent SteamVR changes take priority. If the measured dimensions do not match, the controller returns to passthrough and attempts restoration. Read [recovery](docs/RECOVERY.md) if it reports an outstanding change.

### Real render and upscale level

Try both controls with no game open. The preview uses a 2160 × 2160 example per eye. It saves nothing and changes no SteamVR settings. With a game open the controls edit that game's profile. The plan shows requested sizes. The Left and Right rows show measured sizes when available. On a stream with unlabeled inputs, the controller can show a matching picture or report that an original-size input remains visible.

- **Real render** sets the percentage of original pixels requested through either resolution control. At 25% each axis is half size. With both controls off, SteamVR controls the input.
- **Upscale level** multiplies each input axis. At 25% render on a 2160 × 2160 baseline, the input is 1080 × 1080. Choosing 1.50× gives a 1620 × 1620 working image and 2.00× gives 2160 × 2160. On fitted streams the result returns to the 1080 × 1080 input area. Changing this level keeps a fixed render percentage.
- **Match upscale** keeps the original behavior. The render percentage follows the factor so the planned output matches the original size. The 4× stress test remains exclusive to FSR1Compare.cmd.

| Render choice | Pixel fraction | Example input for 2160 × 2160 |
|---|---:|---:|
| Native | 100% | 2160 × 2160 |
| Ultra Quality, 1.30× | 59.17% | 1662 × 1662 |
| Quality, 1.50× | 44.44% | 1440 × 1440 |
| 50% of pixels | 50% | 1527 × 1527 |
| 70% of pixels | 70% | 1807 × 1807 |

Balanced and Performance remain available. Dimensions can vary with the runtime's rounding and the actual submitted viewport. Manual resolution leaves SteamVR untouched. Choose a factor matching the input you have arranged yourself. Manual mode cannot verify a before/after reduction.

## Reconstruction and regions

- **FSR 1** processes each frame independently. At native size it provides sharpening only. It has no temporal anti-aliasing.
- **Hybrid** is an opt-in Temporal preset. It uses history strength 1, Moving objects 0, tolerance 0.75, Sharp history off, RCAS 0.20 and FXAA off. The synthetic sweep favored that combination for trailing error. Verify text and moving edges in the headset before relying on it.
- **Temporal** keeps the original history algorithm and its own preset. **Bilinear** is a spatial reference. A disabled profile passes through the submitted textures.
- **FSR 2** and **DLSS SR** belong to the [separate lab](docs/EXPERIMENTS.md). A saved request for either remains in the profile. The standard build uses FSR 1 in that session and shows the reason under **Diagnostics**.

**Full frame**, **Fixed center** and **Follow gaze** select the region. Tracking uses the existing Bigscreen Beyond 2e feed when available. Start with 40% visible per axis and 50% processing for tracked Hybrid. After 0.5 seconds without a valid sample, the patch centers itself. Other headsets should use Fixed center unless a compatible provider is verified. Tracking hardware, calibration and streamed latency all need independent validation.

**Gaze-only patch** is the single-proxy compatibility path. The whole game eye still renders once at the selected resolution. Only the patch and required margins receive reconstruction. A full-size composition samples the original outside and feathers the transition inside. The full-frame composition has a measurable cost. A separate two-texture path through the streamer has not been verified. Leave patch mode unchecked for the original two-filter comparison. Patch mode suppresses separate FXAA and peripheral sharpening.

## Diagnostics

Use **Trace 60 seconds** for a short capture. **Stop trace** ends it early. **Export ZIP** creates a local report with a status snapshot, performance CSV, frame JSONL and a short readme. An export from the GUI or a bounded controller session includes `controller.txt` with the eligibility result, requested scale, verification state and original sizes when measured. When a profile is paused, it also records a fixed reason code and last observed eye sizes when available. Use **Open report folder** to locate the file. The exporter excludes raw logs, game keys, user paths, calibration offsets, gaze coordinates and eye images. Do not share plain logs without reviewing them. The compositor uses a bounded background queue, reports drops and keeps the current log plus four older generations per source, up to 16 MiB each.

Batch GPU costs can cover part of an eye or multiple textures. Paired timings sum complementary draws or use a stereo batch. Actual new-frame rates are available for GPU-counted temporal streams. A missing measurement appears as N/A. No compositor batch estimate establishes headset FPS, missed deadlines or motion-to-photon latency.

## Command line

Run from the extracted folder. The controller reads saved profile changes while open. Use the exact game key shown by OpenVR. Replace the example key below before opting in.

```powershell
.\vrupscale.exe --profile steam.app.123 --set mode=fsr --set upscaleFactor=1.30 --set enabled=1
.\vrupscale.exe --profile steam.app.123 --set mode=hybrid --set followGaze=1 --set patch=1 --set gazeArea=0.40 --set processingArea=0.50
.\vrupscale.exe --profile steam.app.123 --set pixelPercent=50 --set logLevel=info
.\vrupscale.exe --status-file .\status.txt --wait-ms 3000
.\vrupscale.exe --reset-history
.\vrupscale.exe --trace-seconds 60
.\vrupscale.exe --export-report .\diagnostic.zip
.\vrupscale.exe --profile steam.app.123 --set enabled=0
```

`--set` accepts repeated keys. Mode IDs remain 0 Temporal, 1 FSR 1, 2 Bilinear, 3 Hybrid, 4 FSR 2 and 5 DLSS. `upscaleFactor` clears a previous pixel percentage. `pixelPercent=0` returns to the stored factor. Use `renderPercent=12` through `renderPercent=100` for independent input control. Use `renderPercent=0` for Match upscale. The legacy `pixelPercent` key selects the reciprocal factor. Set `liveRender=1` on an explicit game profile for a live SteamVR request, `automatic=1` for verified automatic mode, or both to 0 for manual input. Enabling one turns off the other. Logging accepts `error`, `info` or `debug`. Trace is a timed command, defaulting to 60 seconds when the number is omitted. `--set` without a key uses the current eligible scene or disabled defaults. A profile edit alone does not start the controller. `--run-seconds N` runs that worker for a bounded headless session. Close the GUI before using it.

`--preflight` accepts `--steamvr` and a new `--report` file. It refuses to modify an existing report. `--install` and `--uninstall` accept an optional `--steamvr` root. Use `--report` with a file path for command results. For emergency recovery, close the controller and run `Restore.cmd`. See the [recovery guide](docs/RECOVERY.md) for exit codes and removal.

## Source and tests

See [build and verification](docs/BUILD.md), [results](docs/BENCHMARKS.md), [hardware matrix](docs/HARDWARE.md) and [experimental builds](docs/EXPERIMENTS.md). The source package includes tests and raw synthetic results. The standard package includes the application, payload, preflight check, self-test, recovery script, guides and license notices.

Upstream code remains under the MIT license. Keep its copyright notice and the notices for FidelityFX, OpenVR, MinHook and Rubik. The experimental SDKs are separate dependencies and are excluded from the standard package.
