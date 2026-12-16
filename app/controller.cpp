#include "controller.h"
#include "vrlink.h"
#include "gameres.h"
#include <algorithm>
#include <cstring>

namespace app {
bool ValidKey(const std::string &key)
{
    if (key.empty() || key.size()>120 || key==kVrAppKey || key.find("..")!=std::string::npos ||
        key.rfind("openvr.tool.",0)==0 || key.rfind("system.",0)==0 ||
        key=="steam.overlay" || key=="steam.dashboard") return false;
    for (unsigned char c:key)
        if (!((c>='a'&&c<='z') || (c>='A'&&c<='Z') || (c>='0'&&c<='9') || c=='_' || c=='-' || c=='.')) return false;
    return true;
}

static uint32_t Tag(const std::string &key)
{
    if (key.empty()) return 0;
    uint32_t v=2166136261u;
    for (unsigned char c:key) v=(v^c)*16777619u;
    return v ? v : 1;
}

std::wstring ProfilePath(const std::string &key)
{
    if (!ValidKey(key)) return {};
    auto dir=DataDir()+L"\\profiles";
    CreateDirectoryW(dir.c_str(),nullptr);
    // Prefix distinguishes case variants on Windows and avoids DOS device names.
    return dir+Fmt(L"\\%08x-",Tag(key))+Widen(key.c_str())+L".ini";
}

// Only a file for this scene may supply its opt-in. The CLI and live
// controller inherit the same disabled defaults when a profile is first used.
void LoadProfileOrDefaults(const std::wstring &path,Profile &profile)
{
    if (path.empty()) {profile=DefaultSettings(); return;}
    if (!LoadSettings(path,profile)) {
        LoadSettings(g_settingsPath,profile);
        profile.enabled=0;
        profile.liveRender=0; // a defaults file can never opt another game into a live request
    }
}

// Use only fixed descriptions for diagnostics. A rejected scene carries no PID or key.
const char *SceneDescription(SceneState state)
{
    switch(state) {
    case SceneState::Offline: return "SteamVR closed.";
    case SceneState::LinkUnavailable: return "OpenVR connection unavailable.";
    case SceneState::InterfaceUnavailable: return "Required OpenVR interface missing. Check SteamVR version.";
    case SceneState::Dashboard: return "Dashboard visible. Passthrough.";
    case SceneState::NoScene: return "Waiting for an OpenVR scene.";
    case SceneState::Unidentified: return "Could not identify an eligible game key. Passthrough.";
    case SceneState::PropertyError: return "Could not verify the OpenVR application type. Passthrough.";
    case SceneState::Excluded: return "Overlay or internal application. Passthrough.";
    case SceneState::OwnerChanged: return "Scene owner changed. Waiting for a stable game.";
    case SceneState::Eligible: return "Eligible OpenVR game.";
    }
    return "Unknown scene state.";
}

// Slot numbers are for these exact FnTable versions only (Valve openvr_capi.h).
Scene CurrentScene()
{
    Scene out;
    VrSession vr;
    std::wstring error;
    auto reject=[](SceneState state) { Scene empty; empty.state=state; return empty; };
    if (!vr.Open(error)) return reject(SceneState::LinkUnavailable);
    auto a=(void**)vr.Interface("FnTable:IVRApplications_008");
    auto sys=(void**)vr.Interface("FnTable:IVRSystem_026");
    auto overlay=(void**)vr.Interface("FnTable:IVROverlay_029");
    if (!a || !sys || !a[5] || !a[30] || !a[15] || !a[12] || !sys[0] || !overlay || !overlay[70])
        return reject(SceneState::InterfaceUnavailable);
    using BoolFn=bool (__stdcall*)();
    if (((BoolFn)overlay[70])()) return reject(SceneState::Dashboard);
    using ScenePid=uint32_t (__stdcall*)();
    using ByPid=int (__stdcall*)(uint32_t,char*,uint32_t);
    using ByKey=uint32_t (__stdcall*)(const char*);
    using Property=bool (__stdcall*)(const char*,int,int*);
    char key[128]{};
    out.pid=((ScenePid)a[30])();
    if (!out.pid) return reject(SceneState::NoScene);
    if (((ByPid)a[5])(out.pid,key,sizeof(key)) || key[127] || !ValidKey(key)) return reject(SceneState::Unidentified);
    int err=0;
    for(int id:{60,63}) {
        bool excluded=((Property)a[15])(key,id,&err);
        if(err) return reject(SceneState::PropertyError);
        if(excluded) return reject(SceneState::Excluded);
    }
    if (((ByKey)a[12])(key)!=out.pid || ((ScenePid)a[30])()!=out.pid) return reject(SceneState::OwnerChanged);
    if (((BoolFn)overlay[70])()) return reject(SceneState::Dashboard);
    out.state=SceneState::Eligible;
    out.key=key;
    using Target=void (__stdcall*)(uint32_t*,uint32_t*);
    ((Target)sys[0])(&out.w,&out.h);
    // Use only the driver class. Never persist or export arbitrary HMD properties.
    using Name=uint32_t (__stdcall*)(uint32_t,int,char*,uint32_t,int*);
    if (sys[28]) for (int id:{1054,1000}) {
        char driver[64]{};
        int e=0;
        uint32_t n=((Name)sys[28])(0,id,driver,sizeof(driver),&e);
        if (e || n<2 || n>sizeof(driver) || driver[n-1]) continue;
        if (!_stricmp(driver,"vrlink")) out.route=StreamRoute::SteamLink;
        if (!_stricmp(driver,"pico") || !_stricmp(driver,"picoxr")) out.route=StreamRoute::Pico;
        if (out.route!=StreamRoute::Unknown) break;
    }
    {
        auto cfg=(void**)vr.Interface("FnTable:IVRSettings_003");
        using ReadInt=int32_t (__stdcall*)(const char*,const char*,int*);
        using ReadBool=bool (__stdcall*)(const char*,const char*,int*);
        if (cfg && cfg[6]) {
            int e=0, value=((ReadInt)cfg[6])(key,"resolutionScale",&e);
            if (!e && value>=1 && value<=1000) out.appPercent=value;
            else if (e==5) out.appPercent=100; // unset, no per-application override
        }
        if (cfg && cfg[7]) {
            using ReadFloat=float (__stdcall*)(const char*,const char*,int*);
            int e=0;
            float scale=((ReadFloat)cfg[7])("steamvr","supersampleScale",&e);
            if (!e && scale>=.05f && scale<=10) out.globalScale=scale;
        }
        if (cfg && cfg[5]) {
            int e=0;
            bool open=((ReadBool)cfg[5])("steamvr","showMirrorView",&e);
            if (!e) out.mirror=open;
        }
    }
    using Frequency=float (__stdcall*)(uint32_t,int,int*);
    if (sys[23]) out.hz=((Frequency)sys[23])(0,2002,&err);
    if (err || !(out.hz>=20 && out.hz<=500)) out.hz=0;
    using Runtime=const char* (__stdcall*)();
    if (sys[49]) if (auto v=((Runtime)sys[49])()) out.runtime=v;
    using Projection=void (__stdcall*)(int,float*,float*,float*,float*);
    if (sys[2]) for(int i=0;i<2;i++) {
        auto p=out.projection+4*i;
        ((Projection)sys[2])(i,p,p+1,p+2,p+3);
        if (!(p[0]<p[1] && p[2]!=p[3])) memset(p,0,4*sizeof(float));
    }
    return out;
}

static bool Fresh(const VuEye pair[2], DWORD now)
{
    for (int i=0;i<2;++i)
        if (!pair[i].w || !pair[i].h || !pair[i].tick || now-pair[i].tick>700) return false;
    return abs((int32_t)(pair[0].tick-pair[1].tick))<120;
}

bool VerifiedPair(const VuEye before[2], const VuEye after[2], const Profile &profile, DWORD now)
{
    const double factor=1./sqrt(RenderRatio(profile));
    if (!Fresh(after,now) || !(factor>1)) return false;
    for (int i=0;i<2;++i) {
        const auto &a=before[i], &b=after[i];
        if (b.w>=a.w || b.h>=a.h ||
            fabs(b.w*factor-a.w)>16 || fabs(b.h*factor-a.h)>16 ||
            fabs(double(b.outW)-OutputAxis(a.w,profile))>16 || fabs(double(b.outH)-OutputAxis(a.h,profile))>16) return false;
    }
    return true;
}

static uint64_t Modified(const std::wstring &path)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a)) return 0;
    return (uint64_t(a.ftLastWriteTime.dwHighDateTime)<<32) | a.ftLastWriteTime.dwLowDateTime;
}

