// Experimental OpenVR 008 filter. This object wraps a consenting driver's
// public direct-mode interface. It never writes to the original swap images.
#pragma once
#include "direct_openvr.hpp"
#include "../src/settings.h"
#include <mutex>

namespace pico_fsr {
using Direct=vr::IVRDriverDirectModeComponent;
using Handle=vr::SharedTextureHandle_t;
using Eye=Direct::SubmitLayerPerEye_t;
using Set=Direct::SwapTextureSet_t;
using Desc=Direct::SwapTextureSetDesc_t;
using Texture=vu::Ref<ID3D11Texture2D>;

struct Request {
    uint32_t seq=0,pid=0,tag=0,w=0,h=0,targetW=0,targetH=0;
    float factor=1,sharp=0;
    bool grid=false;
    const char *inactive="idle";
};
inline Request Blocked(const char *state) {
    Request r{};
    r.inactive=state;
    return r;
}
constexpr uint32_t checkTag=0x53544552; // matches StereoCheck
inline Request ReadRequest(const VuShared *sh,DWORD now,bool games) {
    if (!sh || sh->magic!=kVuMagic || sh->layout!=kVuLayout || sh->size!=sizeof(VuShared) ||
        !sh->heartbeat || now-sh->heartbeat>1500) return {};
    const int32_t seq=sh->settingsSeq, status=sh->statusSeq;
    if (!seq || (seq&1) || !status || (status&1)) return {};
    MemoryBarrier();
    const auto &st=sh->status;
    const auto cfg=st.current;
    const bool ready=st.pid && st.hooksInstalled && st.appliedSeq==uint32_t(seq) &&
        now-st.tick<=1100 && !std::memcmp(st.version,VU_VERSION_STR,sizeof(VU_VERSION_STR));
    MemoryBarrier();
    if (!ready || sh->settingsSeq!=seq || sh->statusSeq!=status || cfg.enabled!=1) return {};
    if (cfg.mode!=kVuModeFsr || !cfg.fitStream || !cfg.scenePid || !cfg.sceneTag)
        return Blocked("no-stream-fsr");
    if (!games && cfg.sceneTag!=checkTag) return Blocked("standalone-only");
    if (cfg.fxaa) return Blocked("fxaa-enabled");
    if (cfg.patch || cfg.gazeFollow || cfg.temporalArea!=1.f || cfg.sharpArea!=1.f)
        return Blocked("needs-full-frame");
    if (cfg.pixelPercent<0 || cfg.pixelPercent>100 || !(cfg.sharpness>=0 && cfg.sharpness<=1) ||
        !cfg.referenceW || !cfg.referenceH || cfg.referenceW>8192 || cfg.referenceH>8192)
        return Blocked("invalid-settings");
    const float factor=VuFactor(cfg);
    if (!(factor>1 && factor<=2)) return Blocked("factor-range");
    return {uint32_t(seq),cfg.scenePid,cfg.sceneTag,cfg.referenceW,cfg.referenceH,
            cfg.targetW,cfg.targetH,factor,cfg.sharpness,cfg.tint!=0};
}

struct Report {
    const char *state="idle";
    uint32_t presents=0,pairs=0,active=0,iw=0,ih=0,ow=0,oh=0;
    uint32_t expectedW=0,expectedH=0,layers=0,ownedEyes=0,format=0,samples=0;
    bool grid=false;
};
struct Control {
    virtual Request Get()=0;
    virtual void Observe(const Report &r)=0;
protected:
    ~Control()=default;
};

// Only the driver that created these handles interprets them. Open per-device
// views with the API indicated by the swap-set flags. The owner closes handles.
inline bool OpenImage(ID3D11Device *d,Handle h,uint32_t flags,Texture &result) {
    if (!h || !d) return false;
    auto resource=reinterpret_cast<HANDLE>(uintptr_t(h));
    if (flags==vr::VRSwapTextureFlag_Shared_NTHandle) {
        vu::Ref<ID3D11Device1> d1;
        return SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(d1.Put()))) &&
               SUCCEEDED(d1->OpenSharedResource1(resource,IID_PPV_ARGS(result.Put())));
    }
    return flags==0 && SUCCEEDED(d->OpenSharedResource(resource,IID_PPV_ARGS(result.Put())));
}

