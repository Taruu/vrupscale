#pragma once
#include "core.h"
#include "../src/settings.h"

namespace app {
enum class SceneState {
    Offline, LinkUnavailable, InterfaceUnavailable, Dashboard, NoScene,
    Unidentified, PropertyError, Excluded, OwnerChanged, Eligible
};
const char *SceneDescription(SceneState state);
enum class StreamRoute { Unknown, Pico, SteamLink };
struct Scene {
    SceneState state=SceneState::Offline;
    std::string key, runtime;
    uint32_t pid=0, w=0, h=0;
    StreamRoute route=StreamRoute::Unknown;
    int appPercent=0, mirror=-1;
    float hz=0, projection[8]{}, globalScale=0;
};
enum class PauseCause {
    None, Stale, ExternalEdit, InvalidTarget, Disconnected, MissingPair,
    MismatchedEyes, Mirror, OwnerChanged, ApplyFailed, SettingsChanged, Unverified, Recovery
};
const char *PauseCode(PauseCause cause);
inline float RenderRatio(const Profile &p) {
    return p.renderPercent ? p.renderPercent/100.f : VuPixelRatio(p);
}
inline uint32_t OutputAxis(uint32_t original,const Profile &p) {
    return p.renderPercent ? (uint32_t)lround(original*sqrt(double(RenderRatio(p)))*VuFactor(p)) : original;
}
struct LiveRequest {
    float base=0, applied=0;
    int appPercent=0;
    uint32_t baseW=0, baseH=0;
    uint32_t inputW=0, inputH=0;
};
struct Snapshot {
    LiveRequest request{};
    float automaticBase=0;
    std::optional<ImageSize> input, originalInput;
    Scene scene;
    Profile profile=DefaultSettings();
    VuStatus status{};
    bool live=false, verified=false, quit=false, compare=false, paused=false;
    VuEye original[2]{}, observed[2]{};
    PauseCause cause=PauseCause::None;
    std::wstring message;
};

bool ValidKey(const std::string &key);
std::wstring ProfilePath(const std::string &key);
void LoadProfileOrDefaults(const std::wstring &path,Profile &profile);
Scene CurrentScene();
bool VerifiedPair(const VuEye before[2], const VuEye after[2], const Profile &profile, DWORD now);
void AppLog(const char *event, uint32_t tag=0);
std::string StatusText(const VuStatus &s);
bool WriteTextFile(const std::wstring &path,const std::string &data);
bool ExportReport(const std::wstring &path,const VuStatus &s,const Snapshot *snapshot=nullptr);

class Controller {
    Channel channel;
    Snapshot data{};
    enum Phase { Idle, Measuring, Checking, Running, Paused } phase = Idle;
    DWORD start=0, check=0, seq=0, process=0, retry=0, lastEye[2]{};
    unsigned restoreW=0, restoreH=0;
    bool calibrating=false;
    int stable=0;
    bool initial=true, connected=false, ownScale=false, conflict=false;
    uint64_t stamp=0;
    VuSettings sent{};
    void Send(VuSettings next, bool force=false);
    void RequestRender(Profile profile, DWORD now);
    void Pause(PauseCause cause,const std::wstring &reason);
    bool Restore();
public:
    const Snapshot &Tick(bool compare=false);
    bool Close();
};
}
