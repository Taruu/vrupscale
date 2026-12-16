# Building and verifying the fork

## Windows x64

Use a recent x64 MinGW-w64 compiler with C++17 and Windows 10 headers, GNU binutils including `windres`, and Python 3.10 or later. These builds used GCC 16.2.0 UCRT POSIX SEH. Put the toolchain's `bin` folder on PATH or unpack it into `build\toolchain\mingw64\bin`. The Python scripts use only the standard library. The source includes the vendored dependencies and the compiled SM5 shader pack.

Run from the repository root in PowerShell.

```powershell
python tools/build.py --tests
python test/integration.py
python test/integration.py --request --deferred
python test/stereo_check.py
python test/reports.py
python tools/measure.py regression
python tools/measure.py sweep
python tools/build.py --package
python test/package.py --gpu
```

`build\VRUpscaleNext-0.7.5-x64.zip` is the standard portable package. Extract it before running it. The DLL for installation is under `payload`. The self-test has its own DLL. Keep the executable and library layout intact. Running the controller directly from a development folder with `dxgi.dll` next to it is intended only for testing.

To reproduce the padded VRChat dimensions in the private D3D11 test, set the environment variable VRUPSCALE_TEST_LARGE_PAD to 1 for the stereo self-test. It replays a 1052 × 1052 picture in a 2900 × 2900 texture and checks the physical work buffer, grid edges and padding. Use the private self-test folder, which contains a separate copy of the proxy. This option allocates large textures during detection.

Run `python tools/build.py --shaders --tests` after HLSL, constant-layout or permutation changes. Windows supplies `d3dcompiler_47.dll`. The build compiles 71 permutations to a temporary file before replacing `src\gen\shaders.bin`. The proxy uses embedded bytecode. `--dll` builds the proxy and harness, `--app` builds the controller, and the default builds both. Use a fresh build directory after changing compiler versions or compiler flags.

The prior upstream updater and its release UI are excluded from the build. The native entry point is `app/main.cpp`. The manual CI workflow builds locally on the runner with read-only permissions. It never publishes packages.

## Tests without a headset

Run GPU tests sequentially. Do not have a live controller open during the integration suite. It tests exclusive controller ownership using a temporary local profile store, mock SteamVR files, a stub OpenVR settings and scene interface, and a private compositor process. The fake compositor renders synthetic textures on the current D3D11 adapter. The test samples the loaded module names of its own child process in passthrough, Hybrid and DLSS-to-FSR-1 fallback. A detected optional NVIDIA runtime fails the check. It does not open a game or write to the real SteamVR install.

| Command | Coverage |
|---|---|
| `python test/integration.py --deferred` | Use deferred composition in the controller suite. Combine with `--warp` after a software build, or add `--export` to exercise the quick checks and paired capture only. |
| `python test/integration.py --fast` | Defaults, validation, channel compatibility, mock installation, restoration and report filtering |
| `python test/integration.py` | All fast checks plus live stub scenes, crash recovery, resolution changes, trace contents, SDK fallback, conflicting edits and a verified local-patch export |
| `python tools/build.py --tests --warp` then `python test/integration.py --warp` | Separate Microsoft WARP device for functional checks without requiring a hardware GPU. The Windows ZIP always uses its normal hardware test binary. |
| `python test/package.py` | ZIP contents, x64 identity, SDK isolation, read-only preflight, mock install, uninstall and recovery |
| `python test/package.py --gpu` | Those checks plus both D3D11 suites from the freshly extracted ZIP |
| `python test/stereo_check.py --proxy` | Full Frame 1.30× and 1.50× through the proxy in the two-pass, direct and split fixtures. Omit the flag for the full scene suite. |
| `python test/reports.py` | Offline ZIP checks, inconsistent dimensions, missing eyes, mixed jobs, malformed telemetry and missing trace data |
| `python tools/measure.py regression` | Immediate and deferred D3D11 suites, including history, gaze, repeated frames and a second device |
| `python tools/measure.py sweep` | Hybrid grid and matched controls at three scales and two processing areas |
| `python tools/measure.py bench` | Full standard timing matrix, 2 s warm-up, 60 s samples, three runs per case |
| `python tools/measure.py bench --seconds 2 --repeats 1 --filter fsr130,hybrid130` | Short timing smoke test |
| `python experimental/build.py inputs` | Separate lab executable without vendor reconstruction dependencies |