void Controller::Send(VuSettings next, bool force)
{
    if (!connected) return;
    next.scenePid=data.scene.pid;
    next.fitStream=next.enabled && next.mode==kVuModeFsr && data.scene.route!=StreamRoute::Unknown;
    next.sceneTag=Tag(data.scene.key);
    next.refreshHz=data.scene.hz;
    next.referenceW=next.referenceH=0;
    if (next.enabled && data.request.applied) {
        next.referenceW=data.request.inputW;
        next.referenceH=data.request.inputH;
    } else if (next.enabled && data.scene.route!=StreamRoute::Unknown && data.scene.appPercent) {
        // The global target already includes SteamVR's global scaling. The app
        // override is an area percentage. Keep a fixed baseline after a reduction.
        const double ratio=sqrt(data.scene.appPercent/100.);
        const bool reduced=next.targetW && next.targetH;
        next.referenceW=(uint32_t)lround(reduced ? next.targetW/VuFactor(next) : data.scene.w*ratio);
        next.referenceH=(uint32_t)lround(reduced ? next.targetH/VuFactor(next) : data.scene.h*ratio);
    }
    snprintf(next.runtime,sizeof(next.runtime),"%s",data.scene.runtime.c_str());
    VuValidate(next);
    memcpy(next.eyeProj,data.scene.projection,sizeof(next.eyeProj));
    if (!next.scenePid || !next.sceneTag) next.enabled=0;
    if (!force && !memcmp(&next,&sent,sizeof(next))) return;
    channel.Pulse();
    seq=channel.SendSettings(next);
    sent=next;
}

