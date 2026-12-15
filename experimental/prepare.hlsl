// The reference and color-only entry points are separate compiled permutations.
// A reference plane cannot be bound to the color-only shader.
cbuffer Inputs : register(b0) {
    uint4 Size;       // local w,h, eye index, history reset
    float4 Projection; // focal length in source pixels, baseline in meters, near, far
    int4 Window;      // sub-rectangle relative to analysis region, crop delta to previous
};
#if KNOWN
Texture2DArray<float4> Reference : register(t0);
#else
Texture2DArray<float4> Input : register(t0);
Texture2DArray<float> L2 : register(t1);
Texture2DArray<float2> Match : register(t2);
Texture2DArray<float4> Flow : register(t3); // current to previous, input px. Confidence in z.
Texture2DArray<float> Previous : register(t4);
SamplerState Linear : register(s0);
#endif
RWTexture2D<float> Depth : register(u0);
RWTexture2D<float> Validity : register(u1);
RWTexture2D<float2> Motion : register(u2);
RWTexture2D<float> Confidence : register(u3);
RWTexture2D<float> Reactive : register(u4);

[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    if (any(id.xy>=Size.xy)) return;
    int e=Size.z;
    int2 p=int2(id.xy)+Window.xy;
    float d=0,valid=0,conf=0,react=0;
    float2 motion=0;
#if KNOWN
    float4 truth=Reference.Load(int4(p,e,0));
    d=truth.x; motion=truth.yz;
    conf=valid=1;
    react=truth.w==2 ? .6:0;
#else
    uint w,h,n;
    Input.GetDimensions(w,h,n);
    int2 dims=int2(w,h);
    L2.GetDimensions(w,h,n);
    int2 limit=int2(w-1,h-1);
    float lum=dot(Input.Load(int4(p,e,0)).rgb,float3(.299,.587,.114));
    float2 grid=(p+.5)*.25-.5;
    int2 cell=int2(floor(grid));
    float2 fracp=frac(grid);
    float sum=0;
    float2 avgMotion=0;
    float mWeight=0;
    [unroll] for (int j=0;j<=1;++j) [unroll] for(int i=0;i<=1;++i) {
        int2 q=clamp(cell+int2(i,j),0,limit);
        float2 bm=Match.Load(int4(q,e,0));
        float a=L2.Load(int4(q,e,0));
        float weight=(i?fracp.x:1-fracp.x)*(j?fracp.y:1-fracp.y)*rcp(1+18*abs(a-lum));
        int2 other=q+int2(round((2*e-1)*bm.x*.25),0);
        float2 back=Match.Load(int4(clamp(other,0,limit),1-e,0));
        // Left/right and support checks eliminate mutually inconsistent disparities.
        bool agree=all(other>=0) && all(other<=limit) && abs(bm.x-back.x)<1.75 && min(bm.y,back.y)>.15;
        float reliability=agree ? min(bm.y,back.y) : 0.;
        sum+=weight*reliability;
        d+=weight*reliability*bm.x;
        float4 flow=Flow.Load(int4(q,e,0));
        float wt=weight*saturate(flow.z);
        avgMotion+=wt*flow.xy;
        mWeight+=wt;
    }
    d/=max(1e-6,sum);
    valid=sum>.033 && d>=1 && d<=34 ? saturate(3*sum) : 0;
    motion=avgMotion/max(1e-6,mWeight);
    float2 uv=(p+.5+motion)/dims;
    float last=Previous.SampleLevel(Linear,float3(uv,e),0);
    conf=all(uv>0) && all(uv<1) && mWeight>.02 && length(motion)<96 ?
        saturate(3*mWeight)*saturate(1-abs(last-lum)/.42) : 0;
    if (conf<.05) motion=0;
    react=.9*(1-min(valid,conf));
#endif
    float z=Projection.x*Projection.y/max(.1,d);
    valid=z>=Projection.z && z<=Projection.w ? valid:0;
    // Standard positive D3D depth with near -> 0 and far -> 1.
    float deviceZ=Projection.w*(1-Projection.z/z)/(Projection.w-Projection.z);
    Depth[id.xy]=valid>0 ? saturate(deviceZ):1;
    Validity[id.xy]=valid;
    float2 localMotion=motion+Window.zw;
    bool covered=all(id.xy+localMotion>=1.) && all(id.xy+localMotion<Size.xy-1.);
    bool reset=Size.w!=0;
    Motion[id.xy]=reset ? 0:localMotion;
    Confidence[id.xy]=reset || !covered ? 0:conf;
    Reactive[id.xy]=reset ? 0:!covered?1:react;
}
