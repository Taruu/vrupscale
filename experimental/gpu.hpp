#pragma once
#include "lab.hpp"
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <map>
#include "../src/permutations.h"
#include "../src/temporal_params.h"
namespace lab {
using CS=ComPtr<ID3D11ComputeShader>;
using SRV=ID3D11ShaderResourceView*;
using UAV=ID3D11UnorderedAccessView*;
struct Surface {
    ComPtr<ID3D11Texture2D> t;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11UnorderedAccessView> uav;
    unsigned w=0,h=0;
};
struct Buffer {
    ComPtr<ID3D11Buffer> b;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11UnorderedAccessView> uav;
};
inline unsigned ceilDiv(unsigned n,unsigned s) { return (n+s-1)/s; }
inline ComPtr<ID3DBlob> compile(const wchar_t *path,const char *name=nullptr,bool bit=false) {
    D3D_SHADER_MACRO defs[]={{name,bit?"1":"0"},{nullptr,nullptr}};
    ComPtr<ID3DBlob> code,msg;
    HRESULT hr=D3DCompileFromFile(path,name?defs:nullptr,D3D_COMPILE_STANDARD_FILE_INCLUDE,
        "main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&msg);
    if (FAILED(hr) && msg) fprintf(stderr,"%s\n",(const char*)msg->GetBufferPointer());
    check(hr,"Compile shader");
    return code;
}
struct Gpu {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11Device1> d1;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11DeviceContext1> context;
    ComPtr<ID3DDeviceContextState> privateState;
    ComPtr<ID3D11SamplerState> sample;
    ComPtr<ID3D11Buffer> cb;
    std::map<int,CS> kernels;
    DXGI_ADAPTER_DESC desc{};
    size_t bytes=0;
    unsigned draws=0;
    void init(bool warp=false) {
        D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        check(D3D11CreateDevice(nullptr,warp?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE,
              nullptr,0,&level,1,D3D11_SDK_VERSION,&d,nullptr,&ctx),"D3D11CreateDevice");
        check(d.As(&d1),"D3D11.1 device");
        check(ctx.As(&context),"D3D11.1 context");
        check(d1->CreateDeviceContextState(0,&level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),nullptr,&privateState),
              "Isolated D3D state");
        ComPtr<IDXGIDevice> dx; ComPtr<IDXGIAdapter> adapter;
        check(d.As(&dx),"DXGI"); check(dx->GetAdapter(&adapter),"Rendering adapter");
        check(adapter->GetDesc(&desc),"Adapter description");
        LARGE_INTEGER v{};
        adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice),&v);
        printf("Adapter %ls vendor 0x%04x device 0x%04x, driver %u.%u.%u.%u\n",desc.Description,
               desc.VendorId,desc.DeviceId,HIWORD(v.HighPart),LOWORD(v.HighPart),HIWORD(v.LowPart),LOWORD(v.LowPart));
        D3D11_SAMPLER_DESC s{};
        s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxLOD=D3D11_FLOAT32_MAX; s.ComparisonFunc=D3D11_COMPARISON_NEVER;
        check(d->CreateSamplerState(&s,&sample),"Sampler");
        D3D11_BUFFER_DESC b{}; b.ByteWidth=512; b.Usage=D3D11_USAGE_DYNAMIC;
        b.BindFlags=D3D11_BIND_CONSTANT_BUFFER; b.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        check(d->CreateBuffer(&b,nullptr,&cb),"Constant buffer");
    }
    struct Scope {
        Gpu &gpu;
        ComPtr<ID3DDeviceContextState> saved;
        explicit Scope(Gpu &g):gpu(g) { gpu.context->SwapDeviceContextState(g.privateState.Get(),&saved); }
        ~Scope() {
            gpu.context->ClearState();
            gpu.context->SwapDeviceContextState(saved.Get(),nullptr);
        }
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
    };
    void load(int id,const wchar_t *path,const char *def=nullptr,bool bit=false) {
        auto b=compile(path,def,bit);
        check(d->CreateComputeShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&kernels[id]),"Create compute shader");
    }
    void loadMotion() {
        // Only the analysis kernels from the standard shader pack. No reconstruction
        // or postprocessing shader is instantiated in the vendor path.
        using namespace vu;
        std::ifstream f("shaders.bin",std::ios::binary|std::ios::ate);
        auto len=f.tellg();
        if (!f || len<8+SH_COUNT*8 || len>16000000) throw std::runtime_error("Shader pack missing");
        std::vector<char> bin((size_t)len); f.seekg(0); f.read(bin.data(),bin.size());
        auto word=[&](size_t pos){ uint32_t v; memcpy(&v,&bin[pos],4); return v; };
        if(!f || memcmp(bin.data(),"VUSH",4) || word(4)!=SH_COUNT) throw std::runtime_error("Wrong shader pack");
        for (auto k:{SH_T_LUMA_X0,SH_T_DOWN_L2,SH_T_DOWN_L3,SH_T_DOWN_L4,
                     SH_T_SEARCH,SH_T_LK_T,SH_T_GLOBAL,SH_T_REFINE,SH_T_RESTORE}) {
            unsigned off=word(8+8*k), n=word(12+8*k);
            if(size_t(off)+n>bin.size()) throw std::runtime_error("Truncated shader");
            check(d->CreateComputeShader(bin.data()+off,n,nullptr,&kernels[k]),"Upstream analysis shader");
        }
    }
    template<typename T> void constants(const T &v) {
        static_assert(sizeof(T)<=512 && !(sizeof(T)%16));
        D3D11_MAPPED_SUBRESOURCE map{};
        check(ctx->Map(cb.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&map),"Constants");
        memcpy(map.pData,&v,sizeof(v));
        ctx->Unmap(cb.Get(),0);
        ctx->CSSetConstantBuffers(0,1,cb.GetAddressOf());
        ctx->CSSetSamplers(0,1,sample.GetAddressOf());
    }
    Surface surface(unsigned w,unsigned h,DXGI_FORMAT fmt,unsigned slices=1) {
        Surface v;
        v.w=w; v.h=h;
        D3D11_TEXTURE2D_DESC t{};
        t.Width=w; t.Height=h; t.MipLevels=1; t.ArraySize=slices; t.Format=fmt;
        t.SampleDesc.Count=1; t.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        check(d->CreateTexture2D(&t,nullptr,&v.t),"Texture");
        check(d->CreateShaderResourceView(v.t.Get(),nullptr,&v.srv),"SRV");
        check(d->CreateUnorderedAccessView(v.t.Get(),nullptr,&v.uav),"UAV");
        bytes+=size_t(w)*h*slices*(fmt==DXGI_FORMAT_R16G16B16A16_FLOAT?8:fmt==DXGI_FORMAT_R16_UNORM?2:(fmt==DXGI_FORMAT_R8_UNORM || fmt==DXGI_FORMAT_R8_UINT)?1:4);
        return v;
    }
    Buffer raw(unsigned n) {
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=n; b.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        Buffer a;
        std::vector<uint32_t> zeros(n/4);
        D3D11_SUBRESOURCE_DATA data{zeros.data(),0,0};
        check(d->CreateBuffer(&b,&data,&a.b),"Raw buffer");
        D3D11_SHADER_RESOURCE_VIEW_DESC s{};
        s.Format=DXGI_FORMAT_R32_TYPELESS; s.ViewDimension=D3D11_SRV_DIMENSION_BUFFEREX;
        s.BufferEx.NumElements=n/4; s.BufferEx.Flags=D3D11_BUFFEREX_SRV_FLAG_RAW;
        check(d->CreateShaderResourceView(a.b.Get(),&s,&a.srv),"Byte address SRV");
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.Format=DXGI_FORMAT_R32_TYPELESS; u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        u.Buffer.NumElements=n/4; u.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
        check(d->CreateUnorderedAccessView(a.b.Get(),&u,&a.uav),"Byte address UAV");
        bytes+=n;
        return a;
    }
    void run(int kernel,unsigned w,unsigned h,unsigned slices,
             std::initializer_list<SRV> in,std::initializer_list<UAV> out) {
        auto s=kernels.find(kernel);
        if (s==kernels.end() || in.size()>8 || out.size()>8) throw std::runtime_error("Invalid stage");
        ctx->CSSetShader(s->second.Get(),nullptr,0);
        if (in.size()) ctx->CSSetShaderResources(0,(UINT)in.size(),in.begin());
        ctx->CSSetUnorderedAccessViews(0,(UINT)out.size(),out.begin(),nullptr);
        ctx->Dispatch(ceilDiv(w,8),ceilDiv(h,8),slices);
        ++draws;
        SRV srvs[8]{}; UAV uavs[8]{};
        ctx->CSSetUnorderedAccessViews(0,(UINT)out.size(),uavs,nullptr);
        if (in.size()) ctx->CSSetShaderResources(0,(UINT)in.size(),srvs);
    }
    void extract(const View &v,const Surface &dst,unsigned slice=0) {
        const auto &r=v.rect;
        D3D11_BOX box{r.x,r.y,0,r.x+r.w,r.y+r.h,1};
        ctx->CopySubresourceRegion(dst.t.Get(),slice,0,0,0,v.texture,v.slice,&box);
    }
};
} // namespace lab
