// Header-level contract test linked to a local test double only. This never loads
// NGX or processes images. Only fake handles and parameter plumbing are exercised.
#include "lab.hpp"
#include <nvsdk_ngx.h>
#include <cassert>
#include <map>
#include <cstdio>

namespace {
using Result=NVSDK_NGX_Result;
using Params=NVSDK_NGX_Parameter;
using Handle=NVSDK_NGX_Handle;
constexpr auto ok=NVSDK_NGX_Result_Success, fail=NVSDK_NGX_Result_Fail;
struct Data {
    std::map<std::string,double> value;
    std::map<std::string,ID3D11Resource*> resources;
};
struct CallState {
    bool noRuntime=false,oldDriver=false,unsupported=false,rightCreate=false,rightFail=false,alias=false;
    int init=0,shutdown=0,alloc=0,frees=0,created=0,released=0,evals=0;
    lab::Eye expected[2];
    void balanced() const { assert(alloc==frees && created==released && init==shutdown+int(noRuntime)); }
} s;
Data &data(const Params *p) {return *reinterpret_cast<Data*>(const_cast<Params*>(p));}
Result NVSDK_CONV sizes(Params *p) {
    auto &v=data(p).value;
    v[NVSDK_NGX_Parameter_OutWidth]=640;
    v[NVSDK_NGX_Parameter_OutHeight]=480;
    return ok;
}
int tokens[3];
}
Result NVSDK_CONV NVSDK_NGX_D3D11_Init_with_ProjectID(const char *id,NVSDK_NGX_EngineType type,const char *,
    const wchar_t *,ID3D11Device *,const NVSDK_NGX_FeatureCommonInfo *,NVSDK_NGX_Version ver) {
    assert(strlen(id)==36 && type==NVSDK_NGX_ENGINE_TYPE_CUSTOM && ver==NVSDK_NGX_Version_API);
    ++s.init;
    return s.noRuntime?fail:ok;
}
Result NVSDK_CONV NVSDK_NGX_D3D11_Shutdown1(ID3D11Device*) {++s.shutdown; return ok;}
Result NVSDK_CONV NVSDK_NGX_D3D11_AllocateParameters(Params **out) {
    *out=reinterpret_cast<Params*>(new Data); ++s.alloc;
    return ok;
}
Result NVSDK_CONV NVSDK_NGX_D3D11_GetCapabilityParameters(Params **out) {
    NVSDK_NGX_D3D11_AllocateParameters(out);
    auto &v=data(*out).value;
    v[NVSDK_NGX_Parameter_SuperSampling_Available]=!s.unsupported;
    v[NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver]=s.oldDriver;
    return ok;
}
Result NVSDK_CONV NVSDK_NGX_D3D11_DestroyParameters(Params *p) {
    delete &data(p); ++s.frees;
    return ok;
}
void NVSDK_CONV NVSDK_NGX_Parameter_SetI(Params *p,const char *k,int x) {data(p).value[k]=x;}
void NVSDK_CONV NVSDK_NGX_Parameter_SetUI(Params *p,const char *k,unsigned x) {data(p).value[k]=x;}
void NVSDK_CONV NVSDK_NGX_Parameter_SetF(Params *p,const char *k,float x) {data(p).value[k]=x;}
void NVSDK_CONV NVSDK_NGX_Parameter_SetD3d11Resource(Params *p,const char *k,ID3D11Resource *x) {data(p).resources[k]=x;}
Result NVSDK_CONV NVSDK_NGX_Parameter_GetI(Params *p,const char *k,int *out) {*out=int(data(p).value.at(k)); return ok;}
Result NVSDK_CONV NVSDK_NGX_Parameter_GetUI(Params *p,const char *k,unsigned *out) {
    if(!data(p).value.count(k)) return fail;
    *out=unsigned(data(p).value.at(k)); return ok;
}
Result NVSDK_CONV NVSDK_NGX_Parameter_GetF(Params *,const char *,float *out) {*out=0; return ok;}
Result NVSDK_CONV NVSDK_NGX_Parameter_GetVoidPointer(Params *,const char *k,void **out) {
    if(strcmp(k,NVSDK_NGX_Parameter_DLSSOptimalSettingsCallback)) return fail;
    *out=reinterpret_cast<void*>(&sizes); return ok;
}
Result NVSDK_CONV NVSDK_NGX_D3D11_CreateFeature(ID3D11DeviceContext*,NVSDK_NGX_Feature id,Params *p,Handle **out) {
    auto &v=data(p).value;
    assert(id==NVSDK_NGX_Feature_SuperSampling && s.created<2);
    assert(v.at(NVSDK_NGX_Parameter_Width)==640 && v.at(NVSDK_NGX_Parameter_Height)==480);
    assert(v.at(NVSDK_NGX_Parameter_OutWidth)==960 && v.at(NVSDK_NGX_Parameter_OutHeight)==720);
    assert(v.at(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags)==NVSDK_NGX_DLSS_Feature_Flags_MVLowRes);
    if(s.created==1 && s.rightCreate) return fail;
    if(s.alias && s.created) { *out=reinterpret_cast<Handle*>(&tokens[0]); return ok; }
    *out=reinterpret_cast<Handle*>(&tokens[s.created++]); return ok;
}
Result NVSDK_CONV NVSDK_NGX_D3D11_ReleaseFeature(Handle *) {++s.released; return ok;}
Result NVSDK_CONV NVSDK_NGX_D3D11_EvaluateFeature_C(ID3D11DeviceContext *,const Handle *handle,const Params *p,
                                                     PFN_NVSDK_NGX_ProgressCallback_C) {
    int i=s.evals++%2;
    const auto &e=s.expected[i];
    assert(handle==reinterpret_cast<Handle*>(&tokens[i]));
    auto &v=data(p).value;
    auto &r=data(p).resources;
    assert(r.at(NVSDK_NGX_Parameter_Color)==e.color && r.at(NVSDK_NGX_Parameter_Output)==e.output);
    assert(r.at(NVSDK_NGX_Parameter_Depth)==e.depth && r.at(NVSDK_NGX_Parameter_MotionVectors)==e.motion);
    assert(r.at(NVSDK_NGX_Parameter_ExposureTexture)==e.exposure);
    assert(r.at(NVSDK_NGX_Parameter_DLSS_Input_Bias_Current_Color_Mask)==e.reactive);
    assert(v.at(NVSDK_NGX_Parameter_Jitter_Offset_X)==e.jitterX && v.at(NVSDK_NGX_Parameter_Jitter_Offset_Y)==e.jitterY);
    assert(v.at(NVSDK_NGX_Parameter_MV_Scale_X)==1 && v.at(NVSDK_NGX_Parameter_MV_Scale_Y)==1);
    assert(v.at(NVSDK_NGX_Parameter_Reset)==e.reset && v.at(NVSDK_NGX_Parameter_Sharpness)==0);
    return i && s.rightFail?fail:ok;
}
int main() {
    using namespace lab;
    auto device=reinterpret_cast<ID3D11Device*>(&tokens[0]);
    auto ctx=reinterpret_cast<ID3D11DeviceContext*>(&tokens[1]);
    for(int test=0;test<9;++test) {
        s={};
        auto b=makeBackend();
        Geometry d;
        UINT vendor=test==0?0x1002:0x10de;
        s.noRuntime=test==1; s.oldDriver=test==2; s.unsupported=test==3;
        if(test==4) ++d.w;
        s.rightCreate=test==5; s.alias=test==6; s.rightFail=test==7;
        try {
            b->init(device,ctx,d,vendor);
            assert(test>=7);
        } catch(const std::runtime_error&) {
            assert(test<7);
            b->close(); s.balanced();
            if(test==0) assert(!s.init);
            continue;
        }
        Gate gate;
        for(int frame=1;frame<=2;++frame) {
            std::array<Eye,2> pair;
            int dummy[16];
            for(int i=0;i<2;++i) {
                auto tex=[&](int n){return reinterpret_cast<ID3D11Texture2D*>(&dummy[8*i+n]);};
                pair[i]=Eye{uint64_t(frame),unsigned(i),{0,0,d.w,d.h},d,tex(0),tex(1),tex(2),tex(3),
                            tex(4),tex(5),tex(6),tex(7),11.1f,frame==1?.25f:0.f,frame==1?-.25f:0.f,
                            frame==1?Samples::Reference:Samples::Withheld,frame==1};
                s.expected[i]=pair[i];
            }
            bool published=evaluatePair(*b,ctx,pair,gate);
            assert(published==!s.rightFail);
            if(!published) {
                assert(!gate.published && gate.unavailable && s.evals==2);
                break;
            }
        }
        b->close(); s.balanced();
        assert(s.created==2 && s.evals==(s.rightFail?2:4));
    }
    puts("PASS NGX test double. Vendor gate, missing runtime, driver, availability, sizes, aliased histories, partial failure, paired parameters and cleanup.");
}
