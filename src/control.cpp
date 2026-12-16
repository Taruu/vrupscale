// Live control channel to the vrupscale app (see control_shared.h): applies settings the app
// sends, runs its commands, and publishes what the upscaler is doing.
#include "internal.h"
#include "settings.h"
#include <algorithm>

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace vu {

namespace {

bool g_managed = false;
DWORD g_traceStart = 0, g_traceLength = 0;
int g_requested = kVuModeFsr;
VuEye g_eyes[2]{};
struct EyeSource {
    OutSig sig;
    uint64_t serial=0;
    UINT first=0, count=0, format=0, layers=0;
};
EyeSource g_sources[2]{};
uint32_t g_eyeEpoch=1;
float g_samples[1024]{};
uint32_t g_sampleCount = 0, g_pairCount = 0;
float g_pairs[512]{};
struct PendingPair { uint32_t id, mask; float ms; };
PendingPair g_pending[16]{};
void ClearPairTiming()
{
    ++g_eyeEpoch;
    g_pairCount=0;
    memset(g_pending,0,sizeof(g_pending));
}
void ClearEyes()
{
    for (auto &e : g_eyes) e={};
    for (auto &s : g_sources) s={};
    ClearPairTiming();
}
void ExpireEyes(DWORD now)
{
    for (int i=0;i<2;++i) {
        if (!g_eyes[i].frames || now-g_eyes[i].tick <= 700) continue;
        g_eyes[i]={};
        g_sources[i]={};
        ClearPairTiming();
    }
}
const DevState *g_adapter = nullptr;
HANDLE g_map = nullptr;
VuShared *g_sh = nullptr;
int32_t g_lastSettingsSeq = 0;
int32_t g_lastCmdSeq = 0;
DWORD g_lastPublish = 0;

SRWLOCK g_ctlLock = SRWLOCK_INIT;   // texture table and event ring
VuTexInfo g_texTab[kVuMaxTex];
uint32_t g_texGen[kVuMaxTex];
uint32_t g_texN = 0;
char g_events[kVuEvents][160];
uint32_t g_eventN = 0;

struct RateRec { uint32_t id; uint64_t runs; };
RateRec g_rates[kVuMaxStreams];
int g_rateN = 0;
DWORD g_rateTick = 0;
LONG g_upsAtRate = 0;
float g_upsPerSec = 0;
LONG g_batchesAtRate = 0;
float g_batchesPerSec = 0;

void SeqWrite(volatile int32_t *seq, void *dst, const void *src, size_t n)
{
    InterlockedIncrement((volatile LONG *)seq);
    MemoryBarrier();
    memcpy(dst, src, n);
    MemoryBarrier();
    InterlockedIncrement((volatile LONG *)seq);
}

bool SeqRead(volatile int32_t *seq, void *dst, const void *src, size_t n, int32_t *seen)
{
    for (int tries = 0; tries < 256; ++tries) {
        int32_t a = *seq;
        if (a & 1) {
            YieldProcessor();
            continue;
        }
        MemoryBarrier();
        memcpy(dst, src, n);
        MemoryBarrier();
        if (*seq == a) {
            if (seen) *seen = a;
            return true;
        }
    }
    return false;
}

void CopyW(wchar_t *dst, size_t n, const std::wstring &s)
{
    size_t k = s.size() < n - 1 ? s.size() : n - 1;
    memcpy(dst, s.data(), k * sizeof(wchar_t));
    dst[k] = 0;
}

void ConfigToSettings(const Config &c, VuSettings &s)
{
    memset(&s, 0, sizeof(s));
    s.enabled = c.enabled;
    s.logLevel = c.logLevel;
    s.mode = (int)c.mode;
    s.patch = c.patch;
    s.processingArea = c.processingArea;
    s.debugView = c.debugView;
    s.pixelPercent = c.pixelPercent;
    s.scenePid = c.scenePid;
    s.sceneTag = c.sceneTag;
    s.fitStream = c.fitStream;
    s.referenceW = c.referenceW;
    s.referenceH = c.referenceH;
    s.targetW = c.targetW;
    s.targetH = c.targetH;
    s.refreshHz = c.refreshHz;
    memcpy(s.runtime,c.runtime,sizeof(s.runtime));
    s.upscaleFactor = c.upscaleFactor;
    s.fastHistory = c.sharpHistory ? 0 : 1;
    s.bilinearEdges = c.bilinearEdges;
    s.gazeFollow = c.gazeFollow;
    s.gazeShow = c.gazeShow;
    s.gazeOffset[0] = c.gazeOffset[0];
    s.gazeOffset[1] = c.gazeOffset[1];
    memcpy(s.eyeProj, c.eyeProj, sizeof(s.eyeProj));
    s.sharpness = c.sharpness;
    s.tint = c.tint;
    s.hotkeys = c.hotkeys;
    s.maxWeight = c.maxWeight;
    s.localTrust = c.localTrust;
    s.residualTol = c.residualTol;
    s.clipGamma = c.clipGamma;
    s.maxStreams = c.maxStreams;
    s.temporalArea = c.temporalArea;
    s.gazeArea = c.gazeArea;
    s.sharpArea = c.sharpArea;
    s.gazeSharpArea = c.gazeSharpArea;
    s.fxaa = c.fxaa;
    s.requireShared = c.requireShared;
    s.minWidth = c.minWidth;
    s.minHeight = c.minHeight;
    s.minAspect = c.minAspect;
    s.maxAspect = c.maxAspect;
    for (auto &e : c.excludeSizes) {
        if (s.excludeCount >= (int32_t)kVuMaxExclude) break;
        s.exclude[s.excludeCount++] = ((uint32_t)e.w << 16) | ((uint32_t)e.h & 0xffff);
    }
}

void SettingsToConfig(const VuSettings &s, Config &c)
{
    c.enabled = s.enabled != 0;
    c.logLevel = s.logLevel;
    c.mode = s.mode >= 0 && s.mode <= kVuModeHybrid ? (Mode)s.mode : Mode::Fsr;
    c.patch = s.patch;
    c.processingArea = s.processingArea;
    c.debugView = s.debugView;
    c.pixelPercent = s.pixelPercent;
    c.scenePid = s.scenePid;
    c.sceneTag = s.sceneTag;
    c.fitStream = s.fitStream;
    c.referenceW = s.referenceW;
    c.referenceH = s.referenceH;
    c.targetW = s.targetW;
    c.targetH = s.targetH;
    c.refreshHz = s.refreshHz;
    memcpy(c.runtime,s.runtime,sizeof(c.runtime));
    c.upscaleFactor = s.upscaleFactor;
    c.sharpHistory = s.fastHistory == 0;
    c.bilinearEdges = s.bilinearEdges != 0;
    c.gazeFollow = s.gazeFollow != 0;
    c.gazeShow = s.gazeShow != 0;
    c.gazeOffset[0] = s.gazeOffset[0];
    c.gazeOffset[1] = s.gazeOffset[1];
    memcpy(c.eyeProj, s.eyeProj, sizeof(c.eyeProj));
    c.sharpness = s.sharpness;
    c.tint = s.tint != 0;
    c.hotkeys = s.hotkeys != 0;
    c.maxWeight = s.maxWeight;
    c.localTrust = s.localTrust;
    c.residualTol = s.residualTol;
    c.clipGamma = s.clipGamma;
    c.maxStreams = s.maxStreams;
    c.temporalArea = s.temporalArea;
    if (s.gazeArea > 0.0f) c.gazeArea = s.gazeArea;   // (0: an app from before 0.6.1)
    if (s.sharpArea > 0.0f) c.sharpArea = s.sharpArea;   // (0: an app from before 0.6.4)
    if (s.gazeSharpArea > 0.0f) c.gazeSharpArea = s.gazeSharpArea;
    c.fxaa = (s.fxaa == kFxaaBefore || s.fxaa == kFxaaAfter) ? s.fxaa : kFxaaOff;
    c.requireShared = s.requireShared != 0;
    c.minWidth = s.minWidth;
    c.minHeight = s.minHeight;
    c.minAspect = s.minAspect;
    c.maxAspect = s.maxAspect;
    c.excludeSizes.clear();
    int n = s.excludeCount < 0 ? 0 : (s.excludeCount > (int32_t)kVuMaxExclude ? (int32_t)kVuMaxExclude : s.excludeCount);
    for (int i = 0; i < n; ++i) c.excludeSizes.push_back({ (int)(s.exclude[i] >> 16), (int)(s.exclude[i] & 0xffff) });
}

void Publish()
{
    static VuStatus st;   // only ever touched under g_workLock (render tick or worker fallback)
    memset(&st, 0, sizeof(st));
    const DWORD now = GetTickCount();
    st.pid = GetCurrentProcessId();
    st.tick = now;
    snprintf(st.version, sizeof(st.version), "%s", VU_VERSION_STR);
    ExpireEyes(now);
    memcpy(st.eyes, g_eyes, sizeof(g_eyes));
    st.drops = LogDrops();
    st.resets = g_stats.resets;
    st.temporal = g_stats.temporalRuns;
    st.spatial = g_stats.spatial;
    st.compositions = g_stats.compositions;
    st.repeats = g_stats.repeats;
    st.requestedMode = g_requested;
    if (g_adapter) {
        st.lostDecisions = g_adapter->traceLost;
        st.vendor = g_adapter->vendor;
        st.device = g_adapter->device;
        snprintf(st.adapter, sizeof(st.adapter), "%s", g_adapter->adapter);
        snprintf(st.driver, sizeof(st.driver), "%s", g_adapter->driver);
    }
    const char *why = !g_cfg.enabled ? "Passthrough" :
        g_requested == kVuModeDlss && st.vendor && st.vendor != 0x10de ? "DLSS requires a supported NVIDIA adapter" :
        g_requested > kVuModeHybrid ? "SDK backend unavailable in the standard build" : "";
    snprintf(st.fallback, sizeof(st.fallback), "%s", why);
    if (g_traceLength && now - g_traceStart < g_traceLength)
        st.traceLeft = (g_traceLength - (now - g_traceStart) + 999) / 1000;
    st.gpuSamples = std::min(g_sampleCount, 1024u);
    st.median = st.p95 = st.p99 = -1;
    if (st.gpuSamples) {
        float v[1024];
        std::copy_n(g_samples, st.gpuSamples, v);
        std::sort(v, v+st.gpuSamples);
        auto pct = [&](UINT p) { return v[(p * st.gpuSamples+99)/100-1]; };
        st.median = pct(50); st.p95 = pct(95); st.p99 = pct(99);
    }
    if (g_eyes[0].frames && g_eyes[1].frames) st.pairSamples=std::min(g_pairCount,512u);
    st.pairMedian=st.pairP95=st.pairP99=-1;
    if (st.pairSamples) {
        float v[512];
        std::copy_n(g_pairs,st.pairSamples,v);
        std::sort(v,v+st.pairSamples);
        auto pct=[&](UINT p){ return v[(p*st.pairSamples+99)/100-1]; };
        st.pairMedian=pct(50); st.pairP95=pct(95); st.pairP99=pct(99);
    }
    st.hooksInstalled = g_stats.hooksInstalled;
    st.commandLists = ControlCommandLists();
    st.upscalesTotal = (uint32_t)g_stats.upscales;
    if (g_rateTick == 0 || now - g_rateTick >= 1000) {
        const float secs = g_rateTick ? (now - g_rateTick) / 1000.0f : 0.0f;
        LONG ups = g_stats.upscales;
        g_upsPerSec = secs > 0 ? (ups - g_upsAtRate) / secs : 0.0f;
        g_upsAtRate = ups;
        LONG batches = g_jobBatches;
        g_batchesPerSec = secs > 0 ? (batches - g_batchesAtRate) / secs : 0.0f;
        g_batchesAtRate = batches;
        // per-stream update rates
        StreamDesc sd[kVuMaxStreams];
        int n = TemporalDescribe(sd, kVuMaxStreams);
        RateRec next[kVuMaxStreams];
        int nn = 0;
        for (int i = 0; i < n; ++i) {
            float rate = 0;
            for (int k = 0; k < g_rateN; ++k)
                if (g_rates[k].id == sd[i].id && secs > 0) rate = (float)(sd[i].runs - g_rates[k].runs) / secs;
            next[nn++] = { sd[i].id, sd[i].runs };
            st.streams[i] = { sd[i].id, sd[i].w, sd[i].h, sd[i].outW, sd[i].outH, sd[i].textures, rate };
        }
        st.streamCount = (uint32_t)n;
        memcpy(g_rates, next, sizeof(RateRec) * nn);
        g_rateN = nn;
        g_rateTick = now;
        if (g_cfg.logLevel >= 1)
            LogMetric(false, "%lu,%u,%d,%d,%u,%u,%u,%u,%u,%u,%u,%.4f,%.4f,%.4f,%u,%u,%u",
                now, g_cfg.sceneTag, g_requested, g_cfg.enabled ? (int)g_cfg.mode : -1,
                st.eyes[0].w, st.eyes[0].h, st.eyes[1].w, st.eyes[1].h, st.spatial, st.temporal,
                st.gpuSamples, st.median, st.p95, st.p99, st.compositions, st.resets, st.drops);
    } else if (g_sh) {
        st.streamCount = g_sh->status.streamCount;   // keep the last rates between refreshes
        memcpy(st.streams, (const void *)g_sh->status.streams, sizeof(st.streams));
    }
    st.upscalesPerSec = g_upsPerSec;
    st.gpuMs = GpuMsRecent();
    st.gpuMsPerSec = st.gpuMs >= 0 ? st.gpuMs * g_batchesPerSec : -1.0f;
    PoolStatus(&st.eyePools, &st.mixedEyes);
    st.appliedSeq = (uint32_t)g_lastSettingsSeq;
    AcquireSRWLockShared(&g_cfgLock);
    ConfigToSettings(g_cfg, st.current);
    ReleaseSRWLockShared(&g_cfgLock);
    AcquireSRWLockShared(&g_ctlLock);
    st.texCount = g_texN;
    memcpy(st.tex, g_texTab, sizeof(st.tex));
    st.eventCount = g_eventN;
    memcpy(st.events, g_events, sizeof(st.events));
    ReleaseSRWLockShared(&g_ctlLock);
    CopyW(st.iniPath, 260, IniPath());
    CopyW(st.logPath, 260, g_logPath);
    GazeFillStatus(st.gaze);
    if (st.traceLeft)
        LogMetric(true,R"({"type":"source","tick":%lu,"source":%d,"valid":%d,"age":%u,"fallback":%d})",
                  now,st.gaze.source,st.gaze.live,st.gaze.ageMs,(int)(g_requested != (int)g_cfg.mode));
    SeqWrite(&g_sh->statusSeq, &g_sh->status, &st, sizeof(st));
}

volatile LONG g_commandListsSeen = 0;

} // namespace

std::wstring ControlChannelName(bool realCompositor)
{
    wchar_t buf[256];
    DWORD n = GetEnvironmentVariableW(L"VRUPSCALE_CONTROL", buf, 256);
    if (!realCompositor && n > 0 && n < 256 && wcscmp(buf,VU_CONTROL_NAME)) return std::wstring(buf, n);
    if (realCompositor) return VU_CONTROL_NAME;
    // a forced (test) process must not take over the channel of a running SteamVR
    return std::wstring(VU_CONTROL_NAME) + L".test." + std::to_wstring(GetCurrentProcessId());
}

bool ManagedScene() { return g_managed; }

// Cached views only touch their existing row. Reset the table with the
// classification generation, never on a change to RCAS or other uniforms.
void ResetTextureTable()
{
    AcquireSRWLockExclusive(&g_ctlLock);
    g_texN=0;
    memset(g_texTab,0,sizeof(g_texTab));
    ReleaseSRWLockExclusive(&g_ctlLock);
}

void ResetMeasurements()
{
    ClearEyes();
    g_sampleCount=0;
    g_lastPublish=0; // the next control tick must publish the cleared snapshot
}

uint32_t EyeEpoch() { return g_eyeEpoch; }

void NoteDevice(DevState *ds)
{
    if (g_adapter != ds) {
        if (g_adapter) TemporalResetAll("device changed");
        g_adapter = ds;
        ResetMeasurements();
    }
}

void NoteGpu(float ms, const QuerySet &q)
{
    if (q.gen != (uint32_t)g_cfgGen) return;
    g_samples[g_sampleCount++ % 1024] = ms;
    // Sum GPU work of two complementary timed eye draws, or use one timed stereo
    // batch. Exclude time between draws, unmatched and ambiguous samples.
    if (q.eyes && q.pair && q.eyeEpoch==g_eyeEpoch) {
        auto &p=g_pending[q.pair%16];
        if (p.id!=q.pair) p={q.pair,0,0};
        if (!(p.mask&q.eyes)) {
            p.mask|=q.eyes;
            p.ms+=ms;
            if (p.mask==3) g_pairs[g_pairCount++%512]=p.ms;
        }
    }
    if (Tracing()) LogMetric(true, R"({"type":"gpu","pair":%u,"batch":%u,"ms":%.5f})",q.pair,q.batchId,ms);
}

void NoteEye(const OutSig &sig, const ViewEntry *ve, const LinkGeo &geo)
{
    const int side=sig.side;
    if (side<0 || side>1 || !geo.cw || !geo.ch) return;
    const DWORD now=GetTickCount();
    ExpireEyes(now);
    const auto *ts=ve->tex.Get();
    const auto &d=ts->src;
    auto &e=g_eyes[side];
    const auto &other=g_eyes[1-side];
    const auto &src=g_sources[side], &peer=g_sources[1-side];
    // A mirror or overlay can reuse an exact viewport. Do not combine passes,
    // unrelated formats or an old view with one half of a new scene.
    auto matches=[&](const VuEye &x, const EyeSource &s) {
        return x.w==geo.cw && x.h==geo.ch && x.outW==geo.outW && x.outH==geo.outH &&
               s.format==(UINT)d.Format && s.layers==d.ArraySize;
    };
    if ((e.frames && (!matches(e,src) || !(src.sig==sig))) ||
        (other.frames && (now-other.tick>=120 || !matches(other,peer) || !sig.SamePair(peer.sig)))) {
        ClearEyes();
    } else if (other.frames && peer.serial==ts->serial &&
               ve->first<peer.first+peer.count && peer.first<ve->first+ve->count) {
        // The same mono image drawn twice cannot prove two independent inputs.
        ClearEyes();
        return;
    }
    g_sources[side]={sig,ts->serial,ve->first,ve->count,(UINT)d.Format,d.ArraySize};
    e.w=geo.cw; e.h=geo.ch; e.outW=geo.outW; e.outH=geo.outH;
    e.layout=sig.kind;
    e.tick=now;
    ++e.frames;
}

void NoteRegion(int side, UINT w, UINT h, UINT pw, UINT ph)
{
    if (side < 0 || side > 1) return;
    auto &e = g_eyes[side];
    if (!e.frames) return;
    e.visibleW=w; e.visibleH=h; e.workW=pw; e.workH=ph;
}

bool Tracing() { return g_traceLength && GetTickCount() - g_traceStart < g_traceLength; }

void ControlInit(bool realCompositor, bool managed)
{
    g_managed = managed;
    std::wstring name = ControlChannelName(realCompositor);
    const DWORD size = (DWORD)((sizeof(VuShared) + 4095) & ~4095u);
    g_map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, size, name.c_str());
    const bool existed = g_map && GetLastError() == ERROR_ALREADY_EXISTS;
    if (!g_map) {
        LOGE("control: could not create the channel for the vrupscale app (%lu)", GetLastError());
        return;
    }
    g_sh = (VuShared *)MapViewOfFile(g_map, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!g_sh) {
        LOGE("control: could not map the channel (%lu)", GetLastError());
        CloseHandle(g_map);
        g_map = nullptr;
        return;
    }
    if (existed && (g_sh->magic != kVuMagic || g_sh->layout != kVuLayout || g_sh->size != sizeof(VuShared))) {
        LOGE("control layout mismatch. Passthrough.");
        UnmapViewOfFile(g_sh);
        g_sh = nullptr;
        return;
    }
    if (!existed) {
        memset((void *)g_sh, 0, sizeof(VuShared));
    }
    // Settings and commands already sitting in the channel are from an earlier session: the
    // settings file holds the current ones.
    g_lastSettingsSeq = g_sh->settingsSeq;
    g_lastCmdSeq = g_sh->commandSeq;
    g_sh->size = sizeof(VuShared);
    g_sh->layout = kVuLayout;
    MemoryBarrier();
    g_sh->magic = kVuMagic;
    LOGI("control: channel for the vrupscale app ready%s", existed ? " (the app is already running)" : "");
}