The native controls and logging tests write their output in the current folder. Run them in a private directory after the `--tests` build.

```powershell
New-Item -ItemType Directory -Force build\checks | Out-Null
Push-Location build\checks
$env:LOCALAPPDATA = $PWD.Path
$env:VRUPSCALE_TEST_STEAMVR_FLAG = "$PWD\offline"
& ..\native_ui.exe
& ..\log_queue.exe
Pop-Location
```

Use a disposable PowerShell session for that block so the environment overrides end with the session. The UI captures are generated with fictional status data. They are layout checks only.

`tools/measure.py` stages independent executables, logs and CSVs in a new folder under `build`. It prints SHA-256 digests of the harness and DLL. To measure the upstream control set with this harness, supply `bench --upstream --dll <path-to-unmodified-0.6.7-dxgi.dll>`. Use the original release's packaged harness for baseline regression counts. The common timing harness is required for comparable GPU timestamps.

## Rebuild a release from recorded evidence

The source distribution includes the measurement logs. The report generator validates all expected cases, repetitions, timing samples, actual updates and dispatch counts before writing the benchmark table. Run the summary before packaging to include any updated results in the Windows ZIP. The source packaging script builds a local archive with a SHA-256 manifest. It excludes unrelated directories and all optional SDK binaries.

```powershell
python tools/summary.py docs/results/upstream-timeline.csv docs/results/fork-timeline.csv docs/results/hybrid-sweep.csv --report docs/BENCHMARKS.md
python tools/build.py --package --tests
python test/package.py --gpu
python tools/source.py --draft --verify-build
```

The recorded benchmark hashes predate 0.7.2. The historical release verifier is a strict hash check and cannot certify this hardware preview against those earlier binaries. Use draft mode for the preview. The source.py verification pass extracts into a new build folder and recompiles the standard preview. With the same toolchain and unmodified input files it requires byte-identical copies of the proxy, controller, test executable and Windows ZIP. It does not publish or install anything.

## Cross-build

With Python 3 and the x86_64-w64-mingw32 toolchain installed, run `sh build.sh` or `sh tools/package.sh`. The wrappers use the Python build and embedded shaders. Override `CC`, `CXX` and `WINDRES` for non-default compiler names. The existing `tools/shaders.sh` can regenerate the shader pack using Wine and a separately provided compiler DLL. Recheck the result on Windows before hardware testing.

`test/stereo_check.py` builds a private OpenVR fixture and runs the standalone scene loop against the real test proxy in an isolated folder. It checks refusal with another game or VR View open, early exit, two different marker sizes, ordinary independent inputs and ambiguous full views. The scene uses Valve's [raw projection](https://github.com/ValveSoftware/openvr/wiki/IVRSystem::GetProjectionRaw), [predicted poses](https://github.com/ValveSoftware/openvr/wiki/IVRCompositor::WaitGetPoses) and [per-eye submissions](https://github.com/ValveSoftware/openvr/wiki/IVRCompositor::Submit). Only the packaged standalone executable uses the headset client.

## Integration boundaries

The versioned controller mapping is `Local\VRUpscaleNext.control.v8`. Incompatible layouts are rejected. The startup path for a real compositor always begins disabled. The controller polls the registered application key, scene owner, dashboard state and projection through specific [OpenVR C interfaces](https://github.com/ValveSoftware/openvr/blob/master/headers/openvr_capi.h). Missing interfaces, a failed property query, an invalid identity or a stale heartbeat force passthrough. New or older interface revisions require slot and signature verification.

The proxy works at the compositor texture boundary. A genuine compositor trace must establish that both eyes were identified before relying on automatic resolution. Ordinary overlay exclusion, stream continuity, per-eye verification and game behavior still need hardware testing. Avoid setting any `VRUPSCALE_TEST_*` or `VRUPSCALE_FORCE` variable in a normal desktop environment.
