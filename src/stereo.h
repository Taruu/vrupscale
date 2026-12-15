// Evidence available at a single compositor draw. No frame-order or pointer heuristics.
#pragma once
#include <stdint.h>

namespace vu {
enum LayoutKind : unsigned {
    kLayoutUnknown, kViewportX, kViewportY, kOutputSlice, kInputSlice, kScissorX, kScissorY, kLayoutConflict
};

struct StereoRect {
    int x=0, y=0, w=0, h=0;
    bool operator==(const StereoRect &r) const {
        return x==r.x && y==r.y && w==r.w && h==r.h;
    }
    bool Full(int W, int H) const { return x==0 && y==0 && w==W && h==H; }
};

struct StereoLayout {
    unsigned rtW=0, rtH=0, rtFmt=0, layers=1, slice=0, count=1, viewports=0;
    unsigned targetId=0; // diagnostic alias only, never a texture handle or history key
    StereoRect vp, clip;
    bool scissor=false, valid=false;
    int side=-1;
    LayoutKind kind=kLayoutUnknown;

    bool operator==(const StereoLayout &o) const {
        return valid && o.valid && rtW==o.rtW && rtH==o.rtH && rtFmt==o.rtFmt &&
               layers==o.layers && slice==o.slice && count==o.count && viewports==o.viewports &&
               vp==o.vp && scissor==o.scissor && clip==o.clip && side==o.side && kind==o.kind;
    }
    bool SamePair(const StereoLayout &o) const {
        // Canonical halves of the same kind already fix the viewport, clip or layer.
        return side>=0 && o.side==1-side && kind==o.kind && rtW==o.rtW && rtH==o.rtH &&
               rtFmt==o.rtFmt && layers==o.layers && count==o.count;
    }
    void Identify(unsigned inputs=1, unsigned first=0, unsigned exposed=1) {
        side=-1;
        kind=kLayoutUnknown;
        if (!valid || viewports!=1 || !rtW || !rtH || !count || slice>=layers || count>layers-slice ||
            !exposed || first>=inputs || exposed>inputs-first || vp.w<=0 || vp.h<=0) return;
        auto claim=[&](int index, LayoutKind how) {
            if (kind==kLayoutConflict) return;
            if (side>=0 && index!=side) { side=-1; kind=kLayoutConflict; }
            else if (side<0) { side=index; kind=how; }
        };
        auto half=[&](StereoRect r, LayoutKind x, LayoutKind y) {
            if (r.y==0 && r.h==(int)rtH && 2*r.w==(int)rtW && (r.x==0 || r.x==r.w)) claim(r.x!=0,x);
            if (r.x==0 && r.w==(int)rtW && 2*r.h==(int)rtH && (r.y==0 || r.y==r.h)) claim(r.y!=0,y);
        };
        // Steam Link can draw a crop and then a full target for the same input.
        // Neither pass alone identifies an eye. Only explicit splits or slices count.
        half(vp,kViewportX,kViewportY);
        if (!vp.Full(rtW,rtH) && side<0) return; // crops, quadrants, multi-view atlases
        if (scissor && !clip.Full(rtW,rtH) && !(clip==vp)) {
            if (!vp.Full(rtW,rtH) || clip.w<=0 || clip.h<=0) { side=-1; kind=kLayoutUnknown; return; }
            half(clip,kScissorX,kScissorY);
            if (side<0) return;
        }
        if (layers==2 && count==1) claim((int)slice,kOutputSlice);
        if (inputs==2 && exposed==1) claim((int)first,kInputSlice);
    }
};
} // namespace vu
