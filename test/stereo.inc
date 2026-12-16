// Exercise actual D3D11 state capture, not just the standalone rectangle math.
#include "../src/stereo.h"

static void CheckStereo(Gfx &g, const std::vector<Image> &images, bool shared, ID3D11Texture2D *array)
{
    using namespace vu;
    printf("[stereo measurements]\n");
    StereoLayout math;
    math.valid=true;
    math.viewports=1; math.rtW=math.rtH=800;
    math.vp={0,0,800,200}; math.Identify();
    CHECK(math.side==-1,"a quarter-height atlas tile has no implicit eye");
    math.vp={0,0,400,800}; math.Identify(2,1,1);
    CHECK(math.side==-1 && math.kind==kLayoutConflict,"conflicting slice and viewport stay unknown");
    math.viewports=2; math.Identify();
    CHECK(math.side==-1,"a draw with several viewports is ambiguous");
    math.viewports=1; math.vp={11,0,400,800}; math.Identify();
    CHECK(math.side==-1,"an offset crop is not a stereo layout");

    HANDLE map=nullptr;
    auto *sh=OpenTestChannel(&map);
    CHECK(sh && sh->layout==kVuLayout,"test-only measurement channel");
    if (!sh) { if (map) CloseHandle(map); return; }
    VuStatus st{};
    bool ready=WaitStatus(g,sh,st,[](const VuStatus &s,const void *) { return s.pid>0; },nullptr);
    CHECK(ready,"initial measurements published");
    auto original=st.current;
    auto cfg=original;
    cfg.enabled=1; cfg.mode=kVuModeBilinear; cfg.upscaleFactor=1.f; cfg.pixelPercent=0;
    cfg.minWidth=cfg.minHeight=1000; cfg.minAspect=.6f; cfg.maxAspect=1.6f;
    cfg.requireShared=shared; cfg.excludeCount=cfg.hotkeys=cfg.tint=0;
    cfg.referenceW=cfg.referenceH=0;
    auto apply=[&](const VuSettings &s) {
        const auto seq=WriteSettings(sh,s);
        return WaitStatus(g,sh,st,[](const VuStatus &q,const void *arg) {
            return (int32_t)q.appliedSeq==*(const int32_t*)arg;
        },&seq);
    };
    CHECK(apply(cfg),"Native spatial test configuration");
    ID3D11Texture2D *src[2]{};
    ID3D11ShaderResourceView *single[2]{}, *slices[2]{};
    for (int i=0;i<2;++i) {
        src[i]=MakeTexture(g,DXGI_FORMAT_R8G8B8A8_TYPELESS,{images[i]},shared?D3D11_RESOURCE_MISC_SHARED:0);
        if (src[i]) single[i]=MakeView(g,src[i],DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,0);
        slices[i]=MakeView(g,array,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,i);
    }
    const int w=192,h=208;
    ID3D11RenderTargetView *flat=nullptr,*layers[2]{};
    auto target=[&](UINT layers,ID3D11RenderTargetView **views) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width=w*2; td.Height=h*2; td.MipLevels=1; td.ArraySize=layers;
        td.SampleDesc.Count=1; td.Format=DXGI_FORMAT_R8G8B8A8_UNORM; td.BindFlags=D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D *tex=nullptr;
        if (FAILED(g.dev->CreateTexture2D(&td,nullptr,&tex))) return false;
        for (UINT i=0;i<layers;++i) {
            D3D11_RENDER_TARGET_VIEW_DESC v{};
            v.Format=td.Format;
            v.ViewDimension=layers==1 ? D3D11_RTV_DIMENSION_TEXTURE2D : D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
            if (layers==2) { v.Texture2DArray.FirstArraySlice=i; v.Texture2DArray.ArraySize=1; }
            g.dev->CreateRenderTargetView(tex,&v,views+i);
        }
        SafeRelease(tex);
        return views[0] && views[layers-1];
    };
    ID3D11RasterizerState *scissor=nullptr;
    D3D11_RASTERIZER_DESC rs{};
    rs.CullMode=D3D11_CULL_NONE; rs.FillMode=D3D11_FILL_SOLID; rs.ScissorEnable=TRUE;
    g.dev->CreateRasterizerState(&rs,&scissor);
    bool ok=single[0] && single[1] && slices[0] && slices[1] && scissor && target(1,&flat) && target(2,layers);
    CHECK(ok,"two separate single-slice sources, SRV and RTV slice targets");
    auto draw=[&](LayoutKind kind,int e,ID3D11ShaderResourceView *v) {
        const bool horizontal=kind==kViewportX || kind==kLayoutConflict, vertical=kind==kViewportY;
        D3D11_VIEWPORT vp={(float)(horizontal?e*w:0),(float)(vertical?e*h:0),
            (float)(horizontal?w:2*w),(float)(vertical?h:2*h),0,1};
        D3D11_RECT rect{kind==kScissorX ? e*w : 0,kind==kScissorY ? e*h : 0,
                        kind==kScissorX ? (e+1)*w : 2*w,kind==kScissorY ? (e+1)*h : 2*h};
        auto *rc=g.rc;
        auto *rtv=kind==kOutputSlice ? layers[e] : flat;
        float cb[8]={vp.Width,vp.Height,vp.TopLeftX,vp.TopLeftY,0,0,1,1};
        rc->UpdateSubresource(g.cb,0,nullptr,cb,0,0);
        rc->OMSetRenderTargets(1,&rtv,nullptr);
        rc->RSSetState(kind==kScissorX || kind==kScissorY ? scissor : nullptr);
        rc->RSSetScissorRects(1,&rect);
        rc->RSSetViewports(1,&vp);
        rc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        rc->VSSetShader(g.vs,nullptr,0);
        rc->PSSetShader(g.ps,nullptr,0);
        rc->PSSetSamplers(0,1,&g.point);
        rc->PSSetConstantBuffers(0,1,&g.cb);
        rc->PSSetShaderResources(0,1,&v);
        rc->Draw(3,0);
        rc->Draw(3,0); // repeated draw, never the opposite eye
        v=nullptr;
        rc->PSSetShaderResources(0,1,&v);
        rc->OMSetRenderTargets(0,nullptr,nullptr);
        rc->RSSetState(nullptr);
        Submit(g);
    };
    auto sample=[&](LayoutKind kind,bool mono=false,bool one=false) {
        const DWORD t=GetTickCount();
        do {
            for (int e:{1,0}) {
                if (one && e==1) continue;
                auto *v=kind==kInputSlice?slices[e]:kind==kLayoutConflict?slices[1-e]:single[mono?0:e];
                draw(kind,e,v);
            }
            Pump(g);
            g.ctx->Flush();
            Sleep(15);
        } while (GetTickCount()-t<550);
        return ReadStatus(sh,st);
    };
    if (ok) {
        for (auto k:{kViewportX,kViewportY,kScissorX,kScissorY,kOutputSlice,kInputSlice}) {
            bool good=sample(k);
            for (auto &e:st.eyes) good=good && e.layout==(unsigned)k && e.w==1200 && e.h==1300 &&
                                      e.outW==1200 && e.outH==1300 && e.frames>0;
            CHECK(good,"layout %u reports two independent Native views, right drawn first (%u/%u)",
                  (unsigned)k,st.eyes[0].layout,st.eyes[1].layout);
        }
        sample(kLayoutUnknown);
        CHECK(sample(kLayoutUnknown) && !st.eyes[0].w && !st.eyes[1].w && !st.pairSamples,
              "repeated full-viewport draws expire both old readings and paired timing");
        CHECK(sample(kLayoutConflict) && !st.eyes[0].w && !st.eyes[1].w,"contradictory inputs never authorize a pair");
        CHECK(sample(kViewportX,true) && !(st.eyes[0].w && st.eyes[1].w) && !st.pairSamples,
              "one mono resource sampled on both sides is not a pair");
        CHECK(sample(kViewportX,false,true) && st.eyes[0].w && !st.eyes[1].w,"one missing eye stays missing");
        CHECK(sample(kViewportX) && st.eyes[0].w && st.eyes[1].w,"a second independent texture recovers stereo");
        cfg.referenceW=cfg.referenceH=2880;
        CHECK(apply(cfg) && sample(kViewportX) && !st.eyes[0].w && !st.eyes[1].w && !st.pairSamples,
              "a smaller mirror cannot renew scene evidence");
        cfg.referenceW=1200; cfg.referenceH=1300;
        CHECK(apply(cfg) && sample(kViewportY) && st.eyes[0].w && st.eyes[1].w,"matching scene reference is measured");
        cfg.enabled=0;
        CHECK(apply(cfg) && !st.eyes[0].w && !st.eyes[1].w && !st.pairSamples,"disable immediately clears old stereo evidence");
    }
    ClearAll(g);
    if (ok) {
        cfg.enabled=cfg.fitStream=cfg.tint=1;
        cfg.mode=kVuModeFsr; cfg.upscaleFactor=2; cfg.sharpness=.30f;
        cfg.temporalArea=cfg.sharpArea=1; cfg.patch=cfg.gazeFollow=0;
        for (int fx:{0,1,2}) {
            cfg.fxaa=fx;
            CHECK(apply(cfg) && st.current.fitStream && st.current.fxaa==fx, "stream fit enabled, FXAA %d",fx);
            for (int i=0;i<2;++i) {
                ID3D11ShaderResourceView *bound=nullptr;
                Image image=CompositorSample(g,single[i],1200,1300,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,&bound);
                UINT bw=0,bh=0;
                if (bound) ViewSize(bound,&bw,&bh);
                bool centered=bound && bound!=single[i] && bw==1200 && bh==1300;
                for (int axis:{0,1}) for (int sign:{-1,1}) {
                    auto sample=[&](int d) {return image.at(600+(axis?0:d*sign),650+(axis?d*sign:0));};
                    const auto *edge=sample(216), *bar=sample(72);
                    centered &= edge[0]>.9f && edge[1]>.9f && edge[2]<.1f &&
                                bar[0]<.1f && bar[1]>.9f && bar[2]>.9f;
                }
                CHECK(centered,"2x stream fit: original surface and centered grid on all sides, eye %d FXAA %d",i,fx);
                SafeRelease(bound);
            }
        }
        // The game can keep a large swapchain across render-scale changes.
        // Move the active picture to the opposite corner of the same texture.
        // Check the final pixels, including the area the previous frame used.
        // The large optional case replays a 1052-square VRChat viewport.
        // Leave it out of the default check on memory-constrained headsets.
        const bool large=EnvStr("VRUPSCALE_TEST_LARGE_PAD")[0]=='1';
        for (int step=0;step<(large?4:3);++step) {
            const bool replay=step==3, offset=step==1 || step==2;
            const UINT tw=replay?2900:1200, th=replay?2900:1300;
            const UINT cw=replay?1052:offset?480:600, ch=replay?1052:offset?520:650;
            const UINT x=offset?tw-cw:0, y=offset?th-ch:0;
            if (replay) {
                ClearAll(g);
                D3D11_TEXTURE2D_DESC desc{};
                src[0]->GetDesc(&desc);
                desc.Width=tw;
                desc.Height=th;
                SafeRelease(single[0]); SafeRelease(src[0]);
                g.dev->CreateTexture2D(&desc,nullptr,&src[0]);
                if (src[0]) single[0]=MakeView(g,src[0],DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,0);
                CHECK(single[0],"large padded texture ready");
                if (!single[0]) break;
            }
            cfg.fxaa=replay?0:step;
            cfg.referenceW=cw; cfg.referenceH=ch;
            cfg.temporalArea=cfg.sharpArea=step==2?.6f:1.f;
            cfg.patch=0;
            CHECK(apply(cfg),"padded input request with FXAA %d",cfg.fxaa);
            sh->command=kVuCmdResolutionChanging;
            MemoryBarrier();
            InterlockedIncrement((volatile LONG *)&sh->commandSeq);
            D3D11_BOX box{x,y,0,x+cw,y+ch,1};
            std::vector<uint32_t> pixels(tw*th,0xff00ff00u);
            g.ctx->UpdateSubresource(src[0],0,nullptr,pixels.data(),tw*4,0);
            DWORD tick=GetTickCount();
            bool found=false;
            for (int f=0;GetTickCount()-tick<4500;++f) {
                std::fill_n(pixels.data(),cw*ch,f%2?0xff804080u:0xff608060u);
                g.ctx->UpdateSubresource(src[0],0,&box,pixels.data(),cw*4,0);
                draw(kLayoutUnknown,0,single[0]);
                Pump(g);
                g.ctx->Flush();
                Sleep(18);
                if (!ReadStatus(sh,st)) continue;
                auto *t=FindTex(st,tw,th);
                if (t && abs((int)t->contentW-(int)cw)<=2 && abs((int)t->contentH-(int)ch)<=2 &&
                    t->contentOutW==2*t->contentW && t->contentOutH==2*t->contentH) { found=true; break; }
            }
            const auto *processed=FindTex(st,tw,th);
            CHECK(found && processed && processed->spatialTick &&
                  processed->scratchW==processed->contentOutW+96 && processed->scratchH==processed->contentOutH+96,
                  "compact FSR span follows %ux%u at %u,%u",cw,ch,x,y);
            if (replay && processed)
                printf("         padded %ux%u active %ux%u FSR %ux%u scratch %ux%u\n",
                       tw,th,processed->contentW,processed->contentH,processed->contentOutW,processed->contentOutH,
                       processed->scratchW,processed->scratchH);
            Image frame=CompositorSample(g,single[0],tw,th,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
            bool centered=true;
            const int cx=x+cw/2, cy=y+ch/2;
            for (int axis:{0,1}) for(int sign:{-1,1}) {
                int radius=(int)lround(cw*.18)*sign;
                auto *edge=frame.at(cx+(axis?0:radius),cy+(axis?radius:0));
                centered &= edge[0]>.9f && edge[1]>.9f && edge[2]<.1f;
            }
            auto *outside=frame.at(offset?300:tw-240,offset?325:th-260);
            CHECK(centered && outside[0]<.01f && outside[1]>.99f && outside[2]<.01f,
                "padded stream keeps all four grid edges and current padding, FXAA %d",cfg.fxaa);
        }
        ClearAll(g);
    }
    SafeRelease(flat); SafeRelease(scissor);
    for (int i=0;i<2;++i) { SafeRelease(layers[i]); SafeRelease(slices[i]); SafeRelease(single[i]); SafeRelease(src[i]); }
    CHECK(apply(original),"test settings restored");
    UnmapViewOfFile(sh); CloseHandle(map);
    Settle(g);
}