class Filter final:public Direct {
    struct Slot {
        Set set{};
        Desc desc{};
        uint32_t pid=0;
        Texture colors[3];
        int Index(Handle h) const {
            if (h && pid) for (int i=0;i<3;++i) if (set.rSharedTextureHandles[i]==h) return i;
            return -1;
        }
        bool Open(ID3D11Device *dev,int i) {
            if (i<0 || i>=3) return false;
            if (colors[i]) return true;
            if (!OpenImage(dev,set.rSharedTextureHandles[i],set.unTextureFlags,colors[i])) return false;
            D3D11_TEXTURE2D_DESC d{};
            colors[i]->GetDesc(&d);
            if (d.Width==desc.nWidth && d.Height==desc.nHeight && d.Format==desc.nFormat &&
                d.ArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1) return true;
            colors[i].Reset();
            return false;
        }
    };
    struct LayerCopy { Eye eye[2]; };
    Direct &next;
    Control &control;
    std::recursive_mutex guard;
    // Fixed storage keeps allocation failures and malformed layer counts out
    // of the hot path. Full registries continue forwarding untracked sets.
    Slot sources[64]{},output[2]{};
    LayerCopy queue[16]{};
    unsigned pending=0;
    Request request{};
    Report report{};
    bool bypass=false,seen=false;
    DWORD lastTry=0;
    vu::Ref<ID3D11Device> dev;
    vu::Ref<ID3D11DeviceContext> ctx;
    vu::Ref<IDXGIKeyedMutex> mutex;
    Handle syncHandle=0;
    direct_fsr::Reconstructor fsr;
    uint32_t outputIndex[2]{};
    Handle lastOutput[2]{};
    bool injected=false;

