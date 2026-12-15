// Isolated synthetic D3D11 renderer. No DLL injection, no OpenVR or game connection.
#include "present.hpp"
#include "measure.hpp"
#include <cstdlib>
#include <limits>
#include <string>

namespace lab {
struct Options {
    Geometry geometry;
    Samples sampling=Samples::Withheld;
    std::string layout="array",depth="hlsl",motion="shader";
    bool warp=false, aa=false, checks=false, passes=false,failMotion=false;
    std::string region="full",history="reset",scene="mixed",control;
    float work=.5f;
    int frames=90,warmup=8,seconds=0,scoreEvery=1,offset=0;
    double budget=0;
};
static void require(bool test,const char *label) {
    if(!test) throw std::runtime_error(label);
}
static double real(const char *s) {
    char *end=nullptr;
    auto n=strtod(s,&end);
    require(s!=end && !*end && std::isfinite(n) && n>=0 && n<=100000,"Invalid number");
    return n;
}
static Options parse(int n,char **v) {
    Options o;
    double factor=1.5;
    for(int i=1;i<n;++i) {
        std::string k=v[i];
        if (k=="--warp") o.warp=true;
        else if(k=="--checks") o.checks=true;
        else if(k=="--fail-right-motion") o.failMotion=true;
        else if(k=="--passes") o.passes=true;
        else if(k=="--aa") o.aa=true;
        else {
            if (++i>=n) throw std::runtime_error("Missing option value");
            std::string a=v[i];
            if (k=="--sampling") {
                if(a=="reference") o.sampling=Samples::Reference;
                else if(a=="withheld") o.sampling=Samples::Withheld;
                else if(a=="unjittered") o.sampling=Samples::Unjittered;
                else throw std::runtime_error("Use reference, withheld or unjittered");
            } else if(k=="--layout") o.layout=a;
            else if(k=="--depth") o.depth=a;
            else if(k=="--motion") o.motion=a;
            else if(k=="--region") o.region=a;
            else if(k=="--control") o.control=a;
            else if(k=="--start-frame") o.offset=int(real(v[i]));
            else if(k=="--scene") o.scene=a;
            else if(k=="--history") o.history=a;
            else if(k=="--work") o.work=float(real(v[i]));
            else if(k=="--frames") o.frames=int(real(v[i]));
            else if(k=="--seconds") o.seconds=int(real(v[i]));
            else if(k=="--warmup") o.warmup=int(real(v[i]));
            else if(k=="--size") o.geometry.ow=o.geometry.oh=unsigned(real(v[i]));
            else if(k=="--factor") factor=real(v[i]);
            else if(k=="--score-every") o.scoreEvery=int(real(v[i]));
            else if(k=="--budget-ms") o.budget=real(v[i]);
            else throw std::runtime_error("Unknown option");
        }
    }
    require(o.frames>0 && o.scoreEvery>0 && factor>=1 && factor<=3 && o.seconds<=600,"Invalid test duration/scale");
    require(o.layout=="array" || o.layout=="separate" || o.layout=="sbs","Unknown layout");
    require(o.region=="full" || o.region=="fixed" || o.region=="tracked","Invalid region");
    require(o.work==.4f || o.work==.5f || o.work==.6f,"Choose 0.4, 0.5 or 0.6 processing per axis");
    require(o.history=="reset" || o.history=="overlap","Use reset or overlap history");
    require(o.scene=="mixed" || o.scene=="checker","Use mixed or checker scene");
#ifdef LAB_CONTROL
    require(o.control=="fsr" || o.control=="hybrid" || o.control=="temporal" || o.control=="bilinear" ||
            o.control=="passthrough","Select a standard comparison mode");
    require(o.layout=="array" && o.sampling!=Samples::Reference && o.motion=="shader" && o.depth=="hlsl",
            "The standard proxy comparison accepts color arrays only");
    require((o.control!="bilinear" && o.control!="passthrough") || o.region=="full","This control has no region");
#else
    require(o.control.empty(),"Build the separate control process for standard comparisons");
#endif
    require(!o.passes || o.control=="hybrid" || o.control=="temporal","Pass timings are a separate temporal test");
    if(o.region!="full") {
#if !defined(LAB_FSR2) && !defined(LAB_CONTROL)
        throw std::runtime_error("Regional processing has only been implemented for the FSR2 trial");
#endif
        require(o.sampling!=Samples::Reference,"Regional trials use color only");
        require(o.motion=="shader" && o.depth=="hlsl","Regional inputs require local HLSL analysis");
    }
    require(o.motion=="shader" || o.motion=="nvof-quarter" || o.motion=="nvof-half","Unknown motion choice");
    require(!o.failMotion || (o.checks && !o.seconds && o.motion!="shader" && o.sampling!=Samples::Reference &&
                             o.region=="full" && o.warmup==0 && o.frames>=8),
            "Use --checks --warmup 0 --frames 8 and hardware motion for the recovery test");
    require(o.depth=="hlsl" || o.depth=="tensorrt" || o.depth=="cuda","Unknown depth choice");
    o.geometry.w=unsigned(lround(o.geometry.ow/factor)); o.geometry.h=unsigned(lround(o.geometry.oh/factor));
    o.geometry.focal=o.geometry.w*.625f;
    require(o.geometry.valid(),"Unsupported source dimensions or calibration");
    return o;
}
float halton(unsigned i,unsigned base) {
    float x=0, scale=1;
    while (i) {scale/=base; x+=scale*(i%base); i/=base;}
    return x-.5f;
}
struct Renderer {
    Surface array,source[2],truth,high,lastError;
    uint64_t previousScore=0;
    float jx=0,jy=0;
    void init(Gpu &g,const Options &o) {
        const auto &d=o.geometry;
        g.load(RenderLow,L"scene.hlsl","REFERENCE_TARGET",false);
        g.load(RenderHigh,L"scene.hlsl","REFERENCE_TARGET",true);
        g.load(Score,L"score.hlsl");
        array=g.surface(d.w,d.h,rgba,2);
        truth=g.surface(d.w,d.h,rgba,2);
        high=g.surface(d.ow,d.oh,rgba,2);
        lastError=g.surface(ceilDiv(d.ow,4),ceilDiv(d.oh,4),scalar,2);
        if(o.layout=="separate") for(auto &t:source) t=g.surface(d.w,d.h,rgba);
        else if(o.layout=="sbs") source[0]=g.surface(2*d.w+8,d.h+4,rgba);
    }
    Pair draw(Gpu &g,const Options &o,uint64_t frame) {
        const auto &d=o.geometry;
        const unsigned period=(unsigned)std::max(1.,std::floor(8.*d.ow*d.ow/d.w/d.w));
        unsigned k=1+(unsigned)((frame-1)%period);
        jx=o.sampling==Samples::Unjittered?0:halton(k,2);
        jy=o.sampling==Samples::Unjittered?0:halton(k,3);
        struct { unsigned dims[4]; float phase[4],crop[4]; } p{
            {d.w,d.h,d.ow,d.oh},{jx,jy,float(frame%720),float(o.aa)},{float(o.scene=="checker"),0,0,0}};
        g.constants(p);
        g.run(RenderLow,d.w,d.h,2,{}, {array.uav.Get(),truth.uav.Get()});
        Pair result;
        for(unsigned e=0;e<2;++e) {
            result[e]={array.t.Get(),e,{0,0,d.w,d.h},frame,true,array.srv.Get()};
            if(o.layout=="separate") {
                g.ctx->CopySubresourceRegion(source[e].t.Get(),0,0,0,0,array.t.Get(),e,nullptr);
                result[e].texture=source[e].t.Get(); result[e].slice=0; result[e].srv=source[e].srv.Get();
            } else if(o.layout=="sbs") {
                unsigned x=2+e*(d.w+4);
                g.ctx->CopySubresourceRegion(source[0].t.Get(),0,x,2,0,array.t.Get(),e,nullptr);
                result[e]={source[0].t.Get(),0,{x,2,d.w,d.h},frame,true,source[0].srv.Get()};
            }
        }
        return result;
    }
    void score(Gpu &g,Analysis &a,Measures &m,const Region &r,uint64_t frame,SRV presented,bool control,bool reset,bool spatialControl) {
        const bool evaluated=presented!=nullptr;
        const unsigned flags=unsigned(evaluated) | (control?2u:0u) |
            (previousScore && previousScore+1==frame && frame%720!=0 ? 4u:0u);
        previousScore=frame;
        const auto &d=r.full;
        struct {unsigned dims[4]; float phase[4],crop[4];} p{
            {d.w,d.h,d.ow,d.oh},{0,0,float(frame%720),0},{float(r.checker),0,0,0}};
        if(evaluated) {
            g.constants(p);
            g.run(RenderHigh,d.ow,d.oh,2,{}, {high.uav.Get()});
        }
        // Each counter is bounded by two eyes * samples * 4,000.
        unsigned stride=4;
        while(2ull*ceilDiv(d.ow,stride)*ceilDiv(d.oh,stride)*4000>4000000000ull) stride*=2;
        for(unsigned e=0;e<2;++e) {
            auto &b=a.eye[e];
            struct { unsigned dims[4]; float proj[4]; unsigned format[4]; int rect[4]; Rect visible; unsigned lab[4]; } c{
                {r.work.w,r.work.h,d.ow,d.oh},{d.focal,d.baseline,d.nearZ,d.farZ},{e,unsigned(reset),flags,stride},
                {int(r.source[e].x),int(r.source[e].y),r.dx[e],r.dy[e]},r.scoreBounds(e,spatialControl),{d.w,d.h,r.age,std::max(4u,d.ow/80)}};
            g.constants(c);
            g.run(Score,ceilDiv(d.ow,stride),ceilDiv(d.oh,stride),1,
                 {truth.srv.Get(),b.depth.srv.Get(),b.validity.srv.Get(),b.motion.srv.Get(),b.confidence.srv.Get(),
                  presented,high.srv.Get(),array.srv.Get()},{m.counters.uav.Get(),lastError.uav.Get()});
        }
    }
};

struct ThrowOnRight final:Backend {
    unsigned called=0,released=0;
    const char *name() const override {return "failure test";}
    void init(ID3D11Device*,ID3D11DeviceContext*,const Geometry&,UINT) override {}
    void evaluate(ID3D11DeviceContext*,const Eye &eye) override {
        ++called;
        if(eye.side) throw std::runtime_error("synthetic right-eye error");
    }
    void close() noexcept override {++released;}
};
void testGate(const Pair &views,const Geometry &d,const std::array<Eye,2> &inputs) {
    Pair bad=views; bad[1].ready=false;
    require(!complete(bad,d),"late eye not rejected");
    bad=views; ++bad[1].frame; require(!complete(bad,d),"frame mismatch");
    bad=views; bad[1]=bad[0]; require(!complete(bad,d),"duplicate eye");
    bad=views; bad[1].rect.x=UINT_MAX; require(!complete(bad,d),"bounds wrap");
    auto unknown=d; unknown.rectified=false;
    require(!complete(views,unknown),"unknown calibration");
    Gate gate;
    require(gate.begin(true,1)==Action::NewPair && gate.needsReset,"first reset");
    gate.commit(1);
    require(gate.begin(true,1)==Action::Repeat && !gate.needsReset,"repeat advanced history");
    require(gate.begin(false,2)==Action::Original && gate.needsReset,"incomplete pair");
    require(gate.begin(true,3)==Action::NewPair && gate.needsReset,"gap reset");
    gate.commit(3);
    require(gate.begin(true,2)==Action::Original,"stale pair");
    gate.budget(12,11); gate.budget(12,11); gate.budget(4,11);
    require(!gate.unavailable,"premature budget lockout");
    for(int i=0;i<3;i++) gate.budget(12,11);
    require(gate.unavailable,"missed budget lockout");
    ThrowOnRight fail; Gate error;
    auto reject=[&](auto change) {
        auto invalid=inputs;
        change(invalid[0],invalid[1]);
        require(!evaluatePair(fail,nullptr,invalid,error) && !fail.called && !error.published &&
                !error.unavailable && error.needsReset,"partial dispatch on invalid input");
    };
    reject([](Eye&,Eye &r){r.depth=nullptr;});
    reject([](Eye &l,Eye &r){r.output=l.color;});
    reject([](Eye &l,Eye &r){r.output=l.output;});
    reject([](Eye &l,Eye &r){r.motion=l.motion;});
    reject([](Eye &l,Eye &r){r.depth=l.depth;});
    reject([](Eye &l,Eye &r){r.color=l.color;});
    reject([](Eye&,Eye &r){r.frameMs+=1;});
    reject([](Eye&,Eye &r){r.size.baseline*=2;});
    reject([](Eye &l,Eye &r){l.reset=r.reset=false;});
    reject([](Eye &l,Eye &r){l.sampling=r.sampling=Samples::Withheld;r.jitterX=.25f;});
    require(!evaluatePair(fail,nullptr,inputs,error) && fail.called==2 && fail.released==1 &&
            !error.published && error.unavailable,"one-eye failure was published");
    require(!evaluatePair(fail,nullptr,inputs,error) && fail.called==2,"failed backend retried");
    puts("PASS stereo ownership, missing/late/stale views, calibration, resource aliases, input timing, jitter, repeats, discontinuity, pair rollback, budget lockout");
}

static double clockMs() {
    static LARGE_INTEGER frequency=[](){ LARGE_INTEGER n; QueryPerformanceFrequency(&n); return n; }();
    LARGE_INTEGER n; QueryPerformanceCounter(&n);
    return 1000.*n.QuadPart/frequency.QuadPart;
}
struct Pacer {
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_MODIFY_STATE|SYNCHRONIZE);
    ~Pacer() { if(timer) CloseHandle(timer); }
    void until(double deadline) {
        LARGE_INTEGER dt;
        dt.QuadPart=-LONGLONG((deadline-clockMs()-.15)*10000.);
        if(timer && dt.QuadPart<0 && SetWaitableTimer(timer,&dt,0,nullptr,nullptr,FALSE)) WaitForSingleObject(timer,25);
        while(clockMs()<deadline) Sleep(0);
    }
};
static int run(const Options &o) {
    const auto &d=o.geometry;
    Gpu g; g.init(o.warp);
    std::unique_ptr<Backend> backend;
#if defined(LAB_FSR2) || defined(LAB_DLSS)
    backend=makeBackend();
#endif
    const bool control=!o.control.empty();
    const bool evaluated=backend!=nullptr || control;
    const char *sampling=o.sampling==Samples::Reference?"reference":o.sampling==Samples::Withheld?"withheld":"unjittered";
    printf("Experiment %s, %ux%u to %ux%u, %s, %s, source AA %d\n",backend?backend->name():control?o.control.c_str():"inputs only",
           d.w,d.h,d.ow,d.oh,sampling,o.layout.c_str(),o.aa);
    Renderer render; Analysis a; Measures m; Gate gate;
    Region region;
    region.init(d,o.region,o.work,control || o.history=="overlap",o.scene=="checker");
    render.init(g,o); m.create(g);
    Presenter presenter;
    if(evaluated) presenter.create(g,d,control);
#ifdef LAB_CONTROL
    Standard standard;
    standard.create(g,d,region.tracked);
    a.motionLabel=a.depthLabel="none";
#else
    a.create(g,region,o.sampling==Samples::Reference,o.layout=="array");
    a.selectDepth(g,o.depth);
    a.selectMotion(g,o.motion);
    if(o.failMotion) {
#ifdef LAB_NVOF
        require(a.nvof!=nullptr,"Recovery test requires an active optical flow session");
        a.nvof->failRightOnce=true;
#else
        throw std::runtime_error("Recovery test requires the optical flow build");
#endif
    }
#endif
    if(backend) {
        try {
            Gpu::Scope scope(g);
            backend->init(g.d.Get(),g.ctx.Get(),region.work,g.desc.VendorId);
        } catch(const std::exception &e) {
            gate.fail(e.what()); backend->close();
        } catch(...) {gate.fail("backend initialization error"); backend->close();}
        if(gate.unavailable) {
            fprintf(stderr,"ORIGINAL PAIR. %s\n",gate.reason.c_str());
            return 3;
        }
    }
    // Establish non-default state outside our isolated compute passes.
    g.ctx->CSSetConstantBuffers(0,1,g.cb.GetAddressOf());
    g.ctx->PSSetShaderResources(0,1,render.array.srv.GetAddressOf());
    D3D11_VIEWPORT viewport={5,7,111,113,0,1}; g.ctx->RSSetViewports(1,&viewport);
    double start=0,next=clockMs();
    unsigned evaluations=0, submitted=0;
    Pacer pace;
    for (int i=-o.warmup;;++i) {
        if(i==0) start=next=clockMs();
        if (i>=0 && (o.seconds?clockMs()-start>=o.seconds*1000.:i>=o.frames)) break;
        m.poll(g,gate,o.budget);
        if(gate.unavailable) break;
        uint64_t frame=uint64_t(i+o.warmup+1+o.offset);
        const bool first=i==-o.warmup;
        if(i>=0) ++submitted;
        {
            Gpu::Scope scope(g);
            if(i>=0) m.begin(g);
            const double before=clockMs();
            Pair views=render.draw(g,o,frame); m.mark(g,1);
            const double afterGame=clockMs();
            require(gate.begin(complete(views,d),frame)==Action::NewPair,"Incomplete synthetic pair");
            const bool locked=region.locked;
            bool reset=region.place(frame,gate.needsReset || frame%720==0);
            if(!locked && region.locked) puts("Too many crop resets. Fixed center for remaining frames.");
            gate.needsReset=reset;
#ifdef LAB_CONTROL
            standard.submit(g,views,region,frame);
            for(int stage=2;stage<7;++stage) m.mark(g,stage);
            presenter.draw(g,standard.eye[0].Get(),standard.eye[1].Get());
            gate.commit(frame);
            for(int stage=7;stage<=10;++stage) m.mark(g,stage);
#else
            a.submit(g,views,region); m.mark(g,2);
            a.pyramid(g,reset,region); m.mark(g,3);
            a.stereo(g); m.mark(g,4);
            a.motion(g,reset); gate.needsReset=reset; m.mark(g,5);
            if(o.failMotion && i==1)
                require(reset && a.motionFailures==1 && std::string(a.motionLabel)=="shader","Pair recovery failed");
            auto inputs=o.sampling==Samples::Reference ?
                a.convert(g,views,region,o.sampling,reset,&render.truth,render.jx,render.jy):
                a.convert(g,views,region,o.sampling,reset,nullptr);
            m.mark(g,6);
            if(o.checks && first) testGate(views,d,inputs);
            if(backend) {
                if(!evaluatePair(*backend,g.ctx.Get(),inputs,gate)) {
                    fprintf(stderr,"ORIGINAL PAIR. %s\n",gate.reason.c_str());
                    return 4;
                }
                evaluations+=2;
            } else gate.commit(frame);
            m.mark(g,7);
            a.compose(g,views,region);
            m.mark(g,8);
            a.remember(g,views,region);
            a.advance();
            m.mark(g,9);
            if(backend) {
                auto src=[&](int side) {auto &b=a.eye[side]; return (region.enabled?b.present:b.output).srv.Get();};
                presenter.draw(g,src(0),src(1));
            }
            m.mark(g,10);
#endif
            if(i>=0) {
                const double afterDraw=clockMs();
                m.samples[Measures::gameSubmit].push_back(afterGame-before);
                m.samples[Measures::frameSubmit].push_back(afterDraw-before);
            }
            if(m.record) m.record->shiftAge=region.age;
            if (m.record && i%o.scoreEvery==0) render.score(g,a,m,region,frame,presenter.image.Get(),control,reset,o.control=="fsr");
            m.end(g);
        }
        if(first || o.checks) {
            ComPtr<ID3D11Buffer> b; ComPtr<ID3D11ShaderResourceView> s;
            UINT n=1; D3D11_VIEWPORT v{};
            g.ctx->CSGetConstantBuffers(0,1,&b); g.ctx->PSGetShaderResources(0,1,&s); g.ctx->RSGetViewports(&n,&v);
            require(b.Get()==g.cb.Get() && s.Get()==render.array.srv.Get() && n==1 && !memcmp(&viewport,&v,sizeof(v)),
                    "Host D3D11 state changed");
        }
        check(g.d->GetDeviceRemovedReason(),"D3D11 device removed");
        g.ctx->Flush();
        if(o.seconds || (!o.warp && o.checks)) {
            next=std::max(clockMs(),next+1000./90);
            pace.until(next);
        } else if(!o.warp) pace.until(clockMs()+2);
    }
    double elapsed=clockMs()-start;
    m.drain(g,gate,o.budget);
    if (backend) backend->close();
    if(gate.unavailable) { fprintf(stderr,"ORIGINAL PAIR. %s\n",gate.reason.c_str()); return 5; }
    require(gate.published==o.warmup+submitted && evaluations==(backend?2*gate.published:0),"Unexpected backend dispatch count");
    require(a.stereoCalls==a.motionCalls && a.pyramids==a.motionCalls &&
            a.stereoCalls==(a.reference || control?0:gate.published),"Repeated input preparation");
#ifdef LAB_CONTROL
    standard.verify(o.control,gate.published,region.enabled);
    if(o.passes) standard.reportPasses();
#endif
    if(o.failMotion) {
        require(a.motionFailures==1 && gate.resets==2 && m.sums[5],"Missing shader motion after failed pair");
        puts("PASS simulated right-eye motion error reset both histories and resumed with shader flow");
    }
    require(m.count() && (control || m.sums[0]) && !m.sums[1],"Non-finite or missing GPU scores");
    if (evaluated) require(m.sums[17]>0 && m.sums[18]>0 && m.sums[28]>0,"Empty eye output or invalid stereo coverage");
    printf("PASS state restored, %u pairs, %u stereo matches, %u flow estimates, %u SDK evaluations, %u resets\n",
           gate.published,a.stereoCalls,a.motionCalls,evaluations,gate.resets);
    if(region.enabled) {
        require(m.sums[19] && m.sums[21] && m.sums[23],"Missing patch, seam or outside score");
        // The proxy latches samples by wall clock. For a tracked control, its
        // actual rectangle can differ from the script's nominal rectangle.
        if(!control || !region.tracked) require(m.ratio(24,23)<.00001,"Unexpected pixels outside the visible region");
        if(o.checks && region.tracked && gate.published>=360) {
            if(region.locked) {
                // A margin that forces too many resets is a negative trial.
                // Keep its evidence separate from sustained tracking results.
                require(!control && region.centered && region.fallbackFrames && region.shifts &&
                        region.visible[0].x==region.visible[1].x && region.visible[0].y==region.visible[1].y,
                        "Unsafe recovery after excessive crop resets");
            } else require(region.losses && region.shifts && region.hardShifts,"Tracking trial did not cover loss or jump");
        }
        printf("Region %s, visible %ux%u, processing %ux%u -> %ux%u, analysis %ux%u, shifts %u, large %u, centered %u\n",
               o.region.c_str(),region.visible[0].w,region.visible[0].h,region.work.w,region.work.h,region.work.ow,region.work.oh,
               region.aw,region.ah,region.shifts,region.hardShifts,region.losses);
    }
    printf("sampling,layout,motion,depth_backend,depth_failures,aa,input_w,input_h,target_w,target_h,submitted,measured,disjoint,lost,seconds,lab_bytes,valid_pct,disparity_mae,bad2_pct,motion_pct,motion_epe,psnr,linear_psnr,foreground_psnr,detail_psnr,game_ms,copy_ms,pyramid_ms,stereo_ms,motion_ms,convert_ms,both_ms,compose_ms,cache_ms,present_ms,total_ms,total_p95,total_p99,over_90hz,over_72hz,region,history,scene,work_w,work_h,analysis_w,analysis_h,patch_w,patch_h,shifts,hard_shifts,resets,losses,locked,overlap_pct,region_psnr,region_linear_psnr,seam_psnr,outside_bad_pct,shift_0,shift_1,shift_2,shift_3,shift_4,shift_5,shift_6,shift_7,shift_8,stable_db,stereo_residual_db,trail_db,glyph_db,temporal_residual_db,foreground_disparity_mae,scored_pixels,fixed_fallback_pairs,processing_ms,processing_p95,processing_p99,cpu_game_submit_ms,cpu_frame_submit_ms,cpu_frame_submit_p95,submitted_hz,shift_n0,shift_n1,shift_n2,shift_n3,shift_n4,shift_n5,shift_n6,shift_n7,shift_n8,stable_n,motion_failures\n");
    printf("%s,%s,%s,%s,%u,%d,%u,%u,%u,%u,%u,%u,%u,%u,%.3f,%zu,%.3f,%.4f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f",sampling,
           o.layout.c_str(),a.motionLabel,a.depthLabel,a.depthFailures,o.aa,d.w,d.h,d.ow,d.oh,submitted,m.count(),m.disjoint,m.lost,elapsed*.001,g.bytes,
           m.ratio(2,0,100),m.ratio(3,2,.01),m.ratio(4,2,100),m.ratio(5,0,100),m.ratio(6,5,.01),
           m.psnr(8,7,4000),m.psnr(9,7,4000),m.psnr(12,11,2000),m.psnr(14,13,2000));
    for (int i=0;i<=Measures::stages;++i) printf(",%.5f",m.percentile(i,50));
    printf(",%.5f,%.5f,%u,%u",m.percentile(Measures::stages,95),m.percentile(Measures::stages,99),m.missed90,m.missed72);
    printf(",%s,%s,%s,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.3f,%.4f,%.4f,%.4f,%.6f",
           o.region.c_str(),o.history.c_str(),o.scene.c_str(),region.work.w,region.work.h,region.aw,region.ah,
           region.work.ow,region.work.oh,region.shifts,region.hardShifts,gate.resets,region.losses,unsigned(region.locked),
           region.shifts?100*region.overlapSum/region.shifts:-1,m.psnr(27,26,4000),m.psnr(25,26,4000),m.psnr(22,21,4000),m.ratio(24,23,100));
    for(unsigned i=0;i<10;++i) printf(",%.4f",m.afterShift(i));
    printf(",%.4f,%.4f,%.4f,%.4f,%.4f,%llu,%u",m.psnr(29,28,4000),m.psnr(31,30,4000),m.psnr(33,32,4000),
           m.psnr(35,34,4000),m.ratio(16,15,.01),(unsigned long long)m.sums[7],region.fallbackFrames);
    printf(",%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.3f",m.percentile(Measures::processing,50),
           m.percentile(Measures::processing,95),m.percentile(Measures::processing,99),
           m.percentile(Measures::gameSubmit,50),m.percentile(Measures::frameSubmit,50),
           m.percentile(Measures::frameSubmit,95),submitted*1000./elapsed);
    for(auto count:m.ageSamples) printf(",%u",count);
    printf(",%u\n",a.motionFailures);
    if(o.checks && !control && !region.checker) {
        require(m.ratio(2,0)>.35 && m.ratio(3,2,.01)<3,"Stereo validity or disparity error");
        if(a.reference) require(m.ratio(2,0)>.999 && m.ratio(3,2,.01)<.03,"Analytic depth conversion");
        if(m.count()>2) require(m.ratio(5,0)>.15 && m.ratio(6,5,.01)<4,"Motion sign or confidence");
    }
    return 0;
}
} // namespace lab
int main(int argc,char **argv)
{
    setvbuf(stdout,nullptr,_IONBF,0);
    try {return lab::run(lab::parse(argc,argv));}
    catch (const std::exception &e) {fprintf(stderr,"FAIL %s\n",e.what());return 2;}
    catch (...) {fprintf(stderr,"FAIL unexpected backend exception\n");return 2;}
}
