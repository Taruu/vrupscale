// Store only the last real input luma. Conversion is the same as the standard
// temporal pyramid's X0 input. No feature, motion or stereo pass runs here.
cbuffer Bounds : register(b0) { uint4 Area; uint4 View; }
#if ARRAY_INPUT
Texture2DArray<float4> Source : register(t0);
#else
Texture2D<float4> Source : register(t0);
#endif
RWTexture2DArray<unorm float> Cached : register(u0);
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    if(any(id.xy>=Area.zw)) return;
#if ARRAY_INPUT
    float3 c=Source.Load(int4(id.xy+Area.xy,View.x,0)).rgb;
#else
    float3 c=Source.Load(int3(id.xy+Area.xy,0)).rgb;
#endif
    Cached[uint3(id.xy,View.y)]=dot(saturate(c),float3(.299,.587,.114));
}
