#pragma once
#include <windows.h>
#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace lab {
using Microsoft::WRL::ComPtr;
inline void check(HRESULT hr,const char *what) {
    if (FAILED(hr)) throw std::runtime_error(std::string(what)+" HRESULT="+std::to_string((unsigned)hr));
}

enum class Samples { Reference, Withheld, Unjittered };
struct Geometry {
    unsigned w=640,h=480,ow=960,oh=720;
    float nearZ=.1f,farZ=100.f,focal=400.f,baseline=.064f;
    // This harness uses an already rectified, parallel synthetic pair. Never infer
    // rectification or physical scale from the GPU vendor or an unverified headset.
    bool rectified=true;
    bool valid() const {
        return w>=128 && h>=128 && ow>=w && oh>=h && ow<=8192 && oh<=8192 &&
               rectified && std::isfinite(focal) && std::isfinite(baseline) &&
               std::isfinite(farZ) && focal>0 && baseline>0 && nearZ>0 && farZ>nearZ;
    }
};
struct Rect { unsigned x=0,y=0,w=0,h=0; };
struct View {
    ID3D11Texture2D *texture=nullptr;
    unsigned slice=0;
    Rect rect{};
    uint64_t frame=0;
    bool ready=false;
    ID3D11ShaderResourceView *srv=nullptr;
};
using Pair=std::array<View,2>;
inline bool complete(const Pair &p,const Geometry &g)
{
    if (!g.valid() || !p[0].frame || p[0].frame!=p[1].frame) return false;
    ComPtr<ID3D11Device> device[2];
    for (int i=0;i<2;++i) {
        const auto &v=p[i];
        if (!v.texture || !v.ready || v.rect.w!=g.w || v.rect.h!=g.h) return false;
        v.texture->GetDevice(&device[i]);
        D3D11_TEXTURE2D_DESC d{}; v.texture->GetDesc(&d);
        if (d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || d.SampleDesc.Count!=1 || d.MipLevels!=1 ||
            v.slice>=d.ArraySize || g.w>d.Width || g.h>d.Height ||
            v.rect.x>d.Width-g.w || v.rect.y>d.Height-g.h) return false;
    }
    if (device[0].Get()!=device[1].Get()) return false;
    if (p[0].texture==p[1].texture && p[0].slice==p[1].slice) {
        const auto a=p[0].rect,b=p[1].rect;
        if (a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h) return false;
    }
    return true;
}
struct Eye {
    uint64_t frame=0;
    unsigned side=0;
    Rect viewport{};
    Geometry size{};
    ID3D11Texture2D *color=nullptr, *depth=nullptr, *depthValidity=nullptr;
    ID3D11Texture2D *motion=nullptr, *motionConfidence=nullptr, *reactive=nullptr;
    ID3D11Texture2D *exposure=nullptr, *output=nullptr;
    float frameMs=1000.f/90.f;
    float jitterX=0,jitterY=0;
    Samples sampling=Samples::Withheld;
    bool reset=true;
    // Depth is standard D3D [0,1] with finite near/far. Motion is current to previous
    // in input pixels. Color is linear SDR and exposure is an explicit 1x1 unit texture.
    bool valid() const {
        return frame && side<2 && size.valid() && viewport.w==size.w && viewport.h==size.h &&
               color && depth && motion && depthValidity && motionConfidence && reactive && exposure &&
               output && output!=color && frameMs>0 && frameMs<=250 &&
               std::abs(jitterX)<=.5f && std::abs(jitterY)<=.5f &&
               (sampling==Samples::Reference ||
                ((sampling==Samples::Unjittered || sampling==Samples::Withheld) && !jitterX && !jitterY));
    }
};
struct Backend {
    virtual ~Backend()=default;
    virtual const char *name() const=0;
    virtual void init(ID3D11Device*,ID3D11DeviceContext*,const Geometry&,UINT vendor)=0;
    virtual void evaluate(ID3D11DeviceContext*,const Eye&)=0;
    virtual void close() noexcept=0;
};
std::unique_ptr<Backend> makeBackend();

enum class Action { Original, Repeat, NewPair };
struct Gate {
    uint64_t last=0;
    bool needsReset=true, unavailable=false;
    unsigned budgetStrikes=0, resets=0, skips=0, published=0, repeats=0;
    std::string reason;
    Action begin(bool valid,uint64_t frame) {
        if (unavailable || !valid || !frame || frame<last) {
            if (!unavailable) reason="missing, late, mismatched or invalid stereo input";
            ++skips;
            needsReset=true;
            return Action::Original;
        }
        if (frame==last) { ++repeats; return needsReset ? Action::Original : Action::Repeat; }
        if (frame!=last+1) needsReset=true;
        return Action::NewPair;
    }
    void commit(uint64_t frame) {
        ++published;
        if (needsReset) ++resets;
        last=frame; needsReset=false;
    }
    void fail(const std::string &message) {
        ++skips; needsReset=unavailable=true;
        reason=message;
    }
    void budget(double total,double limit) {
        budgetStrikes=total>limit?budgetStrikes+1:0;
        if (budgetStrikes==3) fail("three consecutive measured budget violations");
    }
};
inline bool evaluatePair(Backend &b, ID3D11DeviceContext *ctx, const std::array<Eye,2> &eyes,Gate &gate)
{
    if (gate.unavailable) return false;
    const auto &l=eyes[0],&r=eyes[1];
    // The adapters consume independent 2D textures. Reject input/output
    // aliasing before touching either history. Only unit exposure is shared.
    auto distinct=[](const Eye &a,const Eye &b) {
        return a.output!=b.color && a.output!=b.depth && a.output!=b.motion && a.output!=b.exposure &&
               a.output!=b.motionConfidence && a.output!=b.depthValidity && a.output!=b.reactive;
    };
    if (!l.valid() || !r.valid() || l.side!=0 || r.side!=1 || l.frame!=r.frame ||
        l.output==r.output || l.color==r.color || l.depth==r.depth || l.motion==r.motion ||
        !distinct(l,l) || !distinct(r,r) || !distinct(l,r) || !distinct(r,l) ||
        l.reset!=r.reset || l.sampling!=r.sampling || l.frame<=gate.last || l.frameMs!=r.frameMs ||
        (!l.reset && (gate.needsReset || l.frame!=gate.last+1)) ||
        l.size.w!=r.size.w || l.size.h!=r.size.h || l.size.ow!=r.size.ow || l.size.oh!=r.size.oh ||
        l.size.focal!=r.size.focal || l.size.baseline!=r.size.baseline ||
        l.size.nearZ!=r.size.nearZ || l.size.farZ!=r.size.farZ) {
        gate.needsReset=true; ++gate.skips;
        gate.reason="invalid common input record";
        return false;
    }
    try {
        b.evaluate(ctx,l);
        b.evaluate(ctx,r);
        gate.commit(l.frame);
        return true;
    } catch (const std::exception &e) {
        gate.fail(e.what());
    } catch (...) { gate.fail("SDK dispatch failed"); }
    // Preserve the originals for both eyes. No additional upscale, no partial publish.
    b.close();
    return false;
}
} // namespace lab
