// Only loaded by test/stereo_check.py from an isolated directory. No real OpenVR connection.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <random>
#include <string>
#pragma push_macro("__WIN32")
#undef __WIN32
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "../../third_party/openvr/openvr_capi.h"
#pragma GCC diagnostic pop
#pragma pop_macro("__WIN32")
using Microsoft::WRL::ComPtr;
static VR_IVRSystem_FnTable sys{};
static VR_IVRApplications_FnTable apps{};
static VR_IVRCompositor_FnTable comp{};
static VR_IVROverlay_FnTable overlay{};
static VR_IVRSettings_FnTable cfg{};
static bool scene=false;
static unsigned frames=0,nextEye=0;
static const void *left=nullptr;
static bool flag(const char *key) { return GetEnvironmentVariableA(key,nullptr,0)>0; }
static HmdMatrix34_t Eye(EVREye which) {
    HmdMatrix34_t m{};
    m.m[0][0]=m.m[1][1]=m.m[2][2]=1;
    m.m[0][3]=which?.032f:-.032f;
    return m;
}
static EVRCompositorError Wait(TrackedDevicePose_t *p,uint32_t n,TrackedDevicePose_t *,uint32_t) {
    if (!p || !n || nextEye) return (EVRCompositorError)101;
    Sleep(22);
    p->mDeviceToAbsoluteTracking=Eye(EVREye_Eye_Left);
    p->bDeviceIsConnected=p->bPoseIsValid=true;
    static unsigned calls=0;
    if (flag("STUB_STARTUP")) {
        ++calls;
        if (calls<=2) return EVRCompositorError_VRCompositorError_DoNotHaveFocus;
        if (calls<=4) p->bDeviceIsConnected=false;
        if (calls<=6) p->bPoseIsValid=false;
    }
    return (EVRCompositorError)0;
}
struct EyeImage {
    ComPtr<ID3D11Texture2D> copy;
    ComPtr<ID3D11ShaderResourceView> view;
    UINT size=0;
};
static EyeImage images[2][3];
static ComPtr<ID3D11RenderTargetView> output;
static ComPtr<ID3D11RenderTargetView> crop,views[6];
static int slots[]={0,1,2,3,4,5};
static unsigned restored[2][2]{};
static void ObserveProxy(ID3D11DeviceContext *ctx,unsigned eye,UINT input) {
    if (!flag("STUB_PROXY") || (input!=1551 && input!=1344)) return;
    ComPtr<ID3D11ShaderResourceView> sampled;
    ctx->PSGetShaderResources(0,1,&sampled);
    ComPtr<ID3D11Resource> res;
    ComPtr<ID3D11Texture2D> t;
    if (!sampled) return;
    sampled->GetResource(&res);
    if (!res || FAILED(res.As(&t))) return;
    D3D11_TEXTURE2D_DESC d{};
    t->GetDesc(&d);
    const UINT expected=flag("STUB_LINK")?input:2016;
    if (d.Width==expected && d.Height==expected) ++restored[input==1344][eye];
}
// Use a real texture sample for the stream pass. The scene's PS only draws
// the target and would ignore a bound SRV, hiding a broken proxy.
static ComPtr<ID3D11PixelShader> streamShader;
static unsigned gridSeen[2][2]{}, cleanSeen[2][2]{};
static bool CheckStreamPixel(ID3D11Device *dev,ID3D11DeviceContext *ctx,ID3D11RenderTargetView *v,UINT input,unsigned eye) {
    // Private synthetic fixture only. Sample inside the grid's right cyan bar.
    if (!flag("STUB_PROXY") || frames%13 || (input!=1551 && input!=1344)) return true;
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(dev->CreateTexture2D(&d,nullptr,&staging))) return false;
    ComPtr<ID3D11Resource> res;
    v->GetResource(&res);
    D3D11_BOX box{752,672,0,753,673,1};
    ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,res.Get(),0,&box);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map))) return false;
    auto c=static_cast<const unsigned char *>(map.pData);
    if (c[0]<16 && c[1]>235 && c[2]>235) ++gridSeen[input==1344][eye];
    else if (c[0]>25 && c[3]>230) ++cleanSeen[input==1344][eye];
    ctx->Unmap(staging.Get(),0);
    return true;
}
static bool StreamDraw(ID3D11Device *dev,ID3D11DeviceContext *ctx) {
    // Read using the original submission's pixel coordinates, even if a
    // replacement SRV is larger. Querying the new size would mask a crop.
    static UINT lastInput=0;
    if (!streamShader || lastInput!=images[0][frames%3].size) {
        lastInput=images[0][frames%3].size;
        streamShader.Reset();
        std::string source="#define SUBMITTED "+std::to_string(lastInput)+"\n";
        source+=R"(
            Texture2D<float4> image : register(t0);
            float4 main(float4 pos:SV_POSITION):SV_TARGET {
                return image.Load(int3(pos.xy*SUBMITTED/1344.0,0));
            })";
        ComPtr<ID3DBlob> code;
        if (FAILED(D3DCompile(source.c_str(),source.size(),nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) ||
            FAILED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&streamShader))) return false;
    }
    if (!crop) {
        auto create=[&](auto &v,UINT height,DXGI_FORMAT format) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=1344; d.Height=height; d.Format=format;
            d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_RENDER_TARGET;
            ComPtr<ID3D11Texture2D> t;
            return SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&t)) &&
                   SUCCEEDED(dev->CreateRenderTargetView(t.Get(),nullptr,&v));
        };
        if (!create(crop,2048,DXGI_FORMAT_R16G16B16A16_FLOAT)) return false;
        for (auto &v:views) if (!create(v,1344,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)) return false;
        std::shuffle(slots,slots+6,std::mt19937(391));
    }
    ctx->PSSetShader(streamShader.Get(),nullptr,0);
    // Both submissions are available. Change which eye draws first, independently
    // of the rotation. Reuse an output across eyes in the negative control.
    for (unsigned i=0;i<2;++i) {
        const unsigned e=i^(frames&1), k=frames%3;
        auto &s=images[e][k];
        if (flag("STUB_MISSING") && e && s.size==1728) continue;
        unsigned index=3*e+k;
        if (flag("STUB_REUSE") && s.size==1728) index=k;
        ctx->PSSetShaderResources(0,1,s.view.GetAddressOf());
        ObserveProxy(ctx,e,s.size);
        for (auto *v:{crop.Get(),views[slots[index]].Get()}) {
            D3D11_VIEWPORT vp{0,0,1344,float(v==crop.Get()?s.size:1344),0,1};
            ctx->OMSetRenderTargets(1,&v,nullptr);
            ctx->RSSetViewports(1,&vp);
            ctx->Draw(3,0);
            ctx->Draw(3,0);
            if (v!=crop.Get() && !CheckStreamPixel(dev,ctx,v,s.size,e)) return false;
        }
        ID3D11ShaderResourceView *empty=nullptr;
        ctx->PSSetShaderResources(0,1,&empty);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }
    return true;
}
static EVRCompositorError Submit(EVREye eye,Texture_t *texture,VRTextureBounds_t *,EVRSubmitFlags) {
    auto failure=(EVRCompositorError)102;
    if ((unsigned)eye!=nextEye || !texture || !texture->handle || texture->eType!=ETextureType_TextureType_DirectX ||
        texture->eColorSpace!=EColorSpace_ColorSpace_Gamma) return failure;
    auto *src=(ID3D11Texture2D*)texture->handle;
    if (!eye) left=src;
    else if (left==src) return failure;
    D3D11_TEXTURE2D_DESC d{};
    src->GetDesc(&d);
    if (flag("STUB_FSR")) {
        if (d.ArraySize!=1 || d.Width!=1501 || d.Height!=1313 || !(d.BindFlags&D3D11_BIND_UNORDERED_ACCESS))
            return failure;
        nextEye=1-nextEye;
        if (eye) ++frames;
        return (EVRCompositorError)0;
    }
    if (d.ArraySize!=1 || d.Width!=d.Height) return failure;
    if (flag("STUB_PROXY")) {
        if (d.Width!=2016 && d.Width!=1551 && d.Width!=1344) return failure;
    } else if (d.Width!=1728 && d.Width!=(eye?1584:1488)) return failure;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    src->GetDevice(&dev);
    dev->GetImmediateContext(&ctx);
    bool link=flag("STUB_LINK");
    auto &s=images[eye][link?frames%3:0];
    if (s.size!=d.Width) {
        s={};
        s.size=d.Width;
        d.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
        if (link) d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        if (FAILED(dev->CreateTexture2D(&d,nullptr,&s.copy)) ||
            FAILED(dev->CreateShaderResourceView(s.copy.Get(),nullptr,&s.view))) return failure;
    }
    if (!output) {
        d.MiscFlags=0;
        d.Width=384; d.Height=192;
        ComPtr<ID3D11Texture2D> t;
        if (FAILED(dev->CreateTexture2D(&d,nullptr,&t)) || FAILED(dev->CreateRenderTargetView(t.Get(),nullptr,&output))) return failure;
    }
    ctx->CopyResource(s.copy.Get(),src);
    if (link) {
        if (eye && !StreamDraw(dev.Get(),ctx.Get())) return failure;
        nextEye=1-nextEye;
        if (eye) ++frames;
        return (EVRCompositorError)0;
    }
    ctx->OMSetRenderTargets(1,output.GetAddressOf(),nullptr);
    D3D11_VIEWPORT vp={(float)eye*192.f,0,192,192,0,1};
    if (flag("STUB_FULL")) { vp.TopLeftX=0; vp.Width=384; }
    ctx->RSSetViewports(1,&vp);
    if (!flag("STUB_DIRECT")) ctx->PSSetShaderResources(0,1,s.view.GetAddressOf());
    ObserveProxy(ctx.Get(),eye,s.size);
    ctx->Draw(3,0);
    ctx->Draw(3,0);
    ID3D11ShaderResourceView *empty=nullptr;
    ctx->PSSetShaderResources(0,1,&empty);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    nextEye=1-nextEye;
    if (eye) ++frames;
    return (EVRCompositorError)0;
}
extern "C" __declspec(dllexport) uint32_t VR_InitInternal2(EVRInitError *e,EVRApplicationType type,const char*) {
    *e={};
    scene=type==EVRApplicationType_VRApplication_Scene;
    sys.GetDXGIOutputInfo=[](int32_t *p){*p=0;};
    sys.GetStringTrackedDeviceProperty=[](TrackedDeviceIndex_t,ETrackedDeviceProperty,char *p,uint32_t n,ETrackedPropertyError *e) -> uint32_t {
        *e={};
        if (flag("STUB_LINK") && n>=7 && !(flag("STUB_SWITCH") && frames>158)) {
            memcpy(p,"vrlink",7);
            return 7;
        }
        if (!flag("STUB_DIRECT") || n<5) return 0;
        memcpy(p,"pico",5);
        return 5;
    };
    sys.GetEyeToHeadTransform=Eye;
    sys.GetProjectionRaw=[](EVREye,float *l,float *r,float *t,float *b){ *l=*t=-1; *r=*b=1; };
    sys.GetRecommendedRenderTargetSize=[](uint32_t *w,uint32_t *h){
        if (flag("STUB_PROXY")) { *w=*h=2016; return; }
        *w=flag("STUB_FSR")?1501:3036; *h=flag("STUB_FSR")?1313:3036;
    };
    sys.PollNextEvent=[](VREvent_t *ev,uint32_t) {
        if (!flag("STUB_QUIT") || frames<160) return false;
        ev->eventType=EVREventType_VREvent_Quit;
        return true;
    };
    sys.AcknowledgeQuit_Exiting=[](){ puts("PASS quit acknowledged"); };
    apps.GetCurrentSceneProcessId=[]() -> uint32_t {
        static unsigned checks=0;
        if (scene && flag("STUB_STARTUP") && ++checks<=6) return 0;
        return flag("STUB_OCCUPIED")?88:scene?GetCurrentProcessId():0;
    };
    overlay.IsDashboardVisible=[]() {
        static unsigned checks=0;
        if (scene && flag("STUB_STARTUP") && ++checks<=3) return true;
        return flag("STUB_DASHBOARD") && frames>158;
    };
    cfg.GetBool=[](char *,char *key,EVRSettingsError *e) {
        *e={}; return !strcmp(key,"showMirrorView") && (flag("STUB_MIRROR") || (flag("STUB_OPEN") && frames>158));
    };
    cfg.GetFloat=[](char *,char *,EVRSettingsError *e) { *e={}; return 1.5f; };
    comp.WaitGetPoses=Wait;
    comp.Submit=Submit;
    return 1;
}
extern "C" __declspec(dllexport) void *VR_GetGenericInterface(const char *name,EVRInitError *e) {
    *e={};
    if (strncmp(name,"FnTable:",8)) return nullptr;
    name+=8;
    if (!strcmp(name,IVRSystem_Version)) return &sys;
    if (!strcmp(name,IVRApplications_Version)) return &apps;
    if (!strcmp(name,IVRCompositor_Version)) return &comp;
    if (!strcmp(name,IVRSettings_Version)) return &cfg;
    if (!strcmp(name,IVROverlay_Version)) return &overlay;
    return nullptr;
}
extern "C" __declspec(dllexport) void VR_ShutdownInternal() {
    if (scene && flag("STUB_PROXY"))
        printf("Sampled reconstructed views L/R=%u/%u %u/%u\n",restored[0][0],restored[0][1],restored[1][0],restored[1][1]);
    output.Reset();
    if (scene && flag("STUB_PROXY") && flag("STUB_LINK"))
        for (int p:{0,1}) printf("Stream pixels grid=%u/%u clean=%u/%u\n",
            gridSeen[p][0],gridSeen[p][1],cleanSeen[p][0],cleanSeen[p][1]);
    streamShader.Reset();
    crop.Reset();
    for (auto &v:views) v.Reset();
    for (auto &row:images) for (auto &s:row) s={};
    scene=false;
}
