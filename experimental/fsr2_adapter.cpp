#include "lab.hpp"
#include <cstdio>
#include "ffx_fsr2.h"
#include "dx11/ffx_fsr2_dx11.h"

namespace lab {
namespace {
static void success(FfxErrorCode value, const char *what)
{
    if (value!=FFX_OK) throw std::runtime_error(std::string("FSR2 ")+what+" failed ("+std::to_string(value)+")");
}
struct Fsr2 final : Backend {
    struct Context {
        FfxFsr2Context handle{};
        std::vector<uint64_t> scratch;
        bool active=false;
    };
    Context contexts[2];
    ~Fsr2() override { close(); }
    const char *name() const override { return "FSR 2.2.1 / community D3D11 / SM5"; }
    void close() noexcept override {
        for(auto &c:contexts) {
            if(c.active) {
                try { ffxFsr2ContextDestroy(&c.handle); } catch(...) {}
                c.active=false;
            }
            c.scratch.clear();
        }
    }
    void init(ID3D11Device *device,ID3D11DeviceContext*,const Geometry &g,UINT) override {
        static_assert(FFX_FSR2_VERSION_MAJOR==2 && FFX_FSR2_VERSION_MINOR==2 && FFX_FSR2_VERSION_PATCH==1);
        if (!g.valid() || g.ow>3*g.w || g.oh>3*g.h) throw std::runtime_error("Unsupported FSR2 geometry");
        for (auto &c:contexts) {
            FfxFsr2ContextDescription d{};
            d.device=ffxGetDeviceDX11(device);
            d.maxRenderSize={g.w,g.h};
            d.displaySize={g.ow,g.oh};
            c.scratch.resize((ffxFsr2GetScratchMemorySizeDX11()+7)/8);
            success(ffxFsr2GetInterfaceDX11(&d.callbacks,device,c.scratch.data(),c.scratch.size()*8),"interface");
            success(ffxFsr2ContextCreate(&c.handle,&d),"context");
            c.active=true;
        }
    }
    void evaluate(ID3D11DeviceContext *ctx,const Eye &e) override {
        auto &c=contexts[e.side];
        if (!c.active) throw std::runtime_error("Inactive FSR2 context");
        FfxFsr2DispatchDescription d{};
        d.commandList=reinterpret_cast<FfxCommandList>(ctx);
        d.color=ffxGetResourceDX11(&c.handle,e.color,L"Color");
        d.motionVectors=ffxGetResourceDX11(&c.handle,e.motion,L"CurrentToPreviousPixels");
        d.depth=ffxGetResourceDX11(&c.handle,e.depth,L"StandardD3DDepth");
        d.reactive=ffxGetResourceDX11(&c.handle,e.reactive,L"UncertainCorrespondence");
        d.exposure=ffxGetResourceDX11(&c.handle,e.exposure,L"UnitExposure");
        d.output=ffxGetResourceDX11(&c.handle,e.output,L"EyeOutput",FFX_RESOURCE_STATE_UNORDERED_ACCESS);
        d.jitterOffset={e.jitterX,e.jitterY};
        d.motionVectorScale={1,1};
        d.renderSize={e.size.w,e.size.h};
        d.enableSharpening=false;
        d.frameTimeDelta=e.frameMs;
        d.preExposure=1.f;
        d.reset=e.reset;
        d.cameraNear=e.size.nearZ;
        d.cameraFar=e.size.farZ;
        d.cameraFovAngleVertical=2*atanf(.5f*e.size.h/e.size.focal);
        d.viewSpaceToMetersFactor=1;
        success(ffxFsr2ContextDispatch(&c.handle,&d),"evaluation");
    }
};
}
std::unique_ptr<Backend> makeBackend() {return std::make_unique<Fsr2>();}
}
