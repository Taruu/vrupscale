// Standalone accuracy check. No eye image readback. This is intentionally a
// separate unpaced fixture, never part of a measured renderer or a live process.
#include "gpu.hpp"
#include "cuda_depth.hpp"
#include <cstdio>

namespace lab {
struct Accuracy {
    Gpu &g;
    Buffer counters;
    ComPtr<ID3D11Buffer> result;
    ComPtr<ID3D11Query> done;
    using Totals=std::array<unsigned,8>;
    enum { Draw=400, Match, Compare };
    explicit Accuracy(Gpu &gpu):g(gpu) {
        g.load(Draw,L"depth_test.hlsl","COMPARE",false);
        g.load(Compare,L"depth_test.hlsl","COMPARE",true);
        g.load(Match,L"stereo.hlsl");
        counters=g.raw(sizeof(Totals));
        D3D11_BUFFER_DESC b{}; b.Usage=D3D11_USAGE_STAGING; b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        b.ByteWidth=sizeof(Totals);
        check(g.d->CreateBuffer(&b,nullptr,&result),"Aggregate results");
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        check(g.d->CreateQuery(&q,&done),"Completion");
    }
    Totals collect() {
        g.ctx->CopyResource(result.Get(),counters.b.Get());
        g.ctx->End(done.Get());
        g.ctx->Flush();
        auto end=GetTickCount64()+10000;
        for(;;) {
            BOOL complete=FALSE;
            HRESULT hr=g.ctx->GetData(done.Get(),&complete,sizeof(complete),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            check(hr,"Read fixture completion");
            if(hr==S_OK && complete) break;
            if(GetTickCount64()>end) throw std::runtime_error("Depth fixture timed out");
            Sleep(1);
        }
        Totals totals{};
        D3D11_MAPPED_SUBRESOURCE map{};
        check(g.ctx->Map(result.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map),"Read only aggregate counters");
        memcpy(totals.data(),map.pData,sizeof(totals));
        g.ctx->Unmap(result.Get(),0);
        return totals;
    }
    void test(unsigned input,const std::string &backend) {
        Gpu::Scope scope(g);
        unsigned w1=ceilDiv(input,2),w2=ceilDiv(w1,2);
        auto l1=g.surface(w1,w1,DXGI_FORMAT_R16_UNORM,2);
        auto l2=g.surface(w2,w2,DXGI_FORMAT_R16_UNORM,2);
        auto a=g.surface(w2,w2,DXGI_FORMAT_R16G16_FLOAT,2);
        auto b=g.surface(w2,w2,DXGI_FORMAT_R16G16_FLOAT,2);
#ifdef LAB_CUDA
        CudaDepth alt;
        if(backend!="hlsl") alt.create(g,l1,l2,backend=="tensorrt");
#else
        if(backend!="hlsl") throw std::runtime_error("Rebuild depth with --cuda");
#endif
        unsigned long long cells=0,reference=0,different=0;
        for(unsigned scene=0;scene<=12;++scene) {
            unsigned clear[4]{};
            g.ctx->ClearUnorderedAccessViewUint(counters.uav.Get(),clear);
            auto fixture=[&](Surface &s,unsigned scale){
                unsigned data[]={s.w,s.h,scene,scale};
                g.constants(data);
                g.run(Draw,s.w,s.h,2,{}, {s.uav.Get()});
            };
            fixture(l1,2); fixture(l2,1);
            g.run(Match,w2,w2,2,{l2.srv.Get(),l1.srv.Get()},{a.uav.Get()});
            SRV candidate=a.srv.Get();
#ifdef LAB_CUDA
            if(backend!="hlsl") {
                alt.run(g,l1,l2,b);
                candidate=b.srv.Get();
            }
#endif
            unsigned data[]={w2,w2,scene,0};
            g.constants(data);
            g.run(Compare,w2,w2,2,{a.srv.Get(),candidate},{counters.uav.Get()});
            auto x=collect();
            cells+=x[0]; reference+=x[3]; different+=x[5];
            const unsigned tolerated=scene==12?x[0]/10000:0;
            if(x[0]!=w2*w2*2 || x[1] || x[2] || (scene!=12 && x[3]!=2*(w2-24)*(w2-24)) ||
               x[4] || x[5]>tolerated || (scene==12 && (!x[6] || !x[7]))) {
                fprintf(stderr,"FAIL input %u scene %u. Cells %u, invalid values %u, border %u, "
                               "checked %u, wrong %u, differences %u, valid %u/%u\n",
                        input,scene,x[0],x[1],x[2],x[3],x[4],x[5],x[6],x[7]);
                throw std::runtime_error("StereoBM accuracy or validity mismatch");
            }
        }
        printf("PASS %s input %u, half %u, quarter %u, %llu cells, %llu analytic, %llu outside tolerance\n",
               backend.c_str(),input,w1,w2,cells,reference,different);
    }
};
}
int main(int argc,char **argv) {
    try {
        bool warp=false;
        std::string backend="hlsl";
        for(int i=1;i<argc;++i) {
            std::string a=argv[i];
            if(a=="--warp") warp=true;
            else if(a=="--cuda" || a=="--tensorrt") backend=a.substr(2);
            else throw std::runtime_error("Use --warp, --cuda or --tensorrt");
        }
        lab::Gpu g;
        g.init(warp);
        lab::Accuracy test(g);
        for(unsigned input:{1440u,1527u,1662u,1807u,2160u}) test.test(input,backend);
        puts("PASS 65 cases covering both eyes, padded tiles, sign, range, uniqueness, borders and half-level refinement.");
        return 0;
    } catch(const std::exception &e) {
        fprintf(stderr,"FAIL %s\n",e.what());
        return 1;
    }
}
