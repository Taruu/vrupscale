// Test renderer only. All positions are in input pixels. Produces a parallel,
// rectified stereo pair, with a known camera pan, independent foreground motion,
// rapid reversals, thin strands, diagonal rails, UI glyphs and a translucent band.
// The image-only adapter cannot bind this program's constants or reference UAVs.
cbuffer Render : register(b0) {
    uint4 Dims;       // input width, height, output width, height
    float4 Phase;     // jitter X,Y, frame index, supersample source AA
    float4 Crop;      // comparison only, original full dimensions
};
RWTexture2DArray<float4> Color : register(u0);
RWTexture2DArray<float4> Truth : register(u1);

float hash(int2 p) {
    uint n=asuint(p.x)*1664525u+asuint(p.y)*1013904223u;
    n ^= n >> 15;
    n *= 0x7feb352du; n ^= n >> 16;
    return (n & 65535u) / 65535.;
}
float triangleWave(float x) { return 1-4*abs(frac(x)-.5); }
float2 camera(float frame) { return float2(.875*frame,4*sin(frame*.08)); }
float2 objectCenter(float frame) {
    return float2(.5*Dims.x+min(.28*Dims.x,150.)*triangleWave(frame/120.+.17),
                  .57*Dims.y+min(42.,.1*Dims.y)*sin(frame*.061));
}
float digits(float2 p) {
    // 3 x 5 block glyphs for a high-contrast "120" timer
    int2 u=int2(floor(p/1.125));
    if (any(u<0) || u.x>=12 || u.y>=5 || u.x%4==3) return 0;
    uint mask=u.x<4 ? 0x749au : u.x<8 ? 0x73e7u : 0x7b6fu;
    return (mask >> uint((u.y*3+u.x%4)))&1u;
}
bool foreground(float2 q,float2 b) {
    bool finger=abs(b.x)<23 && b.y<-12 && b.y>-48+8*cos(b.x*.12) && frac((b.x+32)/10.)<.67;
    bool palm=length(b*float2(.963,1.1))<26 || (b.y>0 && b.y<53 && abs(b.x)<12.5);
    float strand=abs(frac((q.x+.19*q.y+.002*q.y*q.y)/3.3)-.5);
    return finger || palm || (b.y<0 && b.y>-65 && b.x<-16 && b.x>-48 && strand<.127);
}
float3 render(float2 p,uint eye,float frame,out float4 gt)
{
    if(Crop.x>0) {
        int2 tile=int2(floor((p+float2(eye*8,0))/8));
        gt=float4(8,0,0,0);
        return (tile.x+tile.y)&1 ? .9:.1;
    }
    float2 pos=p+float2(eye*8,0)-camera(frame);
    float2 uv=pos/float2(Dims.xy);
    float n=hash(int2(floor(pos/6.75)));
    float3 c=lerp(float3(.06,.095,.16),float3(.56,.68,.73),n)*(.78+.14*sin(.076*pos.y)+.08*cos(.031*pos.x));
    float bars=abs(frac((pos.x+pos.y*.643)/10.)-.5);
    if (bars<.067 && uv.y<.56) c=float3(.94,.93,.87);
    if (abs(pos.y-.29*Dims.y-13*sin(.018*pos.x))<.55) c=.016;
    if (uv.x>.55 && uv.y>.12 && uv.y<.44) {
        float2 h=pos-float2(.71,.34)*Dims.xy;
        // A reflective tile reverses the pattern motion without supplying a new layer to the estimator.
        c=lerp(c,float3(.14,.28,.53)+hash(int2(floor(float2(h.x+frame*2,h.y)/6.)))*.32,.66);
    }
    float2 panel=float2(frac(pos.x/72.)*72.,frac(pos.y/104.)*104.);
    if (panel.y<13. && panel.x<23.) {
        c=float3(.014,.028,.034);
        c+=digits(panel-float2(4,4))*.95;
    }
    gt=float4(8,camera(frame-1)-camera(frame),0);
    float2 q=p+float2(eye*20,0)-objectCenter(frame);
    float unit=min(Dims.x,Dims.y)*.0025;
    float2 b=q/unit;
#if !REFERENCE_TARGET
    // Labels for aggregate quality measurements only. The color-only
    // reconstruction permutations cannot access these surfaces.
    float2 prior=p+float2(eye*20,0)-objectCenter(frame-1);
    if(panel.y<13. && panel.x<23.) gt.w=4;
    if(foreground(prior,prior/unit)) gt.w=3;
#endif
    if (foreground(q,b)) {
        float a=hash(int2(floor(q/4.7)));
        c=lerp(float3(.58,.135,.036),float3(.99,.78,.34),a);
        if (length(b)<18 && abs(frac((q.x+q.y)/5.)-.5)<.122) c=float3(.098,.014,.026);
        gt=float4(20,objectCenter(frame-1)-objectCenter(frame),1);
    }
    float glass=abs(p.y-.773*Dims.y-4*sin(.034*p.x+frame*.055));
    if (glass<6.) { c=lerp(c,float3(.05,.81,.94),.37); gt.w=2; }
    return saturate(c);
}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    uint2 size=REFERENCE_TARGET ? Dims.zw : Dims.xy;
    if (any(id.xy>=size)) return;
    float2 stepSize=float2(Dims.xy)/size;
    float2 p=(id.xy+.5)*stepSize-(REFERENCE_TARGET?0:Phase.xy);
    float4 gt;
    float3 c=render(p,id.z,Phase.z,gt);
    if (REFERENCE_TARGET || Phase.w>.5) {
        c=0;
        [unroll] for (int j=0;j<2;++j) [unroll] for (int i=0;i<2;++i) {
            float4 ignored;
            c+=render(p+stepSize*(float2(i,j)-.5)*.5,id.z,Phase.z,ignored)*.25;
        }
    }
    Color[id]=float4(c,1);
#if !REFERENCE_TARGET
    Truth[id]=gt;
#endif
}
