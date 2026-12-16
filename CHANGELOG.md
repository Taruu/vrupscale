# Change log

## 0.7.5 • Live render and padded framebuffers

- Add a per-game **Live SteamVR request** option for games without labeled eye draws. Show the global scale change and keep the game multiplier. Automatic resolution still requires stereo verification.
- Allocate FSR 1 scratch space around the detected picture on fitted streams. Preserve the picture position, current padding, FXAA and the submitted surface size.
- Distinguish the requested input, matching content, game texture, FSR working image and actual buffer size. A texture binding alone no longer qualifies as recent FSR work.
- Update the controller and proxy together with SteamVR closed. The shared memory layout is now version 10.

## 0.7.4 • Stream framing preview

- Fit FSR 1 back into the original texture for Steam Link and PICO Connect to address upper-left zoom with fixed pixel coordinates. The extra pass follows sharpening and optional FXAA.
- Match padded textures using the active image dimensions. Distinguish the FSR working size from the stream surface.
- Update the controller and proxy together. The shared memory layout is now version 9.

## 0.7.3 • Full Frame FSR 1 test preview

- Separate Real render and Upscale level. Preview per-eye dimensions without a game. Existing profiles keep linked scaling by default.
- Use UTC for controller and compositor log entries, StereoCheck session notes and their filenames.
- Add FSR1Compare.cmd to compare nearest-neighbor enlargement with FSR 1 at 2× and an experimental 4× in the standalone scene.
- Compare scene-side and compositor-side FSR 1 at 1.30× and 1.50× with new standalone launchers. Both leave SteamVR resolution unchanged.
- Keep cached texture dimensions visible after a sharpening change. Show matching texture sizes separately from stereo verification on streaming routes.
- Stop the scene on a route switch and pause automatic scaling when VR View status is unavailable. Require paired GPU timings for a successful stereo check.
- Reproduce the Steam Link crop and rotating targets and the PICO no-draw route with a private OpenVR fixture. Headset compatibility with games remains unverified.

## 0.7.2 • Stereo measurement preview

- Separate measured eyes from texture pools. Clear stale sizes and paired GPU timings on expiry, scene or configuration changes, and passthrough.
- Recognize horizontal and vertical halves, single slices of stereo inputs and outputs, and enabled half-screen scissors. Reject conflicting evidence and monoscopic reuse.
- Compare streaming scene size with the SteamVR recommendation and per-game percentage. Pause automatic measurement while VR View is open on detected PICO and Steam Link routes.
- Add a standalone OpenVR stereo target, optional offline GPU checks and numeric layout tracing. The controller and proxy use protocol v8 and must be updated together.

## 0.7.1 - Headset visibility check

- Tint now draws a fixed yellow frame with a cyan 3x3 grid and dark outlines in each processed eye. Turn it off after checking the headset.

## 0.7.0 • VRUpscale Next preview

- New game profiles start disabled. Enabling one selects FSR 1 Ultra Quality by default. Hybrid is an opt-in preset of the existing Temporal algorithm.
- Added a native three-tab controller, per-scene opt-in, measured stereo resolution checks and crash recovery for global SteamVR scale and Auto/Custom state.
- Added fixed and tracked patches with full proxy composition, a local temporal work window and luminance history for tracked input.
- Added bounded traces, per-eye and paired GPU diagnostics, sanitized exports and a recovery script. Removed automatic updates and publishing from the build.
- Added isolated image-only D3D11 experiments. Experimental runtimes are excluded from the standard package.
- Hardware acceptance is pending. See the included test matrix.

## Upstream history

Older entries describe the original vrupscale releases. Their installer, settings and shortcut behavior can differ from this fork.

## 0.6.7

- **FXAA** in the Upscaling panel (Ctrl+F9 in VR): off, before the upscale or after it, in every mode. Off by default: in testing it softened Temporal either way.
- Less GPU time per frame in Temporal and FSR 1 mode, with the same picture: Temporal's motion estimation reads and waits less, and the picture outside the Temporal area can be drawn while it runs. FSR 1 sharpens in the same pass that upscales, which also saves about 200 MB of video memory at high resolutions.
- Less CPU time on SteamVR's thread: vrupscale's own upkeep runs at most every half millisecond, not on every texture SteamVR binds.

## 0.6.6

- Fixed: with the app open, pressing a shortcut twice in quick succession (Ctrl+F1 off and straight back on, say) could undo the second press a moment later.
- Fixed: every settings change (in the app, or the file by hand) held up SteamVR for a few milliseconds, often a dropped frame. The settings file is now read in the background.
- Less work inside SteamVR's frame: Temporal records each texture's passes once and replays them, two calls per texture instead of about a hundred; the log is written in the background, and GPU timing is taken on a sample of frames.
- The log's stats lines show the CPU time vrupscale takes on SteamVR's compositor threads.

