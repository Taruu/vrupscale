#pragma once
#include <algorithm>
#include <cmath>

namespace vu {
// Pixel rectangles in content coordinates. The last origin at a clipped edge can be
// unaligned. Dispatch extents stay constant even at the last pixel of an odd-sized eye.
struct PatchAxis {
    unsigned visible=0, work=0;
    bool initialized=false;
    void place(unsigned total,unsigned size,unsigned padded,float point,float dead,bool following) {
        size=std::min(total,size);
        padded=std::min(total,std::max(size,padded));
        auto clamp=[](long x,unsigned max){return (unsigned)std::max(0L,std::min(x,(long)max));};
        const auto center=following && std::isfinite(point) ? std::clamp(point,0.f,1.f)*total : .5f*total;
        if(!initialized || !following || std::abs(center-(visible+.5f*size))>dead) {
            visible=clamp(std::lround(center-.5f*size),total-size);
            if (size==padded && visible!=total-size) visible=std::min(total-size,(visible+8)&~15u);
        }
        if(!initialized || !following || visible<work || visible+size>work+padded) {
            const unsigned lo=visible+size>padded ? visible+size-padded : 0;
            const unsigned hi=std::min(visible,total-padded);
            const unsigned desired=clamp(long(visible)-long((padded-size)/2),total-padded);
            work=std::clamp((desired+8)&~15u,lo,hi);
            // At a viewport edge center the visible area exactly on the clamped fixation.
            if (visible==0) work=0;
            if (visible+size==total) work=total-padded;
        }
        initialized=true;
    }
};
}
