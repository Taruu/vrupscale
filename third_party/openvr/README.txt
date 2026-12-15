openvr_api.dll (win64) from https://github.com/ValveSoftware/openvr, commit 0924064316de3effbcd1acf1e309182a2deb1c05 (2026-03-27), BSD 3-Clause (LICENSE.txt).
openvr_capi.h from the same commit, SHA-256 3d32d8eb5bcbe2e250610123aee8142c68f0e7d4da823f87513b6a2a333078d7.
StereoCheck.exe uses the C function tables for the standalone D3D11 test scene.
vrupscale.exe loads it to change SteamVR settings (IVRSettings) while SteamVR runs, and to start and close with SteamVR
(IVRApplications: its startup entry; IVRSystem: SteamVR's quit request).