bool Controller::Restore()
{
    if (!ResolutionPending()) { ownScale=false; return true; }
    auto r=SetGlobalResolution("",{true});
    ownScale=ResolutionPending();
    AppLog(r.ok?"resolution restored":r.conflict?"external edit preserved":"restore pending");
    if (!r.ok) {
        data.message=r.error;
        conflict |= r.conflict;
    }
    return r.ok;
}

const char *PauseCode(PauseCause cause)
{
    switch(cause) {
    case PauseCause::Stale: return "stale_compositor";
    case PauseCause::ExternalEdit: return "external_edit";
    case PauseCause::InvalidTarget: return "invalid_target";
    case PauseCause::Disconnected: return "controller_disconnected";
    case PauseCause::MissingPair: return "missing_pair";
    case PauseCause::Mirror: return "mirror_open";
    case PauseCause::MismatchedEyes: return "asymmetric_eyes";
    case PauseCause::OwnerChanged: return "scene_changed";
    case PauseCause::ApplyFailed: return "request_failed";
    case PauseCause::SettingsChanged: return "settings_changed";
    case PauseCause::Unverified: return "unverified_dimensions";
    case PauseCause::Recovery: return "recovery_pending";
    default: return "none";
    }
}

void Controller::Pause(PauseCause cause,const std::wstring &reason)
{
    data.cause=cause;
    data.request={};
    data.automaticBase=0;
    data.input.reset();
    data.originalInput.reset();
    if(data.status.current.scenePid==data.scene.pid && data.status.current.sceneTag==Tag(data.scene.key))
        memcpy(data.observed,data.status.eyes,sizeof(data.observed));
    phase=Paused;
    data.paused=true;
    data.verified=false;
    data.message=reason;
    Send(DefaultSettings(),true);
    if (ownScale && !Restore()) data.cause=conflict?PauseCause::ExternalEdit:PauseCause::Recovery;
    AppLog(PauseCode(data.cause),Tag(data.scene.key));
}