void ControlNoteCommandLists() { InterlockedExchange(&g_commandListsSeen, 1); }
int ControlCommandLists() { return (int)g_commandListsSeen; }

int ControlNoteTexture(const D3D11_TEXTURE2D_DESC &td, bool upscaled, UINT outW, UINT outH, const char *reason)
{
    const DWORD now = GetTickCount();
    AcquireSRWLockExclusive(&g_ctlLock);
    uint32_t i = 0;
    for (; i < g_texN; ++i) {
        VuTexInfo &t = g_texTab[i];
        if (t.w == td.Width && t.h == td.Height && t.slices == td.ArraySize && t.format == (uint32_t)td.Format) break;
    }
    if (i == g_texN) {
        if (g_texN < kVuMaxTex) {
            i = g_texN++;
        } else {   // replace the one seen least recently
            i = 0;
            for (uint32_t k = 1; k < g_texN; ++k)
                if ((int32_t)(g_texTab[k].lastSeenTick - g_texTab[i].lastSeenTick) < 0) i = k;
        }
        g_texGen[i]++;
        g_texTab[i] = {};
    }
    VuTexInfo &t = g_texTab[i];
    if (!upscaled || t.outW!=outW || t.outH!=outH)
        t.spatialTick = t.scratchW = t.scratchH = 0;
    t.w = td.Width;
    t.h = td.Height;
    t.slices = td.ArraySize;
    t.format = (uint32_t)td.Format;
    t.upscaled = upscaled ? 1 : 0;
    t.outW = upscaled ? outW : 0;
    t.outH = upscaled ? outH : 0;
    t.lastSeenTick = now;
    snprintf(t.reason, sizeof(t.reason), "%s", reason ? reason : "");
    if (!upscaled) {
        t.eye = 0;
        t.contentW = t.contentH = t.contentOutW = t.contentOutH = 0;
    }
    int token = (int)((g_texGen[i] << 8) | i);
    ReleaseSRWLockExclusive(&g_ctlLock);
    return token;
}

