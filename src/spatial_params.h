#pragma once
#include <stdint.h>

// Shared with the standalone submission test. Matches shaders/upscale.hlsl.
namespace vu {
constexpr uint32_t FLAG_FINAL = 4, FLAG_TINT = 8;

struct SpatialParams {
    uint32_t con0[4], con1[4], con2[4], con3[4];
    uint32_t outSize[2];
    uint32_t inSize[2];
    uint32_t flags;
    uint32_t pad[3];        // first slice, then scratch origin in virtual output pixels
    uint32_t fov[4];        // band | FOV_* | source w, h
    uint32_t content[4];    // the picture in the output: x0, y0, x1, y1
    uint32_t region[2][4];  // per dispatched slice: the area x, y, w, h
    uint32_t marks[2][4];   // per dispatched slice: gaze ring x, y | calibration cross x, y (~0u = none)
    uint32_t span[4];       // what the passes over the picture cover: x, y, w, h (SpatialSpan)
    uint32_t sharp[2][4];   // per dispatched slice: the sharpening area x, y, w, h (holds the area)
    uint32_t rcasCon[4];    // EASU+RCAS: RCAS's constants (con0..3 are EASU's)
};
static_assert(sizeof(SpatialParams) == 256, "cbuffer layout must match upscale.hlsl");
} // namespace vu
