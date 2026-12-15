#pragma once
#include "gpu.hpp"
#ifdef LAB_NVOF
#include <nvOpticalFlowD3D11.h>
namespace lab {
// Driver entry points are resolved only for hardware flow requested in this
// standalone executable. Contexts and the previous input are private to each eye.
struct OpticalFlow {
    struct Frame {
        Surface surface;
        NvOFGPUBufferHandle buffer=nullptr;
    };
    struct State {
        NvOFHandle session=nullptr;
        Frame current,previous,vectors,costs;
    } eyes[2];
    HMODULE library=nullptr;
    NV_OF_D3D11_API_FUNCTION_LIST api{};
    unsigned divisor=0,grid=0;
    bool reset=true,failRightOnce=false;
    enum { Pack=270,Convert };
    OpticalFlow()=default;
    OpticalFlow(const OpticalFlow&)=delete;
    ~OpticalFlow() {
        for(auto &e:eyes) {
            for(auto f:{&e.current,&e.previous,&e.vectors,&e.costs})
                if(f->buffer) api.nvOFUnregisterResourceD3D11(f->buffer);
            if(e.session) api.nvOFDestroy(e.session);
        }
        if(library) FreeLibrary(library);
    }
    void success(NV_OF_STATUS status,const char *op) {
        if(status!=NV_OF_SUCCESS)
            throw std::runtime_error(std::string("NVOFA ")+op+" status "+std::to_string(int(status)));
    }
    std::vector<uint32_t> capabilities(NV_OF_CAPS id) {
        uint32_t count=0;
        auto h=eyes[0].session;
        success(api.nvOFGetCaps(h,id,nullptr,&count),"query count");
        if(!count || count>128) throw std::runtime_error("NVOFA capability count unavailable");
        std::vector<uint32_t> v(count);
        success(api.nvOFGetCaps(h,id,v.data(),&count),"query caps");
        return v;
    }
    DXGI_FORMAT format(NV_OF_BUFFER_USAGE usage,std::initializer_list<DXGI_FORMAT> choices) {
        uint32_t count=0;
        auto h=eyes[0].session;
        success(api.nvOFGetSurfaceFormatCountD3D11(h,usage,NV_OF_MODE_OPTICALFLOW,&count),"format count");
        if(!count || count>128) throw std::runtime_error("NVOFA surface format count unavailable");
        std::vector<DXGI_FORMAT> v(count);
        success(api.nvOFGetSurfaceFormatD3D11(h,usage,NV_OF_MODE_OPTICALFLOW,v.data()),"formats");
        for(auto f:choices) if(std::find(v.begin(),v.end(),f)!=v.end()) return f;
        printf("NVOFA usage %d, supported formats",int(usage));
        for(auto f:v) printf(" %d",int(f));
        puts("");
        throw std::runtime_error("No matching NVOFA surface format");
    }
    void create(Gpu &g,const Surface &luma,unsigned scale) {
        if(g.desc.VendorId!=0x10de) throw std::runtime_error("NVIDIA adapter required. Driver load skipped.");
        library=LoadLibraryExW(L"nvofapi64.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!library) throw std::runtime_error("NVOFA runtime missing");
        auto fn=reinterpret_cast<decltype(&NvOFAPICreateInstanceD3D11)>(GetProcAddress(library,"NvOFAPICreateInstanceD3D11"));
        if(!fn) throw std::runtime_error("NVOFA D3D11 entry point unavailable");
        success(fn(NV_OF_API_VERSION,&api),"D3D11 API");
        if(!api.nvCreateOpticalFlowD3D11 || !api.nvOFInit || !api.nvOFGetSurfaceFormatCountD3D11 ||
           !api.nvOFGetSurfaceFormatD3D11 || !api.nvOFGetCaps || !api.nvOFRegisterResourceD3D11 ||
           !api.nvOFUnregisterResourceD3D11 || !api.nvOFExecute || !api.nvOFDestroy)
            throw std::runtime_error("Incomplete NVOFA function table");
        for(auto &e:eyes) success(api.nvCreateOpticalFlowD3D11(g.d.Get(),g.ctx.Get(),&e.session),"create session");
        unsigned w=luma.w,h=luma.h;
        if(w<capabilities(NV_OF_CAPS_WIDTH_MIN)[0] || w>capabilities(NV_OF_CAPS_WIDTH_MAX)[0] ||
           h<capabilities(NV_OF_CAPS_HEIGHT_MIN)[0] || h>capabilities(NV_OF_CAPS_HEIGHT_MAX)[0])
            throw std::runtime_error("NVOFA size outside device limits");
        auto grids=capabilities(NV_OF_CAPS_SUPPORTED_OUTPUT_GRID_SIZES);
        divisor=scale;
        for(unsigned n:{1u,2u,4u}) if(n*scale>=4 && std::find(grids.begin(),grids.end(),n)!=grids.end()) {
            grid=n; break;
        }
        if(!grid) throw std::runtime_error("NVOFA grid unavailable");
        auto input=format(NV_OF_BUFFER_USAGE_INPUT,{DXGI_FORMAT_R8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM});
        auto output=format(NV_OF_BUFFER_USAGE_OUTPUT,{DXGI_FORMAT_R16G16_SINT});
        auto cost=format(NV_OF_BUFFER_USAGE_COST,{DXGI_FORMAT_R8_UINT,DXGI_FORMAT_R32_UINT});
        g.load(Pack,L"optical_flow.hlsl","RGBA",input!=DXGI_FORMAT_R8_UNORM);
        g.load(Convert,L"optical_flow.hlsl","CONVERT",true);
        printf("NVOFA SDK %d.%d, %ux%u per eye, grid %u, DXGI %d/%d/%d\n",
               NV_OF_API_MAJOR_VERSION,NV_OF_API_MINOR_VERSION,w,h,grid,int(input),int(output),int(cost));
        NV_OF_INIT_PARAMS settings{};
        settings.width=w; settings.height=h;
        settings.outGridSize=NV_OF_OUTPUT_VECTOR_GRID_SIZE(grid);
        settings.mode=NV_OF_MODE_OPTICALFLOW;
        settings.perfLevel=NV_OF_PERF_LEVEL_MEDIUM;
        settings.enableOutputCost=NV_OF_TRUE;
        settings.predDirection=NV_OF_PRED_DIRECTION_FORWARD;
        settings.inputBufferFormat=input==DXGI_FORMAT_R8_UNORM?NV_OF_BUFFER_FORMAT_GRAYSCALE8:NV_OF_BUFFER_FORMAT_ABGR8;
        for(auto &e:eyes) {
            success(api.nvOFInit(e.session,&settings),"initialize");
            auto allocate=[&](Frame &f,unsigned div,DXGI_FORMAT fmt) {
                f.surface=g.surface(ceilDiv(w,div),ceilDiv(h,div),fmt);
                success(api.nvOFRegisterResourceD3D11(e.session,f.surface.t.Get(),&f.buffer),"register texture");
            };
            allocate(e.current,1,input);
            allocate(e.previous,1,input);
            allocate(e.vectors,grid,output);
            allocate(e.costs,grid,cost);
        }
    }
    void run(Gpu &g,const Surface &luma,Surface &flow,bool fresh) {
        if(fresh) {
            float zero[4]{};
            g.ctx->ClearUnorderedAccessViewFloat(flow.uav.Get(),zero);
        }
        for(unsigned i=0;i<2;++i) {
            auto &e=eyes[i];
            unsigned params[]={i,divisor,grid,0};
            g.constants(params);
            g.run(Pack,luma.w,luma.h,1,{luma.srv.Get()},{e.current.surface.uav.Get()});
            if(!fresh) {
                NV_OF_EXECUTE_INPUT_PARAMS in{};
                in.inputFrame=e.current.buffer;
                in.referenceFrame=e.previous.buffer;
                in.disableTemporalHints=reset ? NV_OF_TRUE : NV_OF_FALSE;
                NV_OF_EXECUTE_OUTPUT_PARAMS out{};
                out.outputBuffer=e.vectors.buffer;
                out.outputCostBuffer=e.costs.buffer;
                if(i==1 && failRightOnce) {
                    failRightOnce=false;
                    throw std::runtime_error("Simulated right-eye NVOFA failure");
                }
                success(api.nvOFExecute(e.session,&in,&out),"estimate motion");
                g.constants(params);
                g.run(Convert,flow.w,flow.h,1,{e.vectors.surface.srv.Get(),e.costs.surface.srv.Get()},{flow.uav.Get()});
            }
            std::swap(e.previous,e.current);
        }
        reset=fresh;
    }
};
}
#endif