void ControlTouchTexture(int token)
{
    if (token < 0) return;
    uint32_t i = (uint32_t)token & 0xff;
    if (i >= kVuMaxTex || g_texGen[i] != ((uint32_t)token >> 8)) return;
    g_texTab[i].lastSeenTick = GetTickCount();   // single aligned store; races are harmless
}

// What the render thread learned about an upscaled texture while drawing it (single aligned stores:
// a reader may briefly see a mix of old and new values, which is harmless for a status display).
void ControlNoteTextureUse(int token, bool eye, UINT contentW, UINT contentH, UINT contentOutW, UINT contentOutH)
{
    if (token < 0) return;
    uint32_t i = (uint32_t)token & 0xff;
    if (i >= kVuMaxTex || g_texGen[i] != ((uint32_t)token >> 8)) return;
    VuTexInfo &t = g_texTab[i];
    t.eye = eye ? 1 : 0;
    t.contentW = contentW;
    t.contentH = contentH;
    t.contentOutW = contentOutW;
    t.contentOutH = contentOutH;
}

void ControlNoteSpatial(int token, UINT scratchW, UINT scratchH)
{
    if (token < 0) return;
    uint32_t i = (uint32_t)token & 0xff;
    if (i >= kVuMaxTex || g_texGen[i] != ((uint32_t)token >> 8)) return;
    auto &t = g_texTab[i];
    t.scratchW = scratchW;
    t.scratchH = scratchH;
    t.spatialTick = GetTickCount();
}