    Slot *Find(Handle h) {
        for (auto &s:sources) if (s.Index(h)>=0) return &s;
        return nullptr;
    }
    void Drain() {
        for (unsigned i=0;i<pending;++i) next.SubmitLayer(queue[i].eye);
        pending=0;
    }
    void Retire() {
        for (auto &s:output) {
            Handle h=s.set.rSharedTextureHandles[0];
            s={};
            if (h) next.DestroySwapTextureSet(h);
        }
        outputIndex[0]=outputIndex[1]=0;
        injected=false;
    }
    bool Device() {
        if (dev) return SUCCEEDED(dev->GetDeviceRemovedReason());
        const auto now=GetTickCount();
        if (lastTry && now-lastTry<2000) return false;
        lastTry=now;
        const D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        if (FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&level,1,D3D11_SDK_VERSION,
                                    dev.Put(),nullptr,ctx.Put()))) return false;
        if (fsr.Open(dev.Get())) return true;
        ctx.Reset(); dev.Reset(); return false;
    }
    bool Sync(Handle sync) {
        if (!sync) return false;
        if (sync!=syncHandle || !mutex) {
            Texture image;
            mutex.Reset();
            if (!OpenImage(dev.Get(),sync,0,image) ||
                FAILED(image->QueryInterface(IID_PPV_ARGS(mutex.Put())))) return false;
            syncHandle=sync;
        }
        return true;
    }
    bool Targets(const Desc &d,uint32_t pid) {
        if (output[0].pid==pid && output[1].pid==pid &&
            output[0].desc.nWidth==d.nWidth && output[0].desc.nHeight==d.nHeight &&
            output[0].desc.nFormat==d.nFormat) return true;
        Retire();
        for (auto &s:output) {
            Set set{};
            next.CreateSwapTextureSet(pid,&d,&set);
            const auto &h=set.rSharedTextureHandles;
            if (!h[0] || !h[1] || !h[2] || h[0]==h[1] || h[1]==h[2] || h[0]==h[2] ||
                Find(h[0]) || Find(h[1]) || Find(h[2]) || output[0].Index(h[0])>=0 ||
                output[0].Index(h[1])>=0 || output[0].Index(h[2])>=0) {
                Retire();
                return false;
            }
            s.set=set; s.desc=d; s.pid=pid;
        }
        return true;
    }
    static bool Size(const Eye &eye,const Slot &s,UINT &w,UINT &h) {
        const auto &b=eye.bounds;
        for (float val:{b.uMin,b.vMin,b.uMax,b.vMax}) if (!(val>=0 && val<=1)) return false;
        w=UINT(std::lround(std::abs(b.uMax-b.uMin)*s.desc.nWidth));
        h=UINT(std::lround(std::abs(b.vMax-b.vMin)*s.desc.nHeight));
        return w>=128 && h>=128;
    }
    bool Match(const Eye (&eyes)[2],const Request &r,Desc &target) {
        if (!r.pid) return false;
        auto *left=Find(eyes[0].hTexture), *right=Find(eyes[1].hTexture);
        // Preserve the best ownership evidence even when a later overlay
        // belongs to another process. Never log handles, PIDs or poses.
        const unsigned owned=unsigned(left && left->pid==r.pid)+unsigned(right && right->pid==r.pid);
        report.ownedEyes=std::max(owned,report.ownedEyes);
        if (owned!=2) return false;
        if (left==right) { report.state="shared-set"; return false; }
        report.format=left->desc.nFormat; report.samples=left->desc.nSampleCount;
        if (eyes[0].hDepthTexture || eyes[1].hDepthTexture) {report.state="depth"; return false;}
        const auto &a=left->desc,&b=right->desc;
        if (a.nFormat!=b.nFormat || (a.nFormat!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
            a.nFormat!=DXGI_FORMAT_R8G8B8A8_UNORM) || a.nSampleCount!=1 || b.nSampleCount!=1) {
            report.state="format"; return false;
        }
        UINT iw=0,ih=0,rw=0,rh=0;
        if (!Size(eyes[0],*left,iw,ih) || !Size(eyes[1],*right,rw,rh) || iw!=rw || ih!=rh) {
            report.state="bounds"; return false;
        }
        report.iw=iw; report.ih=ih;
        if (std::abs(int(iw)-int(r.w))>16 || std::abs(int(ih)-int(r.h))>16) {
            report.state="input-size"; return false;
        }
        UINT w=UINT(std::lround(iw*r.factor)),h=UINT(std::lround(ih*r.factor));
        if (r.targetW && r.targetH && r.targetW<=8192 && r.targetH<=8192 &&
            std::abs(int(w)-int(r.targetW))<=16 && std::abs(int(h)-int(r.targetH))<=16) {
            w=r.targetW; h=r.targetH;
        }
        if (w<=iw || h<=ih || w>2*iw || h>2*ih || uint64_t(w)*h>4096ull*4096) {
            report.state="output-size"; return false;
        }
        target={w,h,a.nFormat,1};
        return true;
    }
    const char *Process(Handle sync) {
        auto &eyes=queue[0].eye;
        const Request live=control.Get();
        if (!live.seq || live.seq!=request.seq || live.pid!=request.pid || live.tag!=request.tag)
            return "request-changed";
        Desc target{};
        if (!Match(eyes,live,target)) return "mismatch";
        if (!Device()) return "device";
        if (!Sync(sync)) return "no-keyed-sync";
        direct_fsr::Swaps in{},out{};
        for (int i=0;i<2;++i) {
            Slot *s=Find(eyes[i].hTexture);
            const int index=s?s->Index(eyes[i].hTexture):-1;
            if (!s || !s->Open(dev.Get(),index)) return "open-input";
            in[i]={eyes[i].hTexture,s->colors[index].Get(),s->pid};
        }
        if (!Targets(target,live.pid)) return "create-output";
        for (int i=0;i<2;++i) {
            auto &slot=output[i];
            const unsigned index=outputIndex[i];
            if (index>2 || !slot.Open(dev.Get(),index)) return "open-output";
            out[i]={slot.set.rSharedTextureHandles[index],slot.colors[index].Get(),slot.pid};
        }
        // Never block the vendor's Present waiting on the producer. WAIT_TIMEOUT
        // and WAIT_ABANDONED are positive HRESULTs, so require exactly S_OK.
        if (mutex->AcquireSync(0,0)!=S_OK) return "sync-busy";
        LayerCopy result=queue[0];
        const bool ok=direct_fsr::ReconstructLayer(fsr,result.eye,live.pid,true,in,out,live.sharp,live.grid);
        if (ok) ctx->Flush();
        if (mutex->ReleaseSync(0)!=S_OK || !ok) return "dispatch";
        queue[0]=result;
        for (int i=0;i<2;++i) lastOutput[i]=out[i].handle;
        report.ow=target.nWidth; report.oh=target.nHeight;
        report.grid=live.grid;
        ++report.pairs;
        injected=true;
        return "processed";
    }
