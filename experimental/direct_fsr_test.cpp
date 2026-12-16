// Isolated direct-mode layer replay. No OpenVR calls or installed drivers.
#include "direct_fsr.hpp"
#ifdef CHECK_OPENVR_LAYER
#include "direct_openvr.hpp"
#endif
#include "../src/utc.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

using namespace direct_fsr;
namespace {
int checks=0;
void Require(bool ok,const char* why,int line) {
    if (!ok) {
        std::fprintf(stderr,"%s FAIL line %d: %s\n",vu::UtcStamp{}.iso,line,why);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(x) Require(bool(x),#x,__LINE__)

constexpr auto srgb=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
constexpr auto unorm=DXGI_FORMAT_R8G8B8A8_UNORM;
using Texture=Ref<ID3D11Texture2D>;
struct Fixture {
    Ref<ID3D11Device> dev;
    Ref<ID3D11DeviceContext> ctx;
    Reconstructor engine;
    explicit Fixture(bool hardware) {
        const D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,
            nullptr,0,&level,1,D3D11_SDK_VERSION,dev.Put(),nullptr,ctx.Put())));
        CHECK(engine.Open(dev.Get()));
    }
    Texture Make(UINT w,UINT h,DXGI_FORMAT fmt=srgb) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h; d.Format=fmt;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        Texture tex;
        CHECK(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,tex.Put())));
        return tex;
    }
    std::vector<uint32_t> Read(ID3D11Texture2D *tex) {
        // Only the fixture reads back synthetic pixels. Never used in the filter.
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.BindFlags=0;
        Texture debug;
        CHECK(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,debug.Put())));
        ctx->CopyResource(debug.Get(),tex);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CHECK(SUCCEEDED(ctx->Map(debug.Get(),0,D3D11_MAP_READ,0,&mapped)));
        std::vector<uint32_t> pixels(size_t(d.Width)*d.Height);
        for (UINT y=0;y<d.Height;++y)
            std::memcpy(&pixels[y*d.Width],(const BYTE*)mapped.pData+y*mapped.RowPitch,d.Width*4);
        ctx->Unmap(debug.Get(),0);
        return pixels;
    }
};

