// Standalone stereo check. No profile writes, SteamVR settings writes,
// game attachments, dashboard overlays, or automatic runtime launch.
#include "core.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <sstream>
#include <cstdio>
#include "../src/settings.h"
#include "../src/utc.h"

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
#include "check_fsr.h"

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
        const vu::UtcStamp saved;
        const auto &t=saved.time;
        const auto path=app::DataDir()+app::Fmt(L"\\stereo-%04u%02u%02u-%02u%02u%02u-%03uZ.txt",
            t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
        FILE *f=_wfopen(path.c_str(),L"wbx");
        if (!f) { puts("Could not save session notes."); return; }
        auto body=std::string("Saved ")+saved.iso+"\n"+text.str();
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
    FsrScene fsr;
    if (!fsr.Open(gpu,769,755)) { puts("FAIL FSR 1 resources"); return 1; }
    for (int p:{0,1}) for (bool grid:{true,false}) {
        for (int e:{1,0}) {
            auto &eye=fsr.eyes[e];
            gpu.Draw(eye.input[p],roomHead,optics[e],e);
            fsr.Dispatch(gpu,e,p,grid?0.f:.3f,grid);
            if (!gpu.VerifyOffline(eye.output,center[e],grid)) {
                printf("FAIL FSR 1 readback preset=%d eye=%d grid=%d\n",p,e,grid);
                return 1;
            }
        }
        if (fabs(center[0]-center[1]-separation)>.002) { puts("FAIL FSR 1 disparity"); return 1; }
    }
    puts("PASS FSR 1 1.30x and 1.50x, odd output, reversed eyes, grid, RCAS and disparity");
    FsrScene comparison;
    if (!comparison.Open(gpu,1024,1024,true,true)) return 1;
    for (int p:{0,1}) for (bool raw:{true,false}) {
        for (int e:{1,0}) {
            auto &eye=comparison.eyes[e];
            if (eye.input[p].w!=(p?256u:512u)) return 1;
            gpu.Draw(eye.input[p],roomHead,optics[e],e,raw?-1.f:1.f);
            comparison.Dispatch(gpu,e,p,raw?0.f:.3f,false,raw);
            if (!gpu.VerifyOffline(eye.output,center[e],false,raw?(p?4:2):1)) {
                printf("FAIL comparison preset=%d eye=%d raw=%d\n",p,e,raw);
                return 1;
            }
        }
        if (fabs(center[0]-center[1]-separation)>.004) return 1;
    }
    puts("PASS point sampling and FSR 1 at 2x and 4x with separate eyes");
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
    bool enabled=false, tracing=false, fitStream=false;
    VuSettings requested{};
    unsigned active[2]{},paired[2]{};
    int scale=-1;
    DWORD sent=0;
    bool Connect() {
        VuStatus s{};
        if (!channel.Open() || !channel.ReadStatus(s) || !app::StatusIsLive(s) ||
            strcmp(s.version,VU_APP_VERSION) || !s.hooksInstalled || s.current.enabled || s.traceLeft) return false;
        pid=s.pid;
        startJobs=jobs=s.spatial;
        return true;
    }
    void Enable(bool on,int preset=-1,bool grid=true,UINT width=0,UINT height=0) {
        if (on==enabled && (!on || (scale==preset && requested.tint==grid))) return;
        scale=preset;
        auto s=app::DefaultSettings();
        s.automatic=s.hotkeys=s.patch=s.pixelPercent=s.fxaa=0;
        s.mode=kVuModeFsr; s.upscaleFactor=1; s.sharpness=0;
        if (on) {
            s.scenePid=GetCurrentProcessId(); s.sceneTag=tag;
            s.enabled=1; s.tint=grid;
            s.referenceW=s.referenceH=nativeSide;
            if (scale>=0) {
                s.fitStream=fitStream;
                s.upscaleFactor=kVuScaleFactor[scale+1];
                s.temporalArea=s.sharpArea=1;
                s.sharpness=grid?0.f:.30f;
                s.targetW=width; s.targetH=height;
                s.minWidth=s.referenceW=FsrScene::Reduced(width,scale);
                s.minHeight=s.referenceH=FsrScene::Reduced(height,scale);
            }
        }
        requested=s;
        channel.Pulse();
        seq=channel.SendSettings(s);
        sent=GetTickCount(); enabled=on;
        if (on && !tracing) { channel.SendCommand(kVuCmdTrace,scale<0?12:19); tracing=true; }
    }
    bool Tick(RunLog &log,DWORD elapsed) {
        channel.Pulse();
        VuStatus s{};
        if (!channel.ReadStatus(s) || s.pid!=pid || GetTickCount()-s.tick>1750) return false;
        if (seq && s.appliedSeq!=seq) return GetTickCount()-sent<1500;
        if (!!s.current.enabled!=enabled ||
            (enabled && (s.current.scenePid!=GetCurrentProcessId() || s.current.sceneTag!=tag ||
                         s.current.fitStream!=requested.fitStream || s.current.tint!=requested.tint || s.current.upscaleFactor!=requested.upscaleFactor ||
                         s.current.mode!=kVuModeFsr || s.current.sharpness!=requested.sharpness ||
                         s.current.temporalArea!=requested.temporalArea))) return false;
        if (!enabled || s.tick==lastTick) return true;
        lastTick=s.tick;
        const bool ran=s.spatial!=jobs;
        jobs=s.spatial;
        const auto &l=s.eyes[0],&r=s.eyes[1];
        if (scale>=0) {
            // A recent matching bind plus job activity is useful even for ambiguous
            // full targets. Neither the texture table nor its counts can prove stereo.
            const auto &a=requested;
            const auto t=app::RecentProxy(s,GetTickCount());
            if (ran && !a.tint && t && t->w==a.referenceW && t->h==a.referenceH &&
                t->outW==a.targetW && t->outH==a.targetH) {
                ++active[scale];
                if (s.pairSamples && l.layout && l.layout==r.layout &&
                    l.w==a.referenceW && r.w==l.w && l.h==a.referenceH && r.h==l.h &&
                    l.outW==a.targetW && r.outW==l.outW && l.outH==a.targetH && r.outH==l.outH &&
                    s.tick-l.tick<=700 && s.tick-r.tick<=700 && abs(int32_t(l.tick-r.tick))<120) ++paired[scale];
            }
        } else if (elapsed>=asymmetricEnd+800) {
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

enum class Mode { Native, Plain, SceneFsr, Compare, ProxyFsr };
static int Run(Mode mode,RunLog &log)
{
    const bool compare=mode==Mode::Compare;
    const bool plain=mode==Mode::Plain, localFsr=compare || mode==Mode::SceneFsr, proxyFsr=mode==Mode::ProxyFsr;
    const bool proxy=!plain && !localFsr, sweep=proxyFsr || localFsr;
    log.Line("VRUpscale Next " VU_APP_VERSION "  |  Stereo Check");
    if (!app::IsSteamVRRunning()) { log.Line("Connect the headset and start SteamVR first. No game required."); return 2; }
    if (GetFileAttributesW((app::DataDir(false)+L"\\resolution.pending").c_str())!=INVALID_FILE_ATTRIBUTES) {
        log.Line("Pending resolution restore. Close the controller and restore the original settings first."); return 2;
    }
    Runtime vr;
    Renderer gpu;
    Surface target[2][2];
    FsrScene fsr;
    FsrTimer timer;
    UINT w=0,h=0;
    Optics optics[2];
    Control control;
    CheckTraceWindow trace;
    app::Channel monitor;
    auto idle=[&]() {
        if (!localFsr || !monitor.Open()) return !monitor.LayoutMismatch();
        VuStatus s{};
        return monitor.ReadStatus(s) && !s.current.enabled;
    };
    if (!idle()) { log.Line("Cannot confirm proxy passthrough. Close VRUpscale and retry."); return 2; }
    if (proxy && !control.Connect()) {
        log.Line("Matching idle " VU_APP_VERSION " proxy unavailable. Check installation, close VRUpscale and wait for any active trace to finish.");
        return 2;
    }
    if (!vr.Load() || !vr.Open(false,log)) { log.Line("Cannot connect to the running OpenVR runtime."); return 2; }
    vr.Snapshot(log,"before");
    if (!vr.EmptyOrHome()) { log.Line("Another scene is active. Close the game first."); return 2; }
    if (vr.Mirror()!=0) { log.Line("Close SteamVR VR View first. Could not confirm a closed mirror."); return 2; }
    if (vr.Quitting() || Interrupted()) return 3;
    vr.Close();
    if (!vr.Open(true,log)) { log.Line("OpenVR scene or compositor interface unavailable."); return 2; }
    int32_t adapter=-1;
    vr.sys->GetDXGIOutputInfo(&adapter);
    if (adapter<0 || !gpu.Open(adapter,false)) { log.Line("Could not open SteamVR's D3D11 adapter."); return 2; }
    if (sweep) {
        if (localFsr) timer.Open(gpu.device.Get());
        vr.sys->GetRecommendedRenderTargetSize(&w,&h);
        if (w<256 || h<256 || w>4096 || h>4096 || !fsr.Open(gpu,w,h,localFsr,compare)) {
            log.Line("Cannot allocate FSR 1 targets at the recommended size (256 to 4096 per axis).");
            return 2;
        }
    }
    for (int i=0;i<2;++i) {
        auto &o=optics[i];
        o.eye=vr.sys->GetEyeToHeadTransform((EVREye)i);
        vr.sys->GetProjectionRaw((EVREye)i,&o.left,&o.right,&o.top,&o.bottom);
        if (!o.Valid()) { log.Line("Invalid headset projection."); return 2; }
        UINT marker=i?1584:1488;
        if (!sweep && (!gpu.Make(target[0][i],marker,marker) || !gpu.Make(target[1][i],nativeSide,nativeSide))) {
            log.Line("Could not allocate the stereo targets."); return 2;
        }
    }
    log.Line(localFsr ? "Scene-side Full Frame FSR 1 before OpenVR Submit. No proxy activation or resolution changes." :
             proxyFsr ? "Compositor Full Frame FSR 1. Only this scene renders smaller. No SteamVR scale changes." :
             plain ? "Plain rendering only. No controller writes." :
             "Look at the target. Clear for 3 s, yellow box and cyan grid for 19 s, then clear for 3 s.");
    log.Line("Close the dashboard and look forward. Esc ends only this check.");
    if (compare) log.Line("Native, 2x, 4x stress test, Native. Orange bar = nearest, green = FSR 1 + RCAS 0.30.");
    else if (sweep) log.Line("Native, 1.30x, 1.50x, Native. Each FSR phase starts with a 3 s grid, then clean RCAS 0.30.");
    else log.Line("Input markers L=1488 R=1584, then both 1728. Scale stays at 1.00x.");
    vr.Snapshot(log,"scene");
    const auto route=vr.Route();
    const bool link=route=="Steam Link";
    control.fitStream=proxyFsr && (link || route=="PICO Connect");
    if (control.fitStream) log.Line("Stream fit enabled. FSR works at the target size and returns the submitted dimensions.");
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
    unsigned pairs[2]{}, rawPairs[2]{};
    const char *labels[2]={compare?"2.00x":"1.30x",compare?"4.00x":"1.50x"};
    int lastPhase=-1;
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
            if (vr.Mirror()!=0) { log.Line("VR View opened or unavailable. Stopping to protect the measurement."); break; }
            if (vr.Route()!=route) { log.Line("Streaming route changed. Stopping."); break; }
            if (!idle()) { log.Line("Proxy passthrough lost. Stopping."); break; }
            if (proxy && !control.Tick(log,submitted?now-start:0)) { log.Line("Proxy status changed or stopped responding."); break; }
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
        if (mode==Mode::Native && control.enabled!=(elapsed>=warmup && elapsed<gridEnd)) {
            if (vr.apps->GetCurrentSceneProcessId()!=GetCurrentProcessId() || vr.overlay->IsDashboardVisible()) break;
            if (link && elapsed<gridEnd) trace.Start(app::DataDir(false)+L"\\frames.jsonl",GetTickCount());
            control.Enable(elapsed<gridEnd);
            log.Line(control.enabled?"Native diagnostic grid requested.":"Passthrough requested.");
        }
        auto head=Multiply(anchor,pose.mDeviceToAbsoluteTracking);
        auto &eyes=target[elapsed<asymmetricEnd?0:1];
        const int phase=elapsed<warmup?0:elapsed<(compare?7000u:6000u)?1:elapsed<12000?2:
                        elapsed<(compare?16000u:15000u)?3:elapsed<gridEnd?4:5;
        const int preset=phase>=3?1:0;
        const bool reduced=sweep && phase>0 && phase<5;
        const bool raw=compare && (phase==1 || phase==3);
        const bool grid=!compare && (phase==1 || phase==3);
        if (sweep && lastPhase!=phase) {
            if (proxyFsr) {
                if (vr.apps->GetCurrentSceneProcessId()!=GetCurrentProcessId() || vr.overlay->IsDashboardVisible() ||
                    vr.Route()!=route || vr.Mirror()!=0) break;
                control.Enable(reduced,reduced?preset:-1,grid,w,h);
            }
            const auto &s=reduced?fsr.eyes[0].input[preset]:fsr.eyes[0].output;
            std::ostringstream line;
            line<<"ms="<<elapsed<<" "<<(reduced?labels[preset]:"Native")
                <<(compare && reduced?(raw?" nearest":" FSR 1"):"")
                <<" L/R render="<<s.w<<"x"<<s.h<<(proxyFsr?" FSR work=":" submit=")<<w<<"x"<<h
                <<" grid="<<grid<<" RCAS="<<(reduced && !grid && !raw?.30:0.);
            log.Line(line.str());
            lastPhase=phase;
        }
        for (int e=0;e<2;++e) {
            auto &dst=sweep?fsr.eyes[e].output:eyes[e];
            gpu.Draw(reduced?fsr.eyes[e].input[preset]:dst,head,optics[e],e,compare && reduced?(raw?-1.f:1.f):0.f);
        }
        if (reduced && localFsr) {
            const bool timed=!grid && !raw && timer.Begin(gpu.ctx.Get(),preset);
            for (int e=0;e<2;++e) fsr.Dispatch(gpu,e,preset,grid || raw?0.f:.30f,grid,raw);
            if (timed) timer.End(gpu.ctx.Get());
        }
        for (int e=0;e<2;++e) {
            auto &dst=proxyFsr && reduced?fsr.eyes[e].input[preset]:sweep?fsr.eyes[e].output:eyes[e];
            Texture_t texture{dst.texture.Get(),ETextureType_TextureType_DirectX,EColorSpace_ColorSpace_Gamma};
            err=vr.comp->Submit((EVREye)e,&texture,nullptr,EVRSubmitFlags_Submit_Default);
            if (err) break;
        }
        gpu.ctx->Flush();
        if (err) { log.Line("OpenVR submission failed with code "+std::to_string((int)err)); break; }
        ++submitted;
        if (raw) ++rawPairs[preset];
        else if (reduced) ++pairs[preset];
    }
    bool stopped=control.StopAndConfirm();
    if (!stopped) { log.Line("Could not confirm passthrough. Controller heartbeat stopped."); result=4; }
    log.Line("Submitted stereo frames="+std::to_string(submitted));
    if (localFsr) {
        if (compare) {
            log.Line("Nearest stereo submissions 2.00x="+std::to_string(rawPairs[0])+" 4.00x="+std::to_string(rawPairs[1]));
            if (!result && (!rawPairs[0] || !rawPairs[1])) result=4;
        }
        log.Line(std::string("Scene-side FSR 1 stereo submissions ")+labels[0]+"="+std::to_string(pairs[0])+
                 " "+labels[1]+"="+std::to_string(pairs[1]));
        for (int p:{0,1}) {
            std::ostringstream line;
            line<<labels[p]<<" FSR 1 + RCAS paired GPU samples="<<timer.count[p]<<" mean_ms=";
            if (timer.count[p]) line<<timer.ms[p]/timer.count[p]; else line<<"N/A";
            log.Line(line.str());
        }
        if (!result && (!pairs[0] || !pairs[1] || lastPhase!=5 || FAILED(gpu.device->GetDeviceRemovedReason()))) result=4;
    }
    if (proxyFsr) {
        for (int p:{0,1}) {
            log.Line(std::string(p?"1.50x":"1.30x")+" matching proxy snapshots with job activity="+
                     std::to_string(control.active[p])+" paired="+std::to_string(control.paired[p]));
        }
    } else if (proxy) {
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
    else if (compare) log.Line("Comparison complete. Check orange then green twice in both eyes and return to Native.");
    else if (localFsr) log.Line("Scene-side FSR 1 complete. Confirm both grid intervals in each eye. Game proxy routing untested.");
    else if (proxyFsr) log.Line(control.paired[0]>=3 && control.paired[1]>=3 ?
        "Both FSR 1 scales measured. Confirm both grid intervals in each eye." :
        "FSR 1 proxy stereo INCONCLUSIVE. Keep automatic scaling off. Verify both grid intervals in each eye.");
    else if (plain) log.Line("Plain scene complete. SteamVR is left running.");
    else if (control.jobs==control.startJobs || control.pairTicks<3 || !control.peakPairs)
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
    auto mode=check::Mode::Native;
    if (argc==2 && !wcscmp(argv[1],L"--plain")) mode=check::Mode::Plain;
    else if (argc==2 && !wcscmp(argv[1],L"--fsr")) mode=check::Mode::SceneFsr;
    else if (argc==2 && !wcscmp(argv[1],L"--compare")) mode=check::Mode::Compare;
    else if (argc==2 && !wcscmp(argv[1],L"--proxy-fsr")) mode=check::Mode::ProxyFsr;
    else if (argc!=1) { puts("StereoCheck.exe [--probe | --plain | --fsr | --compare | --proxy-fsr | --offline | --offline-gpu]"); return 2; }
    HANDLE owner=CreateMutexW(nullptr,TRUE,L"Local\\VRUpscaleNext.controller");
    if (!owner || GetLastError()==ERROR_ALREADY_EXISTS) {
        puts("Close VRUpscale or the previous check first. No settings changed.");
        if (owner) CloseHandle(owner);
        return 2;
    }
    SetConsoleCtrlHandler(check::Stop,TRUE);
    check::RunLog log;
    int result=check::Run(mode,log);
    if (result!=2) log.Save();
    ReleaseMutex(owner); CloseHandle(owner);
    return result;
}
