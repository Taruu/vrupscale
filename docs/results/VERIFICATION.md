# Standard preview verification

Windows x64 · 0.7.0 · Synthetic tests only

| Checks passed | Immediate | Deferred | Total |
|---|---:|---:|---:|
| Unchanged upstream package | 193 | 195 | 388 |
| Extracted preview package on RTX 3080 | 211 | 214 | 425 |
| Controller and test compositor on RTX 3080 | 86 | 87 | 173 |
| Controller and test compositor on Microsoft WARP | 87 | 88 | 175 |

The controller suites repeat a common group of settings, installer and recovery checks. Their totals count successful checks in each invocation. WARP is a CPU renderer and supplies no hardware performance evidence. The preview DLL in the installer is identical to the one exercised by the packaged suites, the 84-cell Hybrid sweep and the 81 timing trials. The raw timeline contains 437,347 valid measurements from 437,347 submitted stereo frames. The embedded pack contains 70 SM5 permutations.

The hidden native window, log queue and sample export passed 10 checks. The ZIP passed 7 groups of archive, recovery and execution checks. The read-only local preflight passed seven checks with SteamVR closed. The installer and emergency script were exercised only in isolated test directories.

The diagnostic reader passed 26 checks. `example-report.zip` contains a verified synthetic reduction and local patch work. `example-rollback.zip` records a simulated game that ignored the request. The latter is expected to produce a warning. Both use a test OpenVR implementation.

Game compatibility, headset output, actual gaze calibration, physical motion response and all streaming routes remain unverified. See [hardware checklist](../HARDWARE.md) and [standard results](../BENCHMARKS.md).

## SHA-256

| Artifact | Digest |
|---|---|
| VRUpscaleNext-0.7.0-x64.zip | `1740db6285dc1abb3de765c7aa0ff949c9f4ec80999dd628c364ab13487a0686` |
| vrupscale.exe | `09a0386a4b431245ddf8c81ad70b361cd243d426bbf00cef3ed0145933580592` |
| dxgi.dll | `5289d1f9a9857c05067b93d5a3d75e2e8a335d31a5a6b7ef886a15ee5678bdc9` |
