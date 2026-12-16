# Restore SteamVR resolution and remove the proxy

## Installation checks

Run `Preflight.cmd` with SteamVR and the controller closed. It reads the local installation and writes a small path-free check result to the Windows temporary folder. It checks x64 image headers without loading the proxy, OpenVR library or compositor. Product and component metadata identify the fork. These checks do not authenticate the binaries. It does not initialize OpenVR or modify profiles, the proxy or SteamVR settings. The command-line form accepts an explicit SteamVR root and a new report file.

```powershell
.\vrupscale.exe --preflight --steamvr "D:\SteamLibrary\steamapps\common\SteamVR" --report .\check.txt
```

An interrupted copy can leave `dxgi.dll.VRUpscaleNext.new` in the compositor folder. Leave SteamVR closed. Check the file's product name and confirm it is a staged VRUpscale Next file before moving it aside. Leave unknown files untouched. Run the preflight check again.

## Normal exit

Turn off **Enable for this game**, leave the scene, or close VRUpscale Next. Wait for the controller to finish. A profile remains opted in until you disable it. Both Automatic resolution and Live SteamVR request use the same global recovery journal. Turn both off for manual input. If you change the global setting yourself while a request is active, the controller preserves the independent edit.

## Recovery after a crash

1. Close any remaining VRUpscale Next controller. A missing heartbeat disables reconstruction after about two seconds. The resolution journal is separate from that timeout.
2. Run `Restore.cmd` from the extracted package. It runs `vrupscale.exe --restore-resolution` and shows the result. It can also be run with `--quiet`. If a normal controller launch is possible, startup checks for pending recovery too.
3. Check SteamVR's global render resolution and Auto/Custom setting. Compare them to the values recorded before the session. The per-application resolution multiplier is left alone. Some games need a restart to pick up a restored size.
4. If recovery is pending while SteamVR is closed, start SteamVR normally and retry the restore command while the controller is closed. Online recovery requires a readable OpenVR settings interface. Offline recovery requires both explicitly stored values in a parseable `steamvr.vrsettings`. The first offline write creates a `.vrupscalenext-backup` copy beside that file.

The pending file is `%LOCALAPPDATA%\VRUpscaleNext\resolution.pending`. It holds the original global scale, original manual flag, requested scale and transaction phase. It is flushed before either runtime write. A completed change is restored only if the current pair still matches the owned values. During an interrupted transition the script also recognizes a partially applied scale. If another edit is detected, it preserves that edit and reports a conflict. An unreadable record is left for inspection. Keep it until the original settings have been verified. A file backup can include unrelated changes, so avoid replacing the entire settings file blindly.

## Uninstall

Close SteamVR, then use **Profiles → Uninstall** from the controller. To remove it from the command line, close the controller as well and run `Restore.cmd --uninstall` from the extracted folder. The command attempts recovery before removal. A foreign `dxgi.dll` is left untouched. After a successful install the controller remembers the chosen SteamVR library. If auto-detection fails, the explicit command is

```powershell
.\vrupscale.exe --uninstall --steamvr "D:\SteamLibrary\steamapps\common\SteamVR" --report .\removal.txt
```

If SteamVR cannot start, close all of its processes and use the offline command first. If restoration needs a live runtime, verify the installed file's **Product name** is exactly `VRUpscaleNext` in Windows file properties before moving that specific `SteamVR\bin\win64\dxgi.dll` to a safe folder outside SteamVR. Leave any other proxy and the Windows system DXGI library alone. Start SteamVR and retry restoration. Settings, profiles and local logs remain under Local AppData.

## Exit codes

| Code | Meaning |
|---:|---|
| 0 | Completed, or no change was pending |
| 1 | No compatible live compositor or a self-check failed |
| 2 | Invalid argument, setting or application key |
| 3 | Another controller owns the active session |
| 4 | Restoration pending, invalid journal or independent edit preserved |
| 5 | Install or uninstall refused or failed |
| 6 | Settings, report or status write failed |
| 7 | Window creation failed |
| 8 | Preflight found an issue requiring attention |

Read the command's report for the specific reason. A conflict can return 4 after the journal is cleared because the current values belong to the user.