void ControlNoteEvent(int level, const char *line)
{
    if (level > 1 || !line) return;
    // the periodic stats lines would push everything else out of the ring
    const char *msg = strstr(line, "] ");
    msg = msg ? strstr(msg + 2, "] ") : nullptr;
    msg = msg ? msg + 2 : line;
    if (strncmp(msg, "stats", 5) == 0 || strncmp(msg, "diag:", 5) == 0 || strncmp(msg, "config: ", 8) == 0) return;
    AcquireSRWLockExclusive(&g_ctlLock);
    snprintf(g_events[g_eventN % kVuEvents], sizeof(g_events[0]), "%s", line);
    g_eventN++;
    ReleaseSRWLockExclusive(&g_ctlLock);
}

// ---- the settings file, re-read while the app writes it ----------------------------------------
// The app saves the settings file with what the upscaler runs with: its own changes (sent through the
// channel first) and the ones made here (shortcuts, calibration), which it mirrors and saves a moment
// later. So the file can hold a state the upscaler has already moved on from: a shortcut pressed twice
// in quick succession, the app saving the first press after the second. Taking the whole file would
// undo the second press. A changed file is therefore taken field by field (the fields the app shows):
// one the file did not change keeps its current value; one it changed to a value the upscaler has had
// since the file was last read is that older state coming back, and the current value stays; any other
// change is an edit, and is taken. (Settings only the file holds come from the file, as before.)

