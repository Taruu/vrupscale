// Optional integration with Valve's openvr_driver.h. This is called by the
// direct-mode driver that owns the swap sets, after synchronizing the frame
// at Present. The driver supplies the queued layer and resolves its own
// handles. No global handle lookup or new driver registration is involved.
#pragma once
#include "direct_fsr.hpp"
#include <openvr_driver.h>

namespace direct_fsr {
using Submission=vr::IVRDriverDirectModeComponent::SubmitLayerPerEye_t;
struct SwapImage {
    vr::SharedTextureHandle_t handle=0;
    ID3D11Texture2D *color=nullptr;
    uint32_t pid=0; // the application's pid supplied to CreateSwapTextureSet
};
using Swaps=std::array<SwapImage,2>;

// For a driver-authorized scene only. Input and output sets must be live and
// synchronized, owned by the same scene, with unused destination indices.
// Keep the original layer for fallback. Never modify the app's input surfaces.
inline bool ReconstructLayer(Reconstructor &fsr,Submission (&queued)[2],uint32_t scenePid,
                             bool isScene,const Swaps &source,const Swaps &target,float sharp,bool grid=false) {
    if (!scenePid || !isScene || source[0].handle==source[1].handle ||
        target[0].handle==target[1].handle) return false;
    Layer layer{};
    layer.scene=true;
    for (int i=0;i<2;++i) {
        const auto &s=source[i], &t=target[i];
        const auto &eye=queued[i];
        if (!s.handle || !t.handle || s.handle!=eye.hTexture || s.pid!=scenePid || t.pid!=scenePid ||
            s.handle==target[0].handle || s.handle==target[1].handle) return false;
        layer.hasDepth|=eye.hDepthTexture!=0;
        const auto &b=eye.bounds;
        layer.eyes[i]={s.color,{b.uMin,b.vMin,b.uMax,b.vMax}};
    }
    const auto processed=fsr.Run(layer,{target[0].color,target[1].color},sharp,grid);
    if (!processed) return false;
    // The pair is an owner-local copy. Keep projections, poses, prediction
    // intervals and any further SDK metadata exactly as received.
    for (int i=0;i<2;++i) {
        const auto &b=(*processed)[i].bounds;
        queued[i].hTexture=target[i].handle;
        queued[i].bounds={b.u0,b.v0,b.u1,b.v1};
    }
    return true;
}
} // namespace direct_fsr
