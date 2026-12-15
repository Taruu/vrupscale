#pragma once
#include "gpu.hpp"
#include "optical_flow.hpp"
#include "region.hpp"
#include "cuda_depth.hpp"
namespace lab {
enum Kernel { RenderLow=200, RenderHigh, Match, PrepareKnown, PrepareEstimated, Score, Composite, Cache };
constexpr auto rgba=DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr auto rg=DXGI_FORMAT_R16G16_FLOAT;
constexpr auto scalar=DXGI_FORMAT_R32_FLOAT;
constexpr auto mask=DXGI_FORMAT_R8_UNORM;

struct EyeBuffers {
    Surface color,depth,validity,motion,confidence,reactive,output,present;
    void create(Gpu &g,const Geometry &d) {
        color=g.surface(d.w,d.h,rgba);
        depth=g.surface(d.w,d.h,scalar);
        validity=g.surface(d.w,d.h,mask);
        motion=g.surface(d.w,d.h,rg);
        confidence=g.surface(d.w,d.h,mask);
        reactive=g.surface(d.w,d.h,mask);
        output=g.surface(d.ow,d.oh,rgba);
    }
};
struct Analysis {
    Surface colors,cur[5],prev[5],pack[4],coarse,local,flow,lastFlow,match,exposure;
    Surface cache,priorWindow;
    Buffer model,ctrl;
    EyeBuffers eye[2];
    unsigned stereoCalls=0, motionCalls=0, pyramids=0;
    bool reference=false;
    const char *motionLabel="shader",*depthLabel="hlsl";
    unsigned depthFailures=0,motionFailures=0;
#ifdef LAB_CUDA
    std::unique_ptr<CudaDepth> cuda;
#endif
    void selectDepth(Gpu &g,const std::string &mode) {
        if(reference) { depthLabel="reference"; return; }
        if(mode=="hlsl") return;
#ifdef LAB_CUDA
        const size_t before=g.bytes;
        try {
            cuda=std::make_unique<CudaDepth>();
            cuda->create(g,cur[1],cur[2],mode=="tensorrt");
            depthLabel=mode=="tensorrt"?"tensorrt":"cuda";
            return;
        } catch(const std::exception &e) {
            cuda.reset();
            g.bytes=before;
            printf("Depth fallback to HLSL. %s\n",e.what());
        }
#else
        puts("Depth fallback to HLSL. CUDA support was omitted at build time.");
#endif
        ++depthFailures;
    }
    bool fresh=true;
    vu::TParams shaderParams{};
#ifdef LAB_NVOF
    std::unique_ptr<OpticalFlow> nvof;
#endif
    void selectMotion(Gpu &g,const std::string &mode) {
        if(reference) { motionLabel="reference"; return; }
        if(mode=="shader") return;
#ifdef LAB_NVOF
        const size_t before=g.bytes;
        try {
            Gpu::Scope scope(g);
            nvof=std::make_unique<OpticalFlow>();
            bool half=mode=="nvof-half";
            nvof->create(g,cur[half?1:2],half?2:4);
            motionLabel=half?"nvof-half":"nvof-quarter";
        } catch(const std::exception &e) {
            nvof.reset();
            g.bytes=before;
            ++motionFailures;
            printf("Motion fallback to shader. %s\n",e.what());
        }
#else
        ++motionFailures;
        printf("Motion fallback to shader. NVOFA was omitted at build time.\n");
#endif
    }
    void create(Gpu &g,const Region &r,bool known,bool array) {
        reference=known;
        const auto &d=r.work;
        for(auto &b:eye) {
            b.create(g,d);
            if(r.enabled) b.present=g.surface(r.full.ow,r.full.oh,rgba);
        }
        if(r.enabled) g.load(Composite,L"compose.hlsl","ARRAY_INPUT",array);
        if(r.tracked) {
            g.load(Cache,L"cache.hlsl","ARRAY_INPUT",array);
            cache=g.surface(r.full.w,r.full.h,mask,2);
            priorWindow=g.surface(r.aw,r.ah,mask,2);
        }
        exposure=g.surface(1,1,scalar);
        const float one[]={1,1,1,1};
        g.ctx->ClearUnorderedAccessViewFloat(exposure.uav.Get(),one);
        if(known) { g.load(PrepareKnown,L"prepare.hlsl","KNOWN",true); return; }
        g.loadMotion();
        g.load(Match,L"stereo.hlsl");
        g.load(PrepareEstimated,L"prepare.hlsl","KNOWN",false);
        colors=g.surface(r.aw,r.ah,rgba,2);
        unsigned w=r.aw,h=r.ah;
        for(int i=1;i<=4;++i) {
            w=ceilDiv(w,2); h=ceilDiv(h,2);
            cur[i]=g.surface(w,h,DXGI_FORMAT_R16_UNORM,2);
            prev[i]=g.surface(w,h,DXGI_FORMAT_R16_UNORM,2);
            if(i<4) pack[i]=g.surface(w,h,rgba,2);
        }
        coarse=g.surface(w,h,rg,2);
        local=g.surface(cur[3].w,cur[3].h,rgba,2);
        flow=g.surface(cur[2].w,cur[2].h,rgba,2);
        lastFlow=g.surface(cur[2].w,cur[2].h,rgba,2);
        match=g.surface(cur[2].w,cur[2].h,rg,2);
        model=g.raw(128); ctrl=g.raw(16);
    }
    void submit(Gpu &g,const Pair &pair,const Region &r) {
        auto work=r.subset(pair,false);
        auto analysis=r.subset(pair,true);
        for(int e=0;e<2;++e) {
            g.extract(work[e],eye[e].color);
            if(!reference) g.extract(analysis[e],colors,e);
        }
    }
    void pyramid(Gpu &g,bool reset,const Region &r) {
        using namespace vu;
        if(reference) return;
        ++pyramids;
        fresh=reset;
        auto &p=shaderParams;
        p={};
        auto dims=[](uint32_t *a,const Surface &s) {a[0]=s.w; a[1]=s.h;};
        dims(p.size01,colors); dims(p.size01+2,cur[1]); dims(p.size23,cur[2]); dims(p.size23+2,cur[3]);
        dims(p.size4out,cur[4]); dims(p.size4out+2,colors);
        dims(p.srcRect+2,colors); dims(p.dstRect+2,colors); dims(p.region+2,colors);
        dims(p.lkCells+2,cur[3]); dims(p.refCells+2,cur[2]); dims(p.searchBox+2,cur[4]);
        dims(p.work+2,cur[4]);
        std::fill_n(p.scaleInfo,4,1.f);
        p.strides[0]=1;
        p.strides[1]=(unsigned)std::ceil(std::sqrt(cur[3].w*cur[3].h/12000.));
        p.strides[3]=128; p.misc[2]=2;
        p.tune0[0]=1; p.tune0[1]=1.25f; p.tune0[2]=1.5f; p.tune0[3]=.35f;
        p.tune1[0]=.05f; p.tune1[1]=.001f; p.tune1[2]=.002f; p.tune1[3]=1;
        p.tune2[0]=1; p.tune2[1]=.6f; p.tune2[2]=.7f;
        p.tune3[0]=47; p.tune3[1]=1; p.tune3[2]=.3f;
        g.constants(p);
        uint32_t gate[]={unsigned(reset),1,0,0};
        g.ctx->UpdateSubresource(ctrl.b.Get(),0,nullptr,gate,0,0);
        if(reset) {
            const float zero[4]{};
            for(int i=1;i<=4;++i) g.ctx->ClearUnorderedAccessViewFloat(prev[i].uav.Get(),zero);
            g.ctx->ClearUnorderedAccessViewFloat(lastFlow.uav.Get(),zero);
        }
        if(r.tracked && r.analysisMoved && !reset) {
            // Previous luminance is refiltered only inside the new analysis box.
            // Flow then represents scene motion, with no crop displacement baked in.
            auto &b=r.box;
            D3D11_BOX src{b.x,b.y,0,b.x+b.w,b.y+b.h,1};
            for(unsigned e=0;e<2;++e)
                g.ctx->CopySubresourceRegion(priorWindow.t.Get(),e,0,0,0,cache.t.Get(),e,&src);
            g.run(SH_T_RESTORE,prev[1].w,prev[1].h,2,{priorWindow.srv.Get()},{prev[1].uav.Get()});
            for(int i=2;i<=4;++i) g.run(SH_T_DOWN_L2+i-2,prev[i].w,prev[i].h,2,
                   {prev[i-1].srv.Get()},{prev[i].uav.Get(),pack[i-1].uav.Get()});
            float zero[4]{};
            g.ctx->ClearUnorderedAccessViewFloat(lastFlow.uav.Get(),zero);
        }
        g.run(SH_T_LUMA_X0,cur[1].w,cur[1].h,2,{colors.srv.Get()},{cur[1].uav.Get()});
        int last=4;
#ifdef LAB_NVOF
        if(nvof) last=2;
#endif
        for(int i=2;i<=last;++i) g.run(SH_T_DOWN_L2+i-2,cur[i].w,cur[i].h,2,
                                     {cur[i-1].srv.Get()},{cur[i].uav.Get(),pack[i-1].uav.Get()});
    }
    void stereo(Gpu &g) {
        if(reference) return;
        ++stereoCalls;
#ifdef LAB_CUDA
        if(cuda) {
            try {
                cuda->run(g,cur[1],cur[2],match);
                return;
            } catch(const std::exception &e) {
                printf("Depth fallback to HLSL for both eyes. %s\n",e.what());
                ++depthFailures;
                depthLabel="hlsl";
                cuda.reset();
            }
        }
#endif
        g.run(Match,match.w,match.h,2,{cur[2].srv.Get(),cur[1].srv.Get()},{match.uav.Get()});
    }
    void motion(Gpu &g,bool &reset) {
        using namespace vu;
        if(reference) return;
        ++motionCalls;
#ifdef LAB_NVOF
        if(nvof) {
            try {
                nvof->run(g,cur[nvof->divisor==2?1:2],flow,fresh);
            } catch(const std::exception &e) {
                // A failed right eye may leave a valid-looking left flow. Drop the
                // entire pair of vectors and both sessions. Use a current-only
                // reset for this pair and seed shader history for the next pair.
                printf("Hardware motion failed. Resetting both eyes and switching to shader flow. %s\n",e.what());
                ++motionFailures;
                nvof.reset();
                motionLabel="shader";
                fresh=reset=true;
                float zero[4]{};
                g.ctx->ClearUnorderedAccessViewFloat(flow.uav.Get(),zero);
                g.ctx->ClearUnorderedAccessViewFloat(lastFlow.uav.Get(),zero);
                g.constants(shaderParams);
                for(int i=3;i<=4;++i)
                    g.run(SH_T_DOWN_L2+i-2,cur[i].w,cur[i].h,2,{cur[i-1].srv.Get()},
                          {cur[i].uav.Get(),pack[i-1].uav.Get()});
            }
            return;
        }
#endif
        // Stereo interop uses b0 for pack/unpack dimensions. Restore the motion
        // constants even when interop failed and the pair fell back to HLSL.
        g.constants(shaderParams);
        g.run(SH_T_SEARCH,coarse.w,coarse.h,2,{cur[4].srv.Get(),prev[4].srv.Get(),lastFlow.srv.Get(),ctrl.srv.Get()},{coarse.uav.Get()});
        g.run(SH_T_LK_T,local.w,local.h,2,{pack[1].srv.Get(),pack[2].srv.Get(),pack[3].srv.Get(),prev[1].srv.Get(),
              prev[2].srv.Get(),prev[3].srv.Get(),coarse.srv.Get(),ctrl.srv.Get()},{local.uav.Get()});
        g.run(SH_T_GLOBAL,1,1,2,{local.srv.Get(),ctrl.srv.Get()},{model.uav.Get()});
        g.run(SH_T_REFINE,flow.w,flow.h,2,{local.srv.Get(),model.srv.Get(),lastFlow.srv.Get(),pack[1].srv.Get(),
              prev[1].srv.Get(),ctrl.srv.Get()},{flow.uav.Get()});
    }
    std::array<Eye,2> convert(Gpu &g,const Pair &pair,const Region &r,Samples mode,bool reset,
                              const Surface *truth,float jitterX=0,float jitterY=0) {
        const auto &d=r.work;
        auto work=r.subset(pair,false);
        if (reference!=(truth!=nullptr) || reference!=(mode==Samples::Reference) ||
            (!reference && (jitterX!=0 || jitterY!=0))) throw std::runtime_error("Reference leakage");
        std::array<Eye,2> records;
        for(unsigned e=0;e<2;++e) {
            auto &b=eye[e];
            struct { unsigned size[4]; float proj[4]; int rect[4]; } p{
                {d.w,d.h,e,unsigned(reset)},{d.focal,d.baseline,d.nearZ,d.farZ},
                {int(r.source[e].x-r.box.x),int(r.source[e].y-r.box.y),r.dx[e],r.dy[e]}};
            g.constants(p);
            auto destinations={b.depth.uav.Get(),b.validity.uav.Get(),b.motion.uav.Get(),b.confidence.uav.Get(),b.reactive.uav.Get()};
            if(reference) g.run(PrepareKnown,d.w,d.h,1,{truth->srv.Get()},destinations);
            else g.run(PrepareEstimated,d.w,d.h,1,{colors.srv.Get(),cur[2].srv.Get(),match.srv.Get(),flow.srv.Get(),prev[1].srv.Get()},destinations);
            records[e]=Eye{pair[e].frame,e,work[e].rect,d,b.color.t.Get(),b.depth.t.Get(),b.validity.t.Get(),b.motion.t.Get(),
                           b.confidence.t.Get(),b.reactive.t.Get(),exposure.t.Get(),b.output.t.Get(),1000.f/90.f,jitterX,jitterY,mode,reset};
        }
        return records;
    }
    void compose(Gpu &g,const Pair &views,const Region &r) {
        if(!r.enabled) return;
        for(unsigned e=0;e<2;++e) {
            auto &v=views[e];
            auto &d=r.full;
            struct { unsigned dims[4]; Rect local,visible; unsigned sub[4]; } p{
                {d.w,d.h,d.ow,d.oh},r.source[e],r.visible[e],
                {v.rect.x,v.rect.y,v.slice,std::max(4u,d.ow/80)}};
            g.constants(p);
            g.run(Composite,d.ow,d.oh,1,{v.srv,eye[e].output.srv.Get()},{eye[e].present.uav.Get()});
        }
    }
    void remember(Gpu &g,const Pair &views,const Region &r) {
        if(!r.tracked) return;
        for(unsigned e=0;e<2;++e) {
            auto &v=views[e];
            struct { Rect area; unsigned view[4]; } p{v.rect,{v.slice,e,0,0}};
            g.constants(p);
            g.run(Cache,r.full.w,r.full.h,1,{v.srv},{cache.uav.Get()});
        }
    }
    void advance() {
        if (reference) return;
        for(int i=1;i<=4;++i) std::swap(cur[i],prev[i]);
        std::swap(flow,lastFlow);
    }
};
} // namespace lab
