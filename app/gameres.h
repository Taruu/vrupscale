// Sets a game's render resolution in SteamVR: its per-application "resolutionScale", the
// "Custom resolution multiplier" of SteamVR's per-application video settings, a percentage of
// SteamVR's global resolution. Section = the app's key (VRChat: steam.app.438100).
//
// While SteamVR runs, SteamVR owns its settings file, so the change goes through OpenVR's settings
// interface (openvr_api.dll next to this exe, initialised as a background app, which never starts
// SteamVR); SteamVR applies it at once and saves it. Otherwise the settings file is edited
// directly (a backup of the original is kept once, as steamvr.vrsettings.vrupscale-backup).
#pragma once

#include <string>

namespace app {

constexpr const char *kVrchatAppKey = "steam.app.438100";
constexpr int kResUnset = -1;     // no per-application value: SteamVR uses 100%
constexpr int kResUnknown = -2;

struct GameResJob {
    int value = 100;          // percent to set, or kResUnset to remove the per-application value
    bool readBefore = false;  // also report the value found before the change
};

struct GameResResult {
    GameResJob job;
    bool ok = false;
    bool viaApi = false;      // SteamVR was running: set through OpenVR (else: its settings file)
    int before = kResUnknown;
    std::wstring error;       // short, for the app's hint
};

// Runs synchronously (may take a moment while SteamVR answers): call it off the UI thread.
GameResResult SetGameResolution(const char *appKey, const GameResJob &job);

// A pending journal is the only authority for restoring global settings.
struct GlobalRes { float scale = 1; bool manual = true; };
// Round only floating-point noise around the supported endpoints. A request
// outside the range must remain visible to the user and must not be applied.
inline float RequestedScale(float base, float share) {
    const float value=base*share;
    if (value<.2f && value>=.2f-1.e-6f) return .2f;
    if (value>5.f && value<=5.f+1.e-6f) return 5.f;
    return value;
}
struct GlobalResJob {
    bool restore = false;
    float target = 1;
    bool checkOnly = false;
    float expectedScale = 0;
    int expectedApp = 0;
};
struct GlobalResResult {
    bool ok = false, conflict = false;
    float applied = 0;
    int perApp = 100;
    std::wstring error;
};
bool ResolutionPending();
GlobalResResult SetGlobalResolution(const char *appKey, const GlobalResJob &job);


// steamvr.vrsettings, from OpenVR's own registry of paths (%LOCALAPPDATA%\openvr\openvrpaths.vrpath),
// else Steam's folder; empty if neither is found.
std::wstring SteamVrSettingsFile();

// The settings file's value for appKey: percent, kResUnset or kResUnknown (no file / unreadable).
int ReadGameResolutionFile(const std::wstring &file, const char *appKey);

// Each eye's projection as SteamVR reports it (IVRSystem::GetProjectionRaw: tangents left, right,
// top, bottom; left eye then right), through OpenVR as a background app. SteamVR must be running.
bool GetEyeProjection(float out[8], std::wstring &error);

// Bigscreen's eye tracking client is publishing gaze data (its "VRCFT" output).
bool EyeTrackerPresent();

// Self-test of the JSON handling (no SteamVR involved): 0 = pass.
int GameResSelfTest(std::wstring &report);

} // namespace app
