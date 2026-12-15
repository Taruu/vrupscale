// Test-only analytic luminance pairs. Each eye is rendered with a known offset.
// The two resolution levels use integer translations to check the refinement sign.
cbuffer Fixture : register(b0) { uint width, height, scene, multiplier; }
#if !COMPARE
RWTexture2DArray<float> Luma : register(u0);
float noise(uint2 p) {
    uint n=p.x*128911u+p.y*843117u;
    n^=n>>13; n*=0x5bd1e995u; n^=n>>15;
    return (n&65535u)/65535.;
}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    if(any(id.xy>=uint2(width,height))) return;
    uint dx=scene<=8?scene*multiplier:2*multiplier;
    if(multiplier==2 && scene==10) dx=5;
    if(multiplier==2 && scene==11) dx=3;
    uint2 p=id.xy+uint2(id.z*dx,0);
    float v=noise(p);
    if(scene==0) v=.4;
    if(scene==9) v=(p.x%2)==0?.1:.9;
    if(scene==12) {
        v=lerp(v,noise(id.xy+uint2(541*id.z,7)),.18);
        if(id.z && abs(float(id.x)-.5*width)<.06*width) v=.5;
    }
    Luma[id]=v;
}
#else
Texture2DArray<float2> Portable : register(t0);
Texture2DArray<float2> Candidate : register(t1);
RWByteAddressBuffer Counts : register(u0);
void count(uint i) { Counts.InterlockedAdd(i*4,1); }
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    uint2 dims=uint2(width,height);
    if(any(id.xy>=dims)) return;
    float2 a=Portable.Load(int4(id,0));
    float2 b=Candidate.Load(int4(id,0));
    count(0);
    if(!all(isfinite(float4(a,b))) || any(float4(a,b)<0) || a.y>1 || b.y>1 || a.x>34 || b.x>34) count(1);
    bool edge=any(id.xy<2) || any(id.xy+2>=dims);
    if(edge && any(float4(a,b)!=0.)) count(2);
    if(scene!=12 && all(id.xy>=12) && all(id.xy+12<dims)) {
        count(3);
        float d=scene==10?10.:scene==11?6.:4.*scene;
        if(scene==0 || scene==9) {
            if(any(float4(a,b)!=0.)) count(4);
        } else if(a.x!=d || b.x!=d || a.y<.99 || b.y<.99) count(4);
    }
    if(abs(a.x-b.x)>.03125 || abs(a.y-b.y)>.002 || ((a.y>.15)!=(b.y>.15))) count(5);
    if(a.y>.15) count(6);
    if(b.y>.15) count(7);
}
#endif
