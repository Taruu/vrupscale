// D3D11 experiment for a cooperating direct-mode compositor. The owner
// supplies two synchronized color images and two unused destination images.
// No driver discovery, process attachment, SteamVR startup or settings writes.
#pragma once
#include "../src/common.h"
#include "../src/permutations.h"
#include "../src/spatial_params.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define A_CPU 1
#include "../third_party/ffx/ffx_a.h"
#include "../third_party/ffx/ffx_fsr1.h"
#pragma GCC diagnostic pop

namespace direct_fsr {
using vu::Ref;
struct Bounds {
    float u0=0, v0=0, u1=1, v1=1;
};
struct View {
    ID3D11Texture2D *color=nullptr;
    Bounds bounds;
};
using Pair=std::array<View,2>;
using Targets=std::array<ID3D11Texture2D*,2>;

// Caller maps the two colors and bounds from ONE SubmitLayer call, in
// left/right order. Never synthesize a missing eye or infer the scene from size.
struct Layer {
    Pair eyes{};
    bool scene=false, hasDepth=false;
};

class Reconstructor {
    struct Size {
        UINT w=0,h=0;
        bool operator==(Size b) const { return w==b.w && h==b.h; }
    };
    struct Work {
        Size input, output;
        Ref<ID3D11Texture2D> crop, image;
        Ref<ID3D11ShaderResourceView> read;
        Ref<ID3D11UnorderedAccessView> write;
    } work;
    Ref<ID3D11Device> device;
    Ref<ID3D11DeviceContext> record;
    Ref<ID3D11SamplerState> clamp;
    Ref<ID3D11Buffer> constants;
    Ref<ID3D11ComputeShader> shaders[2];

    // Require pixel-aligned bounds. A fractional crop needs its own filter.
    // Normalize the directions separately so flipped source UVs stay flipped.
    static bool Axis(float a,float b,UINT length,UINT &lo,UINT &hi,float &outA,float &outB) {
        if (!(a>=0 && a<=1 && b>=0 && b<=1)) return false;
        const double x=double(a)*length, y=double(b)*length;
        if (std::abs(std::round(x)-x)>.01 || std::abs(std::round(y)-y)>.01) return false;
        lo=UINT(std::lround(std::min(x,y)));
        hi=UINT(std::lround(std::max(x,y)));
        outA=a>b?1.f:0.f;
        outB=1-outA;
        return hi-lo>=16;
    }
    bool Describe(ID3D11Texture2D *tex,D3D11_TEXTURE2D_DESC &d) const {
        if (!tex) return false;
        Ref<ID3D11Device> owner;
        tex->GetDevice(owner.Put());
        tex->GetDesc(&d);
        return owner.Get()==device.Get() && d.Usage==D3D11_USAGE_DEFAULT &&
            d.ArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1 &&
            !d.CPUAccessFlags && (d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                                  d.Format==DXGI_FORMAT_R8G8B8A8_UNORM);
    }
    bool Prepare(Size input, Size output) {
        if (work.input==input && work.output==output) return true;
        Work next{};
        next.input=input;
        next.output=output;
        // A compact copy prevents the EASU taps from ever reaching padding.
        // Bit-compatible UNORM copies retain the sRGB bytes expected by X0.
        D3D11_TEXTURE2D_DESC d{};
        d.MipLevels=d.SampleDesc.Count=1;
        d.ArraySize=2;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.Width=input.w; d.Height=input.h;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&d,nullptr,next.crop.Put())) ||
            FAILED(device->CreateShaderResourceView(next.crop.Get(),nullptr,next.read.Put()))) return false;
        d.Width=output.w; d.Height=output.h;
        d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(device->CreateTexture2D(&d,nullptr,next.image.Put())) ||
            FAILED(device->CreateUnorderedAccessView(next.image.Get(),nullptr,next.write.Put()))) return false;
        work=std::move(next);
        return true;
    }