namespace {

struct FileField {
    size_t offset, words;   // in VuSettings (32-bit words)
    float tol;              // floats: how far apart the file (rounded) and the value held still match; 0 = integers
    const char *name;
};
#define VU_FIELD(m, tol, name) { offsetof(VuSettings, m), sizeof(((VuSettings *)nullptr)->m) / 4, tol, name }
const FileField kFileFields[] = {
    VU_FIELD(enabled, 0.0f, "enabled"), VU_FIELD(mode, 0.0f, "mode"), VU_FIELD(upscaleFactor, 0.006f, "upscaleFactor"),
    VU_FIELD(sharpness, 0.006f, "sharpness"), VU_FIELD(tint, 0.0f, "debugTint"), VU_FIELD(hotkeys, 0.0f, "hotkeys"),
    VU_FIELD(maxWeight, 0.006f, "maxWeight"), VU_FIELD(localTrust, 0.006f, "localTrust"),
    VU_FIELD(residualTol, 0.006f, "residualTol"), VU_FIELD(clipGamma, 0.006f, "clipGamma"),
    VU_FIELD(maxStreams, 0.0f, "maxStreams"), VU_FIELD(requireShared, 0.0f, "requireShared"),
    VU_FIELD(minWidth, 0.0f, "minWidth"), VU_FIELD(minHeight, 0.0f, "minHeight"), VU_FIELD(minAspect, 0.006f, "minAspect"),
    VU_FIELD(maxAspect, 0.006f, "maxAspect"),
    { offsetof(VuSettings, excludeCount), 1 + kVuMaxExclude, 0.0f, "excludeSizes" },   // (count and list together)
    VU_FIELD(temporalArea, 0.006f, "temporalArea"), VU_FIELD(fastHistory, 0.0f, "sharpHistory"),
    VU_FIELD(bilinearEdges, 0.0f, "bilinearEdges"), VU_FIELD(gazeFollow, 0.0f, "followGaze"),
    VU_FIELD(gazeShow, 0.0f, "showGaze"), VU_FIELD(gazeOffset, 0.0002f, "offset"), VU_FIELD(eyeProj, 0.0002f, "projection"),
    VU_FIELD(gazeArea, 0.006f, "gazeArea"), VU_FIELD(sharpArea, 0.006f, "sharpnessArea"),
    VU_FIELD(gazeSharpArea, 0.006f, "gazeSharpnessArea"), VU_FIELD(fxaa, 0.0f, "fxaa"),
};
#undef VU_FIELD
static_assert(offsetof(VuSettings, exclude) == offsetof(VuSettings, excludeCount) + 4, "excludeCount, then exclude");

SRWLOCK g_fileLock = SRWLOCK_INIT;
VuSettings g_fileSettings;        // the file's, as last read
bool g_haveFile = false;
constexpr int kHeld = 32;
VuSettings g_held[kHeld];          // every state applied since, oldest first
int g_heldN = 0;

bool SameField(const VuSettings &a, const VuSettings &b, const FileField &f, bool exact)
{
    const uint32_t *x = (const uint32_t *)((const char *)&a + f.offset), *y = (const uint32_t *)((const char *)&b + f.offset);
    for (size_t i = 0; i < f.words; ++i) {
        if (x[i] == y[i]) continue;
        if (exact || f.tol <= 0.0f) return false;
        float u, v;
        memcpy(&u, &x[i], 4);
        memcpy(&v, &y[i], 4);
        if (!(fabsf(u - v) <= f.tol)) return false;
    }
    return true;
}

} // namespace

