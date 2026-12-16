#pragma once
#include "control_shared.h"
#include <math.h>
#include <wchar.h>

// Shared by the native UI, CLI, INI readers and the controller boundary.
inline constexpr const wchar_t *VuNames[] = {L"temporal", L"fsr", L"bilinear", L"hybrid", L"fsr2", L"dlss"};
inline int VuBool(const wchar_t *s)
{
    if (!wcscmp(s,L"1") || !_wcsicmp(s,L"on") || !_wcsicmp(s,L"yes") || !_wcsicmp(s,L"true")) return 1;
    if (!wcscmp(s,L"0") || !_wcsicmp(s,L"off") || !_wcsicmp(s,L"no") || !_wcsicmp(s,L"false")) return 0;
    return -1;
}
inline int VuFxaa(const wchar_t *s)
{
    if (!wcscmp(s,L"0") || !_wcsicmp(s,L"off")) return 0;
    if (!wcscmp(s,L"1") || !_wcsicmp(s,L"before")) return 1;
    if (!wcscmp(s,L"2") || !_wcsicmp(s,L"after")) return 2;
    return -1;
}
inline int VuParseMode(const wchar_t *name)
{
    for (int i = 0; i <= kVuModeDlss; ++i)
        if (!_wcsicmp(name, VuNames[i]) || (name[0] == L'0' + i && !name[1])) return i;
    if (!_wcsicmp(name, L"fsr1") || !_wcsicmp(name, L"fsr 1")) return kVuModeFsr;
    return -1;
}
inline void VuPreset(VuSettings &s, int mode)
{
    s.mode = mode >= 0 && mode <= kVuModeDlss ? mode : kVuModeFsr;
    s.sharpness = s.mode == kVuModeHybrid ? .20f : s.mode == kVuModeTemporal ? 1.f : .30f;
    s.maxWeight = 1;
    s.localTrust = s.mode == kVuModeHybrid ? 0.f : 1;
    s.residualTol = s.mode == kVuModeHybrid ? .75f : 1.5f;
    s.fastHistory = 1;
    s.fxaa = s.bilinearEdges = 0;
}
inline float VuNumber(float n, float lo, float hi, float fallback)
{
    return n >= lo && n <= hi ? n : fallback;
}
inline void VuValidate(VuSettings &s)
{
    if (s.mode < 0 || s.mode > kVuModeDlss) s.mode = kVuModeFsr;
    VuSettings d{};
    VuPreset(d, s.mode);
    s.enabled = s.enabled == 1;
    if (s.logLevel<0 || s.logLevel>2) s.logLevel=1;
    s.automatic = s.automatic==1;
    s.fitStream = s.fitStream==1 && s.mode==kVuModeFsr;
    s.patch = s.patch==1 && s.mode!=kVuModeBilinear;
    s.hotkeys = s.hotkeys==1;
    s.tint = s.tint==1;
    s.gazeFollow = s.gazeFollow==1;
    s.gazeShow = s.gazeShow==1;
    s.fastHistory = s.fastHistory!=0;
    s.bilinearEdges = s.bilinearEdges==1;
    s.requireShared = s.requireShared!=0;
    s.runtime[sizeof(s.runtime)-1]=0;
    for (char *p=s.runtime; *p; ++p) {
        if ((*p<'0'||*p>'9') && *p!='.') { *p=0; break; }
    }
    s.upscaleFactor = roundf(100 * VuNumber(s.upscaleFactor, 1, 3, 1.30f)) / 100;
    s.sharpness = VuNumber(s.sharpness, 0, 1, d.sharpness);
    s.maxWeight = VuNumber(s.maxWeight, .1f, 64, 1);
    s.localTrust = VuNumber(s.localTrust, 0, 1, d.localTrust);
    s.residualTol = VuNumber(s.residualTol, .05f, 10, d.residualTol);
    s.clipGamma = VuNumber(s.clipGamma, .25f, 10, 1.25f);
    auto area = [](float a, float fallback) { return roundf(100 * VuNumber(a, .3f, 1, fallback)) / 100; };
    s.temporalArea = area(s.temporalArea, .6f);
    s.gazeArea = area(s.gazeArea, .4f);
    s.sharpArea = fmaxf(s.temporalArea, area(s.sharpArea, .6f));
    s.gazeSharpArea = fmaxf(s.gazeArea, area(s.gazeSharpArea, .4f));
    s.processingArea = fmaxf(s.gazeArea, area(s.processingArea, .5f));
    if (s.pixelPercent < 12 || s.pixelPercent > 100) s.pixelPercent = 0;
    if (s.fxaa < 0 || s.fxaa > 2) s.fxaa = 0;
    if (s.debugView < 0 || s.debugView > 3) s.debugView = 0;
    if (s.maxStreams < 0 || s.maxStreams > 16) s.maxStreams = 4;
    if (s.excludeCount < 0 || s.excludeCount > (int)kVuMaxExclude) s.excludeCount = 0;
    for (auto &v : s.eyeProj) v = VuNumber(v, -100, 100, 0);
    for (auto &v : s.gazeOffset) v = VuNumber(v, -1, 1, 0);
    s.minAspect = VuNumber(s.minAspect, .01f, 100, .6f);
    s.maxAspect = fmaxf(s.minAspect, VuNumber(s.maxAspect, .01f, 100, 1.6f));
    if (s.minWidth < 0 || s.minWidth > 16384) s.minWidth = 1000;
    if (s.minHeight < 0 || s.minHeight > 16384) s.minHeight = 1000;
    if (s.targetW > 16384 || s.targetH > 16384) s.targetW = s.targetH = 0;
    if (!s.referenceW || !s.referenceH || s.referenceW > 16384 || s.referenceH > 16384) s.referenceW = s.referenceH = 0;
    s.refreshHz = VuNumber(s.refreshHz, 20, 500, 0);
}
inline float VuPixelRatio(const VuSettings &s)
{
    return s.pixelPercent ? s.pixelPercent * .01f : 1.f / (s.upscaleFactor * s.upscaleFactor);
}
inline float VuFactor(const VuSettings &s) { return s.pixelPercent ? sqrtf(100.f / s.pixelPercent) : s.upscaleFactor; }

