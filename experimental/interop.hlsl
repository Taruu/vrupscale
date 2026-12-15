// GPU-only D3D11/CUDA transfer. Buffer order is [eye, y, x] for inputs,
// [eye, y, x, disparity/confidence] for outputs.
cbuffer Shape : register(b0) { uint4 Dims; }
#if UNPACK
ByteAddressBuffer Disparity : register(t0);
RWTexture2DArray<float2> Match : register(u0);
#else
Texture2DArray<float> HalfLuma : register(t0);
Texture2DArray<float> QuarterLuma : register(t1);
RWByteAddressBuffer HalfBuffer : register(u0);
RWByteAddressBuffer QuarterBuffer : register(u1);
#endif
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    uint q=(id.z*Dims.w+id.y)*Dims.z+id.x;
#if UNPACK
    if(all(id.xy<Dims.zw)) Match[id]=asfloat(Disparity.Load2(q*8));
#else
    if(all(id.xy<Dims.xy))
        HalfBuffer.Store(4*((id.z*Dims.y+id.y)*Dims.x+id.x),asuint(HalfLuma.Load(int4(id,0))));
    if(all(id.xy<Dims.zw))
        QuarterBuffer.Store(q*4,asuint(QuarterLuma.Load(int4(id,0))));
#endif
}