void ControlFileRead(const Config &file)
{
    AcquireSRWLockExclusive(&g_fileLock);
    ConfigToSettings(file, g_fileSettings);
    g_haveFile = true;
    g_heldN = 0;
    ReleaseSRWLockExclusive(&g_fileLock);
}

void ControlNoteState(const Config &c)
{
    AcquireSRWLockExclusive(&g_fileLock);
    if (g_heldN == kHeld) {
        memmove(&g_held[0], &g_held[1], sizeof(g_held[0]) * (kHeld - 1));
        --g_heldN;
    }
    ConfigToSettings(c, g_held[g_heldN++]);
    ReleaseSRWLockExclusive(&g_fileLock);
}

int ControlMergeFile(Config &file, const Config &cur, char *kept, size_t keptSize)
{
    if (kept && keptSize) kept[0] = 0;
    VuSettings f, c;
    ConfigToSettings(file, f);
    ConfigToSettings(cur, c);
    VuSettings m = f;
    int n = 0;
    size_t len = 0;
    AcquireSRWLockShared(&g_fileLock);
    const bool have = g_haveFile;
    for (const FileField &ff : kFileFields) {
        if (!have) break;
        bool keep = SameField(f, g_fileSettings, ff, true);   // not changed in the file: ours stays
        if (!keep) {
            for (int i = 0; i < g_heldN && !keep; ++i) keep = SameField(f, g_held[i], ff, false);
            if (keep && !SameField(f, c, ff, false)) {   // an older state of ours: the current one stays
                ++n;
                if (kept && len + 32 < keptSize) len += snprintf(kept + len, keptSize - len, "%s%s", len ? ", " : "", ff.name);
            }
        }
        if (keep) memcpy((char *)&m + ff.offset, (const char *)&c + ff.offset, ff.words * 4);
    }
    ReleaseSRWLockShared(&g_fileLock);
    if (have) SettingsToConfig(m, file);
    return n;
}

