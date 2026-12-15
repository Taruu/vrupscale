// Native-only, standalone stereo check. No profile writes, SteamVR settings writes,
// game attachments, dashboard overlays, or automatic runtime launch.
#include "core.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <sstream>
#include <cstdio>
#include "../src/settings.h"

// The Valve C header declares a C-only bool typedef for __WIN32. MinGW C++
// already has bool. Leave _WIN32 defined for the official calling conventions.
#pragma push_macro("__WIN32")
#undef __WIN32
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "../third_party/openvr/openvr_capi.h"
#pragma GCC diagnostic pop
#pragma pop_macro("__WIN32")
#include "check_renderer.h"
#include "check_layout.h"

namespace check {
constexpr unsigned tag=0x53544552; // STER
constexpr DWORD warmup=3000, asymmetricEnd=7000, gridEnd=22000, finish=25000;
constexpr uint32_t nativeSide=1728;
static volatile LONG cancel=0;
BOOL WINAPI Stop(DWORD) { InterlockedExchange(&cancel,1); return TRUE; }
static bool Interrupted() { return cancel || (GetAsyncKeyState(VK_ESCAPE)&0x8000); }

struct RunLog {
    std::ostringstream text;
    void Line(const std::string &s) {
        puts(s.c_str());
        text<<s<<'\n';
    }
    void Save() {
        SYSTEMTIME t; GetLocalTime(&t);
        const auto path=app::DataDir()+app::Fmt(L"\\stereo-%04u%02u%02u-%02u%02u%02u-%03u.txt",
            t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
        FILE *f=_wfopen(path.c_str(),L"wbx");
        if (!f) { puts("Could not save session notes."); return; }
        auto body=text.str();
        bool wrote=fwrite(body.data(),1,body.size(),f)==body.size();
        if (fclose(f) || !wrote) puts("Incomplete session notes.");
        else puts("Session notes saved in %LOCALAPPDATA%\\VRUpscaleNext\\stereo-*.txt");
    }
};
static int Offline(bool warp)
{
    Renderer gpu;
    if (!gpu.Open(-1,warp)) { puts("FAIL D3D11 renderer initialization"); return 1; }
    Optics optics[2];
    Surface surfaces[2];
    auto head=Identity();
    head.m[1][3]=1.62f;
    head.m[0][3]=.17f;
    head.m[0][0]=head.m[2][2]=.8f; head.m[0][2]=.6f; head.m[2][0]=-.6f;
    auto roomHead=Multiply(Anchor(head),head);
    double center[2]{};
    for (int i=0;i<2;++i) {
        optics[i].eye.m[0][3]=i?.032f:-.032f;
        if (!gpu.Make(surfaces[i],768,768) || !optics[i].Valid()) return 1;
        gpu.Draw(surfaces[i],roomHead,optics[i],i);
        if (!gpu.VerifyOffline(surfaces[i],center[i])) { printf("FAIL eye %d readback\n",i); return 1; }
    }
    const double separation=center[0]-center[1];
    if (surfaces[0].texture.Get()==surfaces[1].texture.Get() || fabs(separation-.064/4.6)>.002) {
        printf("FAIL stereo geometry %.6f\n",separation); return 1;
    }
    printf("PASS %s stereo target, independent textures, projected disparity %.5f, no debug grid\n",
           warp?"WARP":"D3D11",separation);
    return 0;
}

struct Runtime {
    HMODULE dll=nullptr;
    using InitFn=uint32_t (__cdecl*)(EVRInitError*,EVRApplicationType,const char*);
    using InterfaceFn=void* (__cdecl*)(const char*,EVRInitError*);
    using ShutdownFn=void (__cdecl*)();
    InitFn init=nullptr;
    InterfaceFn get=nullptr;
    ShutdownFn shutdown=nullptr;
    VR_IVRSystem_FnTable *sys=nullptr;
    VR_IVRCompositor_FnTable *comp=nullptr;
    VR_IVRApplications_FnTable *apps=nullptr;
    VR_IVROverlay_FnTable *overlay=nullptr;
    VR_IVRSettings_FnTable *settings=nullptr;
    bool started=false;
    template<class T> void Resolve(T &fn,const char *name) {
        auto p=GetProcAddress(dll,name);
        static_assert(sizeof(p)==sizeof(fn));
        memcpy(&fn,&p,sizeof(p));
    }
    bool Load() {
        auto path=app::ExeDir()+L"\\openvr_api.dll";
        dll=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return false;
        Resolve(init,"VR_InitInternal2"); Resolve(get,"VR_GetGenericInterface"); Resolve(shutdown,"VR_ShutdownInternal");
        return init && get && shutdown;
    }
    template<class T> T *Table(const char *version) {
        EVRInitError err{};
        auto p=get((std::string("FnTable:")+version).c_str(),&err);
        return err ? nullptr : static_cast<T*>(p);
    }
    void Close() {
        if (started) shutdown();
        started=false; sys=nullptr; apps=nullptr; overlay=nullptr; comp=nullptr; settings=nullptr;
    }
    ~Runtime() {
        Close();
        if (dll) FreeLibrary(dll);
    }
    bool Open(bool scene,RunLog &log) {
        if (!app::IsSteamVRRunning()) return false;
        EVRInitError err{};
        init(&err,scene?EVRApplicationType_VRApplication_Scene:EVRApplicationType_VRApplication_Background,nullptr);
        if (err) { log.Line("OpenVR initialization failed with code "+std::to_string((int)err)); return false; }
        started=true;
        sys=Table<VR_IVRSystem_FnTable>(IVRSystem_Version);
        apps=Table<VR_IVRApplications_FnTable>(IVRApplications_Version);
        overlay=Table<VR_IVROverlay_FnTable>(IVROverlay_Version);
        settings=Table<VR_IVRSettings_FnTable>(IVRSettings_Version);
        if (!sys || !apps || !apps->GetCurrentSceneProcessId || !overlay || !overlay->IsDashboardVisible ||
            !sys->PollNextEvent || !sys->AcknowledgeQuit_Exiting) return false;
        if (!scene) return true;
        comp=Table<VR_IVRCompositor_FnTable>(IVRCompositor_Version);
        return comp && comp->WaitGetPoses && comp->Submit && sys->GetDXGIOutputInfo &&
               sys->GetProjectionRaw && sys->GetEyeToHeadTransform && sys->GetRecommendedRenderTargetSize;
    }
    bool EmptyOrHome() const {
        uint32_t pid=apps->GetCurrentSceneProcessId();
        if (!pid) return true;
        char key[256]{};
        return apps->GetApplicationKeyByProcessId && !apps->GetApplicationKeyByProcessId(pid,key,sizeof(key)) &&
               !key[sizeof(key)-1] && !strcmp(key,"openvr.tool.steamvr_environments");
    }
    bool Quitting() const {
        VREvent_t event{};
        while (sys->PollNextEvent(&event,sizeof(event))) {
            if (event.eventType==EVREventType_VREvent_Quit || event.eventType==EVREventType_VREvent_DriverRequestedQuit ||
                event.eventType==EVREventType_VREvent_RestartRequested) {
                sys->AcknowledgeQuit_Exiting();
                return true;
            }
        }
        return false;
    }
    int Mirror() const {
        if (!settings || !settings->GetBool) return -1;
        EVRSettingsError err{};
        char section[]="steamvr",key[]="showMirrorView";
        bool b=settings->GetBool(section,key,&err);
        return err ? -1 : (int)b;
    }
    std::string Route() const {
        if (sys->GetStringTrackedDeviceProperty) for (auto prop:{ETrackedDeviceProperty_Prop_ActualTrackingSystemName_String,
                                                                  ETrackedDeviceProperty_Prop_TrackingSystemName_String}) {
            ETrackedPropertyError e{};
            char name[64]{};
            auto n=sys->GetStringTrackedDeviceProperty(0,prop,name,sizeof(name),&e);
            if (e || n<2 || n>sizeof(name) || name[n-1]) continue;
            if (!_stricmp(name,"vrlink")) return "Steam Link";
            if (!_stricmp(name,"pico") || !_stricmp(name,"picoxr")) return "PICO Connect";
        }
        return "unknown";
    }
    void Snapshot(RunLog &log,const char *phase) const {
        uint32_t w=0,h=0;
        if (sys->GetRecommendedRenderTargetSize) sys->GetRecommendedRenderTargetSize(&w,&h);
        std::ostringstream s;
        s<<phase<<" route="<<Route()<<" recommended="<<w<<"x"<<h<<" mirror="<<Mirror();
        if (settings && settings->GetBool && settings->GetFloat) {
            EVRSettingsError err{};
            char section[]="steamvr",scale[]="supersampleScale",manual[]="supersampleManualOverride";
            auto val=settings->GetFloat(section,scale,&err);
            if (!err && std::isfinite(val)) s<<" scale="<<val;
            err={};
            bool custom=settings->GetBool(section,manual,&err);
            if (!err) s<<" manual="<<custom;
        }
        log.Line(s.str());
    }
};

struct Control {
    app::Channel channel;
    uint32_t seq=0, pid=0, lastTick=0, samples=0, pairTicks=0, peakPairs=0, startJobs=0, jobs=0;
    bool enabled=false, tracing=false;
    DWORD sent=0;
    bool Connect() {
        VuStatus s{};
        if (!channel.Open() || !channel.ReadStatus(s) || !app::StatusIsLive(s) ||
            strcmp(s.version,VU_APP_VERSION) || !s.hooksInstalled || s.current.enabled || s.traceLeft) return false;
        pid=s.pid;
        startJobs=jobs=s.spatial;
        return true;
    }
    void Enable(bool on) {
        if (on==enabled) return;
        auto s=app::DefaultSettings();
        s.automatic=s.hotkeys=s.patch=s.pixelPercent=s.fxaa=0;
        s.mode=kVuModeFsr; s.upscaleFactor=1; s.sharpness=0;
        if (on) {
            s.scenePid=GetCurrentProcessId(); s.sceneTag=tag;
            s.enabled=s.tint=1;
            s.referenceW=s.referenceH=nativeSide;
        }
        channel.Pulse();
        seq=channel.SendSettings(s);
        sent=GetTickCount(); enabled=on;
        if (on && !tracing) { channel.SendCommand(kVuCmdTrace,12); tracing=true; }
    }
    bool Tick(RunLog &log,DWORD elapsed) {
        channel.Pulse();
        VuStatus s{};
        if (!channel.ReadStatus(s) || s.pid!=pid || GetTickCount()-s.tick>1750) return false;
        if (seq && s.appliedSeq!=seq) return GetTickCount()-sent<1500;
        if (!!s.current.enabled!=enabled ||
            (enabled && (s.current.scenePid!=GetCurrentProcessId() || s.current.sceneTag!=tag ||
                         !s.current.tint || s.current.upscaleFactor!=1))) return false;
        if (!enabled || s.tick==lastTick) return true;
        lastTick=s.tick;
        jobs=s.spatial;
        const auto &l=s.eyes[0],&r=s.eyes[1];
        if (elapsed>=asymmetricEnd+800) {
            ++samples;
            if (l.w==nativeSide && r.w==nativeSide && l.h==nativeSide && r.h==nativeSide &&
                l.layout && l.layout==r.layout && s.tick-l.tick<=700 && s.tick-r.tick<=700) ++pairTicks;
            peakPairs=std::max(peakPairs,s.pairSamples);
        }
        std::ostringstream line;
        line<<"ms="<<elapsed<<" jobs="<<jobs-startJobs<<" L="<<l.w<<"x"<<l.h<<" R="<<r.w<<"x"<<r.h
            <<" layout="<<l.layout<<"/"<<r.layout<<" pairedGPU="<<s.pairSamples<<" drops="<<s.drops;
        log.Line(line.str());
        return true;
    }
    bool StopAndConfirm() {
        if (!channel.IsOpen()) return true;
        Enable(false);
        if (tracing) { channel.SendCommand(kVuCmdTrace,0); tracing=false; }
        if (!seq) return true;
        // With no further draws, the proxy's 500 ms fallback tick takes over
        // after one idle second. Allow it to acknowledge an early exit.
        DWORD t=GetTickCount();
        do {
            VuStatus s{};
            if (channel.ReadStatus(s) && s.appliedSeq==seq && !s.current.enabled) return true;
            Sleep(15);
        } while (GetTickCount()-t<1850);
        return false;
    }
    ~Control() { Enable(false); if (tracing) channel.SendCommand(kVuCmdTrace,0); }
};

// No scene activation, rendering, shared-memory writes or pose logging.
static int Probe()
{
    Runtime vr;
    RunLog log;
    if (!app::IsSteamVRRunning() || !vr.Load() || !vr.Open(false,log)) {
        puts("No running SteamVR session available.");
        return 2;
    }
    vr.Snapshot(log,"probe");
    printf("dashboard=%d sceneFreeOrHome=%d\n",(int)vr.overlay->IsDashboardVisible(),(int)vr.EmptyOrHome());
    if (!vr.sys->GetDeviceToAbsoluteTrackingPose) return 2;
    TrackedDevicePose_t pose{};
    vr.sys->GetDeviceToAbsoluteTrackingPose(ETrackingUniverseOrigin_TrackingUniverseStanding,0,&pose,1);
    printf("headsetConnected=%d trackingValid=%d trackingResult=%d\n",
           (int)pose.bDeviceIsConnected,(int)pose.bPoseIsValid,(int)pose.eTrackingResult);
    return 0;
}

static int Run(bool plain,RunLog &log)
{
    log.Line("VRUpscale Next " VU_APP_VERSION "  |  Stereo Check");
    if (!app::IsSteamVRRunning()) { log.Line("Connect the headset and start SteamVR first. No game required."); return 2; }
    if (GetFileAttributesW((app::DataDir(false)+L"\\resolution.pending").c_str())!=INVALID_FILE_ATTRIBUTES) {
        log.Line("Pending resolution restore. Close the controller and restore the original settings first."); return 2;
    }
    Runtime vr;
    Renderer gpu;
    Surface target[2][2];
    Optics optics[2];
    Control control;
    CheckTraceWindow trace;
    if (!plain && !control.Connect()) {
        log.Line("Matching idle " VU_APP_VERSION " proxy unavailable. Check installation, close VRUpscale and wait for any active trace to finish.");
        return 2;
    }
    if (!vr.Load() || !vr.Open(false,log)) { log.Line("Cannot connect to the running OpenVR runtime."); return 2; }
    vr.Snapshot(log,"before");
    if (!vr.EmptyOrHome()) { log.Line("Another scene is active. Close the game first."); return 2; }
    if (vr.Mirror()==1) { log.Line("Close SteamVR VR View first. The desktop mirror affects this measurement."); return 2; }
    if (vr.Quitting() || Interrupted()) return 3;
    vr.Close();
    if (!vr.Open(true,log)) { log.Line("OpenVR scene or compositor interface unavailable."); return 2; }
    int32_t adapter=-1;
    vr.sys->GetDXGIOutputInfo(&adapter);
    if (adapter<0 || !gpu.Open(adapter,false)) { log.Line("Could not open SteamVR's D3D11 adapter."); return 2; }
    for (int i=0;i<2;++i) {
        auto &o=optics[i];
        o.eye=vr.sys->GetEyeToHeadTransform((EVREye)i);
        vr.sys->GetProjectionRaw((EVREye)i,&o.left,&o.right,&o.top,&o.bottom);
        if (!o.Valid()) { log.Line("Invalid headset projection."); return 2; }
        UINT marker=i?1584:1488;
        if (!gpu.Make(target[0][i],marker,marker) || !gpu.Make(target[1][i],nativeSide,nativeSide)) {
            log.Line("Could not allocate the stereo targets."); return 2;
        }
    }
    log.Line(plain ? "Plain rendering only. No controller writes." :
             "Look at the target. Clear for 3 s, yellow box and cyan grid for 19 s, then clear for 3 s.");
    log.Line("Close the dashboard and look forward. Esc ends only this check.");
    log.Line("Input markers L=1488 R=1584, then both 1728. Scale stays at 1.00x.");
    vr.Snapshot(log,"scene");
    const bool link=vr.Route()=="Steam Link";
    const DWORD waiting=GetTickCount();
    constexpr DWORD startupLimit=90000;
    DWORD lastHint=0;
    std::string reason;
    auto hint=[&](const std::string &message) {
        const DWORD now=GetTickCount();
        if (reason==message && now-lastHint<5000) return;
        reason=message;
        lastHint=now;
        const DWORD age=now-waiting;
        log.Line("Waiting ("+std::to_string(age>=startupLimit?0:(startupLimit-age+999)/1000)+" s left). "+reason);
    };
    DWORD start=0, nextCheck=0;
    unsigned submitted=0;
    HmdMatrix34_t anchor{};
    int result=3;
    while (!Interrupted()) {
        if (vr.Quitting()) { log.Line("SteamVR requested exit."); break; }
        DWORD now=GetTickCount();
        if (!submitted && now-waiting>=startupLimit) {
            log.Line("Startup timed out. "+reason);
            break;
        }
        if (submitted && now-start>=finish) { result=0; break; }
        if (now-waiting>=nextCheck) {
            nextCheck=now-waiting+100;
            const bool owner=vr.apps->GetCurrentSceneProcessId()==GetCurrentProcessId();
            const bool dashboard=vr.overlay->IsDashboardVisible();
            if (!owner || dashboard) {
                if (submitted) {
                    log.Line(dashboard?"SteamVR dashboard opened. Stopping.":"Another scene has focus. Stopping.");
                    break;
                }
                if (dashboard) hint("SteamVR dashboard is open. Dismiss it inside the headset with the system button.");
                else hint("Waiting for SteamVR to select StereoCheck as the scene. Close any other game.");
                // No proxy activation or submissions until the dashboard closes.
                nextCheck=0; Sleep(50); continue;
            }
            if (vr.Mirror()==1) { log.Line("VR View opened. Stopping to protect the measurement."); break; }
            if (!plain && !control.Tick(log,submitted?now-start:0)) { log.Line("Proxy status changed or stopped responding."); break; }
        }
        TrackedDevicePose_t pose{};
        auto err=vr.comp->WaitGetPoses(&pose,1,nullptr,0);
        if (err || !pose.bDeviceIsConnected || !pose.bPoseIsValid) {
            if (submitted || (err && err!=EVRCompositorError_VRCompositorError_DoNotHaveFocus)) {
                log.Line("Tracking or compositor focus lost. Code "+std::to_string((int)err)); break;
            }
            if (err) hint("Waiting for compositor focus. Close any other game.");
            else if (!pose.bDeviceIsConnected) hint("Headset disconnected. Check the streaming connection.");
            else hint("Tracking unavailable. Put on the headset and look forward. Tracking result "+
                      std::to_string((int)pose.eTrackingResult)+".");
            nextCheck=0; Sleep(30); continue;
        }
        now=GetTickCount();
        if (!submitted) {
            log.Line("Scene active. Tracking valid. Starting 25-second check.");
            start=now;
            anchor=Anchor(pose.mDeviceToAbsoluteTracking);
        }
        const DWORD elapsed=now-start;
        if (!plain && control.enabled!=(elapsed>=warmup && elapsed<gridEnd)) {
            if (vr.apps->GetCurrentSceneProcessId()!=GetCurrentProcessId() || vr.overlay->IsDashboardVisible()) break;
            if (link && elapsed<gridEnd) trace.Start(app::DataDir(false)+L"\\frames.jsonl",GetTickCount());
            control.Enable(elapsed<gridEnd);
            log.Line(control.enabled?"Native diagnostic grid requested.":"Passthrough requested.");
        }
        auto head=Multiply(anchor,pose.mDeviceToAbsoluteTracking);
        auto &eyes=target[elapsed<asymmetricEnd?0:1];
        for (int e=0;e<2;++e) {
            gpu.Draw(eyes[e],head,optics[e],e);
            Texture_t texture{eyes[e].texture.Get(),ETextureType_TextureType_DirectX,EColorSpace_ColorSpace_Gamma};
            err=vr.comp->Submit((EVREye)e,&texture,nullptr,EVRSubmitFlags_Submit_Default);
            if (err) break;
        }
        gpu.ctx->Flush();
        if (err) { log.Line("OpenVR submission failed with code "+std::to_string((int)err)); break; }
        ++submitted;
    }
    bool stopped=control.StopAndConfirm();
    if (!stopped) { log.Line("Could not confirm passthrough. Controller heartbeat stopped."); result=4; }
    log.Line("Submitted stereo frames="+std::to_string(submitted));
    if (!plain) {
        log.Line("Measured both inputs in "+std::to_string(control.pairTicks)+" of "+std::to_string(control.samples)+
                 " steady snapshots. Peak paired GPU samples="+std::to_string(control.peakPairs));
        if (!result && control.jobs==control.startJobs) {
            log.Line("No proxy jobs detected on this path. The scene ran without measured VRUpscale processing.");
            if (vr.Route()=="PICO Connect")
                log.Line("PICO Connect may deliver frames outside the monitored draw path. Compare with Steam Link.");
        }
        if (!result && control.pairTicks<3) {
            MarkerTrace markers;
            if (link && control.jobs!=control.startJobs && trace.Analyze(markers)) {
                log.Line("Steam Link marker analysis for this run only. Separate output targets per eye="+
                    std::to_string(markers.targets.size()/2)+", 1728-square draws L="+
                    std::to_string(markers.sideDraws[0])+" R="+std::to_string(markers.sideDraws[1]));
            }
            log.Line("Live stereo assignment unresolved. Keep automatic scaling off for this test.");
        }
        log.Line("Headset visibility requires your observation. A submission count cannot confirm it.");
    }
    if (result==0) vr.Snapshot(log,"end");
    vr.Close();
    if (result) log.Line("Check stopped early.");
    else if (plain) log.Line("Plain scene complete. SteamVR is left running.");
    else if (control.jobs==control.startJobs || control.pairTicks<3)
        log.Line("Scene complete. VRUpscale stereo check INCONCLUSIVE. SteamVR is left running.");
    else log.Line("Check complete. Both inputs measured. Confirm the grid in each eye. SteamVR is left running.");
    return result;
}
} // namespace check

int wmain(int argc,wchar_t **argv)
{
    setvbuf(stdout,nullptr,_IONBF,0);
    if (argc==2 && !wcscmp(argv[1],L"--offline")) return check::Offline(true);
    if (argc==2 && !wcscmp(argv[1],L"--offline-gpu")) return check::Offline(false);
    if (argc==2 && !wcscmp(argv[1],L"--probe")) return check::Probe();
    bool plain=argc==2 && !wcscmp(argv[1],L"--plain");
    if (argc!=1 && !plain) { puts("StereoCheck.exe [--probe | --plain | --offline | --offline-gpu]"); return 2; }
    HANDLE owner=CreateMutexW(nullptr,TRUE,L"Local\\VRUpscaleNext.controller");
    if (!owner || GetLastError()==ERROR_ALREADY_EXISTS) {
        puts("Close VRUpscale or the previous check first. No settings changed.");
        if (owner) CloseHandle(owner);
        return 2;
    }
    SetConsoleCtrlHandler(check::Stop,TRUE);
    check::RunLog log;
    int result=check::Run(plain,log);
    if (result!=2) log.Save();
    ReleaseMutex(owner); CloseHandle(owner);
    return result;
}
