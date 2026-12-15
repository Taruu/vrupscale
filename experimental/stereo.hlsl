// Two directions of the same stereo matcher in one dispatch. L2 is one quarter
// of the *submitted* resolution. L1 refines the winner around a half-size center.
// Positive disparity for both eyes. Rectified left x = right x + disparity.
Texture2DArray<float> L2 : register(t0);
Texture2DArray<float> L1 : register(t1);
RWTexture2DArray<float2> Match : register(u0);
float cost(Texture2DArray<float> tex,int2 p,int e,int d,int2 size,int radius)
{
    int dx=(2*e-1)*d;
    if (p.x+dx<radius || p.x+dx>=size.x-radius) return 99.;
    float sad=0;
    [loop] for (int j=-radius;j<=radius;++j) [loop] for (int i=-radius;i<=radius;++i) {
        int2 a=p+int2(i,j);
        sad+=min(.4,abs(tex.Load(int4(a,e,0))-tex.Load(int4(a+int2(dx,0),1-e,0))));
    }
    return sad/((radius*2+1)*(radius*2+1));
}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID)
{
    uint w,h,n;
    L2.GetDimensions(w,h,n);
    if (id.x>=w || id.y>=h) return;
    if (id.x<2 || id.y<2 || id.x+2>=w || id.y+2>=h) { Match[id]=0; return; }
    int2 p=id.xy;
    int e=id.z;
    int win=0;
    float best=99,second=99;
    [loop] for (int d=0;d<=8;++d) {
        float c=cost(L2,p,e,d,int2(w,h),2);
        if(c<best) { second=best; best=c; win=d; }
        else second=min(second,c);
    }
    float confidence=saturate((second-best)/max(.015,second))*saturate(1-best/.11);
    if (!win || second>1 || confidence<.15) { Match[id]=0; return; }
    L1.GetDimensions(w,h,n);
    int d0=win*2;
    int2 q=2*p+1;
    float a=cost(L1,q,e,d0-1,int2(w,h),2);
    float b=cost(L1,q,e,d0,int2(w,h),2);
    float c=cost(L1,q,e,d0+1,int2(w,h),2);
    float delta=b<=min(a,c) ? clamp(.5*(a-c)/max(1e-6,a+c-2*b),-.5,.5) : (a<c ? -1 : 1);
    // Equal samples at the exact sub-grid position should not be nudged by the other costs.
    if (b<.0002) delta=0;
    Match[id]=float2((d0+delta)*2,confidence*saturate(1-min(b,min(a,c))/.13));
}
