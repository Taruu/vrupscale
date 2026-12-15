// Only loaded by test/stereo_check.py from an isolated directory. No real OpenVR connection.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstring>
#include <cstdio>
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
static EyeImage images[2];
static ComPtr<ID3D11RenderTargetView> output;
static EVRCompositorError Submit(EVREye eye,Texture_t *texture,VRTextureBounds_t *,EVRSubmitFlags) {
    auto failure=(EVRCompositorError)102;
    if ((unsigned)eye!=nextEye || !texture || !texture->handle || texture->eType!=ETextureType_TextureType_DirectX ||
        texture->eColorSpace!=EColorSpace_ColorSpace_Gamma) return failure;
    auto *src=(ID3D11Texture2D*)texture->handle;
    if (!eye) left=src;
    else if (left==src) return failure;
    D3D11_TEXTURE2D_DESC d{};
    src->GetDesc(&d);
    if (d.ArraySize!=1 || d.Width!=d.Height || (d.Width!=1728 && d.Width!=(eye?1584:1488))) return failure;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    src->GetDevice(&dev);
    dev->GetImmediateContext(&ctx);
    auto &s=images[eye];
    if (s.size!=d.Width) {
        s={};
        s.size=d.Width;
        d.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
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
    ctx->OMSetRenderTargets(1,output.GetAddressOf(),nullptr);
    D3D11_VIEWPORT vp={(float)eye*192.f,0,192,192,0,1};
    if (flag("STUB_FULL")) { vp.TopLeftX=0; vp.Width=384; }
    ctx->RSSetViewports(1,&vp);
    if (!flag("STUB_DIRECT")) ctx->PSSetShaderResources(0,1,s.view.GetAddressOf());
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
        if (!flag("STUB_DIRECT") || n<5) return 0;
        memcpy(p,"pico",5);
        return 5;
    };
    sys.GetEyeToHeadTransform=Eye;
    sys.GetProjectionRaw=[](EVREye,float *l,float *r,float *t,float *b){ *l=*t=-1; *r=*b=1; };
    sys.GetRecommendedRenderTargetSize=[](uint32_t *w,uint32_t *h){*w=*h=3036;};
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
        *e={}; return !strcmp(key,"showMirrorView") && flag("STUB_MIRROR");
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
    output.Reset();
    for (auto &s:images) s={};
    scene=false;
}
