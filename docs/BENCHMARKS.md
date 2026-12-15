# Standard build · RTX 3080 software results

**Keep FSR 1 as the default.** On this synthetic scene native passthrough took 5.020 ms for both eyes. FSR 1 at 1.30× took 3.735 ms (25.6% below native). At 1.50× it took 2.914 ms (41.9% below native). These are the total GPU costs of this specific workload, including the game simulation, copy and presentation.

Hybrid remains opt-in. The tuned preset reduced trailing error on the two reduced-resolution fixtures. At native size the FSR 1 control was more stable and left fewer trails. At 1.30× the 90 Hz interval exceedance counts were 12 for Hybrid and 9 for FSR 1. At 1.50× they were 12 and 1. These counts vary across trials. Headset presentation, encoding and user comfort still require the [hardware checks](HARDWARE.md).

## Method

- Windows x64, GeForce RTX 3080, driver 32.0.16.2101 (621.01), D3D11 immediate context. The packaged regressions separately exercise deferred command lists.
- The upstream control uses unmodified [0.6.7 at 85d758a](https://github.com/Zakhazerd/vrupscale/tree/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2). Its own packaged tests passed 193 immediate and 195 deferred checks. The same timing workload was run with the upstream and preview DLLs, in separate rounds.
- A fixed 1024-iteration synthetic pixel workload draws two eyes. A texture-array copy simulates submission. Two compositor draws consume the real proxy at a 2160 × 2160 target per eye. At 1.30× rounding 1662 × 1.30 can give the upstream proxy 2161 pixels before the common final draw. The fork uses the explicit target. The target stays fixed even for reduced passthrough.
- Each case gets 2 seconds of warm-up and 3 × 60 seconds of measurements at a nominal 90 Hz. The order rotates across repetitions. Valid frames totaled 194,397 / 194,397 upstream and 437,347 / 437,347 in the fork. The timing loop checks updates and exclusive dispatch counts.
- Each time column shows the median of the per-run statistic in milliseconds. Whole-frame totals come from enclosing timestamps. Individual medians need not sum to the total. The eye column includes reconstruction, any composition and presentation of both eyes. Over-budget columns sum measured frames exceeding 11.11 ms or 13.89 ms. These are synthetic GPU intervals. Runtime frame misses, reprojection, game FPS, CPU simulation, encoder cost and motion-to-photon latency are unavailable.
- The timings include normal desktop scheduling, variable clocks and background CPU activity, including builds and short software-renderer checks during the fork pass. The long GPU suites ran sequentially. Even identical game workload stages can change across runs. Compare eye-draw times and total percentiles together. Small deltas alone do not establish a performance improvement over upstream.
- Numeric suffixes 100, 130 and 150 denote native, 1.30× and 1.50×. The ordinary controls use a 60% central region. The timing fixture sets FSR 1 sharpness to 0.30 and Temporal and Hybrid to 0.20. The legacy Temporal profile preset retains its original sharpness. Full, Fixed and tracked variants at 1.30× respectively use whole-eye processing, a 40% center patch and a moving 40% patch. Hybrid 40, 50 and 60 vary the tracked work extent. Pixels50 and Pixels70 select a fraction of original pixels, independently of patch size.
- Patch mode fills the entire proxy once. Outside the visible region it samples the original input directly. All times include this cost. The tracked fixture uses a private gaze simulator. The geometry is synthetic and there is no verified two-texture streamer path.

## Synthetic GPU results

| Case | Input | Game | Copy | Eye draws | Total | P95 | P99 | Native saving | Over 90 / 72 Hz |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| native | 2160 | 4.866 | 0.094 | 0.060 | 5.020 | 6.702 | 7.099 | +0.0% | 29 / 17 |
| bilinear100 | 2160 | 4.856 | 0.094 | 0.215 | 5.174 | 6.787 | 7.080 | -3.1% | 25 / 14 |
| fsr100 | 2160 | 4.855 | 0.094 | 0.320 | 5.269 | 7.021 | 7.482 | -5.0% | 60 / 44 |
| temporal100 | 2160 | 5.317 | 0.094 | 0.784 | 6.575 | 7.057 | 8.083 | -31.0% | 52 / 25 |
| hybrid100 | 2160 | 5.424 | 0.094 | 0.782 | 6.474 | 7.521 | 8.662 | -29.0% | 69 / 32 |
| pass130 | 1662 | 3.100 | 0.061 | 0.062 | 3.490 | 4.384 | 4.860 | +30.5% | 5 / 3 |
| bilinear130 | 1662 | 2.928 | 0.058 | 0.187 | 3.474 | 4.418 | 4.761 | +30.8% | 9 / 2 |
| fsr130 | 1662 | 2.881 | 0.058 | 0.426 | 3.735 | 4.431 | 4.768 | +25.6% | 9 / 2 |
| temporal130 | 1662 | 2.882 | 0.058 | 0.706 | 3.851 | 4.680 | 5.014 | +23.3% | 3 / 1 |
| hybrid130 | 1662 | 2.882 | 0.058 | 0.691 | 4.027 | 4.898 | 5.274 | +19.8% | 12 / 6 |
| pass150 | 1440 | 2.408 | 0.049 | 0.066 | 2.523 | 3.462 | 4.054 | +49.7% | 1 / 0 |
| bilinear150 | 1440 | 2.408 | 0.049 | 0.194 | 2.652 | 3.277 | 3.432 | +47.2% | 1 / 1 |
| fsr150 | 1440 | 2.408 | 0.049 | 0.456 | 2.914 | 3.927 | 4.226 | +41.9% | 1 / 0 |
| temporal150 | 1440 | 2.291 | 0.046 | 0.695 | 3.142 | 4.144 | 4.451 | +37.4% | 14 / 7 |
| hybrid150 | 1440 | 2.408 | 0.049 | 0.798 | 3.256 | 4.080 | 4.166 | +35.1% | 12 / 6 |
| fsrFull | 1662 | 3.184 | 0.063 | 0.691 | 3.967 | 4.612 | 4.855 | +21.0% | 3 / 3 |
| hybridFull | 1662 | 2.886 | 0.058 | 1.137 | 4.083 | 4.891 | 5.362 | +18.7% | 7 / 3 |
| fsrFixed | 1662 | 3.206 | 0.064 | 0.311 | 3.581 | 4.205 | 4.457 | +28.7% | 0 / 0 |
| hybridFixed | 1662 | 3.206 | 0.064 | 0.563 | 3.833 | 4.563 | 4.702 | +23.6% | 2 / 1 |
| fsrTracked | 1662 | 3.206 | 0.064 | 0.310 | 3.581 | 4.310 | 4.563 | +28.7% | 1 / 0 |
| hybrid40 | 1662 | 3.205 | 0.063 | 0.625 | 3.897 | 4.591 | 4.780 | +22.4% | 2 / 1 |
| hybrid50 | 1662 | 3.151 | 0.063 | 0.718 | 3.937 | 4.643 | 4.958 | +21.6% | 3 / 1 |
| hybrid60 | 1662 | 3.182 | 0.062 | 0.714 | 3.981 | 4.664 | 5.195 | +20.7% | 6 / 2 |
| fsrPixels50 | 1527 | 2.709 | 0.054 | 0.463 | 3.228 | 3.958 | 4.258 | +35.7% | 5 / 3 |
| fsrPixels70 | 1807 | 3.490 | 0.069 | 0.434 | 3.995 | 4.725 | 4.966 | +20.4% | 1 / 0 |
| trackedPixels50 | 1527 | 2.709 | 0.054 | 0.704 | 3.470 | 4.299 | 4.486 | +30.9% | 9 / 4 |
| trackedPixels70 | 1807 | 3.384 | 0.067 | 0.624 | 4.077 | 4.951 | 5.336 | +18.8% | 27 / 15 |

## Matched controls

| Case | Upstream total | Fork total | Upstream P95 | Fork P95 | Upstream over 90 Hz | Fork over 90 Hz |
|---|---:|---:|---:|---:|---:|---:|
| native | 5.008 | 5.020 | 6.610 | 6.702 | 21 | 29 |
| bilinear100 | 5.768 | 5.174 | 6.494 | 6.787 | 22 | 25 |
| fsr100 | 5.412 | 5.269 | 7.189 | 7.021 | 33 | 60 |
| temporal100 | 6.410 | 6.575 | 8.283 | 7.057 | 87 | 52 |
| pass130 | 3.254 | 3.490 | 4.526 | 4.384 | 20 | 5 |
| bilinear130 | 3.339 | 3.474 | 4.252 | 4.418 | 3 | 9 |
| fsr130 | 3.742 | 3.735 | 4.565 | 4.431 | 10 | 9 |
| temporal130 | 3.852 | 3.851 | 4.743 | 4.680 | 6 | 3 |
| pass150 | 2.524 | 2.523 | 3.336 | 3.462 | 3 | 1 |
| bilinear150 | 2.652 | 2.652 | 3.907 | 3.277 | 8 | 1 |
| fsr150 | 2.918 | 2.914 | 4.257 | 3.927 | 12 | 1 |
| temporal150 | 2.988 | 3.142 | 4.089 | 4.144 | 8 | 14 |

## Repeatability at the default scale

Each row below covers one repetition. Ranges across runs help identify changes in clock or scheduling conditions. Times include the two eyes and are in milliseconds.

| Case | Run | Scene median | Copy median | Eye median | Total median | P95 | P99 | Over 90 Hz |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| native | 1 | 4.866 | 0.093 | 0.059 | 5.020 | 6.702 | 7.099 | 0 |
| native | 2 | 4.855 | 0.094 | 0.060 | 5.008 | 5.659 | 5.905 | 0 |
| native | 3 | 5.924 | 0.094 | 0.060 | 6.242 | 8.113 | 9.783 | 29 |
| pass130 | 1 | 3.100 | 0.061 | 0.062 | 3.555 | 4.566 | 4.944 | 3 |
| pass130 | 2 | 3.206 | 0.064 | 0.066 | 3.337 | 3.962 | 4.115 | 2 |
| pass130 | 3 | 2.888 | 0.058 | 0.060 | 3.490 | 4.384 | 4.860 | 0 |
| bilinear130 | 1 | 2.928 | 0.058 | 0.187 | 3.226 | 5.039 | 6.117 | 8 |
| bilinear130 | 2 | 3.206 | 0.064 | 0.204 | 3.474 | 4.106 | 4.330 | 0 |
| bilinear130 | 3 | 2.881 | 0.058 | 0.187 | 3.730 | 4.418 | 4.761 | 1 |
| fsr130 | 1 | 2.867 | 0.058 | 0.424 | 3.348 | 4.431 | 4.768 | 0 |
| fsr130 | 2 | 3.206 | 0.064 | 0.464 | 3.735 | 4.369 | 4.576 | 2 |
| fsr130 | 3 | 2.881 | 0.058 | 0.426 | 4.047 | 4.770 | 5.105 | 7 |
| temporal130 | 1 | 2.866 | 0.058 | 0.703 | 3.630 | 4.680 | 5.014 | 0 |
| temporal130 | 2 | 3.026 | 0.060 | 0.732 | 3.851 | 4.588 | 4.879 | 3 |
| temporal130 | 3 | 2.882 | 0.058 | 0.706 | 4.492 | 5.110 | 5.359 | 0 |
| hybrid130 | 1 | 3.205 | 0.058 | 0.690 | 4.027 | 4.898 | 5.303 | 6 |
| hybrid130 | 2 | 2.866 | 0.058 | 0.691 | 3.615 | 4.562 | 4.908 | 1 |
| hybrid130 | 3 | 2.882 | 0.058 | 0.694 | 4.515 | 5.027 | 5.274 | 5 |
| fsrFixed | 1 | 3.206 | 0.064 | 0.310 | 3.581 | 4.187 | 4.457 | 0 |
| fsrFixed | 2 | 3.206 | 0.064 | 0.311 | 3.581 | 4.205 | 4.274 | 0 |
| fsrFixed | 3 | 3.206 | 0.064 | 0.311 | 3.581 | 4.436 | 4.779 | 0 |
| fsrTracked | 1 | 3.206 | 0.064 | 0.310 | 3.581 | 4.310 | 4.563 | 0 |
| fsrTracked | 2 | 3.206 | 0.064 | 0.313 | 3.584 | 4.208 | 4.384 | 1 |
| fsrTracked | 3 | 3.206 | 0.064 | 0.310 | 3.581 | 4.389 | 4.649 | 0 |
| hybrid50 | 1 | 3.180 | 0.063 | 0.723 | 3.971 | 4.643 | 4.879 | 0 |
| hybrid50 | 2 | 3.047 | 0.059 | 0.674 | 3.866 | 4.582 | 4.958 | 1 |
| hybrid50 | 3 | 3.151 | 0.063 | 0.718 | 3.937 | 4.643 | 4.967 | 2 |

## Submission and both-eye timing

CPU values cover the harness submitting graphics commands. GPU work may overlap CPU execution. Synchronization and compositor wait time are unavailable. The final column is the paced harness submission rate.

| Case | CPU game median | CPU frame P95 | GPU eyes P95 | GPU eyes P99 | Submitted/s |
|---|---:|---:|---:|---:|---:|
| native | 0.0069 | 0.0900 | 0.0603 | 0.0604 | 90.0000 |
| bilinear100 | 0.0063 | 0.1309 | 0.2172 | 0.8342 | 90.0000 |
| fsr100 | 0.0058 | 0.1521 | 0.3252 | 1.0161 | 90.0000 |
| temporal100 | 0.0058 | 0.2064 | 1.7864 | 2.1361 | 90.0000 |
| hybrid100 | 0.0061 | 0.2037 | 0.7876 | 1.6349 | 90.0000 |
| pass130 | 0.0061 | 0.0920 | 0.0646 | 0.0654 | 90.0000 |
| bilinear130 | 0.0069 | 0.1455 | 0.1956 | 0.7275 | 90.0000 |
| fsr130 | 0.0068 | 0.1312 | 0.4733 | 0.9163 | 90.0000 |
| temporal130 | 0.0058 | 0.2009 | 1.6788 | 2.0628 | 90.0000 |
| hybrid130 | 0.0062 | 0.2148 | 0.7607 | 1.3118 | 90.0000 |
| pass150 | 0.0052 | 0.1148 | 0.0668 | 0.0670 | 90.0000 |
| bilinear150 | 0.0049 | 0.1186 | 0.1964 | 0.7243 | 90.0000 |
| fsr150 | 0.0053 | 0.1488 | 0.4667 | 1.3804 | 90.0000 |
| temporal150 | 0.0062 | 0.2101 | 1.4644 | 1.8024 | 90.0000 |
| hybrid150 | 0.0057 | 0.2082 | 1.2289 | 1.3357 | 90.0000 |
| fsrFull | 0.0063 | 0.1360 | 0.7019 | 1.3188 | 90.0000 |
| hybridFull | 0.0050 | 0.1840 | 1.1460 | 1.9461 | 90.0000 |
| fsrFixed | 0.0050 | 0.1067 | 0.3124 | 0.3203 | 90.0000 |
| hybridFixed | 0.0050 | 0.1715 | 0.5709 | 1.0452 | 90.0000 |
| fsrTracked | 0.0050 | 0.1196 | 0.3146 | 0.7458 | 90.0000 |
| hybrid40 | 0.0050 | 0.1938 | 0.6612 | 1.1820 | 90.0000 |
| hybrid50 | 0.0056 | 0.2571 | 0.7397 | 1.3259 | 89.9700 |
| hybrid60 | 0.0051 | 0.2617 | 0.7474 | 1.4912 | 90.0000 |
| fsrPixels50 | 0.0051 | 0.1581 | 0.8786 | 1.2429 | 89.9800 |
| fsrPixels70 | 0.0050 | 0.1333 | 0.4415 | 0.9461 | 90.0000 |
| trackedPixels50 | 0.0051 | 0.2264 | 1.1377 | 1.4331 | 90.0000 |
| trackedPixels70 | 0.0051 | 0.2017 | 1.0534 | 1.3595 | 90.0000 |

## Hybrid sweep

A separate 24-frame sequence uses 400 × 440 input per eye, two eyes and eight warm-up frames. Each scale and region has a matched FSR 1 control, original Temporal and twelve Hybrid settings. RCAS stays at 0.20 for all methods. FXAA and Sharp history are off. Each candidate starts with fresh history.

All scores are in dB. Higher is better. Stationary detail uses the fine grating. Stability measures changes in left-eye background error after compensating camera motion. Trail measures error in the previous eight positions of the moving object, excluding its current neighborhood. These proxies cannot establish headset legibility or binocular comfort.

The table shows only the controls and selected Hybrid values. Moving objects 0 and tolerance 0.75 gave the lowest trailing error among Hybrid candidates in all six groups. At 60% area the measured stability and trail differences against FSR 1 were +0.87 and +0.38 dB at 1.30×, +1.12 and +0.56 dB at 1.50×, and -1.98 and -4.15 dB at native. Check the full grid in the source distribution before changing the preset.

| Scale | Area | Method | Stationary detail | Stability | Trail | Moving object | Full image |
|---|---|---|---:|---:|---:|---:|---:|
| 1.00 | 0.60 | fsr | 30.85 | 40.48 | 41.16 | 41.35 | 38.31 |
| 1.00 | 0.60 | temporal | 32.93 | 37.83 | 36.47 | 29.25 | 37.13 |
| 1.00 | 0.60 | hybrid | 33.25 | 38.50 | 37.01 | 41.19 | 38.97 |
| 1.00 | 1.00 | fsr | 28.75 | 36.88 | 40.36 | 41.35 | 35.01 |
| 1.00 | 1.00 | temporal | 31.13 | 33.87 | 35.88 | 29.25 | 34.04 |
| 1.00 | 1.00 | hybrid | 31.13 | 34.47 | 36.28 | 41.20 | 35.11 |
| 1.30 | 0.60 | fsr | 18.91 | 25.17 | 27.13 | 20.17 | 23.12 |
| 1.30 | 0.60 | temporal | 18.95 | 26.15 | 27.17 | 19.50 | 23.21 |
| 1.30 | 0.60 | hybrid | 18.96 | 26.04 | 27.51 | 20.74 | 23.27 |
| 1.30 | 1.00 | fsr | 19.05 | 24.67 | 26.98 | 20.17 | 23.07 |
| 1.30 | 1.00 | temporal | 19.14 | 27.31 | 27.15 | 19.50 | 23.44 |
| 1.30 | 1.00 | hybrid | 19.14 | 26.98 | 27.48 | 20.74 | 23.48 |
| 1.50 | 0.60 | fsr | 17.98 | 24.99 | 26.53 | 19.01 | 22.24 |
| 1.50 | 0.60 | temporal | 18.26 | 26.23 | 26.69 | 17.91 | 22.41 |
| 1.50 | 0.60 | hybrid | 18.29 | 26.10 | 27.09 | 19.30 | 22.49 |
| 1.50 | 1.00 | fsr | 18.08 | 24.48 | 26.38 | 19.01 | 22.23 |
| 1.50 | 1.00 | temporal | 18.59 | 27.93 | 26.69 | 17.91 | 22.78 |
| 1.50 | 1.00 | hybrid | 18.59 | 27.50 | 27.09 | 19.30 | 22.83 |

## Evidence

The source archive includes the raw timelines, Hybrid sweep, test logs and an example diagnostic export under `docs/results`. The example uses a stub OpenVR runtime. It is unrelated to real SteamVR settings. See [BUILD.md](BUILD.md) for reproduction and [EXPERIMENTS.md](EXPERIMENTS.md) for the separate synthetic stereo lab.