## 0.6.4

- The app starts with SteamVR, minimized, and closes when SteamVR does. It adds itself to SteamVR's startup apps the first time SteamVR runs while it is open. **Start with SteamVR** switches this off.
- SteamVR's resolution is no longer lowered while vrupscale isn't installed in SteamVR.
- **Sharpness area**: sharpening can reach past the Temporal area, up to the whole picture. It starts at the Temporal area's defaults, 60% (40% while following your gaze).

## 0.6.3

- The app always sets SteamVR's resolution while VRChat runs; the option is gone. The resolution you set in SteamVR, VRChat's own included, is what you see, and VRChat renders the preset's share of it.
- Fixed: raising VRChat's own resolution made the app lower SteamVR's further, so you still saw the old resolution.
- Per-pass GPU times are always in the log, alongside the app's GPU figure; the `passTiming` setting is gone.
- Fixed: the app said its GPU time "needs passTiming=0" whenever nothing had been timed for a few seconds.

## 0.6.2

- A **Change log** button shows this list. After an update, what's new since your last version is marked.
- FSR 1 and Bilinear are much faster when the game renders smaller than its textures, as with **Set VRChat's resolution**.
- Fixed: `passTiming` per-pass times read several times too low.
- Fixed: an eye could stay on FSR 1 for 30 seconds after an earlier, brief **Temporal paused**.

## 0.6.1

- FSR 1 mode uses the **Temporal area** too: FSR 1 inside it, a fast spatial upscale outside. **Bilinear edges**, **Debug tint**, **Follow gaze** and calibration now work in FSR 1 mode.
- The area has its own value while **Follow gaze** is on: 40% by default (60% otherwise).

## 0.6.0

- The app updates itself from GitHub: an **Update** button appears when a new version is out.

## 0.5.1

- Resting the pointer on a control shows a longer description of it.

## 0.5.0

- Less smearing on moving objects such as avatars.
- Switching scaling presets no longer causes **Temporal paused**, and a new render size is picked up faster.
- Less GPU work outside the temporal area.

## 0.4.9

- **Set VRChat's resolution** takes effect immediately while VRChat runs.

## 0.4.8

- Eye tracking (Bigscreen Beyond 2e): the temporal area can follow your gaze. Includes **Calibrate** (Ctrl+F8 in VR), **Clear calibration** and **Show gaze**.
- The Settings card's buttons moved into the SteamVR card.

## 0.4.7

- **Native (1×)** replaces Ultra Performance: no upscaling, just temporal anti-aliasing. A saved Ultra Performance becomes Performance.
- **Set VRChat's resolution** (off by default): VRChat renders at the resolution the preset needs.

## 0.4.6

- **Bilinear edges** (off by default): a cheaper, softer upscale outside the temporal area. Ctrl+F7 in VR.

## 0.4.5

- Scaling presets replace the factor slider.
- **Sharp history** is off by default. If you used 0.4.4, switch it off once (Ctrl+F6).
- New shortcuts: Ctrl+F5 next scaling preset, Ctrl+F6 Sharp history.

## 0.4.4

- New defaults: Sharpness 1.00, History strength 1.00, Moving objects 1.00, Motion tolerance 1.50. **Restore defaults** applies them.
- **Sharp history**: keeps finer detail, for some GPU time.
- History strength goes up to 2.00, Motion tolerance to 3.00.
- Removed the fixed output height and the Reset history button.

## 0.4.3

- A new look for the app; it also works from the keyboard and scrolls on small screens.
- Fixed: unticking a texture didn't stick.

## 0.4.2

- Fixed: changing SteamVR's resolution while the game ran made temporal mode flicker.
- When an eye can't use temporal mode, it stays on FSR 1 and the app says **Temporal paused**, instead of alternating.
- The app shows the game's render resolution, and marks eye textures, which can't be unticked.
- Fixed: the app showed the wrong installed version.

## 0.4.1

- Fixed: every mode was slower than native. Each new frame is now upscaled once, not on every draw.
- The app shows new frames per second and GPU time per frame.

## 0.4.0

- Much cheaper temporal mode: only the **Temporal area** (default 60%) gets temporal detail.
- The app shows the GPU time vrupscale takes inside SteamVR.
- Uses less video memory.

## 0.3.0

- An app replaces the ini file and install script: install, uninstall, live status and live settings.
- Settings are kept in one place: `%LOCALAPPDATA%\vrupscale\vrupscale.ini`.
- The log and the app say why each texture is left alone.

## 0.2.4

- Works with SteamVR's command-list rendering.

## 0.2.3

- Covers every variant of the D3D11 calls the compositor uses.

## 0.2.2

- A cheaper temporal path, and self-test fixes for NVIDIA.
