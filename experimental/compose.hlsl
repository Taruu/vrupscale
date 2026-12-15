// One compatibility presentation over the whole proxy. Outside the visible
// selection read the original submission directly. No second upscaler or AA.
cbuffer Patch : register(b0) {
    uint4 Dims;       // whole input, whole output
    uint4 Local;      // SDK input origin and size, in whole input pixels
    uint4 Visible;    // high-resolution rectangle
    uint4 Sub;        // submission base xy, slice and feather radius
};
#if ARRAY_INPUT
Texture2DArray<float4> Color : register(t0);
#else
Texture2D<float4> Color : register(t0);
#endif
Texture2D<float4> Reconstructed : register(t1);
RWTexture2D<float4> Presented : register(u0);
SamplerState Linear : register(s0);
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    if(any(id.xy>=Dims.zw)) return;
    uint w,h,n;
    float2 input=(id.xy+.5)*Dims.xy/float2(Dims.zw);
#if ARRAY_INPUT
    Color.GetDimensions(w,h,n);
    float2 uv=(clamp(input,.5,Dims.xy-.5)+Sub.xy)/float2(w,h);
    float4 original=Color.SampleLevel(Linear,float3(uv,Sub.z),0);
#else
    Color.GetDimensions(w,h);
    float2 uv=(clamp(input,.5,Dims.xy-.5)+Sub.xy)/float2(w,h);
    float4 original=Color.SampleLevel(Linear,uv,0);
#endif
    float2 p=id.xy+.5-Visible.xy;
    float2 margin=min(p,Visible.zw-p);
    float m=min(margin.x,margin.y);
    float4 result=original;
    [branch] if(m>0) {
        float2 loc=(input-Local.xy)/Local.zw;
        float3 enhanced=Reconstructed.SampleLevel(Linear,loc,0).rgb;
        result.rgb=lerp(original.rgb,enhanced,smoothstep(0.,float(Sub.w),m));
    }
    Presented[id.xy]=result;
}