uint32_t Marker(int eye,UINT x,UINT y,UINT w,UINT h) {
    // All four corners are different. The blue channel identifies the eye.
    return (eye?0xffbe0000u:0xff410000u) | (x<w/2?0x22:0xd9) | (y<h/2?0x3300:0xc400);
}
bool Near(uint32_t actual,uint32_t expected) {
    for (int channel=0;channel<4;++channel)
        if (std::abs(int((actual>>(channel*8))&255)-int((expected>>(channel*8))&255))>2) return false;
    return true;
}
void Replay(Fixture &f,UINT w,UINT h,UINT iw,UINT ih,UINT ow,UINT oh,DXGI_FORMAT fmt,bool move) {
    Texture source[2]{f.Make(w,h,fmt),f.Make(w,h,fmt)};
    Texture target[2]{f.Make(ow,oh,fmt),f.Make(ow,oh,fmt)};
    Targets dst{target[0].Get(),target[1].Get()};
    Layer layer{}; layer.scene=true;
    for (int step=0;step<(move?3:1);++step) {
        const bool reverse=step==1, grid=step==2;
        for (int side=0;side<2;++side) {
            const UINT x0=(side!=reverse)?w-iw:0, y0=reverse?h-ih:0;
            std::vector<uint32_t> pixels(size_t(w)*h,0xffff00ffu);
            for (UINT y=0;y<ih;++y) for (UINT x=0;x<iw;++x)
                pixels[(y0+y)*w+x0+x]=Marker(side,x,y,iw,ih);
            f.ctx->UpdateSubresource(source[side].Get(),0,nullptr,pixels.data(),w*4,0);
            Bounds b{float(x0)/w,float(y0)/h,float(x0+iw)/w,float(y0+ih)/h};
            if (reverse) std::swap(b.v0,b.v1);
            if (reverse && side) std::swap(b.u0,b.u1);
            layer.eyes[side]={source[side].Get(),b};
        }
        f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        auto output=f.engine.Run(layer,dst,reverse?0.f:.30f,grid);
        CHECK(output);
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        f.ctx->IAGetPrimitiveTopology(&topology);
        CHECK(topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for (int side=0;side<2;++side) {
            const auto &view=(*output)[side];
            CHECK(view.color==target[side].Get());
            CHECK(view.bounds.u0==(reverse && side) && view.bounds.u1==!(reverse && side));
            CHECK(view.bounds.v0==reverse && view.bounds.v1==!reverse);
            const auto pixels=f.Read(view.color);
            auto expected=[&](UINT x,UINT y){
                const auto p=Marker(side,x,y,ow,oh);
                return grid?(p&0xffff00ffu)|(uint32_t(std::lround(((p>>8)&255)*.72))<<8):p;
            };
            for (UINT y:{0u,oh-1}) for (UINT x:{0u,ow-1})
                CHECK(Near(pixels[y*ow+x],expected(x,y)));
            // Check for a full field of view, including the two center seams.
            for (UINT y:{oh/4,oh*3/4}) for (UINT x:{ow/4,ow*3/4})
                CHECK(Near(pixels[y*ow+x],expected(x,y)));
            if (grid) {
                const UINT radius=UINT(std::lround(.18*std::min(ow,oh)));
                for (int s:{-1,1}) {
                    CHECK(Near(pixels[(oh/2+s*radius)*ow+ow/2],0xff00ffffu));
                    CHECK(Near(pixels[oh/2*ow+ow/2+s*radius],0xff00ffffu));
                }
            }
        }
    }
    std::printf("%s PASS %ux%u allocation, %ux%u active, %ux%u full output per eye, %s\n",
        vu::UtcStamp{}.iso,w,h,iw,ih,ow,oh,move?"offsets + flips + grid":"corners");
}

void Reject(Fixture &f) {
    auto left=f.Make(200,200), right=f.Make(200,200), a=f.Make(400,400), b=f.Make(400,400);
    auto wrong=f.Make(400,400,unorm), stretched=f.Make(400,320), tall=f.Make(400,320);
    Layer good{}; good.scene=true;
    good.eyes[0].color=left.Get(); good.eyes[1].color=right.Get();
    Targets dst{a.Get(),b.Get()};
    std::vector<uint32_t> sentinel(400*400,0xff123456u);
    for (auto dest:dst) f.ctx->UpdateSubresource(dest,0,nullptr,sentinel.data(),400*4,0);
    Layer bad=good;
    bad.eyes[1].color=nullptr; // PICO reported a missing right eye
    CHECK(!f.engine.Run(bad,dst,.3f));
    bad=good; bad.eyes[1].color=left.Get();
    CHECK(!f.engine.Run(bad,dst,.3f));
    bad=good; bad.scene=false;
    CHECK(!f.engine.Run(bad,dst,.3f));
    bad=good; bad.hasDepth=true;
    CHECK(!f.engine.Run(bad,dst,.3f));
    bad=good; bad.eyes[1].bounds.u1=.9f;
    CHECK(!f.engine.Run(bad,dst,.3f));
    for (float val:{-1.f,1.f,1.1f,.0025f,std::numeric_limits<float>::quiet_NaN()}) {
        bad=good; bad.eyes[0].bounds.u0=bad.eyes[1].bounds.u0=val;
        CHECK(!f.engine.Run(bad,dst,.3f));
    }
    CHECK(!f.engine.Run(good,{a.Get(),nullptr},.3f));
    CHECK(!f.engine.Run(good,{a.Get(),a.Get()},.3f));
    CHECK(!f.engine.Run(good,{a.Get(),wrong.Get()},.3f));
    CHECK(!f.engine.Run(good,{a.Get(),left.Get()},.3f));
    CHECK(!f.engine.Run(good,{a.Get(),stretched.Get()},.3f));
    CHECK(!f.engine.Run(good,{tall.Get(),stretched.Get()},.3f));
    CHECK(!f.engine.Run(good,dst,std::numeric_limits<float>::quiet_NaN()));
    for (auto dest:dst) CHECK(f.Read(dest)==sentinel);
    std::printf("%s PASS invalid pairs rejected, both original destinations untouched\n",vu::UtcStamp{}.iso);
}
#ifdef CHECK_OPENVR_LAYER
// Direct-mode 008 used by PICO has no prediction field. 009 added it.
template<class T,class=void> struct Prediction {
    static void Set(T &) {}
    static void Check(const T &,const T &) {}
};
template<class T> struct Prediction<T,std::void_t<decltype(T::flHmdPosePredictionTimeInSecondsFromNow)>> {
    static void Set(T &s) { s.flHmdPosePredictionTimeInSecondsFromNow=.009f; }
    static void Check(const T &a,const T &b) {
        CHECK(a.flHmdPosePredictionTimeInSecondsFromNow==b.flHmdPosePredictionTimeInSecondsFromNow);
    }
};
void DriverReplay(Fixture &f) {
    // Use real SDK metadata and local, synthetic color resources. The keys
    // are opaque fixture IDs. They are never opened as operating system handles.
    Texture src[2]{f.Make(512,512),f.Make(512,512)};
    Texture dest[2]{f.Make(512,512),f.Make(512,512)};
    constexpr uint32_t owner=42;
    Swaps input{},output{};
    Submission submitted[2]{}, original[2]{};
    for (int i=0;i<2;++i) {
        input[i]={uint64_t(i+1),src[i].Get(),owner};
        output[i]={uint64_t(i+3),dest[i].Get(),owner};
        auto &eye=submitted[i];
        eye.hTexture=input[i].handle;
        eye.bounds={.25f,.75f,.75f,.25f};
        eye.mProjection.m[0][2]=i?.12f:-.12f;
        eye.mHmdPose.m[0][3]=i?.032f:-.032f;
        Prediction<Submission>::Set(eye);
        std::vector<uint32_t> pixels(512*512,0xffff00ffu);
        for (UINT y=0;y<256;++y) for (UINT x=0;x<256;++x)
            pixels[(128+y)*512+x+128]=Marker(i,x,y,256,256);
        f.ctx->UpdateSubresource(src[i].Get(),0,nullptr,pixels.data(),512*4,0);
    }
    std::memcpy(original,submitted,sizeof(original));
    auto reject=[&](uint32_t pid,bool scene,Swaps in,Swaps out) {
        Submission before[2];
        std::memcpy(before,submitted,sizeof(submitted));
        CHECK(!ReconstructLayer(f.engine,submitted,pid,scene,in,out,.3f));
        CHECK(!std::memcmp(before,submitted,sizeof(before)));
    };
    reject(owner,false,input,output);
    reject(0,true,input,output);
    reject(owner+1,true,input,output);
    submitted[1].hDepthTexture=10;
    reject(owner,true,input,output);
    submitted[1].hDepthTexture=0;
    submitted[1].hTexture=0;
    reject(owner,true,input,output);
    submitted[1]=original[1];
    auto stale=input; stale[0].pid=owner+1;
    reject(owner,true,stale,output);
    stale=output; stale[1].handle=input[0].handle;
    reject(owner,true,input,stale);
    stale=output; stale[0].handle=0;
    reject(owner,true,input,stale);
    reject(owner,true,{input[1],input[0]},output);
    CHECK(ReconstructLayer(f.engine,submitted,owner,true,input,output,.3f));
    for (int i=0;i<2;++i) {
        const auto &e=submitted[i], &old=original[i];
        CHECK(e.hTexture==output[i].handle && !e.hDepthTexture);
        CHECK(e.bounds.uMin==0 && e.bounds.vMin==1 && e.bounds.uMax==1 && e.bounds.vMax==0);
        CHECK(!std::memcmp(&e.mProjection,&old.mProjection,sizeof(e.mProjection)));
        CHECK(!std::memcmp(&e.mHmdPose,&old.mHmdPose,sizeof(e.mHmdPose)));
        Prediction<Submission>::Check(e,old);
        auto pixels=f.Read(dest[i].Get());
        CHECK(Near(pixels.front(),Marker(i,0,0,256,256)));
        CHECK(Near(pixels.back(),Marker(i,255,255,256,256)));
        CHECK(f.Read(src[i].Get()).front()==0xffff00ffu);
    }
    std::printf("%s PASS %s layer metadata, ownership, orientation and paired replacement\n",
                vu::UtcStamp{}.iso,vr::IVRDriverDirectModeComponent_Version);
}
#endif
} // namespace

int main(int argc,char **argv) {
    const bool hardware=argc==2 && !std::strcmp(argv[1],"--gpu");
    if (argc>1 && !hardware) return 2;
    Fixture fixture(hardware);
    Reject(fixture);
#ifdef CHECK_OPENVR_LAYER
    DriverReplay(fixture);
#endif
    Replay(fixture,340,288,153,127,305,253,unorm,true);
    Replay(fixture,528,488,348,324,522,486,srgb,true);
    Replay(fixture,2352,2352,1176,1176,2352,2352,srgb,true);
    Replay(fixture,2092,2092,1047,1047,2092,2092,srgb,false);
    Replay(fixture,2900,2900,1052,1052,2104,2104,srgb,false);
    std::printf("%s PASS %d D3D11 %s checks, synthetic direct-mode frames only\n",vu::UtcStamp{}.iso,
        checks,hardware?"hardware":"WARP");
}