public:
    bool Open(ID3D11Device *dev) {
        *this=Reconstructor{};
        if (!dev || dev->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) return false;
        D3D11_SAMPLER_DESC samp{};
        samp.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samp.AddressU=samp.AddressV=samp.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.ComparisonFunc=D3D11_COMPARISON_NEVER;
        samp.MaxLOD=D3D11_FLOAT32_MAX;
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth=sizeof(vu::SpatialParams);
        cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateDeferredContext(0,record.Put())) ||
            FAILED(dev->CreateSamplerState(&samp,clamp.Put())) ||
            FAILED(dev->CreateBuffer(&cb,nullptr,constants.Put()))) return false;
        for (int i=0;i<2;++i) {
            auto b=vu::GetShaderBlob(i?vu::SH_FSR_EASURCAS_X0:vu::SH_FSR_EASU_X0);
            if (!b.data || FAILED(dev->CreateComputeShader(b.data,b.size,nullptr,shaders[i].Put()))) return false;
        }
        device=Ref<ID3D11Device>(dev,true);
        return true;
    }

    // One instance per device, serialized by the owner. The owner retains
    // all textures through completion and handles swap synchronization. A
    // null result means forward the original pair and its original bounds.
    std::optional<Pair> Run(const Layer &layer,const Targets &dest,float sharpness,bool grid=false) {
        if (!device || !record || !layer.scene || layer.hasDepth || !(sharpness>=0 && sharpness<=1) ||
            dest[0]==dest[1] || layer.eyes[0].color==layer.eyes[1].color) return {};
        Size input{},output{};
        Pair result{};
        D3D11_BOX boxes[2]{};
        DXGI_FORMAT fmt=DXGI_FORMAT_UNKNOWN;
        for (int eye=0;eye<2;++eye) {
            const auto &src=layer.eyes[eye];
            if (src.color==dest[0] || src.color==dest[1]) return {};
            D3D11_TEXTURE2D_DESC in{},out{};
            if (!Describe(src.color,in) || !Describe(dest[eye],out) || in.Format!=out.Format ||
                (eye && fmt!=in.Format)) return {};
            fmt=in.Format;
            const auto &uv=src.bounds;
            auto &full=result[eye].bounds;
            auto &box=boxes[eye];
            box.back=1;
            if (!Axis(uv.u0,uv.u1,in.Width,box.left,box.right,full.u0,full.u1) ||
                !Axis(uv.v0,uv.v1,in.Height,box.top,box.bottom,full.v0,full.v1)) return {};
            Size crop{box.right-box.left,box.bottom-box.top},target{out.Width,out.Height};
            if (eye && (!(input==crop) || !(output==target))) return {};
            input=crop;
            output=target;
            result[eye].color=dest[eye];
        }
        // Only upscale in both axes. Permit one pixel of rounding per axis.
        if (output.w<=input.w || output.h<=input.h || output.w>2*input.w || output.h>2*input.h ||
            std::abs(double(output.w)*input.h-double(output.h)*input.w)>input.w+input.h ||
            FAILED(device->GetDeviceRemovedReason()) || !Prepare(input,output)) return {};

        vu::SpatialParams p{};
        p.inSize[0]=p.fov[2]=input.w; p.inSize[1]=p.fov[3]=input.h;
        p.outSize[0]=p.content[2]=p.span[2]=output.w;
        p.outSize[1]=p.content[3]=p.span[3]=output.h;
        std::memset(p.marks,0xff,sizeof(p.marks));
        p.flags=vu::FLAG_FINAL|(grid?vu::FLAG_TINT:0);
        FsrEasuCon(p.con0,p.con1,p.con2,p.con3,input.w,input.h,input.w,input.h,output.w,output.h);
        FsrRcasCon(p.rcasCon,2-2*sharpness);
        auto ctx=record.Get();
        for (UINT eye=0;eye<2;++eye)
            ctx->CopySubresourceRegion(work.crop.Get(),eye,0,0,0,layer.eyes[eye].color,0,&boxes[eye]);
        ctx->UpdateSubresource(constants.Get(),0,nullptr,&p,0,0);
        ctx->CSSetConstantBuffers(0,1,constants.AddressOf());
        ctx->CSSetSamplers(0,1,clamp.AddressOf());
        ctx->CSSetShader(shaders[sharpness>0].Get(),nullptr,0);
        ctx->CSSetShaderResources(0,1,work.read.AddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,work.write.AddressOf(),nullptr);
        const UINT tile=sharpness>0?32:16;
        ctx->Dispatch((output.w+tile-1)/tile,(output.h+tile-1)/tile,2);
        ID3D11UnorderedAccessView *none=nullptr;
        ctx->CSSetUnorderedAccessViews(0,1,&none,nullptr);
        for (UINT eye=0;eye<2;++eye)
            ctx->CopySubresourceRegion(dest[eye],0,0,0,0,work.image.Get(),eye,nullptr);
        Ref<ID3D11CommandList> commands;
        if (FAILED(ctx->FinishCommandList(FALSE,commands.Put()))) {
            record.Reset(); // do not replay an incomplete command list on the next frame
            return {};
        }
        Ref<ID3D11DeviceContext> immediate;
        device->GetImmediateContext(immediate.Put());
        immediate->ExecuteCommandList(commands.Get(),TRUE);
        if (FAILED(device->GetDeviceRemovedReason())) return {};
        return result;
    }
};
} // namespace direct_fsr
