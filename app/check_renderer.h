// Renderer for the standalone OpenVR check. Never draws the proxy's box or cyan grid.
#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>

namespace check {
using Microsoft::WRL::ComPtr;

inline HmdMatrix34_t Identity()
{
    HmdMatrix34_t m{};
    for (int i=0;i<3;i++) m.m[i][i]=1;
    return m;
}
inline HmdMatrix34_t Multiply(const HmdMatrix34_t &a,const HmdMatrix34_t &b)
{
    HmdMatrix34_t m{};
    for (int r=0;r<3;++r) for (int c=0;c<4;++c) {
        for (int k=0;k<3;++k) m.m[r][c]+=a.m[r][k]*b.m[k][c];
        if (c==3) m.m[r][c]+=a.m[r][3];
    }
    return m;
}

// Translate and rotate about the vertical once, so the target faces the starting
// head position. After that the room stays still, including during head motion.
inline HmdMatrix34_t Anchor(const HmdMatrix34_t &pose)
{
    auto m=Identity();
    const float x=pose.m[0][2], z=pose.m[2][2], len=std::sqrt(x*x+z*z);
    if (len>.05f) {
        m.m[0][0]=m.m[2][2]=z/len;
        m.m[2][0]=x/len; m.m[0][2]=-x/len;
    }
    for (int r=0;r<3;++r) for (int k=0;k<3;++k) m.m[r][3]-=m.m[r][k]*pose.m[k][3];
    return m;
}

struct Optics {
    HmdMatrix34_t eye=Identity();
    float left=-1,right=1,top=-1,bottom=1;
    bool Valid() const {
        for (const auto &row:eye.m) for (float v:row) if (!std::isfinite(v) || fabsf(v)>2.f) return false;
        return -10<left && left<right && right<10 && -10<top && top<bottom && bottom<10;
    }
};
struct Surface {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> view;
    UINT w=0,h=0;
};
struct Renderer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> buffer;
    struct Params {
        HmdMatrix34_t world;
        float bounds[4], resolution[4];
    };
    static_assert(sizeof(Params)==80,"D3D constant layout");

