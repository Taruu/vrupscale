// Real D3D11 cross-device presentation tests. No OpenVR runtime or PICO DLL.
#include "pico_provider.hpp"
#include "../src/utc.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <map>
#include <memory>

namespace {
using namespace pico_fsr;
int checks=0;
void Require(bool ok,const char* why,int line) {
    if (!ok) {
        std::fprintf(stderr,"%s FAIL line %d: %s\n",vu::UtcStamp{}.iso,line,why);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(x) Require(bool(x),#x,__LINE__)

struct Reader final:Control {
    VuShared state{};
    Report latest{};
    bool games=false;
    Reader() {
        state.magic=kVuMagic; state.layout=kVuLayout; state.size=sizeof(state);
        state.statusSeq=state.settingsSeq=2; state.status.appliedSeq=2;
        state.status.pid=99; state.status.hooksInstalled=1;
        std::strcpy(state.status.version,VU_VERSION_STR);
        auto &c=state.status.current;
        c.scenePid=17; c.sceneTag=checkTag; c.enabled=c.fitStream=1;
        c.mode=kVuModeFsr; c.temporalArea=c.sharpArea=1;
        c.upscaleFactor=2; c.referenceW=c.referenceH=256;
        c.sharpness=.30f;
        state.status.tick=7000; state.heartbeat=7050;
    }
    Request Get() override { return ReadRequest(&state,7100,games); }
    void Observe(const Report &r) override { latest=r; }
    bool Is(const char *s) const {return !std::strcmp(s,latest.state);}
};
void CheckControl() {
    Reader reader;
    auto &v=reader.state;
    auto &c=v.status.current;
    CHECK(reader.Get().pid==17);
    CHECK(!ReadRequest(nullptr,7000,true).pid);
    CHECK(!ReadRequest(&v,8600,true).pid);
    ++v.settingsSeq; CHECK(!reader.Get().pid); --v.settingsSeq;
    ++v.statusSeq; CHECK(!reader.Get().pid); --v.statusSeq;
    ++v.status.appliedSeq; CHECK(!reader.Get().pid); --v.status.appliedSeq;
    ++v.layout; CHECK(!reader.Get().pid); --v.layout;
    c.enabled=0; CHECK(!reader.Get().pid); c.enabled=1;
    c.sceneTag=23; CHECK(!reader.Get().pid);
    CHECK(!std::strcmp(reader.Get().inactive,"standalone-only"));
    reader.games=true; CHECK(reader.Get().pid==17);
    c.mode=kVuModeBilinear; CHECK(!reader.Get().pid); c.mode=kVuModeFsr;
    c.fxaa=2; CHECK(!reader.Get().pid && !std::strcmp(reader.Get().inactive,"fxaa-enabled")); c.fxaa=0;
    c.temporalArea=.5f; CHECK(!reader.Get().pid && !std::strcmp(reader.Get().inactive,"needs-full-frame")); c.temporalArea=1;
    c.upscaleFactor=1; CHECK(!reader.Get().pid && !std::strcmp(reader.Get().inactive,"factor-range")); c.upscaleFactor=2;
    CHECK(reader.Get().factor==2);
}

struct Driver final:Direct {
    struct Entry {
        Texture tex;
        uint32_t owner=0;
        Handle first=0;
        int index=0;
    };
    vu::Ref<ID3D11Device> dev;
    vu::Ref<ID3D11DeviceContext> ctx;
    vu::Ref<IDXGIKeyedMutex> gate;
    Texture sync;
    Handle token=0;
    std::map<Handle,Entry> images;
    struct Layer { Eye eyes[2]; };
    std::vector<Layer> active, presented;
    unsigned presents=0,rotations=0,post=0,destructions=0;
    bool failNext=false;
    Driver() {
        const D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&level,1,D3D11_SDK_VERSION,
            dev.Put(),nullptr,ctx.Put())));
        token=Make(8,8,DXGI_FORMAT_R8G8B8A8_UNORM,sync,true);
        CHECK(SUCCEEDED(sync->QueryInterface(IID_PPV_ARGS(gate.Put()))));
    }
    Handle Make(UINT w,UINT h,DXGI_FORMAT format,Texture &out,bool keyed=false) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h; d.Format=format;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=keyed?D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX:D3D11_RESOURCE_MISC_SHARED;
        CHECK(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,out.Put())));
        vu::Ref<IDXGIResource> dx;
        CHECK(SUCCEEDED(out->QueryInterface(IID_PPV_ARGS(dx.Put()))));
        HANDLE hnd=nullptr;
        CHECK(SUCCEEDED(dx->GetSharedHandle(&hnd)) && hnd);
        return Handle(uintptr_t(hnd));
    }
    void CreateSwapTextureSet(uint32_t pid,const Desc *d,Set *out) override {
        *out={};
        if (failNext) { failNext=false; return; }
        for (int i=0;i<3;++i) {
            Entry e{};
            auto h=Make(d->nWidth,d->nHeight,DXGI_FORMAT(d->nFormat),e.tex);
            out->rSharedTextureHandles[i]=h;
            e.owner=pid; e.first=out->rSharedTextureHandles[0]; e.index=i;
            CHECK(images.emplace(h,e).second);
        }
    }
    void DestroySwapTextureSet(Handle h) override {
        ++destructions;
        CHECK(images.count(h));
        const auto first=images.at(h).first;
        for (auto it=images.begin();it!=images.end();)
            if (it->second.first==first) it=images.erase(it); else ++it;
    }
    void DestroyAllSwapTextureSets(uint32_t pid) override {
        for (auto it=images.begin();it!=images.end();)
            if (it->second.owner==pid) it=images.erase(it); else ++it;
    }
    void GetNextSwapTextureSetIndex(Handle h[2],uint32_t (*idx)[2]) override {
        ++rotations;
        for (int i=0;i<2;++i) (*idx)[i]=(images.at(h[i]).index+1)%3;
    }
    void SubmitLayer(const Eye (&views)[2]) override {
        active.push_back({{views[0],views[1]}});
    }
    void Present(Handle syncHandle) override {
        if (syncHandle==token) CHECK(gate->AcquireSync(0,200)==S_OK);
        ++presents;
        presented=active; active.clear();
        if (syncHandle==token) CHECK(gate->ReleaseSync(0)==S_OK);
    }
    void PostPresent(const Throttling_t *) override { ++post; }
    void GetFrameTiming(vr::DriverDirectMode_FrameTiming *t) override { t->m_nNumFramePresents=presents; }
    void Fill(Handle h,UINT x0,UINT y0,UINT side,uint32_t color) {
        auto tex=images.at(h).tex.Get();
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        std::vector<uint32_t> pixels(size_t(d.Width)*d.Height,0xffff00ffu);
        for (UINT y=y0;y<side+y0;++y) for (UINT x=x0;x<side+x0;++x) pixels[y*d.Width+x]=color;
        ctx->UpdateSubresource(tex,0,nullptr,pixels.data(),4*d.Width,0);
    }
    uint32_t Read(Handle h,UINT x,UINT y,UINT expectSize) {
        auto tex=images.at(h).tex.Get();
        D3D11_TEXTURE2D_DESC d{}; tex->GetDesc(&d);
        CHECK(d.Width==expectSize && d.Height==expectSize && x<d.Width && y<d.Height);
        d.Width=d.Height=1; d.Usage=D3D11_USAGE_STAGING;
        d.BindFlags=d.MiscFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Texture read;
        CHECK(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,read.Put())));
        D3D11_BOX box{x,y,0,x+1,y+1,1};
        ctx->CopySubresourceRegion(read.Get(),0,0,0,0,tex,0,&box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CHECK(SUCCEEDED(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped)));
        auto p=*(uint32_t*)mapped.pData;
        ctx->Unmap(read.Get(),0);
        return p;
    }
};
struct Device final:vr::ITrackedDeviceServerDriver {
    Driver direct;
    int activations=0,stops=0,standby=0;
    vr::EVRInitError Activate(uint32_t) override { ++activations; return vr::VRInitError_None; }
    void Deactivate() override { ++stops; }
    void EnterStandby() override { ++standby; }
    void *GetComponent(const char *v) override {
        if (!std::strcmp(v,vr::IVRDriverDirectModeComponent_Version)) return static_cast<Direct*>(&direct);
        return this; // sentinel for other components
    }
    void DebugRequest(const char *,char *response,uint32_t n) override { if(n) response[0]='X'; }
    vr::DriverPose_t *GetPose(vr::DriverPose_t *p) override {
        *p={};
        p->poseTimeOffset=.125;
        p->vecPosition[2]=3.5;
        p->deviceIsConnected=true;
        return p;
    }
};
struct Runtime final:vr::IVRServerDriverHost,vr::IVRDriverContext {
    vr::ITrackedDeviceServerDriver *head=nullptr,*hand=nullptr;
    unsigned events=0;
    void *GetGenericInterface(const char *name,vr::EVRInitError *e) override {
        if (e) *e=vr::VRInitError_None;
        if (!std::strcmp(name,vr::IVRServerDriverHost_Version)) return static_cast<vr::IVRServerDriverHost*>(this);
        return &events;
    }
    vr::DriverHandle_t GetDriverHandle() override { return 73; }
    bool TrackedDeviceAdded(const char *,vr::ETrackedDeviceClass c,vr::ITrackedDeviceServerDriver *d) override {
        if (c==vr::TrackedDeviceClass_HMD) head=d; else hand=d;
        return true;
    }
    void TrackedDevicePoseUpdated(uint32_t,const vr::DriverPose_t &,uint32_t) override { ++events; }
    void VsyncEvent(double) override { ++events; }
    void VendorSpecificEvent(uint32_t,vr::EVREventType,const vr::VREvent_Data_t &,double) override { ++events; }
    bool IsExiting() override { return true; }
    bool PollNextEvent(vr::VREvent_t *,uint32_t) override { return false; }
    void GetRawTrackedDevicePoses(float,vr::TrackedDevicePose_t *,uint32_t) override {}
    void RequestRestart(const char *,const char *,const char *,const char *) override {}
    uint32_t GetFrameTimings(vr::Compositor_FrameTiming *,uint32_t) override { return 7; }
    void SetDisplayEyeToHead(uint32_t,const vr::HmdMatrix34_t &,const vr::HmdMatrix34_t &) override {}
    void SetDisplayProjectionRaw(uint32_t,const vr::HmdRect2_t &,const vr::HmdRect2_t &) override {}
    void SetRecommendedRenderTargetSize(uint32_t,uint32_t,uint32_t) override {}
};
struct Native final:vr::IServerTrackedDeviceProvider {
    Device device;
    vr::IVRServerDriverHost *host=nullptr;
    unsigned cleanup=0,frames=0;
    vr::EVRInitError Init(vr::IVRDriverContext *ctx) override {
        CHECK(ctx->GetDriverHandle()==73);
        host=static_cast<vr::IVRServerDriverHost*>(ctx->GetGenericInterface(vr::IVRServerDriverHost_Version));
        CHECK(host && host->IsExiting() && host->GetFrameTimings(nullptr,0)==7);
        CHECK(host->TrackedDeviceAdded("HMD",vr::TrackedDeviceClass_HMD,&device));
        CHECK(host->TrackedDeviceAdded("controller",vr::TrackedDeviceClass_Controller,&device));
        host->VsyncEvent(0);
        return vr::VRInitError_None;
    }
    void Cleanup() override { ++cleanup; }
    const char *const *GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
    void RunFrame() override { ++frames; }
    bool ShouldBlockStandbyMode() override { return false; }
    void EnterStandby() override {}
    void LeaveStandby() override {}
};
void TestProvider() {
    Reader reader;
    Native vendor;
    Runtime runtime;
    Provider proxy(vendor,reader);
    CHECK(proxy.GetInterfaceVersions()==vendor.GetInterfaceVersions());
    CHECK(proxy.Init(nullptr)==vr::VRInitError_Driver_Failed);
    CHECK(proxy.Init(&runtime)==vr::VRInitError_None);
    CHECK(runtime.head && runtime.head!=&vendor.device && runtime.hand==&vendor.device && runtime.events==1);
    CHECK(runtime.head->Activate(0)==vr::VRInitError_None && vendor.device.activations==1);
    struct PaddedPose {
        uint64_t before=123;
        vr::DriverPose_t value{};
        uint64_t after=456;
    } pose;
    CHECK(runtime.head->GetPose(&pose.value)==&pose.value);
    CHECK(pose.value.poseTimeOffset==.125 && pose.value.vecPosition[2]==3.5 && pose.value.deviceIsConnected);
    CHECK(pose.before==123 && pose.after==456);
    CHECK(runtime.head->GetComponent("IVRDisplayComponent_002")==&vendor.device);
    CHECK(runtime.head->GetComponent("IVRDriverDirectModeComponent_009")==&vendor.device);
    auto direct=static_cast<Direct*>(runtime.head->GetComponent(vr::IVRDriverDirectModeComponent_Version));
    CHECK(direct && direct!=&vendor.device.direct);
    CHECK(runtime.head->GetComponent(vr::IVRDriverDirectModeComponent_Version)==direct);
    Eye empty[2]{};
    direct->SubmitLayer(empty); direct->Present(vendor.device.direct.token);
    CHECK(vendor.device.direct.presents==1 && reader.latest.presents==1);
    runtime.head->EnterStandby(); CHECK(vendor.device.standby==1);
    runtime.head->Deactivate(); CHECK(vendor.device.stops==1);
    proxy.RunFrame(); CHECK(vendor.frames==1);
    proxy.Cleanup(); proxy.Cleanup(); CHECK(vendor.cleanup==1);
    std::printf("%s PASS public OpenVR provider, HMD only, other components and host callbacks preserved\n",vu::UtcStamp{}.iso);
}

