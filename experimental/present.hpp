#pragma once
#include "analysis.hpp"

namespace lab {
// Both the standard comparison process and the SDK harness finish with the same
// stereo draw. Only the comparison process loads the actual packaged proxy.
struct Presenter {
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> image;
    unsigned width=0,height=0;
    void create(Gpu &g,const Geometry &d,bool array) {
        width=d.ow; height=d.oh;
        static const char code[]=R"(
            SamplerState Filter : register(s0);
            struct Vertex { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
            Vertex vertex(uint index : SV_VertexID) {
                Vertex v;
                v.uv=float2((index<<1)&2,index&2);
                v.pos=float4(v.uv*float2(2,-2)+float2(-1,1),0,1);
                return v;
            }
            #if ARRAY
            Texture2DArray<float4> Color : register(t0);
            float4 pixel(Vertex v) : SV_Target { return Color.SampleLevel(Filter,float3(v.uv,0),0); }
            #else
            Texture2D<float4> Color : register(t0);
            float4 pixel(Vertex v) : SV_Target { return Color.SampleLevel(Filter,v.uv,0); }
            #endif
        )";
        auto shader=[&](const char *entry,const char *target) {
            D3D_SHADER_MACRO defs[]={{"ARRAY",array?"1":"0"},{nullptr,nullptr}};
            ComPtr<ID3DBlob> blob,errors;
            HRESULT hr=D3DCompile(code,sizeof(code)-1,"present",defs,nullptr,entry,target,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&errors);
            if(FAILED(hr) && errors) fprintf(stderr,"%s\n",(const char*)errors->GetBufferPointer());
            check(hr,"Compile presentation shader");
            return blob;
        };
        auto v=shader("vertex","vs_5_0"),p=shader("pixel","ps_5_0");
        check(g.d->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs),"Presentation VS");
        check(g.d->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps),"Presentation PS");
        D3D11_TEXTURE2D_DESC t{};
        t.Width=2*width; t.Height=height; t.MipLevels=1; t.ArraySize=1; t.Format=rgba;
        t.SampleDesc.Count=1; t.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture;
        check(g.d->CreateTexture2D(&t,nullptr,&texture),"Stereo target");
        check(g.d->CreateRenderTargetView(texture.Get(),nullptr,&rtv),"Stereo target RTV");
        check(g.d->CreateShaderResourceView(texture.Get(),nullptr,&image),"Stereo target SRV");
        g.bytes+=size_t(width)*height*16;
    }
    void draw(Gpu &g,SRV left,SRV right) {
        auto ctx=g.ctx.Get();
        ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetSamplers(0,1,g.sample.GetAddressOf());
        for(unsigned e=0;e<2;++e) {
            D3D11_VIEWPORT vp={float(e*width),0,float(width),float(height),0,1};
            ctx->RSSetViewports(1,&vp);
            SRV src=e?right:left;
            ctx->PSSetShaderResources(0,1,&src);
            ctx->Draw(3,0);
            src=nullptr;
            ctx->PSSetShaderResources(0,1,&src);
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }
};
#ifdef LAB_CONTROL
struct Standard {
    struct Stats {
        LONG installed,shaders,textures,views,upscales,ps,substitutions,rejects,opened,copies,queued,streams,
             temporal,cs,draw,copy,extra,recorded,replayed,resets,spatial,compositions,repeats;
    };
    struct Sample {
        float lx,ly,lz,rx,ry,rz,cx,cy,cz,confidence;
        int64_t timestamp;
        int32_t valid;
        float leftClosed,rightClosed;
    };
    using Query=int(*)(void*,int);
    Query query=nullptr;
    HANDLE map=nullptr;
    Sample *latest=nullptr;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> eye[2];
    ~Standard() {
        if(latest) UnmapViewOfFile(latest);
        if(map) CloseHandle(map);
    }
    Stats stats() const {
        Stats value{};
        if(!query || query(&value,sizeof(value))!=sizeof(value))
            throw std::runtime_error("Run the control through experimental/measure.py with a matching test proxy");
        return value;
    }
    void create(Gpu &g,const Geometry &d,bool tracked) {
        auto mod=GetModuleHandleW(L"dxgi.dll");
        if(mod) query=reinterpret_cast<Query>(GetProcAddress(mod,"VrUpscaleGetStats"));
        for(int i=0;i<200;++i) {
            auto s=stats();
            if(s.installed && s.shaders) break;
            Sleep(50);
        }
        if(!stats().installed || !stats().shaders) throw std::runtime_error("Standard proxy did not initialize");
        if(tracked) {
            wchar_t name[128];
            swprintf(name,128,L"Local\\VRUpscaleNext.gaze.test.%lu",GetCurrentProcessId());
            map=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Sample),name);
            if(map) latest=(Sample*)MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(Sample));
            if(!latest) throw std::runtime_error("Synthetic gaze map unavailable");
        }
        D3D11_TEXTURE2D_DESC t{};
        t.Width=d.w; t.Height=d.h; t.MipLevels=1; t.ArraySize=2; t.Format=rgba;
        t.SampleDesc.Count=1; t.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        t.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
        check(g.d->CreateTexture2D(&t,nullptr,&texture),"Standard submission");
        g.bytes+=size_t(d.w)*d.h*16;
        for(unsigned e=0;e<2;++e) {
            D3D11_SHADER_RESOURCE_VIEW_DESC s{};
            s.Format=rgba; s.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            s.Texture2DArray.FirstArraySlice=e;
            s.Texture2DArray.MipLevels=s.Texture2DArray.ArraySize=1;
            check(g.d->CreateShaderResourceView(texture.Get(),&s,&eye[e]),"Standard per-eye view");
        }
    }
    void submit(Gpu &g,const Pair &pair,const Region &r,uint64_t frame) {
        if(latest) {
            Sample s{};
            s.timestamp=int64_t(frame);
            s.valid=r.validSample;
            s.confidence=1;
            float x=r.u*2-1, y=1-r.v*2, inv=1/sqrtf(x*x+y*y+1);
            s.lx=s.rx=s.cx=x*inv; s.ly=s.ry=s.cy=y*inv; s.lz=s.rz=s.cz=inv;
            memcpy(latest,&s,sizeof(s));
        }
        g.ctx->CopyResource(texture.Get(),pair[0].texture);
    }
    // Diagnostic trial only. Query the private test controller once, after
    // the last completed submission. Never poll synchronous exports per frame.
    void reportPasses() const {
        auto mod=GetModuleHandleW(L"dxgi.dll");
        using Times=int(*)(double*,const char**,int,int);
        using Counts=void(*)(int*,int*,double*);
        auto get=reinterpret_cast<Times>(GetProcAddress(mod,"VrUpscaleDebugPassTimes"));
        auto runs=reinterpret_cast<Counts>(GetProcAddress(mod,"VrUpscaleDebugPassRuns"));
        double ms[9]{}, checksMs=0;
        int n=0,checks=0;
        if(!get || !runs || get(ms,nullptr,9,0)!=9) throw std::runtime_error("Missing temporal pass information");
        runs(&n,&checks,&checksMs);
        if(n<1) throw std::runtime_error("No timed updates");
        printf("timed_updates,repeat_checks,luma_decide_ms,pyramid_ms,search_ms,lk_ms,global_ms,refine_ms,accumulate_ms,output_ms,history_copy_ms\n");
        printf("%d,%d",n,checks);
        for(double value:ms) printf(",%.6f",value);
        puts("");
    }
    void verify(const std::string &name,unsigned pairs,bool patch) const {
        auto s=stats();
        printf("Standard proxy %s, %ld substitutions, %ld spatial jobs, %ld temporal jobs, %ld compositions\n",
               name.c_str(),s.substitutions,s.spatial,s.temporal,s.compositions);
        if(name=="passthrough") {
            if(patch || s.upscales || s.spatial || s.temporal || s.substitutions || s.compositions)
                throw std::runtime_error("Passthrough unexpectedly reconstructed a view");
            return;
        }
        bool temporal=name=="hybrid" || name=="temporal";
        if(s.substitutions<LONG(2*pairs) || (temporal?s.temporal:s.spatial)<LONG(pairs) ||
           (temporal?s.spatial:s.temporal)!=0 || (patch?s.compositions<LONG(pairs):s.compositions!=0))
            throw std::runtime_error("Unexpected standard dispatch counts");
    }
};
#endif
} // namespace lab
