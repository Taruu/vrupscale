# PICO Connect direct-mode experiment

Windows x64 · VRUpscale Next 0.7.5 · PICO Connect driver build 86341169 · SteamVR

**Experimental.** The D3D11 test uses a mock driver with real shared textures. Successful offline checks do not prove that the installed PICO driver can present reconstructed frames. Do the standalone check first. Stay seated and stop if the image freezes, crops, flickers, disappears or differs between eyes.

## First test · standalone only

Use the lab package alongside the standard 0.7.5 folder. You control when SteamVR starts. This test takes 25 seconds once tracking is valid. It leaves the game profile and resolution settings alone. The older **FSR1Check.cmd** runs FSR inside the test scene and cannot validate the new driver path.

1. Close VRChat, VRUpscale and SteamVR. Keep the matching 0.7.5 compositor installed. Start PICO Connect on the PC, but leave the headset disconnected for now. Extract the lab ZIP into its own writable folder. Keep the original PICO installation in place. Never replace a PICO DLL.
2. Run **Pico-Check.cmd**. It checks the signed PICO driver, 0.7.5 compositor hash, pending resolution recovery and OpenVR paths. It does not start SteamVR. If the check fails, use the normal launch path.
3. Run **Pico-Standalone.cmd** to start a single SteamVR test session. Connect the headset via PICO Connect, close the dashboard and VR View, and keep the game and controller closed. Start **FSR1ProxyCheck.cmd** from the standard 0.7.5 folder. Look for a centered yellow frame and cyan grid in both eyes at 3–6 and 12–15 seconds. The image should clear after each interval.
4. Look in `%LOCALAPPDATA%\VRUpscaleNext` for the latest `pico-direct-...Z.txt`. A successful driver test needs increasing `stereoPairs`, the expected output dimensions, both grid intervals visible and a clean return to the original. The 0.7.5 controller and StereoCheck count compositor work separately. They can report no matching texture or an inconclusive result even if the driver processed a pair. A missing driver log means the adapter has not been confirmed active.
5. Exit SteamVR normally before changing session type. Start SteamVR normally to return to the installed PICO driver. The launcher leaves the registered OpenVR driver list unchanged. No uninstall is required.

## What to report

Record the UTC time, whether both grid intervals appeared in both eyes, whether the image stayed centered with all four edges visible, and whether it cleared after each interval. Include any tracking loss, stutter, zoom or black frames. If the driver log exists, report the states and counts around the two intervals. Share only relevant lines.

| Latest session evidence | Meaning or next action |
|---|---|
| No fresh log or only a startup line | Driver processing is unconfirmed. Stop before Games mode and check which driver SteamVR loaded. |
| `idle` or `empty` throughout | No active request or no submitted layer. Confirm the standard **FSR1ProxyCheck.cmd** was used. |
| `no-scene-pair` or `shared-set` | Read `ownedEyes` and `layers`. Two independent textures from the requested scene are required. |
| `input-size`, `bounds`, `format` or `depth` | Report `expected`, `active`, `format` and `samples`. The original layer was forwarded. |
| `no-keyed-sync`, `sync-busy` or an open, allocation or dispatch error | The adapter could not safely process that frame. Keep the original driver for normal use. |
| `processed` | Check that `stereoPairs` increases, `output` reaches the test target, and `grid=1` appears in both intervals with `grid=0` between them. The headset observation is also required. |

## Second test · games

Only after a standalone pass, exit SteamVR normally and launch **Pico-Games.cmd**. Connect via PICO Connect and open the 0.7.5 controller. Record the original profile, global SteamVR scale and game multiplier. In the VRChat profile select FSR 1, Full frame and FXAA off. Use Live SteamVR request with 25% Real render and 2.00× from a 100% baseline. This changes the global SteamVR scale temporarily. The game multiplier stays separate. Automatic still needs independent compositor eye evidence.

In a fully loaded scene close the dashboard and VR View. Test Tint briefly, then turn it off. Check both eyes, full framing and increasing `stereoPairs`. A blurry image alone verifies only the render reduction. For `fxaa-enabled`, `needs-full-frame` or `factor-range`, check the corresponding profile control. Disable Live and verify the scale returned to its original value. Exit the game before restoring any previously enabled Live profile. Exit SteamVR normally.

The launcher keeps its copied resources and temporary driver list in a local-only subfolder. Do not share that folder or raw logs. PICO resources, binaries, user profiles and SteamVR settings are excluded from the lab ZIP.

## How it works

The launcher sets [Valve’s path registry override](https://github.com/ValveSoftware/openvr/blob/master/src/vrcore/vrpathregistry_public.cpp) only for the test process tree. The alternate list points to a local OpenVR provider. That provider calls the original driver at its installed path. Tracking, input, display and non-scene layers stay with PICO. There is no game hook, codec change or permanent registration. The normal SteamVR configuration and log locations still apply. The adapter does not write SteamVR resolution settings. The controller handles a requested scale in Games mode.

The [OpenVR direct-mode interface](https://github.com/ValveSoftware/openvr/blob/master/docs/Driver_API_Documentation.md#ivrdriverdirectmodecomponent) provides paired colors and bounds. On a matching enabled profile the experiment queues the candidate layer until Present. It checks the active process, texture ownership, reported scale, both bounds and synchronization. It reconstructs the active crop of each eye in one stereo EASU or EASU + RCAS dispatch and supplies two full-size images with full UV bounds. The original source textures and tracking metadata are preserved. Missing eyes, depth, unsupported formats, marker mismatches, an inactive controller, uncertain ownership, duplicate candidates or unavailable synchronization leave the original layers in place. The experiment accepts single-sample, separate RGBA8 textures, aligned crops, up to 2× and at most 4096² output pixels per eye. The resulting frame size does not determine the video encoder resolution.

## Rebuild from source

Use the project’s x64 MinGW compiler and the checked-in shader pack. Supply the official [OpenVR v2.0.10 driver header](https://raw.githubusercontent.com/ValveSoftware/openvr/v2.0.10/headers/openvr_driver.h) under `build/sdk/openvr-2.0.10`. The PICO target checks the SHA-256 of the LF-normalized header. It requires direct-mode 008. A later 009 layer has an extra prediction field.

The build generates a local copy of the pinned header under `build/experimental/pico-abi`. Its single change makes the result buffer of the tracked device's `GetPose` callback explicit. This preserves the [Microsoft x64 instance method argument order](https://github.com/llvm/llvm-project/blob/main/clang/lib/CodeGen/MicrosoftCXXABI.cpp#L1116-L1117) when compiling with MinGW. The original SDK file stays unchanged.

```powershell
python experimental/build.py check-direct
python experimental/build.py check-pico
```

The first command runs a software D3D11 check. The second runs the version-specific layer test and a hardware cross-device fixture before building the separate session package. Keep SteamVR and the game closed during GPU checks. Neither command starts the vendor driver or registers any components.