    bool Open(int adapter,bool warp)
    {
        ComPtr<IDXGIFactory1> factory;
        ComPtr<IDXGIAdapter1> gpu;
        if (adapter>=0 && (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
            FAILED(factory->EnumAdapters1((UINT)adapter,&gpu)))) return false;
        auto backend=gpu ? D3D_DRIVER_TYPE_UNKNOWN : warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        if (FAILED(D3D11CreateDevice(gpu.Get(),backend,nullptr,0,&level,1,D3D11_SDK_VERSION,&device,nullptr,&ctx))) return false;

        // A static room with a paper target, stepped line pairs and warm/cool
        // swatches. The only monocular marks are small dots below the panel.
        const char shader[]=R"hlsl(
cbuffer Camera : register(b0) {
    float4 frameX,frameY,frameZ, bounds, info;
};
float4 VS(uint id:SV_VertexID) : SV_Position {
    float2 p=float2((id<<1)&2,id&2);
    return float4(p*float2(2,-2)+float2(-1,1),0,1);
}
float rect(float2 p, float2 b, float aa) {
    float2 q=abs(p)-b;
    return 1-smoothstep(-aa,aa,max(q.x,q.y));
}
float disk(float2 p,float radius,float aa) {
    return 1-smoothstep(radius-aa,radius+aa,length(p));
}
float4 PS(float4 screen:SV_Position) : SV_Target {
    float2 uv=screen.xy*info.xy;
    float3 v=float3(lerp(bounds.x,bounds.y,uv.x),-lerp(bounds.z,bounds.w,uv.y),-1);
    float3 dir=normalize(float3(dot(frameX.xyz,v),dot(frameY.xyz,v),dot(frameZ.xyz,v)));
    float3 pos=float3(frameX.w,frameY.w,frameZ.w);
    float3 ink=float3(.065,.092,.146), paper=float3(.91,.90,.86);
    float3 warm=float3(.93,.32,.18), blue=float3(.24,.36,.83);
    float3 color=lerp(float3(.29,.33,.41),ink,saturate(.6+dir.y));
    if (dir.y<-.01) {
        float t=(-1.5-pos.y)/dir.y;
        float2 p=pos.xz+dir.xz*t;
        float checkers=frac(.5*(floor(p.x*1.6)+floor(p.y*1.6)))*2;
        color=lerp(color,lerp(ink,float3(.24,.27,.32),checkers),saturate(1-t/15));
    }
    if (dir.z<-.01) {
        float t=(-2.3-pos.z)/dir.z;
        float2 p=pos.xy+t*dir.xy;
        float aa=clamp(1.25*max(info.x,info.y)*t,.001,.025);
        if (t>0 && abs(p.x)<1.76 && abs(p.y)<1.18) {
            float3 card=lerp(ink,paper,rect(p,float2(1.63,.98),aa));
            float2 q=float2(abs(p.x)-1.12,p.y);
            float3 swatch=p.x<0 ? warm : blue;
            card=lerp(card,swatch,rect(q-float2(0,.63),float2(.35,.17),aa));
            float freq=18*exp2(clamp(floor((q.y+.8)*4),0,4));
            float wave=sin(freq*q.x);
            card=lerp(card,lerp(ink,paper,smoothstep(-freq*aa,freq*aa,wave)),
                      rect(q+float2(0,.19),float2(.34,.55),aa));
            card=lerp(card,ink,disk(p,.65,aa));
            card=lerp(card,paper,disk(p,.59,aa));
            card=lerp(card,ink,disk(p,.43,aa));
            card=lerp(card,paper,disk(p,.32,aa));
            card=lerp(card,warm,disk(p,.13,aa));
            card=lerp(card,ink,disk(p,.043,aa));
            card=lerp(card,paper,disk(p-float2(info.z*.38,-1.072),.048,aa));
            if (info.w!=0) {
                float3 marker=info.w<0 ? float3(1,.62,.08) : float3(.04,.77,.39);
                card=lerp(card,marker,rect(p-float2(0,.82),float2(.45,.065),aa));
            }
            color=card;
        }
    }
    return float4(color,1);
}
)hlsl";
        auto compile=[&](const char *entry,const char *profile,ComPtr<ID3DBlob> &blob) {
            ComPtr<ID3DBlob> errors;
            HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,entry,profile,
                                 D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&errors);
            if (FAILED(hr) && errors) fprintf(stderr,"%s\n",(const char*)errors->GetBufferPointer());
            return SUCCEEDED(hr);
        };
        ComPtr<ID3DBlob> vertex,pixel;
        if (!compile("VS","vs_5_0",vertex) || !compile("PS","ps_5_0",pixel)) return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(Params); b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        return SUCCEEDED(device->CreateVertexShader(vertex->GetBufferPointer(),vertex->GetBufferSize(),nullptr,&vs)) &&
               SUCCEEDED(device->CreatePixelShader(pixel->GetBufferPointer(),pixel->GetBufferSize(),nullptr,&ps)) &&
               SUCCEEDED(device->CreateBuffer(&b,nullptr,&buffer));
    }
    bool Make(Surface &s,UINT w,UINT h,UINT extraBind=0)
    {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=s.w=w; d.Height=s.h=h;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags=D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | extraBind;
        return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&s.texture)) &&
               SUCCEEDED(device->CreateRenderTargetView(s.texture.Get(),nullptr,&s.view));
    }
    void Draw(const Surface &s,const HmdMatrix34_t &head,const Optics &opt,int eye,float indicator=0)
    {
        const Params p={Multiply(head,opt.eye),{opt.left,opt.right,opt.top,opt.bottom},
                        {1.f/s.w,1.f/s.h,eye?1.f:-1.f,indicator}};
        D3D11_VIEWPORT vp{0,0,(float)s.w,(float)s.h,0,1};
        ctx->UpdateSubresource(buffer.Get(),0,nullptr,&p,0,0);
        ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,s.view.GetAddressOf(),nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,buffer.GetAddressOf());
        ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }
    // Readback is only used with the synthetic offline pose. Never read a live frame.
    bool VerifyOffline(const Surface &s,double &center,bool expectGrid=false,UINT block=0)
    {
        D3D11_TEXTURE2D_DESC d{};
        s.texture->GetDesc(&d);
        d.BindFlags=0; d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(device->CreateTexture2D(&d,nullptr,&staging))) return false;
        ctx->CopyResource(staging.Get(),s.texture.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map))) return false;
        size_t red=0,blue=0,white=0,grid=0,core=0;
        double moment=0;
        size_t withinBlockChanges=0;
        for (UINT y=0;y<s.h;++y) for (UINT x=0;x<s.w;++x) {
            const auto *p=(const unsigned char*)map.pData+y*map.RowPitch+4*x;
            if (block && x%(block==1?2:block) && memcmp(p,p-4,4)) ++withinBlockChanges;
            if (p[0]>210 && p[1]<120 && p[2]<100) {
                ++red;
                if (x>.4*s.w && x<.6*s.w) { moment+=x+.5; ++core; }
            }
            if (p[2]>180 && p[0]<100 && p[1]<110) ++blue;
            if (p[0]>215 && p[1]>215 && p[2]>195) ++white;
            if ((p[0]<16 && p[1]>230 && p[2]>230) || (p[0]>235 && p[1]>235 && p[2]<16)) ++grid;
        }
        ctx->Unmap(staging.Get(),0);
        center=core ? moment/(core*s.w) : 0;
        if (block && (block==1 ? withinBlockChanges<100 : withinBlockChanges!=0)) return false;
        return red>500 && blue>500 && (expectGrid ? grid>1000 : !grid && white>10000) &&
               core>100 && fabs(center-.5)<.02;
    }
};
} // namespace check
