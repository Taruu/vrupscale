// Full-frame FSR 1 for the scene's own gamma-encoded D3D11 textures.
// Runs before OpenVR Submit, including on routes without compositor draws.
#pragma once
#include "../src/common.h"
#include "../src/permutations.h"
#include "../src/spatial_params.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define A_CPU 1
#include "../third_party/ffx/ffx_a.h"
#include "../third_party/ffx/ffx_fsr1.h"
#pragma GCC diagnostic pop

namespace check {
// Time only the two dispatches, without waiting for a GPU result or counting
// the scene render, submission, stream or display latency.
struct FsrTimer {
    struct Sample {
        ComPtr<ID3D11Query> disjoint, start, end;
        int preset=-1;
    } ring[8];
    unsigned next=0, count[2]{};
    double ms[2]{};
    bool available=false;
    void Open(ID3D11Device *dev) {
        D3D11_QUERY_DESC interval{D3D11_QUERY_TIMESTAMP_DISJOINT,0}, stamp{D3D11_QUERY_TIMESTAMP,0};
        for (auto &s:ring)
            if (FAILED(dev->CreateQuery(&interval,&s.disjoint)) || FAILED(dev->CreateQuery(&stamp,&s.start)) ||
                FAILED(dev->CreateQuery(&stamp,&s.end))) return;
        available=true;
    }
    bool Begin(ID3D11DeviceContext *ctx,int preset) {
        if (!available) return false;
        auto &s=ring[next];
        if (s.preset>=0) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
            UINT64 a=0,b=0;
            auto ready=[&](ID3D11Query *q,auto &result) {
                return ctx->GetData(q,&result,sizeof(result),D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK;
            };
            if (!ready(s.disjoint.Get(),d) || !ready(s.start.Get(),a) || !ready(s.end.Get(),b)) return false;
            if (!d.Disjoint && d.Frequency && b>a) {
                ms[s.preset]+=1000.*(b-a)/d.Frequency;
                ++count[s.preset];
            }
        }
        s.preset=preset;
        ctx->Begin(s.disjoint.Get());
        ctx->End(s.start.Get());
        return true;
    }
    void End(ID3D11DeviceContext *ctx) {
        auto &s=ring[next];
        ctx->End(s.end.Get());
        ctx->End(s.disjoint.Get());
        next=(next+1)%std::size(ring);
    }
};

struct FsrScene {
    struct Eye {
        Surface output, input[2];
        ComPtr<ID3D11ShaderResourceView> read[2];
        ComPtr<ID3D11UnorderedAccessView> write;
    } eyes[2];
    ComPtr<ID3D11ComputeShader> cs[2], nearest;
    ComPtr<ID3D11SamplerState> clamp;
    ComPtr<ID3D11Buffer> constants;
    static UINT Reduced(UINT size,int preset) {
        return (UINT)std::lround(size/kVuScaleFactor[preset+1]);
    }
    // The 4x case deliberately exceeds the normal FSR 1 presets. Scene only.
    bool Open(Renderer &gpu,UINT w,UINT h,bool local=true,bool compare=false) {
        if (compare && !local) return false;
        for (auto &e:eyes) {
            if (!gpu.Make(e.output,w,h,local?D3D11_BIND_UNORDERED_ACCESS:0)) return false;
            for (int i=0;i<2;++i) {
                const UINT factor=i?4:2;
                if (!gpu.Make(e.input[i],compare?(w+factor/2)/factor:Reduced(w,i),
                                         compare?(h+factor/2)/factor:Reduced(h,i))) return false;
            }
        }
        if (!local) return true;
        auto dev=gpu.device.Get();
        for (int i=0;i<2;++i) {
            auto b=vu::GetShaderBlob(i?vu::SH_FSR_EASURCAS_X0:vu::SH_FSR_EASU_X0);
            if (!b.data || FAILED(dev->CreateComputeShader(b.data,b.size,nullptr,&cs[i]))) return false;
        }
        if (compare) {
            // Point sampling keeps hard pixel edges visible before stream filtering.
            const char shader[]=R"hlsl(
Texture2DArray<float4> src : register(t0);
RWTexture2DArray<float4> dst : register(u0);
[numthreads(16,16,1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint w,h,layers,iw,ih;
    dst.GetDimensions(w,h,layers);
    if (id.x>=w || id.y>=h) return;
    src.GetDimensions(iw,ih,layers);
    uint2 pixel=(2*id.xy+1)*uint2(iw,ih)/(2*uint2(w,h));
    dst[id]=src.Load(int4(pixel,0,0));
}
)hlsl";
            ComPtr<ID3DBlob> code,errors;
            if (FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","cs_5_0",
                                  D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors))) {
                if (errors) fprintf(stderr,"%s\n",(const char*)errors->GetBufferPointer());
                return false;
            }
            if (FAILED(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&nearest))) return false;
        }
        D3D11_SAMPLER_DESC samp{};
        samp.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samp.AddressU=samp.AddressV=samp.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.ComparisonFunc=D3D11_COMPARISON_NEVER;
        samp.MaxLOD=D3D11_FLOAT32_MAX;
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth=sizeof(vu::SpatialParams);
        cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateSamplerState(&samp,&clamp)) || FAILED(dev->CreateBuffer(&cb,nullptr,&constants))) return false;
        for (auto &e:eyes) {
            D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
            u.ViewDimension=D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
            u.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            u.Texture2DArray.ArraySize=1;
            if (FAILED(dev->CreateUnorderedAccessView(e.output.texture.Get(),&u,&e.write))) return false;
            for (int i=0;i<2;++i) {
                D3D11_SHADER_RESOURCE_VIEW_DESC s{};
                s.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
                s.Format=u.Format;
                s.Texture2DArray.ArraySize=s.Texture2DArray.MipLevels=1;
                if (FAILED(dev->CreateShaderResourceView(e.input[i].texture.Get(),&s,&e.read[i]))) return false;
            }
        }
        return true;
    }
    void Dispatch(Renderer &gpu,int side,int preset,float sharp,bool grid,bool raw=false) {
        auto &e=eyes[side];
        const auto &in=e.input[preset], &out=e.output;
        vu::SpatialParams p{};
        p.inSize[0]=p.fov[2]=in.w; p.inSize[1]=p.fov[3]=in.h;
        p.outSize[0]=p.content[2]=p.span[2]=out.w;
        p.outSize[1]=p.content[3]=p.span[3]=out.h;
        memset(p.marks,0xff,sizeof(p.marks));
        p.flags=vu::FLAG_FINAL|(grid?vu::FLAG_TINT:0);
        FsrEasuCon(p.con0,p.con1,p.con2,p.con3,in.w,in.h,in.w,in.h,out.w,out.h);
        FsrRcasCon(p.rcasCon,2-2*sharp);
        auto ctx=gpu.ctx.Get();
        ctx->UpdateSubresource(constants.Get(),0,nullptr,&p,0,0);
        ctx->CSSetConstantBuffers(0,1,constants.GetAddressOf());
        ctx->CSSetSamplers(0,1,clamp.GetAddressOf());
        ctx->CSSetShader(raw?nearest.Get():cs[sharp>0].Get(),nullptr,0);
        ctx->CSSetShaderResources(0,1,e.read[preset].GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,e.write.GetAddressOf(),nullptr);
        const UINT tile=!raw && sharp>0?32:16;
        ctx->Dispatch((out.w+tile-1)/tile,(out.h+tile-1)/tile,1);
        ID3D11ShaderResourceView *none=nullptr;
        ID3D11UnorderedAccessView *empty=nullptr;
        ctx->CSSetShaderResources(0,1,&none);
        ctx->CSSetUnorderedAccessViews(0,1,&empty,nullptr);
        ctx->CSSetShader(nullptr,nullptr,0);
    }
};
} // namespace check
