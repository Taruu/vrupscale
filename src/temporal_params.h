#pragma once
#include <stdint.h>

namespace vu {
struct TParams {   // cbuffer TParams in temporal.hlsl
    uint32_t size01[4];
    uint32_t size23[4];
    uint32_t size4out[4];
    float scaleInfo[4];
    uint32_t rcasCon[4];
    float tune0[4];
    float tune1[4];
    uint32_t misc[4];
    float debugFlow[4];
    float tune2[4];
    uint32_t region[4];      // output region with history: x0, y0, w, h
    uint32_t lkCells[4];     // L3 cells: first x, y, count x, y (strided)
    uint32_t refCells[4];    // L2 cells: first x, y, count x, y
    uint32_t searchBox[4];   // L4 pixels: x0, y0, w, h
    uint32_t strides[4];     // LK cell step, global-fit step (in LK cells), 0, 0
    uint32_t srcRect[4];     // content origin in the source x, y | source texture w, h
    uint32_t dstRect[4];     // content origin in the proxy x, y | proxy w, h
    uint32_t marks[4];       // gaze ring x, y | calibration cross x, y (content output px; ~0u = none)
    float tune3[4];          // localCheck (bits), localAgree (input px), localAperture, 0
    uint32_t work[4];        // L4 pixels the pyramid is built over (x0, y0, x1, y1): the region and a margin
    uint32_t visible[4];     // patch within temporal work region
    uint32_t sharp[4];       // the sharpening area: w, h (centred on the region, at least its size), 0, 0
};
static_assert(sizeof(TParams) == 352, "cbuffer layout must match temporal.hlsl");

} // namespace vu