// This explicit per-game option follows the original project's live SteamVR
// control. It does not depend on a draw carrying an eye label, and never
// promotes a settings acknowledgement or an unlabeled texture to verification.
void Controller::RequestRender(Profile profile, DWORD now)
{
    const Scene &scene=data.scene;
    const float ratio=RenderRatio(profile);
    auto &request=data.request;
    data.verified=false;
    if (scene.mirror!=0) {
        Pause(PauseCause::Mirror,scene.mirror==1 ? L"Close VR View to make a live render request." :
              L"Could not check VR View. Live render request paused.");
        return;
    }
    if (!scene.appPercent || !scene.globalScale || !scene.w || !scene.h || scene.w>16384 || scene.h>16384) {
        Pause(PauseCause::InvalidTarget,L"Could not read the SteamVR render size and scale. Live request paused.");
        return;
    }
    if (phase==Idle) {
        // Let a previous restoration and any slider edits settle before
        // capturing the baseline. Read it again immediately before writing.
        if (now-start<1000) {
            data.message=L"Waiting for a stable SteamVR target…";
            return;
        }
        const float applied=RequestedScale(scene.globalScale,ratio);
        if (!(applied>=.2f && applied<=5.f)) {
            Pause(PauseCause::InvalidTarget,Fmt(
                L"SteamVR %.1f%% × %.1f%% pixels = %.1f%%. Supported global range is 20–500%%. Resolution unchanged.",
                scene.globalScale*100.,ratio*100.,applied*100.));
            return;
        }
        const double axis=sqrt(scene.appPercent/100.);
        LiveRequest next{};
        next.base=scene.globalScale;
        next.appPercent=scene.appPercent;
        next.baseW=(uint32_t)lround(scene.w*axis);
        next.baseH=(uint32_t)lround(scene.h*axis);
        next.inputW=(uint32_t)lround(scene.w*axis*sqrt(ratio));
        next.inputH=(uint32_t)lround(scene.h*axis*sqrt(ratio));
        if (next.inputW<64 || next.inputH<64 || next.baseW>16384 || next.baseH>16384) {
            Pause(PauseCause::InvalidTarget,L"SteamVR target outside supported dimensions. No change made.");
            return;
        }
        const Scene confirmed=CurrentScene();
        if (confirmed.pid!=scene.pid || confirmed.key!=scene.key || confirmed.route!=scene.route ||
            confirmed.mirror!=0 || confirmed.globalScale!=scene.globalScale ||
            confirmed.appPercent!=scene.appPercent || confirmed.w!=scene.w || confirmed.h!=scene.h) {
            Pause(PauseCause::OwnerChanged,L"Scene or settings changed. Live request paused.");
            return;
        }
        auto r=SetGlobalResolution(scene.key.c_str(),{false,ratio,false,scene.globalScale,scene.appPercent});
        ownScale=ResolutionPending();
        if (!r.ok) { Pause(PauseCause::ApplyFailed,r.error); return; }
        next.applied=r.applied;
        request=next;
        channel.SendCommand(kVuCmdResolutionChanging);
        start=check=now;
        phase=Running;
        char summary[160];
        snprintf(summary,sizeof(summary),"live request global %.4f -> %.4f app %d%% estimated input %ux%u stereo unverified",
                 request.base,request.applied,request.appPercent,request.inputW,request.inputH);
        AppLog(summary,Tag(scene.key));
    } else if (scene.appPercent!=request.appPercent || fabsf(scene.globalScale-request.applied)>.00005f) {
        conflict=true; // returning to the original value is also a user edit
        Pause(PauseCause::SettingsChanged,L"SteamVR scale changed. Live request stopped.");
        return;
    }
    if (now-check>1000) {
        check=now;
        auto r=SetGlobalResolution(scene.key.c_str(),{false,ratio,true});
        if (!r.ok) { Pause(PauseCause::SettingsChanged,r.error); return; }
    }
    profile.enabled=!data.compare;
    // Keep hotkeys from independently changing the factor during a managed request.
    profile.hotkeys=0;
    profile.minWidth=std::min(profile.minWidth,(int)request.inputW-16);
    profile.minHeight=std::min(profile.minHeight,(int)request.inputH-16);
    Send(profile);
    if (data.compare) {
        data.input.reset();
        data.originalInput.reset();
        data.message=L"Bypass • SteamVR render request active. Reconstruction off.";
    } else if (data.input) {
        data.message=Fmt(L"SteamVR accepted %.1f%% → %.1f%%. Matching input %u×%u. Stereo unverified.",
            100.*request.base,100.*request.applied,data.input->w,data.input->h);
    } else if (data.originalInput) {
        data.message=Fmt(L"Still seeing the original %u×%u size. SteamVR accepted the request. Game reduction unconfirmed.",
            data.originalInput->w,data.originalInput->h);
    } else {
        data.message=Fmt(L"SteamVR accepted %.1f%% → %.1f%%. %s",100.*request.base,100.*request.applied,
            now-start<6000 ? L"Waiting for matching input…" :
            scene.route==StreamRoute::Pico ? L"No matching input. PICO may bypass FSR 1." :
            L"No matching input. The game may keep its own size.");
    }
}

