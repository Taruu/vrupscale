// Cheap deterministic placement tests. No D3D device, eye input or headset.
#include "region.hpp"
#include <cstdio>
#include <random>

using namespace lab;
static void checkCase(bool value,const char *label) {
    if(!value) throw std::runtime_error(label);
}

static void movement() {
    unsigned cases=0,frames=0,locks=0;
    for(auto bounds:std::array<std::array<unsigned,2>,5>{{{2160,2160},{1921,2049},{2448,2448},{1441,1603},{1512,1680}}})
    for(double factor:{1.,1.30,1.50,sqrt(2.),sqrt(10./7.)})
    for(auto extent:{.40f,.50f,.60f})
    for(bool tracking:{false,true})
    for(bool checker:{false,true})
    for(bool reuse:{false,true}) {
        Geometry d;
        d.ow=bounds[0]; d.oh=bounds[1];
        d.w=unsigned(lround(d.ow/factor)); d.h=unsigned(lround(d.oh/factor));
        d.focal=.625f*d.w;
        Region r;
        r.init(d,tracking?"tracked":"fixed",extent,reuse,checker);
        checkCase(r.aw<d.w && r.ah<d.h && r.aw>=r.work.w && r.ah>=r.work.h,"Unexpected analysis size");
        Rect window[2]{};
        unsigned x[2]{},y[2]{};
        unsigned recently=0;
        for(unsigned i=1;i<=720;++i) {
            bool locked=r.locked;
            bool reset=false;
            try { reset=r.place(i,i==1 || i==420); }
            catch(...) {
                fprintf(stderr,"Coverage %ux%u factor %.3f work %.2f tracked %d checker %d frame %u displacement %d,%d\n",
                        d.ow,d.oh,factor,extent,tracking,checker,i,int(r.source[0].x)-int(r.source[1].x),int(r.source[0].y)-int(r.source[1].y));
                throw;
            }
            recently+=reset;
            if(locked) {
                checkCase(r.locked && r.centered && r.visible[0].x==r.visible[1].x &&
                          r.visible[0].y==r.visible[1].y,"Lockout did not keep both views centered");
            } else if(r.locked) {
                checkCase(tracking && !reuse && i%90==0 && recently>18,"Spurious crop lockout");
                ++locks;
            }
            if(i%90==0) recently=0;
            checkCase(reset==(i==1 || i==420 || (r.moved && (!reuse || r.overlap<.25))),"Unexpected reset");
            for(int e=0;e<2;++e) {
                const auto &v=r.visible[e], &w=r.source[e];
                auto &a=r.axis[e];
                auto spatial=r.scoreBounds(e,true),temporal=r.scoreBounds(e,false);
                checkCase(temporal.x==v.x && temporal.y==v.y,"Shifted temporal scoring window");
                checkCase(spatial.w==v.w && spatial.h==v.h,"Invalid spatial scoring size");
                if(!tracking) checkCase(spatial.x==(d.ow-v.w)/2 && spatial.y==(d.oh-v.h)/2,
                                       "Spatial review must use the exact fixed center");
                checkCase(v.x+v.w<=d.ow && v.y+v.h<=d.oh &&
                          w.x+w.w<=d.w && w.y+w.h<=d.h,"Out of bounds");
                checkCase(a[0].work<=v.x && a[0].work+r.work.ow>=v.x+v.w &&
                          a[1].work<=v.y && a[1].work+r.work.oh>=v.y+v.h,"Invalid visible placement");
                if(i>1) {
                    if(tracking && !r.centered) {
                        if(v.x>=x[e] && v.x+v.w<=x[e]+r.work.ow) checkCase(a[0].work==x[e],"Unneeded X shift");
                        if(v.y>=y[e] && v.y+v.h<=y[e]+r.work.oh) checkCase(a[1].work==y[e],"Unneeded Y shift");
                    }
                    // Full = previous origin + (current local sample + local vector).
                    // Confirm the crop delta contributes exactly once in each direction.
                    for(int motion:{-23,0,12}) {
                        checkCase(17+motion+int(w.x)==int(window[e].x)+17+motion+r.dx[e],"Wrong X origin conversion");
                        checkCase(19-motion+int(w.y)==int(window[e].y)+19-motion+r.dy[e],"Wrong Y origin conversion");
                    }
                }
                x[e]=a[0].work; y[e]=a[1].work;
                window[e]=w;
            }
            if(tracking && ((i-1)%360)>=277 && ((i-1)%360)<307) {
                checkCase(r.centered && r.visible[0].x==r.visible[1].x && r.visible[0].y==r.visible[1].y,
                          "Tracking loss failed to center both eyes");
            }
            ++frames;
        }
        if(tracking && !r.locked && !(r.losses==2 && r.shifts>0 && r.hardShifts>0)) {
            fprintf(stderr,"Coverage %ux%u factor %.3f work %.2f checker %d shifts %u hard %u losses %u\n",
                    d.ow,d.oh,factor,extent,checker,r.shifts,r.hardShifts,r.losses);
            throw std::runtime_error("Missing tracking event");
        }
        if(!tracking) checkCase(!r.shifts && !r.losses && !r.hardShifts,"Fixed mode drift");
        ++cases;
    }
    checkCase(locks>0,"Reset protection untested");
    printf("PASS %u combinations, %u stereo frames, %u excessive-reset fallbacks, drift, jumps, overlap and crop-vector signs\n",cases,frames,locks);
}
static void boundaries() {
    std::mt19937 samples(101);
    vu::PatchAxis a;
    unsigned cases=0;
    for(unsigned total:{511,1024,1441,1920,2160,3119,4096}) {
        for(float size:{.30f,.40f,.45f,.60f,.70f,.95f,1.f}) for(float padded:{.40f,.50f,.60f,.95f,1.f}) {
            unsigned visible=std::min(total,16u*unsigned(ceil(total*size/16)));
            unsigned work=std::clamp(16u*unsigned(ceil(total*padded/16)),visible,total);
            a={};
            for(unsigned i=0;i<1000;++i) {
                float target=i==0?NAN:std::uniform_real_distribution<float>(-.25f,1.25f)(samples);
                auto before=a;
                bool follow=i%49!=48;
                a.place(total,visible,work,target,.02f*total,follow);
                checkCase(a.visible+visible<=total && a.work+work<=total &&
                          a.work<=a.visible && a.work+work>=a.visible+visible,"Fuzzed patch bounds");
                if(follow && before.initialized && before.work<=a.visible && before.work+work>=a.visible+visible)
                    checkCase(before.work==a.work,"Unnecessary work shift");
                ++cases;
            }
        }
    }
    bool refused=false;
    try {
        Geometry small; small.w=400; small.h=400; small.ow=600; small.oh=600;
        Region invalid; invalid.init(small,"tracked",.60f,false,false);
    } catch (const std::runtime_error&) {refused=true;}
    checkCase(refused,"Oversize stereo margin did not fail closed");
    printf("PASS %u randomized placements, dead zone, bounds, undersized analysis rejection\n",cases);
}
int main() {
    try { boundaries(); movement(); }
    catch(const std::exception &e) {fprintf(stderr,"FAIL %s\n",e.what());return 2;}
    return 0;
}
