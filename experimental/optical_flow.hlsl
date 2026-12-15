// Driver optical flow is current -> previous, with 5 fractional bits.
// One two-dimensional resource per eye is registered with the D3D11 API.
cbuffer Control : register(b0) { uint4 Params; } // eye, input divisor, grid, reserved
#if CONVERT
Texture2D<int2> Vectors : register(t0);
Texture2D<uint> Costs : register(t1);
RWTexture2DArray<float4> Flow : register(u0);
#else
Texture2DArray<float> Luma : register(t0);
#if RGBA
RWTexture2D<float4> Dest : register(u0);
#else
RWTexture2D<float> Dest : register(u0);
#endif
#endif
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    uint w,h,n;
#if CONVERT
    Flow.GetDimensions(w,h,n);
    if(any(id.xy>=uint2(w,h))) return;
    Vectors.GetDimensions(w,h);
    uint2 at=min(uint2(w-1,h-1),(4*id.xy+2)/(Params.y*Params.z));
    float2 motion=Vectors.Load(int3(at,0))*(float(Params.y)/32.);
    uint cost=Costs.Load(int3(at,0));
    // Reject low-quality vectors. The common conversion shader also checks a
    // photometric residual and bounds in full submitted-image coordinates.
    float confidence=rcp(1.+float(cost)/16.);
    Flow[uint3(id.xy,Params.x)]=float4(motion,confidence,0);
#else
    Dest.GetDimensions(w,h);
    if(any(id.xy>=uint2(w,h))) return;
    float value=Luma.Load(int4(id.xy,Params.x,0));
#if RGBA
    Dest[id.xy]=float4(value,value,value,1);
#else
    Dest[id.xy]=value;
#endif
#endif
}