void Test() {
    Driver vendor;
    Reader reader;
    auto &config=reader.state.status.current;
    Filter filter(vendor,reader);
    Set sets[2]{};
    const Desc d{512,512,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,1};
    for (auto &s:sets) filter.CreateSwapTextureSet(config.scenePid,&d,&s);
    Eye views[2]{}, overlay[2]{};
    for (int i=0;i<2;++i) {
        views[i].hTexture=sets[i].rSharedTextureHandles[0];
        views[i].bounds={0,0,.5f,.5f};
        views[i].mHmdPose.m[0][3]=i?.032f:-.032f;
        views[i].mProjection.m[0][2]=i?.2f:-.2f;
    }
    auto original=[&](size_t pos=0) {
        CHECK(vendor.presented.size()>pos);
        const auto &queued=vendor.presented[pos];
        for (int i=0;i<2;++i) {
            CHECK(queued.eyes[i].hTexture==views[i].hTexture);
            CHECK(queued.eyes[i].bounds.uMax==views[i].bounds.uMax);
        }
    };
    auto frame=[&]() { filter.SubmitLayer(views); filter.Present(vendor.token); };
    config.enabled=0; frame(); original();
    CHECK(reader.Is("idle") && vendor.images.size()==6); config.enabled=1;
    auto right=views[1];
    views[1].hTexture=0; frame(); original(); views[1]=right;
    CHECK(reader.Is("no-scene-pair") && reader.latest.ownedEyes==1 && reader.latest.layers==1);
    views[1].hTexture=sets[0].rSharedTextureHandles[1]; frame(); original(); views[1]=right;
    CHECK(reader.Is("shared-set") && reader.latest.ownedEyes==2);
    views[1].hDepthTexture=9; frame(); original(); CHECK(reader.Is("depth")); views[1]=right;
    config.scenePid=13; frame(); original(); config.scenePid=17;
    CHECK(reader.Is("no-scene-pair") && reader.latest.ownedEyes==0);
    config.referenceW=600; frame(); original(); CHECK(reader.Is("input-size")); config.referenceW=256;
    CHECK(reader.latest.expectedW==600 && reader.latest.iw==256 && reader.latest.format==d.nFormat);
    filter.SubmitLayer(views); filter.SubmitLayer(views); filter.Present(vendor.token);
    original(0); original(1); CHECK(reader.Is("ambiguous"));
    filter.SubmitLayer(views); config.enabled=0; filter.Present(vendor.token);
    original(); CHECK(reader.Is("request-changed")); config.enabled=1;
    filter.SubmitLayer(views); filter.Present(0);
    original(); CHECK(reader.Is("no-keyed-sync"));
    vendor.failNext=true;
    frame(); original();
    if (!reader.Is("create-output")) std::fprintf(stderr,"unexpected: %s\n",reader.latest.state);
    CHECK(reader.Is("create-output") && vendor.images.size()==6);
    Texture busy;
    auto busyToken=vendor.Make(8,8,DXGI_FORMAT_R8G8B8A8_UNORM,busy,true);
    vu::Ref<IDXGIKeyedMutex> held;
    CHECK(SUCCEEDED(busy->QueryInterface(IID_PPV_ARGS(held.Put()))));
    CHECK(held->AcquireSync(0,200)==S_OK);
    filter.SubmitLayer(views); filter.Present(busyToken);
    original(); CHECK(reader.Is("sync-busy"));
    CHECK(held->ReleaseSync(0)==S_OK);
    CHECK(reader.latest.pairs==0);
    std::printf("%s PASS inactive, partial, depth, ownership, stale control, ambiguous layers, missing or busy sync and failed allocation\n",vu::UtcStamp{}.iso);
    uint32_t colors[2]={0xff00ff00u,0xff0000ffu};
    for (int n=0;n<9;++n) {
        const int offset=n%2?256:0;
        config.tint=n==5;
        if (n==3) config.upscaleFactor=1.5f;
        if (n==6) config.upscaleFactor=2.f;
        const UINT output=n>=3 && n<6?384:512;
        if (n%2) std::swap(colors[0],colors[1]);
        CHECK(vendor.gate->AcquireSync(0,200)==S_OK);
        for (int eye=0;eye<2;++eye) {
            views[eye].hTexture=sets[eye].rSharedTextureHandles[n%3];
            const float p=float(offset)/512;
            views[eye].bounds={p,p+.5f,p+.5f,p};
            vendor.Fill(views[eye].hTexture,offset,offset,256,colors[eye]);
        }
        vendor.ctx->Flush();
        CHECK(vendor.gate->ReleaseSync(0)==S_OK);
        filter.SubmitLayer(overlay); filter.SubmitLayer(views); filter.SubmitLayer(overlay);
        filter.Present(vendor.token);
        if (!reader.Is("processed")) std::fprintf(stderr,"unexpected: %s\n",reader.latest.state);
        CHECK(reader.Is("processed") && reader.latest.pairs==unsigned(n+1));
        CHECK(reader.latest.ow==output && reader.latest.oh==output && reader.latest.grid==bool(config.tint));
        CHECK(vendor.images.size()==12 && vendor.presented.size()==3);
        CHECK(reader.latest.layers==3 && reader.latest.ownedEyes==2 && reader.latest.samples==1);
        CHECK(!vendor.presented[0].eyes[0].hTexture && !vendor.presented[2].eyes[1].hTexture);
        for (int eye=0;eye<2;++eye) {
            auto &out=vendor.presented[1].eyes[eye];
            CHECK(out.hTexture!=views[eye].hTexture);
            CHECK(out.bounds.uMin==0 && out.bounds.vMin==1 && out.bounds.uMax==1 && out.bounds.vMax==0);
            CHECK(out.mHmdPose.m[0][3]==views[eye].mHmdPose.m[0][3]);
            CHECK(out.mProjection.m[0][2]==views[eye].mProjection.m[0][2]);
            CHECK(vendor.images.at(out.hTexture).index==n%3);
            if (!config.tint) {
                CHECK(vendor.Read(out.hTexture,0,0,output)==colors[eye]);
                CHECK(vendor.Read(out.hTexture,output-1,output-1,output)==colors[eye]);
            } else {
                CHECK(vendor.Read(out.hTexture,output/2+UINT(std::lround(output*.18)),output/2,output)==0xff00ffffu);
            }
            CHECK(vendor.Read(views[eye].hTexture,511-offset,511-offset,512)==0xffff00ffu);
        }
    }
    Handle h[2]{views[0].hTexture,views[1].hTexture}; uint32_t indices[2]{};
    filter.GetNextSwapTextureSetIndex(h,&indices);
    CHECK(!indices[0] && !indices[1] && vendor.rotations==10);
    filter.Present(vendor.token);
    CHECK(reader.Is("empty") && !reader.latest.layers && !reader.latest.ow && !reader.latest.grid && reader.latest.pairs==9);
    filter.PostPresent(nullptr); CHECK(vendor.post==1);
    vr::DriverDirectMode_FrameTiming timing{};
    filter.GetFrameTiming(&timing); CHECK(timing.m_nNumFramePresents==vendor.presents);
    filter.DestroySwapTextureSet(views[0].hTexture); CHECK(vendor.images.size()==9);
    filter.DestroyAllSwapTextureSets(17); CHECK(vendor.images.empty());
    filter.Close(); CHECK(vendor.destructions==7);
    std::printf("%s PASS cross-device copies, two rotations, original bounds, overlays, changed scale, both eyes and cleanup\n",vu::UtcStamp{}.iso);
}
} // namespace
int main() {
    CheckControl();
    TestProvider();
    Test();
    std::printf("%s PASS %d D3D11 PICO bridge fixture checks\n",vu::UtcStamp{}.iso,checks);
}
