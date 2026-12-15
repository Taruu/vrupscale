// Synthetic GPU timeline. Standalone test only. The game stage renders both eyes, then
// a GPU copy models submission and the same two compositor draws exercise the real proxy.
// No eye-image readback. A fixed pixel workload (not calibrated between modes) and target.
struct BenchQuery {
    ID3D11Query *dj=nullptr, *t[4]{};
    bool pending=false;
    void release() { SafeRelease(dj); for(auto &q:t) SafeRelease(q); }
};
static int Benchmark(Gfx &g, bool shared)
{
    LoadDebugExports();
    const int seconds=std::max(1,atoi(EnvStr("VRUPSCALE_BENCH_SECONDS")));
    const int repetitions=std::max(1,atoi(EnvStr("VRUPSCALE_BENCH_REPS")));
    const std::string filter=EnvStr("VRUPSCALE_BENCH_FILTER");
    const int out=2160;
    const unsigned hz=90;
    const int iterations=std::max(1,atoi(EnvStr("VRUPSCALE_BENCH_ITERATIONS")));
    const char *shader=R"(
    cbuffer C : register(b0) { float4 info; float4 opts; };
    float4 main(float4 pos:SV_Position):SV_Target {
        float2 p=pos.xy/info.xy;
        float frame=info.z;
        float eye=info.w;
        p+=float2(.03*eye+.035*sin(frame*.017),.02*cos(frame*.023));
        float bars=smoothstep(.33,.47,abs(frac(64*(p.x+p.y*.47))-.5));
        float panel=step(abs(p.x-.5-.25*sin(frame*.041)-eye*.028),.07)*step(abs(p.y-.52),.15);
        float x=frac(p.x*.0137+p.y*.0071);
        [loop] for (uint i=0;i<uint(opts.x);i++) x=frac(x*1.618+.271);
        float3 c=lerp(float3(.14,.20,.25)+bars*.50,float3(.95,.40,.16),panel);
        return float4(c+x*.01,1);
    })";
    auto dc=(pD3DCompile)GetProcAddress(GetModuleHandleA("d3dcompiler_47.dll"),"D3DCompile");
    ID3DBlob *blob=nullptr,*err=nullptr;
    ID3D11PixelShader *ps=nullptr;
    if (!dc || FAILED(dc(shader,strlen(shader),"scene",nullptr,nullptr,"main","ps_5_0",0,0,&blob,&err))) {
        if(err) printf("%s\n",(char*)err->GetBufferPointer());
        return 2;
    }
    HRESULT hr=g.dev->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps);
    SafeRelease(blob); SafeRelease(err);
    if(FAILED(hr)) return 3;
    EyeTarget target;
    EnsureEyeTarget(g,target,out,out);
    BenchQuery q[5];
    D3D11_QUERY_DESC time={D3D11_QUERY_TIMESTAMP,0}, disjoint={D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    for(auto &b:q) {
        if(FAILED(g.dev->CreateQuery(&disjoint,&b.dj))) return 4;
        for(auto &t:b.t) if(FAILED(g.dev->CreateQuery(&time,&t))) return 5;
    }
    struct Case { const char *name,*mode; float factor,area,sharp,work; };
    const Case cases[] = {
        {"native","off",1,1,0,0},
        {"bilinear100","bilinear",1,1,0,0},{"fsr100","fsr",1,.6f,.30f,0},
        {"temporal100","temporal",1,.6f,.20f,0},{"hybrid100","hybrid",1,.6f,.20f,0},
        {"pass130","off",1.3f,1,0,0},{"bilinear130","bilinear",1.3f,1,0,0},
        {"fsr130","fsr",1.3f,.6f,.30f,0},{"temporal130","temporal",1.3f,.6f,.20f,0},
        {"hybrid130","hybrid",1.3f,.6f,.20f,0},
        {"pass150","off",1.5f,1,0,0},{"bilinear150","bilinear",1.5f,1,0,0},
        {"fsr150","fsr",1.5f,.6f,.30f,0},{"temporal150","temporal",1.5f,.6f,.20f,0},
        {"hybrid150","hybrid",1.5f,.6f,.20f,0},
        {"fsrFull","fsr",1.3f,1,.30f,0},{"hybridFull","hybrid",1.3f,1,.20f,0},
        {"fsrFixed","fsr",1.3f,.4f,.30f,-1},{"hybridFixed","hybrid",1.3f,.4f,.20f,-1},
        {"fsrTracked","fsr",1.3f,.4f,.30f,.4f},{"hybrid40","hybrid",1.3f,.4f,.20f,.40f},
        {"hybrid50","hybrid",1.3f,.4f,.20f,.50f},{"hybrid60","hybrid",1.3f,.4f,.20f,.60f},
        {"fsrPixels50","fsr",1.41421356f,.6f,.30f,0},{"fsrPixels70","fsr",1.19522861f,.6f,.30f,0},
        {"trackedPixels50","hybrid",1.41421356f,.40f,.20f,.5f},
        {"trackedPixels70","hybrid",1.19522861f,.40f,.20f,.5f}
    };
    LARGE_INTEGER freq; QueryPerformanceFrequency(&freq);
    auto clockMs=[&]() { LARGE_INTEGER n; QueryPerformanceCounter(&n); return (double)n.QuadPart*1000./freq.QuadPart; };
    printf("case,rep,input,target,iterations,seconds,frames,valid,game_median,copy_median,eyes_median,eyes_p95,eyes_p99,total_median,total_p95,total_p99,over_90hz,over_72hz,new_eye_updates,spatial_jobs,temporal_jobs,compositions,cpu_game_submit_median,cpu_frame_submit_p95,game_p95,copy_p95,simulated_fps\n");
    HANDLE pace=CreateWaitableTimerExW(nullptr,nullptr,2 /*high resolution*/,TIMER_MODIFY_STATE|SYNCHRONIZE);
    const int count=(int)(sizeof(cases)/sizeof(cases[0]));
    for(int rep=0;rep<repetitions;++rep) for(int j=0;j<count;++j) {
        auto &c=cases[(j+rep*7)%count];
        if(!filter.empty() && (","+filter+",").find(","+std::string(c.name)+",")==std::string::npos) continue;
        UINT n=(UINT)lroundf(out/c.factor);
        bool enabled=strcmp(c.mode,"off")!=0;
        bool temporal=!strcmp(c.mode,"temporal") || !strcmp(c.mode,"hybrid");
        char ini[1024];
        snprintf(ini,sizeof(ini),"[general]\ngpuTiming=0\nstatsIntervalSec=0\nhotkeys=0\n[match]\nrequireShared=%d\n"
            "[upscale]\nenabled=%d\nmode=%s\nupscaleFactor=%.6f\nsharpness=%.2f\npatch=%d\ndedupeMs=0\n"
            "pixelPercent=%d\ntestTargetW=2160\ntestTargetH=2160\n[temporal]\ntemporalArea=%.2f\ngazeArea=0.40\n[eyes]\nfollowGaze=%d\nprocessingArea=%.2f\nprojection=-1 1 -1 1 -1 1 -1 1\n",
            shared,enabled,c.mode,c.factor,c.sharp,c.work!=0,strstr(c.name,"Pixels50")?50:strstr(c.name,"Pixels70")?70:0,c.area,c.work>0,c.work);
        WriteIni(ini); Pump(g);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=n; d.MipLevels=1; d.ArraySize=2; d.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;
        d.SampleDesc.Count=1; d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        ID3D11Texture2D *game=nullptr,*submission=nullptr;
        if(FAILED(g.dev->CreateTexture2D(&d,nullptr,&game))) return 6;
        d.MiscFlags=shared ? D3D11_RESOURCE_MISC_SHARED : 0;
        if(FAILED(g.dev->CreateTexture2D(&d,nullptr,&submission))) return 7;
        ID3D11RenderTargetView *rt[2]{};
        ID3D11ShaderResourceView *srv[2]{};
        for(int eye=0;eye<2;++eye) {
            D3D11_RENDER_TARGET_VIEW_DESC v{};
            v.Format=DXGI_FORMAT_R8G8B8A8_UNORM; v.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
            v.Texture2DArray.FirstArraySlice=eye; v.Texture2DArray.ArraySize=1;
            if(FAILED(g.dev->CreateRenderTargetView(game,&v,&rt[eye]))) return 8;
            srv[eye]=MakeView(g,submission,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,eye);
            if(!srv[eye]) return 9;
        }
        HANDLE map=nullptr;
        if (c.work>0) {
            map=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(FakeGaze),PrivateGazeMap());
            if (!map) return 10;
            g_fakeGaze=(volatile FakeGaze*)MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(FakeGaze));
            if(!g_fakeGaze) return 11;
        }
        std::vector<double> ms[6];
        auto retire=[&](BenchQuery &b) {
            if (!b.pending) return;
            b.pending=false;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
            HRESULT h;
            while((h=g.ctx->GetData(b.dj,&dj,sizeof(dj),0))==S_FALSE) Sleep(0);
            if(FAILED(h) || dj.Disjoint || !dj.Frequency) return;
            UINT64 t[4]{};
            for(int i=0;i<4;i++) {
                while((h=g.ctx->GetData(b.t[i],&t[i],8,0))==S_FALSE) Sleep(0);
                if(FAILED(h) || (i && t[i]<t[i-1])) return;
            }
            for(int i=0;i<4;i++) ms[i].push_back((i==3?t[3]-t[0]:t[i+1]-t[i])*1000./dj.Frequency);
        };
        D3D11_VIEWPORT vp={0,0,(float)n,(float)n,0,1};
        int measured=0;
        double start=clockMs(), next=start;
        uint64_t before=0;
        DebugStats old{};
        for(int frame=0;;++frame) {
            double at=clockMs();
            if(at>=start+2000+seconds*1000.) break;
            bool timed=at>=start+2000.;
            if(timed && !measured) { before=SumNewFrames(); old=Stats(); }
            if(map) WriteGaze(((frame/64)%2?-.46f:.46f)+.05f*sinf(frame*.09f),.32f*cosf(frame*.025f));
            BenchQuery &b=q[frame%5];
            retire(b);
            double cpuStart=clockMs();
            if(timed) { g.ctx->Begin(b.dj); g.ctx->End(b.t[0]); }
            for(int eye=0;eye<2;++eye) {
                float data[8]={(float)n,(float)n,(float)frame,(float)eye,(float)iterations};
                g.ctx->UpdateSubresource(g.cb,0,nullptr,data,0,0);
                g.ctx->OMSetRenderTargets(1,rt+eye,nullptr);
                g.ctx->RSSetViewports(1,&vp);
                g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                g.ctx->VSSetShader(g.vs,nullptr,0);
                g.ctx->PSSetShader(ps,nullptr,0);
                g.ctx->PSSetConstantBuffers(0,1,&g.cb);
                g.ctx->Draw(3,0);
            }
            g.ctx->OMSetRenderTargets(0,nullptr,nullptr);
            if(timed) { ms[4].push_back(clockMs()-cpuStart); g.ctx->End(b.t[1]); }
            g.ctx->CopyResource(submission,game);
            if(timed) g.ctx->End(b.t[2]);
            for(int eye=0;eye<2;++eye) DrawEye(g,target,srv[eye],eye,nullptr,false);
            if(timed) { g.ctx->End(b.t[3]); g.ctx->End(b.dj); b.pending=true; measured++; }
            g.ctx->Flush();
            if(timed) ms[5].push_back(clockMs()-cpuStart);
            next=std::max(at,next+1000./hz);
            LARGE_INTEGER dt;
            dt.QuadPart=-(LONGLONG)((next-clockMs()-.15)*10000.);
            if(pace && dt.QuadPart<0 && SetWaitableTimer(pace,&dt,0,nullptr,nullptr,FALSE))
                WaitForSingleObject(pace,25);
            while(clockMs()<next) Sleep(0);
        }
        for(auto &b:q) retire(b);
        auto now=Stats();
        if(ms[3].size()<measured*.9 || !measured) return 12;
        for(auto &v:ms) std::sort(v.begin(),v.end());
        auto pct=[&](int i,int p) { return ms[i][(ms[i].size()*p+99)/100-1]; };
        auto over=[&](double limit){return (int)(ms[3].end()-std::upper_bound(ms[3].begin(),ms[3].end(),limit));};
        const auto updates=temporal?SumNewFrames()-before:0;
        printf("%s,%d,%u,%d,%d,%d,%d,%zu,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d,%llu,%ld,%ld,%ld,%.5f,%.5f,%.4f,%.4f,%.2f\n",
            c.name,rep+1,n,out,iterations,seconds,measured,ms[3].size(),pct(0,50),pct(1,50),pct(2,50),pct(2,95),pct(2,99),
            pct(3,50),pct(3,95),pct(3,99),over(1000./90),over(1000./72),(unsigned long long)updates,
            now.spatial-old.spatial,now.temporalRuns-old.temporalRuns,now.compositions-old.compositions,
            pct(4,50),pct(5,95),pct(0,95),pct(1,95),double(measured)/seconds);
        if(temporal && (updates!=2ull*measured || now.spatial!=old.spatial)) return 13;
        if(!temporal && now.temporalRuns!=old.temporalRuns) return 14;
        if(enabled && now.substitutions==old.substitutions) return 15;
        if(!enabled && now.substitutions!=old.substitutions) return 16;
        if(c.work!=0 && now.compositions==old.compositions) return 17;
        if(map) { UnmapViewOfFile((void*)g_fakeGaze); g_fakeGaze=nullptr; CloseHandle(map); }
        ClearAll(g);
        for(int eye=0;eye<2;eye++) { SafeRelease(rt[eye]); SafeRelease(srv[eye]); }
        SafeRelease(submission); SafeRelease(game);
        Settle(g);
    }
    for(auto &b:q) b.release();
    if(pace) CloseHandle(pace);
    target.Release(); SafeRelease(ps);
    return 0;
}
