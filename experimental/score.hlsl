// GPU-only comparison with independent truth. Only aggregate integers reach the test
// runner. Sampling one point per 4 x 4 bounds the sums for large stereo outputs.
cbuffer Control : register(b0) {
    uint4 Dims;        // input w,h; output w,h
    float4 Projection; // focal, baseline, near, far
    uint4 Format;      // eye, reset, flags (output, control, previous), stride
    int4 Window;       // scored source origin, crop delta to previous
    uint4 Visible;     // zero for full frame
    uint4 Lab;         // whole input size, shift age and feather
};
Texture2DArray<float4> Truth : register(t0);
Texture2D<float> Depth : register(t1);
Texture2D<float> Validity : register(t2);
Texture2D<float2> Motion : register(t3);
Texture2D<float> Confidence : register(t4);
Texture2D<float4> Output : register(t5);
Texture2DArray<float4> High : register(t6);
Texture2DArray<float4> Submitted : register(t7);
SamplerState Linear : register(s0);
RWByteAddressBuffer Scores : register(u0);
RWTexture2DArray<float> LastError : register(u1);
void add(uint i,uint x) { Scores.InterlockedAdd(i*4,x); }
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    uint2 p=id.xy*Format.w+Format.w/2;
    uint e=Format.x;
    if(!(Format.z&2) && all(p<Dims.xy)) {
        float4 gt=Truth.Load(int4(int2(p)+Window.xy,e,0));
        float conf=Confidence.Load(int3(p,0));
        float valid=Validity.Load(int3(p,0));
        float z=Depth.Load(int3(p,0));
        float2 flow=Motion.Load(int3(p,0));
        float disparity=Projection.x*Projection.y*(1-z*(Projection.w-Projection.z)/Projection.w)/Projection.z;
        if(!all(isfinite(float4(z,flow,valid))) || !isfinite(conf) || z<0 || z>1) add(1,1);
        add(0,1);
        if(valid>.01) {
            add(2,1); add(3,(uint)round(min(32.,abs(gt.x-disparity))*100));
            if(abs(gt.x-disparity)>2) add(4,1);
            if(gt.w==1.) { add(15,1); add(16,(uint)round(min(32.,abs(gt.x-disparity))*100)); }
        }
        if(!Format.y && conf>.05) {
            add(5,1);
            add(6,(uint)round(min(32.,length(gt.yz+Window.zw-flow))*100));
        }
    }
    if(!(Format.z&1) || any(p>=Dims.zw)) return;
    float2 uv=(p+.5)/float2(Dims.zw);
    float3 c=Output.Load(int3(p+uint2(e*Dims.z,0),0)).rgb;
    float3 ref=High.Load(int4(p,e,0)).rgb;
    float3 base=Submitted.SampleLevel(Linear,float3(uv,e),0).rgb;
    if (!all(isfinite(c))) { add(1,1); return; }
    float3 diff=abs(c-ref);
    float3 spatial=abs(base-ref);
    add(7,1);
    add(8,(uint)round(4000*min(1.,dot(diff,diff)/3)));
    add(9,(uint)round(4000*min(1.,dot(spatial,spatial)/3)));
    add(10,(uint)round(255*saturate(dot(c,float3(.299,.587,.114)))));
    float4 label=Truth.Load(int4(int2(uv*Lab.xy),e,0));
    // Compare errors after warping to the other eye using the *test*
    // disparity. Reject disocclusions. Do not mix this with input confidence.
    float2 other=uv+float2((e?label.x:-label.x)/Lab.x,0);
    if(other.x>.001 && other.x<.999 && label.w!=2) {
        float4 gtOther=Truth.Load(int4(int2(other*Lab.xy),1-e,0));
        if(gtOther.x==label.x && gtOther.w!=2) {
            float3 view=Output.SampleLevel(Linear,float2((other.x+1-e)*.5,other.y),0).rgb;
            float3 expected=High.SampleLevel(Linear,float3(other,1-e),0).rgb;
            float3 delta=(c-ref)-(view-expected);
            add(28,1);
            add(29,(uint)round(4000*min(1.,dot(delta,delta)/3)));
        }
    }
    if(label.w==3) {
        add(30,1);
        add(31,(uint)round(4000*min(1.,dot(diff,diff)/3)));
    }
    if(label.w==4) {
        add(32,1);
        add(33,(uint)round(4000*min(1.,dot(diff,diff)/3)));
    }
    float residual=dot(c-ref,float3(.299,.587,.114));
    uint3 coord=uint3(id.xy,e);
    if(Format.z&4) {
        float change=residual-LastError[coord];
        add(34,1);
        add(35,(uint)round(4000*min(1.,change*change)));
    }
    LastError[coord]=residual;
    if(Visible.z>0) {
        float2 loc=p+.5-Visible.xy;
        float2 edge=min(loc,Visible.zw-loc);
        float m=min(edge.x,edge.y);
        if(m>0) {
            add(19,1);
            add(20,(uint)round(4000*min(1.,dot(diff,diff)/3)));
            if(m<=Lab.w) {
                add(21,1);
                add(22,(uint)round(4000*min(1.,dot(diff,diff)/3)));
            }
        } else {
            add(23,1);
            // Bilinear sampling can differ by one interpolation weight step
            // when the eye lives at a padded offset in a side-by-side surface.
            if(any(abs(c-base)>.012)) add(24,1);
        }
    }
    if(!Visible.z || all(p>=Visible.xy) && all(p<Visible.xy+Visible.zw)) {
        float3 err=base-ref;
        add(25,(uint)round(4000*min(1.,dot(err,err)/3)));
        add(26,1);
        add(27,(uint)round(4000*min(1.,dot(diff,diff)/3)));
    }
    if(label.w==1.) {
        add(11,1);
        add(12,(uint)round(2000*min(1.,dot(diff,diff)/3)));
    }
    if(uv.y<.5) {
        add(13,1);
        add(14,(uint)round(2000*min(1.,dot(diff,diff)/3)));
    }
    add(17+e,(uint)round(255*saturate(dot(c,float3(.299,.587,.114)))));
}
