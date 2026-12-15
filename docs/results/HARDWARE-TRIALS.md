# Record one headset comparison

**These sheets are blank.** Run the short [hardware checklist](../HARDWARE.md) first. Check passthrough, Native, tint in both eyes, dashboard exclusion and restoration before collecting performance measurements. No data collection script connects to SteamVR. Keep an unedited copy of your results.

Use a separate sheet for each build, device, route, refresh rate, game, camera path, source AA setting and game settings combination. For the first comparison use the 12-row quick sheet. It covers native passthrough and reduced passthrough, FSR 1 and Hybrid at 1.30×. Test three times each. The order rotates across repetitions. Choose a safe game and mode for each session. If a mode fails the route check, stop that test. Record the failure separately.

From the extracted source tree, create a new file in PowerShell.

```powershell
python tools/hardware_trials.py --template quick.csv
python tools/hardware_trials.py --template standard.csv --matrix standard
python tools/hardware_trials.py --template patches.csv --matrix patch
```

The standard sheet covers Native, 1.30× and 1.50×. The patch sheet covers 50% and 70% render pixels, full, fixed and tracked areas. Only test tracked rows with a verified gaze provider. Skip unsupported cases by leaving every repetition of that case untouched. Patch mode uses one full-size compatibility composition.

## Fill a sheet

- Keep the comma separator, header, case names and repetition numbers. Use decimal points. Use short labels for `game`, `scene` and `game_settings`. Keep account information, private paths and headset serial numbers out of the notes.
- `pixel_pct` is the intended game pixel percentage. `visible_pct` and `work_pct` describe each axis before alignment. Use the actual observed dimensions in `original_l`, `original_r`, `input_l`, `input_r`, `output_l` and `output_r`, for example `2160x2160`. Use the submitted dimensions for reduced passthrough if no proxy texture is used.
- Keep the native control at the original resolution with the profile disabled. For reduced passthrough, verify automatic reduction first, then select **Bypass upscaling** at the same input size and confirm it persists. Restore the original resolution before recording a new native control.
- Set `warmup_s` to the actual warm-up in seconds and `duration_s` to 60 for each completed measurement. Use matched whole-frame GPU times in milliseconds from a suitable external measurement. Do not substitute the controller's processing or eye-draw times. Leave unavailable fields as `N/A`. The comparison needs total median, P95 and P99 per row.
- Record `reprojected` and `missed` as frame counts. Use `yes`, `no` or `N/A` for `stereo_ok`, `detail_ok`, `trails_ok` and `restore_ok`. A positive trail check means acceptable motion. Any failure or unknown result needs review. Keep an accompanying diagnostic export and headset observations for the same settings.

## Read results offline

```powershell
python tools/hardware_trials.py --read quick.csv
python test/hardware_trials.py
```

The reader checks labels, dimensions, warm-up, sample duration, repetition numbers and time ordering. It reports the median of each three-run statistic, total runtime misses and whole-frame change from native. A change of headset, route, output, game settings or source AA requires a separate series. The tool cannot verify what appeared in the headset or whether the external timing values are correct.

Exit code 0 means the supplied checks passed. Code 1 flags incomplete, unavailable or adverse results, including a blank sheet. Code 2 indicates a malformed or incompatible file. The test script exercises all three templates using invented values in a temporary directory. These tests establish no headset results.
