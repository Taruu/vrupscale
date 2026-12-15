// Standalone NGX D3D11 Super Resolution adapter. No game or compositor linkage.
#include "lab.hpp"
#include <cstdio>
#include <nvsdk_ngx_helpers_d3d.h>
#include <nvsdk_ngx_helpers.h>

namespace lab {
namespace {
void ngx(NVSDK_NGX_Result code,const char *op)
{
    if (NVSDK_NGX_FAILED(code)) {
        char description[128];
        snprintf(description,sizeof(description),"NGX %s failed (0x%08x)",op,unsigned(code));
        throw std::runtime_error(description);
    }
}
void runtimeVersion()
{
    auto module=GetModuleHandleW(L"nvngx_dlss.dll");
    wchar_t file[32768];
    DWORD size=module?GetModuleFileNameW(module,file,32768):0;
    DWORD length=size && size<32768?GetFileVersionInfoSizeW(file,nullptr):0;
    if(length && length<=16*1024*1024) {
        std::vector<unsigned char> data(length);
        VS_FIXEDFILEINFO *v=nullptr;
        UINT n=0;
        if(GetFileVersionInfoW(file,0,length,data.data()) &&
           VerQueryValueW(data.data(),L"\\",reinterpret_cast<void**>(&v),&n) && n>=sizeof(*v) &&
           v && v->dwSignature==0xfeef04bd) {
            printf("DLSS runtime %u.%u.%u.%u, model N/A (runtime selection)\n",
                   HIWORD(v->dwFileVersionMS),LOWORD(v->dwFileVersionMS),
                   HIWORD(v->dwFileVersionLS),LOWORD(v->dwFileVersionLS));
            return;
        }
    }
    puts("DLSS runtime version and model N/A");
}
struct Dlss final:Backend {
    struct Context {
        NVSDK_NGX_Parameter *params=nullptr;
        NVSDK_NGX_Handle *feature=nullptr;
    };
    Context eyes[2];
    ID3D11Device *initialized=nullptr;
    NVSDK_NGX_Parameter *caps=nullptr;
    Geometry geometry;
    ~Dlss() override { close(); }
    const char *name() const override { return "DLSS Super Resolution / NGX D3D11"; }
    void close() noexcept override {
        for(auto &c:eyes) {
            if(c.feature) NVSDK_NGX_D3D11_ReleaseFeature(c.feature);
            if(c.params) NVSDK_NGX_D3D11_DestroyParameters(c.params);
            c={};
        }
        if(caps) NVSDK_NGX_D3D11_DestroyParameters(caps);
        caps=nullptr;
        if(initialized) NVSDK_NGX_D3D11_Shutdown1(initialized);
        initialized=nullptr;
    }
    void init(ID3D11Device *device,ID3D11DeviceContext *ctx,const Geometry &d,UINT vendor) override {
        if(vendor!=0x10de) throw std::runtime_error("NVIDIA adapter required. NGX initialization skipped.");
        if(!d.valid() || !device || !ctx || initialized) throw std::runtime_error("Invalid NGX initialization");
        wchar_t folder[32768];
        DWORD n=GetFullPathNameW(L"ngx-data",32768,folder,nullptr);
        if(!n || n>=32768 || (!CreateDirectoryW(folder,nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS))
            throw std::runtime_error("Cannot initialize private NGX data folder");
        // Project GUID identifies this standalone custom renderer only.
        constexpr char project[]="831aab2b-b28b-4efb-9700-9e852a8a070d";
        printf("NGX API 0x%08x\n",unsigned(NVSDK_NGX_Version_API));
        ngx(NVSDK_NGX_D3D11_Init_with_ProjectID(project,NVSDK_NGX_ENGINE_TYPE_CUSTOM,
                                                "0.7.0",folder,device),"initialization");
        initialized=device;
        ngx(NVSDK_NGX_D3D11_GetCapabilityParameters(&caps),"capabilities");
        if(!caps) throw std::runtime_error("No NGX capabilities");
        int available=0,old=0;
        if(NVSDK_NGX_SUCCEED(NVSDK_NGX_Parameter_GetI(caps,NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver,&old)) && old)
            throw std::runtime_error("DLSS SR requires a newer driver");
        ngx(NVSDK_NGX_Parameter_GetI(caps,NVSDK_NGX_Parameter_SuperSampling_Available,&available),"DLSS SR availability");
        if(!available) throw std::runtime_error("DLSS Super Resolution unavailable on the render adapter");
        unsigned w=0,h=0,maxW=0,maxH=0,minW=0,minH=0;
        float ignored=0;
        constexpr auto quality=NVSDK_NGX_PerfQuality_Value_MaxQuality;
        ngx(NGX_DLSS_GET_OPTIMAL_SETTINGS(caps,d.ow,d.oh,quality,&w,&h,&maxW,&maxH,&minW,&minH,&ignored),
            "supported render sizes");
        printf("Quality input %ux%u, range %ux%u to %ux%u\n",w,h,minW,minH,maxW,maxH);
        if(!w || !h || !minW || !minH || d.w<minW || d.h<minH || d.w>maxW || d.h>maxH)
            throw std::runtime_error("Requested input outside DLSS SR Quality limits");
        geometry=d;
        for(auto &c:eyes) {
            ngx(NVSDK_NGX_D3D11_AllocateParameters(&c.params),"eye parameters");
            if(!c.params) throw std::runtime_error("No DLSS SR parameters");
            NVSDK_NGX_DLSS_Create_Params p{};
            p.Feature.InWidth=d.w; p.Feature.InHeight=d.h;
            p.Feature.InTargetWidth=d.ow; p.Feature.InTargetHeight=d.oh;
            p.Feature.InPerfQualityValue=quality;
            p.InFeatureCreateFlags=NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
            ngx(NGX_D3D11_CREATE_DLSS_EXT(ctx,&c.feature,c.params,&p),"eye context");
            if(!c.feature) throw std::runtime_error("No DLSS SR feature");
        }
        if(eyes[0].feature==eyes[1].feature) {
            eyes[1].feature=nullptr;
            throw std::runtime_error("NGX eye histories are aliased");
        }
        runtimeVersion();
    }
    void evaluate(ID3D11DeviceContext *ctx,const Eye &e) override {
        if(!e.valid() || !initialized || !eyes[e.side].feature ||
           e.size.w!=geometry.w || e.size.h!=geometry.h || e.size.ow!=geometry.ow || e.size.oh!=geometry.oh)
            throw std::runtime_error("Invalid DLSS SR input or geometry change");
        auto &c=eyes[e.side];
        NVSDK_NGX_D3D11_DLSS_Eval_Params p{};
        p.Feature.pInColor=e.color;
        p.Feature.pInOutput=e.output;
        p.pInDepth=e.depth;
        p.pInMotionVectors=e.motion;
        p.InJitterOffsetX=e.jitterX; p.InJitterOffsetY=e.jitterY;
        p.InRenderSubrectDimensions={e.size.w,e.size.h};
        p.InReset=e.reset?1:0;
        p.InMVScaleX=p.InMVScaleY=1.f;
        p.pInExposureTexture=e.exposure;
        p.pInBiasCurrentColorMask=e.reactive;
        p.InPreExposure=p.InExposureScale=1.f;
        p.InFrameTimeDeltaInMsec=e.frameMs;
        ngx(NGX_D3D11_EVALUATE_DLSS_EXT(ctx,c.feature,c.params,&p),"eye evaluation");
    }
};
}
std::unique_ptr<Backend> makeBackend() {return std::make_unique<Dlss>();}
} // namespace lab