const Snapshot &Controller::Tick(bool compare)
{
    if (initial) {
        initial=false;
        AppLog("controller started");
        Restore();
    }
    bool running=IsSteamVRRunning() || GetEnvironmentVariableW(L"VRUPSCALE_TEST_STEAMVR_RUNNING",nullptr,0)>0;
    std::wstring error;
    if (!running && VrLinkIsOpen()) VrLinkClose();
    bool linked=running && (VrLinkIsOpen() || VrLinkOpen(error));
    if (linked && VrLinkPollQuit()) {
        data.quit=true;
        return data;
    }
    Scene scene=linked ? CurrentScene() : Scene{};
    if(running && !linked) scene.state=SceneState::LinkUnavailable;
    if(data.scene.state!=scene.state) AppLog(SceneDescription(scene.state),Tag(scene.key));
    VuStatus st{};
    bool live=channel.Open() && channel.ReadStatus(st) && StatusIsLive(st);
    // Read the clock after the shared snapshot. A render tick can land during OpenVR polling.
    const DWORD now=GetTickCount();
    if (!live) { channel.Close(); st={}; }
    // A prior interrupted change can outlive the controller. Retry only restoration
    // while OpenVR is unavailable, never use a failed recovery as an activation.
    if (ResolutionPending() && phase!=Checking && phase!=Running && now-retry>2500) {
        retry=now;
        if (Restore() && phase==Paused && !conflict) phase=Idle;
    }
    const bool changed=data.scene.key!=scene.key || data.scene.pid!=scene.pid || data.scene.route!=scene.route || process!=st.pid || live!=connected;
    const auto path=ProfilePath(scene.key);
    uint64_t m=Modified(path);
    bool reload=changed || m!=stamp;
    Profile profile=data.profile;
    if (reload) {
        LoadProfileOrDefaults(path,profile);
        stamp=m;
        calibrating=false;
    } else if (live && scene.pid && st.appliedSeq==seq && st.current.scenePid==scene.pid &&
               st.current.sceneTag==Tag(scene.key)) {
        if (calibrating && st.gaze.calState==kVuCalDone && profile.enabled) {
            memcpy(profile.gazeOffset,st.current.gazeOffset,sizeof(profile.gazeOffset));
            if (SaveSettings(path,profile)) {
                stamp=Modified(path);
                AppLog("calibration saved",Tag(scene.key));
            } else AppLog("could not save calibration",Tag(scene.key));
        }
        calibrating=st.gaze.calState==kVuCalRunning;
    }
    const bool newReference=(scene.route!=StreamRoute::Unknown || profile.liveRender) && !ownScale &&
        (scene.w!=data.scene.w || scene.h!=data.scene.h || scene.appPercent!=data.scene.appPercent ||
         (profile.liveRender && scene.globalScale!=data.scene.globalScale));
    const bool restart=changed || newReference || (phase==Paused && data.cause==PauseCause::Mirror && scene.mirror==0) ||
                       data.profile.enabled!=profile.enabled || data.profile.automatic!=profile.automatic ||
                       data.profile.liveRender!=profile.liveRender || RenderRatio(data.profile)!=RenderRatio(profile) ||
                       (!profile.liveRender && VuFactor(data.profile)!=VuFactor(profile));
    connected=data.live=live;
    process=st.pid;
    data.status=st;
    data.profile=profile;
    data.compare=compare;
    data.scene=scene;
    data.input.reset();
    data.originalInput.reset();
    if (!restart && live && scene.pid && scene.mirror==0 && st.appliedSeq==seq &&
        st.current.scenePid==scene.pid && st.current.sceneTag==Tag(scene.key)) {
        data.input=RecentInput(st,now);
        if (!data.input && data.request.applied && now-start>=1500)
            data.originalInput=RecentInput(st,now,data.request.baseW,data.request.baseH);
    }
    if (changed) {
        restoreW=restoreH=0;
        compare=data.compare=false;
        AppLog(scene.key.empty()?"no eligible scene":"scene selected",Tag(scene.key));
    }
    if (restart) {
        data.request={};
        data.automaticBase=0;
        Send(DefaultSettings(),true);
        phase=Idle;
        stable=0;
        data.verified=false;
        lastEye[0]=lastEye[1]=0;
        if (ownScale && !changed && data.original[0].w) {
            restoreW=data.original[0].w;
            restoreH=data.original[0].h;
        }
        memset(data.original,0,sizeof(data.original));
        if (ownScale && !Restore()) {
            phase=Paused; data.paused=true;
            data.cause=conflict?PauseCause::ExternalEdit:PauseCause::Recovery;
            memset(data.observed,0,sizeof(data.observed));
            return data;
        }
        start=now;
    }
    data.paused=phase==Paused;
    if (phase==Paused) return data;
    data.cause=PauseCause::None;
    memset(data.observed,0,sizeof(data.observed));
    if (phase==Idle && ResolutionPending()) {
        data.message=L"Resolution recovery pending. No new changes until restoration succeeds.";
        Send(DefaultSettings());
        return data;
    }
    if (!live || !scene.pid || !profile.enabled) {
        if (!live && channel.LayoutMismatch()) data.message=L"Controller layout mismatch. Reinstall the matching proxy.";
        else if(running && !linked) data.message=error.empty()?L"OpenVR connection unavailable.":error;
        else if(!live && running) data.message=L"Waiting for the compositor. Check the proxy installation in Profiles.";
        else if(!scene.pid) data.message=Widen(SceneDescription(scene.state));
        else data.message=L"Profile disabled. Passthrough.";
        return data;
    }
    channel.Pulse();
    if (now-st.tick > 1500) { Pause(PauseCause::Stale,L"Compositor stopped responding."); return data; }
    const float factor=VuFactor(profile);
    const float renderRatio=RenderRatio(profile);
    bool automatic=profile.automatic && renderRatio<.999f;
    const bool liveRender=profile.liveRender && !profile.automatic && renderRatio<.999f;
    if ((automatic || liveRender) && conflict) {
        Pause(PauseCause::ExternalEdit,L"External edit preserved. Use manual resolution or restart to re-enable automatic changes.");
        return data;
    }
    if (liveRender) {
        RequestRender(profile,now);
        return data;
    }
    if (!automatic) {
        profile.enabled=!compare;
        Send(profile,profile.enabled && st.appliedSeq==seq && !st.current.enabled && !st.current.scenePid);
        data.message=compare ? L"Comparison • original submission" :
            factor<=1.001f? L"Native size. SteamVR resolution unchanged." : L"Manual resolution. No SteamVR settings changed.";
        if (!compare && scene.route!=StreamRoute::Unknown && profile.mode==kVuModeFsr && st.appliedSeq==seq &&
            st.current.enabled && st.current.scenePid==scene.pid && st.current.sceneTag==Tag(scene.key) &&
            (!st.eyes[0].w || !st.eyes[1].w)) {
            const auto *route=scene.route==StreamRoute::Pico?L"PICO Connect":L"Steam Link";
            if (scene.mirror!=0) data.message=L"Close VR View to check the headset path. SteamVR resolution unchanged.";
            else if (auto t=data.input) {
                if (st.current.fitStream && (t->w!=t->outW || t->h!=t->outH))
                    data.message=Fmt(L"%s • FSR 1 %u×%u → %u×%u → fit %u×%u. Stereo unverified.",
                        route,t->w,t->h,t->outW,t->outH,t->w,t->h);
                else data.message=Fmt(L"%s • FSR 1 content %u×%u → %u×%u. Stereo unverified.",route,t->w,t->h,t->outW,t->outH);
            }
            else data.message=Fmt(L"%s • No recent matching FSR 1 texture. SteamVR resolution unchanged.",route);
        }
        return data;
    }
    if (scene.route!=StreamRoute::Unknown && scene.mirror!=0) {
        Pause(PauseCause::Mirror,scene.mirror==1 ?
              L"Close SteamVR VR View to measure the headset stream. Automatic scaling paused." :
              L"Could not verify VR View is closed. Automatic scaling paused.");
        return data;
    }
    if (scene.route!=StreamRoute::Unknown && !scene.appPercent) {
        Pause(PauseCause::InvalidTarget,L"Could not read the per-game resolution. Automatic scaling paused.");
        return data;
    }
    if (phase==Idle) {
        if (!scene.w || !scene.h || scene.w>16384 || scene.h>16384) {
            Pause(PauseCause::InvalidTarget,L"No valid SteamVR render target. Use manual resolution.");
            return data;
        }
        // Observe through a native-size unsharpened proxy before touching any runtime settings.
        VuSettings measure=profile;
        measure.mode=kVuModeBilinear;
        measure.upscaleFactor=1;
        measure.pixelPercent=measure.fxaa=measure.tint=measure.patch=0;
        Send(measure,true);
        start=now; phase=Measuring;
    }
    bool ack=st.appliedSeq==seq && st.current.scenePid==scene.pid && st.current.sceneTag==Tag(scene.key);
    if (!ack && st.appliedSeq==seq && !st.current.scenePid) {
        Pause(PauseCause::Disconnected,L"Controller connection interrupted. Restart the profile to resume.");
        return data;
    }
    // A fast poll or repeated passes for one eye must not count the same
    // pair toward stability twice. Wait for both timestamps to advance.
    bool distinct=st.eyes[0].tick!=lastEye[0] && st.eyes[1].tick!=lastEye[1];
    if (distinct) for (int i=0;i<2;++i) lastEye[i]=st.eyes[i].tick;
    if (phase==Measuring) {
        data.message=L"Measuring the original submission in both eyes…";
        if (now-start>7000) {
            Pause(PauseCause::MissingPair,scene.route==StreamRoute::Pico ?
                  L"PICO Connect • No stereo pair. The stream may bypass the proxy. Resolution unchanged." :
                  scene.route==StreamRoute::SteamLink ?
                  L"Steam Link • No eye labels. Resolution unchanged. Use Live SteamVR request to set render size." :
                  L"Could not identify both eyes. Resolution unchanged.");
            return data;
        }
        if (!ack || !Fresh(st.eyes,now)) { stable=0; return data; }
        if (!distinct) return data;
        if (restoreW && (abs(int(restoreW)-int(st.eyes[0].w))>16 || abs(int(restoreH)-int(st.eyes[0].h))>16)) {
            stable=0;
            data.message=L"Waiting for the original resolution before applying the next scale…";
            return data;
        }
        if (!stable || data.original[0].w!=st.eyes[0].w || data.original[0].h!=st.eyes[0].h ||
            data.original[1].w!=st.eyes[1].w || data.original[1].h!=st.eyes[1].h) stable=0;
        memcpy(data.original,st.eyes,sizeof(st.eyes));
        if (++stable<3 || now-start<1250) return data;
        if (st.eyes[0].w!=st.eyes[1].w || st.eyes[0].h!=st.eyes[1].h) {
            Pause(PauseCause::MismatchedEyes,L"Different eye dimensions. Automatic mode paused."); return data;
        }
        restoreW=restoreH=0;
        Scene confirmed=CurrentScene();
        if (confirmed.pid!=scene.pid || confirmed.key!=scene.key || confirmed.route!=scene.route ||
            (scene.route!=StreamRoute::Unknown && confirmed.mirror!=0) || confirmed.appPercent!=scene.appPercent || confirmed.w!=scene.w || confirmed.h!=scene.h) {
            Pause(PauseCause::OwnerChanged,L"Scene changed before the resolution request. Passthrough.");
            return data;
        }
        auto r=SetGlobalResolution(scene.key.c_str(),{false,renderRatio});
        ownScale=ResolutionPending();
        if (!r.ok) { Pause(PauseCause::ApplyFailed,r.error); return data; }
        data.automaticBase=r.applied/renderRatio;
        AppLog("resolution requested",Tag(scene.key));
        channel.SendCommand(kVuCmdResolutionChanging);
        start=check=now;
        phase=Checking;
        stable=0;
        ack=false;
    }
    profile.targetW=OutputAxis(data.original[0].w,profile);
    profile.targetH=OutputAxis(data.original[0].h,profile);
    profile.minWidth=std::min(profile.minWidth, (int)floorf(profile.targetW/factor)-16);
    profile.minHeight=std::min(profile.minHeight, (int)floorf(profile.targetH/factor)-16);
    if (phase==Running) profile.enabled=!compare;
    Send(profile);
    if (now-check>1000) {
        check=now;
        auto r=SetGlobalResolution(scene.key.c_str(),{false,renderRatio,true});
        if (!r.ok) { Pause(PauseCause::SettingsChanged,r.error); return data; }
    }
    if (compare && phase==Running) {
        data.message=L"Comparison • reduced input, no reconstruction.";
        start=now;
        return data;
    }
    bool ok=ack && st.appliedSeq==seq && VerifiedPair(data.original,st.eyes,profile,now);
    stable=ok ? stable+(distinct?1:0) : 0;
    if (stable>=2 && ok) {
        phase=Running;
        data.verified=true;
        start=now;
        data.message=Fmt(L"Verified both eyes • %.1f%% / %.1f%% of original pixels",
            100.*st.eyes[0].w*st.eyes[0].h/(data.original[0].w*data.original[0].h),
            100.*st.eyes[1].w*st.eyes[1].h/(data.original[1].w*data.original[1].h));
    } else {
        data.verified=false;
        data.message=L"Waiting for reduced dimensions in both eyes…";
        if (now-start>6000) Pause(PauseCause::Unverified,Fmt(L"Unverified input %u×%u / %u×%u. Restored. Passthrough.",
             st.eyes[0].w,st.eyes[0].h,st.eyes[1].w,st.eyes[1].h));
    }
    return data;
}

bool Controller::Close()
{
    Send(DefaultSettings(),true);
    bool ok=Restore();
    VrLinkClose();
    channel.Close();
    return ok;
}
}