// Called with g_workLock held: from the render-thread tick, or from the worker thread while the
// compositor is not passing through the hooks.
void ControlTick()
{
    if (!g_sh) return;
    if (g_traceLength && !Tracing()) {
        g_traceLength=0;
        LogWrite(3,"Frame trace expired");
    }
    auto stale=[]() {
        const DWORD pulse=g_sh->heartbeat;
        return !pulse || GetTickCount()-pulse>2000;
    };
    int32_t seq = g_sh->settingsSeq;
    if (!(seq & 1) && seq != g_lastSettingsSeq) {
        VuSettings s;
        int32_t seen = 0;
        if (SeqRead(&g_sh->settingsSeq, &s, &g_sh->settings, sizeof(s), &seen)) {
            g_lastSettingsSeq = seen;
            Config nc;
            AcquireSRWLockShared(&g_cfgLock);
            nc = g_cfg;
            ReleaseSRWLockShared(&g_cfgLock);
            VuValidate(s);
            if (g_managed && (!s.scenePid || !s.sceneTag || stale())) s.enabled = 0;
            if (g_managed && (!s.enabled || s.automatic)) s.hotkeys = 0;
            if (s.scenePid != nc.scenePid || s.sceneTag != nc.sceneTag || s.mode != g_requested ||
                s.enabled != nc.enabled || VuFactor(s) != nc.upscaleFactor || s.patch!=nc.patch ||
                s.temporalArea!=nc.temporalArea || s.gazeFollow!=nc.gazeFollow || s.gazeArea!=nc.gazeArea ||
                s.processingArea!=nc.processingArea || s.sharpness!=nc.sharpness || s.fxaa!=nc.fxaa) {
                ResetMeasurements();
            }
            if (s.scenePid!=nc.scenePid || s.sceneTag!=nc.sceneTag || g_requested!=s.mode)
                LOGI("controller: profile %08x, SteamVR %s, %.1f Hz, requested %d, fallback %d",
                    s.sceneTag,s.runtime[0]?s.runtime:"N/A",s.refreshHz,s.mode,(int)(s.mode>kVuModeHybrid));
            g_requested = s.mode;
            SettingsToConfig(s, nc);
            SanitizeConfig(nc);
            ApplyConfig(nc, "the vrupscale app");
            g_lastPublish=0; // acknowledge the sequence in this tick, including a stop
        }
    }
    if (g_managed && g_cfg.enabled && stale()) {
        Config off = g_cfg;
        off.enabled = off.hotkeys = false;
        off.scenePid = off.sceneTag = 0;
        ApplyConfig(off, "controller timeout");
    }
    int32_t cs = g_sh->commandSeq;
    if (cs != g_lastCmdSeq) {
        g_lastCmdSeq = cs;
        uint32_t cmd = g_sh->command;
        if (cmd == kVuCmdResetHistory) TemporalResetAll("requested by the vrupscale app");
        else if (cmd == kVuCmdTrace) {
            g_traceStart = GetTickCount();
            g_traceLength = 1000u * std::min(600u, g_sh->traceSeconds);
            LogWrite(3, "Frame trace requested for %lu ms", g_traceLength);
        }
        else if (!g_managed && cmd == kVuCmdReloadIni) InterlockedExchange(&g_reloadRequested, 1);
        else if (cmd == kVuCmdCalibrateGaze) GazeStartCalibration("the vrupscale app");
        else if (cmd == kVuCmdResolutionChanging) ContentHint("the vrupscale app");
    }
    const DWORD now = GetTickCount();
    if (g_lastPublish == 0 || now - g_lastPublish >= 250) {
        g_lastPublish = now;
        Publish();
    }
}

} // namespace vu
