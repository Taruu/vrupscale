// vrupscale app: settings file, SteamVR install, and the live channel to the DLL.
// No UI here; main.cpp builds the window on top of these.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>
#include <vector>
#include <optional>

#include "../src/control_shared.h"

namespace app {

// ---- paths ------------------------------------------------------------------------------------

std::wstring ExeDir();
std::wstring DataDir(bool ensure=true); // %LOCALAPPDATA%\VRUpscaleNext
std::wstring DefaultSettingsPath(bool ensure=true); // DataDir()\vrupscale.ini
std::wstring DefaultLogPath();      // DataDir()\compositor.log
std::wstring PayloadPath();         // the dxgi.dll this app installs

extern std::wstring g_settingsPath; // overridable (--settings)
extern std::wstring g_channelName;  // overridable (--channel)

// ---- settings (same keys and meaning as the DLL reads) -------------------------------------------

// Render percentage belongs to the controller. Only the reconstruction
// settings cross the shared-memory boundary. Zero keeps legacy linked scaling.
struct Profile : VuSettings {
    int renderPercent=0;
    int liveRender=0; // explicit per-game SteamVR request, independent of stereo verification
};
Profile DefaultSettings();
// false: file missing (defaults). *adjusted: a value was changed on loading (an upscale factor
// close to a scaling preset is moved onto it), so the caller should save them back.
bool LoadSettings(const std::wstring &path, Profile &s, bool *adjusted = nullptr);
bool SaveSettings(const std::wstring &path, const Profile &s);
bool SameSettings(const Profile &a, const Profile &b);  // fields the app manages
const wchar_t *ModeLabel(int mode);
bool SetSettingByName(Profile &s, const std::wstring &key, const std::wstring &value);   // --set, call VuValidate after the last assignment

std::wstring ReadAppString(const wchar_t *key);               // [app] section of the settings file
void WriteAppString(const wchar_t *key, const std::wstring &v);

// ---- SteamVR ----------------------------------------------------------------------------------

std::wstring FindSteamVR();          // root folder, or empty
bool IsSteamVRRoot(const std::wstring &root);
bool IsX64Image(const std::wstring &path,bool dll);
bool IsSteamVRRunning();
struct DllInfo {
    bool present = false;
    bool ours = false;
    std::wstring product, version;
};
DllInfo GetDllInfo(const std::wstring &path);
std::wstring InstalledDllPath(const std::wstring &root);   // root\bin\win64\dxgi.dll

enum class InstallResult { Ok, SteamVRRunning, NoPayload, ForeignDll, AccessDenied, Failed };
InstallResult Install(const std::wstring &root, std::wstring &message);
InstallResult Uninstall(const std::wstring &root, std::wstring &message);

// ---- live channel to the DLL ------------------------------------------------------------------

class Channel {
public:
    ~Channel() { Close(); }
    bool Open();                         // true if the DLL's channel exists (and is our layout)
    void Close();
    bool IsOpen() const { return sh_ != nullptr; }
    bool LayoutMismatch() const { return mismatch_; }
    bool ReadStatus(VuStatus &st) const;
    int32_t SendSettings(const VuSettings &s);   // returns the sequence the DLL will echo
    void Pulse();
    void SendCommand(uint32_t cmd, uint32_t seconds = 60);
private:
    HANDLE map_ = nullptr;
    VuShared *sh_ = nullptr;
    bool mismatch_ = false;
};

// Status is live if the DLL's process exists and published recently.
bool StatusIsLive(const VuStatus &st);
// A recent spatial submission can show a matching input on a full target.
// It never certifies either eye, GPU execution or the actual encoded resolution.
struct ImageSize {
    uint32_t w,h,outW,outH;
    uint32_t surfaceW=0,surfaceH=0;
    uint32_t scratchW=0,scratchH=0;
};
std::optional<ImageSize> RecentInput(const VuStatus &st, DWORD now, uint32_t expectedW=0, uint32_t expectedH=0);
std::optional<ImageSize> RecentProxy(const VuStatus &st, DWORD now);
const wchar_t *FormatLabel(uint32_t dxgiFormat);

std::wstring Widen(const char *s);
std::wstring Fmt(const wchar_t *fmt, ...);

} // namespace app