public:
    Filter(Direct &vendor,Control &reader):next(vendor),control(reader) {}
    void Close() {
        std::lock_guard lock(guard);
        pending=0; Retire();
        for (auto &set:sources) set={};
        mutex.Reset(); syncHandle=0;
        fsr={}; ctx.Reset(); dev.Reset();
    }
    void CreateSwapTextureSet(uint32_t pid,const Desc *desc,Set *out) override {
        std::lock_guard lock(guard);
        next.CreateSwapTextureSet(pid,desc,out);
        if (!pid || !desc || !out || !desc->nWidth || !desc->nHeight ||
            desc->nWidth>16384 || desc->nHeight>16384) return;
        const auto &h=out->rSharedTextureHandles;
        if (!h[0] || !h[1] || !h[2] || h[0]==h[1] || h[1]==h[2] || h[0]==h[2]) return;
        for (auto &s:sources) if (!s.pid) {
            s.pid=pid; s.desc=*desc; s.set=*out;
            return;
        }
    }
    void DestroySwapTextureSet(Handle h) override {
        std::lock_guard lock(guard);
        if (pending) Drain();
        if (auto *s=Find(h)) {
            const auto pid=s->pid;
            *s={};
            bool stillUsed=false;
            for (const auto &other:sources) if (other.pid==pid) stillUsed=true;
            if (!stillUsed && pid==output[0].pid) Retire();
        }
        next.DestroySwapTextureSet(h);
    }
    void DestroyAllSwapTextureSets(uint32_t pid) override {
        std::lock_guard lock(guard);
        if (pending) Drain();
        if (output[0].pid==pid) Retire();
        for (auto &s:sources) if (s.pid==pid) s={};
        next.DestroyAllSwapTextureSets(pid);
    }
    void GetNextSwapTextureSetIndex(Handle handles[2],uint32_t (*idx)[2]) override {
        std::lock_guard lock(guard);
        next.GetNextSwapTextureSetIndex(handles,idx);
    }
    void SubmitLayer(const Eye (&eyes)[2]) override {
        std::lock_guard lock(guard);
        if (!seen) {
            request=control.Get();
            seen=true;
            report.state=request.pid?"no-scene-pair":request.inactive;
            report.expectedW=request.w; report.expectedH=request.h;
            report.iw=report.ih=report.ow=report.oh=0;
            report.ownedEyes=report.layers=report.format=report.samples=0;
            report.grid=false;
            if (request.pid) ++report.active;
        }
        ++report.layers;
        Desc d{};
        if (!bypass && Match(eyes,request,d)) {
            if (pending) {
                // A second candidate makes layer identity ambiguous.
                Drain(); report.state="ambiguous"; bypass=true;
            } else {
                queue[0]={eyes[0],eyes[1]};
                pending=1;
                return;
            }
        }
        if (pending==std::size(queue)) {
            Drain(); report.state="layer-count"; bypass=true;
        }
        if (pending) queue[pending++]={eyes[0],eyes[1]};
        else next.SubmitLayer(eyes);
    }
    void Present(Handle sync) override {
        std::lock_guard lock(guard);
        ++report.presents;
        if (pending) {
            report.state=Process(sync);
            Drain();
        } else if (!seen) {
            // Keep cumulative counters but never report the previous frame's grid.
            report={"empty",report.presents,report.pairs,report.active};
        }
        next.Present(sync);
        if (injected) {
            uint32_t indices[2]{(outputIndex[0]+1)%3,(outputIndex[1]+1)%3};
            next.GetNextSwapTextureSetIndex(lastOutput,&indices);
            for (int i=0;i<2;++i) outputIndex[i]=indices[i];
            injected=false;
        }
        control.Observe(report);
        seen=bypass=false;
    }
    void PostPresent(const Throttling_t *t) override { next.PostPresent(t); }
    void GetFrameTiming(vr::DriverDirectMode_FrameTiming *t) override { next.GetFrameTiming(t); }
};
} // namespace pico_fsr
