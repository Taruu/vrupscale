#pragma once
#include "lab.hpp"
#include "../src/patch.h"
#include <algorithm>
namespace lab {
// A moving vendor crop is a separate, synthetic FSR2 trial. Both eye work
// windows fit in one rectified analysis box with identical source coordinates.
// A displacement measured within that box is already in full-image input pixels.
struct Region {
    Geometry full,work;
    unsigned aw=0,ah=0;
    bool enabled=false,tracked=false,allowOverlap=false,history=false;
    bool moved=false,analysisMoved=false,centered=false,locked=false,checker=false;
    unsigned shifts=0,hardShifts=0,losses=0,age=1000,checkFrames=0,checkResets=0;
    unsigned fallbackFrames=0;
    double overlap=1,overlapSum=0;
    float u=.5f,v=.5f;
    bool validSample=false;
    Rect box{},source[2]{},visible[2]{};
    int dx[2]{},dy[2]{};
    vu::PatchAxis axis[2][2];
    void init(const Geometry &d,const std::string &region,float extent,bool permitOverlap,bool checkerboard) {
        full=work=d;
        enabled=region!="full";
        tracked=region=="tracked";
        allowOverlap=permitOverlap;
        checker=checkerboard;
        aw=d.w; ah=d.h;
        if(!enabled) return;
        auto align=[](unsigned n,float p){return (unsigned(std::ceil(n*double(p)-.0001))+15)&~15u;};
        work.ow=align(d.ow,extent); work.oh=align(d.oh,extent);
        work.w=unsigned(std::ceil(double(d.w)*work.ow/d.ow));
        work.h=unsigned(std::ceil(double(d.h)*work.oh/d.oh));
        if(!work.valid() || work.ow>=d.ow || work.oh>=d.oh)
            throw std::runtime_error("Crop outside the supported render size");
        // The two visible rectangles are close, but their padded windows
        // recenter independently. Allow the displacement of one recenter,
        // both dead zones, calibrated eye offset, tile alignment and 44 input
        // pixels of matching support per side. Allocate once for the trial.
        const unsigned recenter=unsigned(std::ceil((double(work.ow)-align(d.ow,.40f))*.5*d.w/d.ow));
        const unsigned drift=unsigned(std::ceil(.04*d.w))+6+16;
        const unsigned margin=tracked?std::max(256u,recenter+drift+2*44):256u;
        aw=(work.w+margin+15)&~15u;
        ah=(work.h+2*80+15)&~15u;
        if(aw>=d.w || ah>=d.h) throw std::runtime_error("Crop margins would require full-eye analysis");
        for(auto &v:visible) { v.w=align(d.ow,.40f); v.h=align(d.oh,.40f); }
    }
    static double common(const Rect &a,const Rect &b) {
        if(!a.w || !a.h) return 0;
        auto w=std::max(0,int(std::min(a.x+a.w,b.x+b.w))-int(std::max(a.x,b.x)));
        auto h=std::max(0,int(std::min(a.y+a.h,b.y+b.h))-int(std::max(a.y,b.y)));
        return double(w)*h/(double(a.w)*a.h);
    }
    bool place(uint64_t frame,bool discontinuity) {
        if(!enabled) return discontinuity;
        auto oldBox=box;
        const auto f=unsigned((frame-1)%360);
        // Brief blink holds the prior fixation. A prolonged dropout centers
        // after 45 synthetic 90 Hz frames. Wait for 3 fresh samples to resume.
        const bool loss=tracked && !locked && f>=277 && f<307;
        bool follow=tracked && !loss && !locked;
        if(loss && !centered) ++losses;
        centered=loss || locked;
        if(locked) ++fallbackFrames;
        float t=float(f);
        if((f>=56 && f<65) || (f>=232 && f<277)) t=f<65?55.f:231.f;
        float x=.5f+.09f*sinf(t*.033f),y=.5f+.06f*cosf(t*.06f);
        if(t>=90 && t<232) {
            x=(((int(t)-90)/34)%2)?.83f:.17f;
            y=(((int(t)-90)/34)%2)?.69f:.31f;
        }
        if(t>=307) {x=.97f; y=.09f;}
        if(checker) {
            // Fixed drift and then a non-overlapping jump with a stationary scene.
            x=.24f+.04f*float(std::min(12u,f/7u));
            y=.5f;
            // Move in both axes. With a 60% work extent, horizontal
            // translation alone always preserves at least a third.
            if(f>=112) { x=f<152?.1f:.9f; y=f<152?.12f:.88f; }
        }
        u=x; v=y;
        validSample=!(f>=56 && f<65) && !(f>=232 && f<305);
        moved=false; overlap=1;
        for(int e=0;e<2;++e) {
            auto &a=axis[e];
            a[0].place(full.ow,visible[e].w,work.ow,x+(e?-3.f:3.f)/full.w,full.ow*.02f,follow);
            a[1].place(full.oh,visible[e].h,work.oh,y,full.oh*.02f,follow);
            visible[e].x=a[0].visible; visible[e].y=a[1].visible;
            Rect prev=source[e];
            source[e]={std::min(full.w-work.w,unsigned(lround(double(a[0].work)*full.w/full.ow))),
                       std::min(full.h-work.h,unsigned(lround(double(a[1].work)*full.h/full.oh))),work.w,work.h};
            dx[e]=history?int(source[e].x)-int(prev.x):0;
            dy[e]=history?int(source[e].y)-int(prev.y):0;
            moved|=dx[e]!=0 || dy[e]!=0;
            overlap=std::min(overlap,common(source[e],prev));
        }
        auto cover=[](unsigned a,unsigned b,unsigned n,unsigned extent,unsigned limit) {
            long center=(long(a)+long(b)+long(n)-long(extent))/2;
            return unsigned(std::clamp(center,0L,long(limit-extent)));
        };
        box={cover(source[0].x,source[1].x,work.w,aw,full.w),
             cover(source[0].y,source[1].y,work.h,ah,full.h),aw,ah};
        for(auto &r:source) {
            if(r.x<box.x || r.y<box.y || r.x+r.w>box.x+aw || r.y+r.h>box.y+ah ||
               (box.x && r.x-box.x<44) || (box.x+aw<full.w && box.x+aw-r.x-r.w<44) ||
               (box.y && r.y-box.y<16) || (box.y+ah<full.h && box.y+ah-r.y-r.h<16))
                throw std::runtime_error("Insufficient stereo or motion support around a work window");
        }
        analysisMoved=history && (oldBox.x!=box.x || oldBox.y!=box.y);
        bool jump=moved && overlap<.25;
        bool reset=discontinuity || !history || jump || (moved && !allowOverlap);
        if(moved) {
            ++shifts; overlapSum+=overlap; age=0;
            if(jump) ++hardShifts;
        } else ++age;
        if(tracked && !locked) {
            checkResets+=reset;
            if(++checkFrames==90) {
                if(checkResets>18) locked=true;
                checkResets=checkFrames=0;
            }
        }
        history=true;
        return reset;
    }
    Rect scoreBounds(unsigned side,bool spatialControl) const {
        Rect r=visible[side];
        if(enabled && spatialControl && !tracked) {
            // PlaceSpatialArea centers the fixed FSR 1 patch exactly. Only a
            // moving temporal work origin needs to snap to the tile grid.
            r.x=(full.ow-r.w)/2;
            r.y=(full.oh-r.h)/2;
        }
        return r;
    }
    Pair subset(const Pair &input,bool analysis) const {
        Pair sub=input;
        if(!enabled) return sub;
        for(unsigned e=0;e<2;++e) {
            auto p=analysis?box:source[e];
            p.x+=input[e].rect.x; p.y+=input[e].rect.y;
            sub[e].rect=p;
        }
        return sub;
    }
};
} // namespace lab
