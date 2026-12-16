#include "core.h"
#include "../src/settings.h"

#include <shlobj.h>
#include <tlhelp32.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <math.h>
#include <algorithm>

namespace app {

std::wstring g_settingsPath;
std::wstring g_channelName = VU_CONTROL_NAME;

std::wstring Widen(const char *s)
{
    if (!s || !*s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

std::wstring Fmt(const wchar_t *fmt, ...)
{
    wchar_t buf[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 2047, fmt, ap);
    va_end(ap);
    buf[2047] = 0;
    return buf;
}

static bool FileExists(const std::wstring &p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    std::wstring s(buf, n);
    size_t p = s.find_last_of(L"\\/");
    return p == std::wstring::npos ? L"." : s.substr(0, p);
}

std::wstring DataDir(bool ensure)
{
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH * 2);
    std::wstring dir = (n > 0 && n < MAX_PATH * 2) ? std::wstring(buf, n) + L"\\VRUpscaleNext" : ExeDir();
    if (ensure) CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring DefaultSettingsPath(bool ensure) { return DataDir(ensure) + L"\\vrupscale.ini"; }
std::wstring DefaultLogPath() { return DataDir() + L"\\compositor.log"; }

std::wstring PayloadPath()
{
    std::wstring p = ExeDir() + L"\\payload\\dxgi.dll";
    if (FileExists(p)) return p;
    return ExeDir() + L"\\dxgi.dll";
}

// ---- settings ---------------------------------------------------------------------------------

Profile DefaultSettings()
{
    Profile s = {};
    VuPreset(s, kVuModeFsr);
    s.automatic = 1;
    s.logLevel = 1;
    s.processingArea = .50f;
    s.upscaleFactor = kVuScaleFactor[kVuScaleDefault];
    s.hotkeys = 1;
    s.clipGamma = 1.25f;
    s.maxStreams = 4;
    s.temporalArea = 0.6f;
    s.gazeArea = 0.4f;   // following the gaze: it is where you look, so less does
    s.sharpArea = 0.6f;       // the Sharpness area: as the area's defaults
    s.gazeSharpArea = 0.4f;
    s.requireShared = 1;
    s.minWidth = 1000;
    s.minHeight = 1000;
    s.minAspect = 0.6f;
    s.maxAspect = 1.6f;
    return s;
}

static std::wstring IniStr(const std::wstring &path, const wchar_t *sec, const wchar_t *key)
{
    wchar_t buf[1024];
    GetPrivateProfileStringW(sec, key, L"", buf, 1024, path.c_str());
    std::wstring s(buf);
    size_t sc = s.find_first_of(L";#");
    if (sc != std::wstring::npos) s.resize(sc);
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    size_t b = 0;
    while (b < s.size() && iswspace(s[b])) ++b;
    return s.substr(b);
}

static void IniFloat(const std::wstring &p, const wchar_t *sec, const wchar_t *key, float &v)
{
    std::wstring s = IniStr(p, sec, key);
    wchar_t *end;
    const auto value = wcstod(s.c_str(), &end);
    if (!s.empty() && !*end) v = (float)value;
}

static void IniInt(const std::wstring &p, const wchar_t *sec, const wchar_t *key, int32_t &v)
{
    std::wstring s = IniStr(p, sec, key);
    wchar_t *end;
    long value=wcstol(s.c_str(),&end,10);
    if (!s.empty() && !*end) v=(int32_t)value;
}

static void IniBool(const std::wstring &p, const wchar_t *sec, const wchar_t *key, int32_t &v)
{
    std::wstring s = IniStr(p, sec, key);
    if (s.empty()) return;
    int value=VuBool(s.c_str());
    if (value>=0) v=value;
}

// [upscale] fxaa: off, before (the upscale), after (it); 0, 1, 2 too
static int32_t FxaaFromText(const std::wstring &v)
{
    int fx=VuFxaa(v.c_str());
    return fx<0 ? 0 : fx;
}

bool LoadSettings(const std::wstring &p, Profile &s, bool *adjusted)
{
    if (adjusted) *adjusted = false;
    s = DefaultSettings();
    if (!FileExists(p)) return false;
    IniBool(p, L"upscale", L"enabled", s.enabled);
    std::wstring mode = IniStr(p, L"upscale", L"mode");
    VuPreset(s, VuParseMode(mode.c_str()));
    IniBool(p, L"upscale", L"automatic", s.automatic);
    if (!s.automatic) IniBool(p, L"upscale", L"liveRender", s.liveRender);
    IniBool(p, L"upscale", L"patch", s.patch);
    IniInt(p, L"upscale", L"pixelPercent", s.pixelPercent);
    IniInt(p, L"upscale", L"renderPercent", s.renderPercent);
    if (s.renderPercent<12 || s.renderPercent>100) s.renderPercent=0;
    IniInt(p, L"upscale", L"debugView", s.debugView);
    IniFloat(p, L"eyes", L"processingArea", s.processingArea);
    IniFloat(p, L"upscale", L"upscaleFactor", s.upscaleFactor);
    IniFloat(p, L"upscale", L"sharpness", s.sharpness);
    IniFloat(p, L"upscale", L"sharpnessArea", s.sharpArea);
    IniFloat(p, L"upscale", L"gazeSharpnessArea", s.gazeSharpArea);
    IniBool(p, L"upscale", L"debugTint", s.tint);
    {
        const std::wstring fx = IniStr(p, L"upscale", L"fxaa");
        if (!fx.empty()) s.fxaa = FxaaFromText(fx);
    }
    IniBool(p, L"general", L"hotkeys", s.hotkeys);
    IniInt(p, L"general", L"logLevel", s.logLevel);
    IniFloat(p, L"temporal", L"maxWeight", s.maxWeight);
    IniFloat(p, L"temporal", L"localTrust", s.localTrust);
    IniFloat(p, L"temporal", L"residualTol", s.residualTol);
    IniFloat(p, L"temporal", L"clipGamma", s.clipGamma);
    int32_t sharpHistory = 0;
    IniBool(p, L"temporal", L"sharpHistory", sharpHistory);
    s.fastHistory = sharpHistory ? 0 : 1;
    IniBool(p, L"temporal", L"bilinearEdges", s.bilinearEdges);
    IniBool(p, L"eyes", L"followGaze", s.gazeFollow);
    IniBool(p, L"eyes", L"showGaze", s.gazeShow);
    IniFloat(p, L"eyes", L"offsetX", s.gazeOffset[0]);
    IniFloat(p, L"eyes", L"offsetY", s.gazeOffset[1]);
    {
        std::wstring pr = IniStr(p, L"eyes", L"projection");
        float v[8] = {};
        if (swscanf(pr.c_str(), L"%f %f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8)
            memcpy(s.eyeProj, v, sizeof(v));
    }
    IniInt(p, L"temporal", L"maxStreams", s.maxStreams);
    IniFloat(p, L"temporal", L"temporalArea", s.temporalArea);
    IniFloat(p, L"temporal", L"gazeArea", s.gazeArea);
    IniBool(p, L"match", L"requireShared", s.requireShared);
    IniInt(p, L"match", L"minWidth", s.minWidth);
    IniInt(p, L"match", L"minHeight", s.minHeight);
    IniFloat(p, L"match", L"minAspect", s.minAspect);
    IniFloat(p, L"match", L"maxAspect", s.maxAspect);
    std::wstring ex = IniStr(p, L"match", L"excludeSizes");
    s.excludeCount = 0;
    size_t i = 0;
    while (i < ex.size() && s.excludeCount < (int32_t)kVuMaxExclude) {
        size_t j = ex.find(L',', i);
        if (j == std::wstring::npos) j = ex.size();
        int w = 0, h = 0;
        std::wstring item = ex.substr(i, j - i);
        if ((swscanf(item.c_str(), L" %dx%d", &w, &h) == 2 || swscanf(item.c_str(), L" %dX%d", &w, &h) == 2) && w > 0 &&
            h > 0)
            s.exclude[s.excludeCount++] = ((uint32_t)w << 16) | (uint32_t)h;
        i = j + 1;
    }
    VuValidate(s);
    return true;
}

static bool WriteProfile(const std::wstring &p, Profile s)
{
    VuValidate(s);
    if (!FileExists(p)) {
        // a header for anyone opening the file; the keys follow
        HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            const char hdr[] = "; VRUpscale Next profile. Keep the controller open while playing.\r\n"
                               "; Settings apply to this application only.\r\n\r\n";
            DWORD wr = 0;
            WriteFile(f, hdr, sizeof(hdr) - 1, &wr, nullptr);
            CloseHandle(f);
        }
    }
    bool ok = true;
    auto put = [&](const wchar_t *sec, const wchar_t *key, const std::wstring &v) {
        ok = WritePrivateProfileStringW(sec, key, v.c_str(), p.c_str()) && ok;
    };
    put(L"upscale", L"enabled", s.enabled ? L"1" : L"0");
    put(L"upscale", L"mode", VuNames[s.mode]);
    put(L"upscale", L"automatic", s.automatic ? L"1" : L"0");
    put(L"upscale", L"liveRender", s.liveRender && !s.automatic ? L"1" : L"0");
    put(L"upscale", L"patch", s.patch ? L"1" : L"0");
    put(L"upscale", L"pixelPercent", std::to_wstring(s.pixelPercent));
    put(L"upscale", L"renderPercent", std::to_wstring(s.renderPercent));
    put(L"upscale", L"debugView", std::to_wstring(s.debugView));
    put(L"eyes", L"processingArea", Fmt(L"%.2f", s.processingArea));
    put(L"temporal", L"clipGamma", Fmt(L"%.2f", s.clipGamma));
    put(L"temporal", L"maxStreams", std::to_wstring(s.maxStreams));
    put(L"match", L"requireShared", s.requireShared ? L"1" : L"0");
    put(L"match", L"minWidth", std::to_wstring(s.minWidth));
    put(L"match", L"minHeight", std::to_wstring(s.minHeight));
    put(L"match", L"minAspect", Fmt(L"%.3f", s.minAspect));
    put(L"match", L"maxAspect", Fmt(L"%.3f", s.maxAspect));
    put(L"upscale", L"upscaleFactor", Fmt(L"%.2f", s.upscaleFactor));
    WritePrivateProfileStringW(L"upscale", L"targetHeight", nullptr, p.c_str());   // removed in 0.4.4
    put(L"upscale", L"sharpness", Fmt(L"%.2f", s.sharpness));
    put(L"upscale", L"sharpnessArea", Fmt(L"%.2f", s.sharpArea));
    put(L"upscale", L"gazeSharpnessArea", Fmt(L"%.2f", s.gazeSharpArea));
    put(L"upscale", L"debugTint", s.tint ? L"1" : L"0");
    put(L"upscale", L"fxaa", s.fxaa == 1 ? L"before" : (s.fxaa == 2 ? L"after" : L"off"));
    put(L"general", L"logLevel", std::to_wstring(s.logLevel));
    put(L"general", L"hotkeys", s.hotkeys ? L"1" : L"0");
    put(L"temporal", L"maxWeight", Fmt(L"%.2f", s.maxWeight));
    put(L"temporal", L"localTrust", Fmt(L"%.2f", s.localTrust));
    put(L"temporal", L"residualTol", Fmt(L"%.2f", s.residualTol));
    put(L"temporal", L"temporalArea", Fmt(L"%.2f", s.temporalArea));
    put(L"temporal", L"gazeArea", Fmt(L"%.2f", s.gazeArea));
    put(L"temporal", L"sharpHistory", s.fastHistory ? L"0" : L"1");
    put(L"temporal", L"bilinearEdges", s.bilinearEdges ? L"1" : L"0");
    put(L"eyes", L"followGaze", s.gazeFollow ? L"1" : L"0");
    put(L"eyes", L"showGaze", s.gazeShow ? L"1" : L"0");
    put(L"eyes", L"offsetX", Fmt(L"%.4f", s.gazeOffset[0]));
    put(L"eyes", L"offsetY", Fmt(L"%.4f", s.gazeOffset[1]));
    {
        bool known = false;
        for (float v : s.eyeProj) known = known || v != 0.0f;
        if (known) {
            const float *v = s.eyeProj;
            put(L"eyes", L"projection", Fmt(L"%.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]));
        }
    }
    std::wstring ex;
    for (int i = 0; i < s.excludeCount; ++i)
        ex += Fmt(L"%s%ux%u", i ? L"," : L"", s.exclude[i] >> 16, s.exclude[i] & 0xffff);
    put(L"match", L"excludeSizes", ex);
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, p.c_str());   // flush the profile cache
    return ok;
}

bool SaveSettings(const std::wstring &p, const Profile &s)
{
    if (p.empty()) return false;
    const auto tmp = p + Fmt(L".%lu.%lu.tmp", GetCurrentProcessId(), GetCurrentThreadId());
    if (FileExists(p) && !CopyFileW(p.c_str(), tmp.c_str(), FALSE)) return false;
    if (WriteProfile(tmp, s) && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

bool SameSettings(const Profile &a, const Profile &b)
{
    auto feq = [](float x, float y) { return fabsf(x - y) < 0.004f; };
    if (a.liveRender!=b.liveRender || a.renderPercent!=b.renderPercent || a.logLevel!=b.logLevel || a.automatic != b.automatic || a.patch != b.patch || a.pixelPercent != b.pixelPercent ||
        a.debugView != b.debugView || !feq(a.processingArea, b.processingArea) || a.enabled != b.enabled || a.mode != b.mode || !feq(a.upscaleFactor, b.upscaleFactor) ||
        a.fastHistory != b.fastHistory || a.bilinearEdges != b.bilinearEdges || a.gazeFollow != b.gazeFollow ||
        a.gazeShow != b.gazeShow || fabsf(a.gazeOffset[0] - b.gazeOffset[0]) > 0.0002f ||
        fabsf(a.gazeOffset[1] - b.gazeOffset[1]) > 0.0002f ||
        !feq(a.sharpness, b.sharpness) ||
        a.tint != b.tint || a.hotkeys != b.hotkeys || a.fxaa != b.fxaa ||
        !feq(a.maxWeight, b.maxWeight) || !feq(a.localTrust, b.localTrust) || !feq(a.residualTol, b.residualTol) ||
        !feq(a.temporalArea, b.temporalArea) || !feq(a.gazeArea, b.gazeArea) || a.excludeCount != b.excludeCount ||
        // (0: a DLL from before 0.6.4, which has no Sharpness area)
        (a.sharpArea > 0 && b.sharpArea > 0 && (!feq(a.sharpArea, b.sharpArea) || !feq(a.gazeSharpArea, b.gazeSharpArea))))
        return false;
    for (int i = 0; i < a.excludeCount; ++i)
        if (a.exclude[i] != b.exclude[i]) return false;
    for (int i = 0; i < 8; ++i)   // (saved to 5 decimals)
        if (fabsf(a.eyeProj[i] - b.eyeProj[i]) > 0.0001f) return false;
    return true;
}

const wchar_t *ModeLabel(int mode)
{
    return VuNames[mode >= 0 && mode <= kVuModeDlss ? mode : kVuModeFsr];

}

bool SetSettingByName(Profile &s, const std::wstring &key, const std::wstring &v)
{
    wchar_t *end;
    const float f = (float)wcstod(v.c_str(), &end);
    const int b=VuBool(v.c_str());
    if (b<0 && (key==L"enabled" || key==L"automatic" || key==L"liveRender" || key==L"patch" || key==L"sharpHistory" ||
        key==L"bilinearEdges" || key==L"followGaze" || key==L"showGaze" || key==L"debugTint" ||
        key==L"tint" || key==L"hotkeys")) return false;
    if (key==L"fxaa" && VuFxaa(v.c_str())<0) return false;
    if (key == L"mode") {
        int m = VuParseMode(v.c_str());
        if (m < 0) return false;
        if (m != s.mode) VuPreset(s, m);
    } else if (key == L"enabled") s.enabled = b;
    else if (key == L"automatic") { s.automatic = b; if (b) s.liveRender = 0; }
    else if (key == L"liveRender") { s.liveRender = b; if (b) s.automatic = 0; }
    else if (key == L"logLevel") {
        if (!_wcsicmp(v.c_str(),L"error") || v==L"0") s.logLevel=0;
        else if (!_wcsicmp(v.c_str(),L"info") || v==L"1") s.logLevel=1;
        else if (!_wcsicmp(v.c_str(),L"debug") || v==L"2") s.logLevel=2;
        else return false;
    }
    else if (key == L"patch") s.patch = b;
    else if (key == L"processingArea") s.processingArea = f;
    else if (key == L"renderPercent") {
        if (v.empty() || !isfinite(f) || *end || truncf(f)!=f || (f!=0 && (f<12 || f>100))) return false;
        s.renderPercent=(int)f;
    }
    else if (key == L"debugView" || key == L"pixelPercent") {
        if (v.empty() || !isfinite(f) || *end || f < 0 || f > 100 || truncf(f) != f ||
            (key==L"pixelPercent" ? f>0 && f<12 : f>3)) return false;
        (key == L"debugView" ? s.debugView : s.pixelPercent) = (int)f;
    } else if (key == L"upscaleFactor") { s.upscaleFactor = f; s.pixelPercent = 0; }
    else if (key == L"sharpHistory") s.fastHistory = b ? 0 : 1;
    else if (key == L"bilinearEdges") s.bilinearEdges = b;
    else if (key == L"followGaze") s.gazeFollow = b;
    else if (key == L"showGaze") s.gazeShow = b;
    else if (key == L"offsetX") s.gazeOffset[0] = f;
    else if (key == L"offsetY") s.gazeOffset[1] = f;
    else if (key == L"sharpness") s.sharpness = f;
    else if (key == L"debugTint" || key == L"tint") s.tint = b;
    else if (key == L"fxaa") s.fxaa = FxaaFromText(v);
    else if (key == L"hotkeys") s.hotkeys = b;
    else if (key == L"maxWeight") s.maxWeight = f;
    else if (key == L"localTrust") s.localTrust = f;
    else if (key == L"residualTol") s.residualTol = f;
    else if (key == L"temporalArea") s.temporalArea = f;
    else if (key == L"gazeArea") s.gazeArea = f;
    else if (key == L"sharpnessArea") s.sharpArea = f;
    else if (key == L"gazeSharpnessArea") s.gazeSharpArea = f;
    else if (key == L"excludeSizes") {
        s.excludeCount = 0;
        size_t a = 0;
        while (a < v.size() && s.excludeCount < (int32_t)kVuMaxExclude) {
            size_t z = v.find(L',', a);
            if (z == std::wstring::npos) z = v.size();
            int w = 0, h = 0;
            if (swscanf(v.substr(a, z - a).c_str(), L" %dx%d", &w, &h) == 2 && w > 0 && h > 0)
                s.exclude[s.excludeCount++] = ((uint32_t)w << 16) | (uint32_t)h;
            a = z + 1;
        }
    } else return false;
    if (key == L"upscaleFactor" || key == L"sharpness" || key == L"maxWeight" || key == L"localTrust" ||
        key == L"residualTol" || key == L"offsetX" || key == L"offsetY" || key.find(L"Area") != std::wstring::npos)
        if (*end || v.empty() || !isfinite(f)) return false;
    // Validate dependent areas together after all CLI assignments.
    return true;
}

std::wstring ReadAppString(const wchar_t *key)
{
    wchar_t buf[1024];
    GetPrivateProfileStringW(L"app", key, L"", buf, 1024, g_settingsPath.c_str());
    return buf;
}

void WriteAppString(const wchar_t *key, const std::wstring &v)
{
    WritePrivateProfileStringW(L"app", key, v.empty() ? nullptr : v.c_str(), g_settingsPath.c_str());
}

// ---- SteamVR ----------------------------------------------------------------------------------

bool IsSteamVRRoot(const std::wstring &root)
{
    return !root.empty() && FileExists(root + L"\\bin\\win64\\vrcompositor.exe");
}

// Check architecture without loading code. A damaged compositor must still
// be eligible for removal of a proxy previously installed by this fork.
bool IsX64Image(const std::wstring &path,bool dll)
{
    HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE) return false;
    auto read=[&](void *p,DWORD n) {
        DWORD got=0;
        return ReadFile(f,p,n,&got,nullptr) && got==n;
    };
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    LARGE_INTEGER offset{};
    bool ok=read(&dos,sizeof(dos)) && dos.e_magic==IMAGE_DOS_SIGNATURE && dos.e_lfanew>=LONG(sizeof(dos));
    offset.QuadPart=dos.e_lfanew;
    ok=ok && SetFilePointerEx(f,offset,nullptr,FILE_BEGIN) && read(&nt,sizeof(nt)) &&
        nt.Signature==IMAGE_NT_SIGNATURE && nt.FileHeader.Machine==IMAGE_FILE_MACHINE_AMD64 &&
        nt.FileHeader.SizeOfOptionalHeader==sizeof(nt.OptionalHeader) && nt.FileHeader.NumberOfSections &&
        nt.OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        (nt.FileHeader.Characteristics&IMAGE_FILE_EXECUTABLE_IMAGE) &&
        bool(nt.FileHeader.Characteristics&IMAGE_FILE_DLL)==dll;
    CloseHandle(f);
    return ok;
}

static std::string ReadFileA(const std::wstring &p)
{
    std::string out;
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    DWORD size = GetFileSize(f, nullptr);
    if (size != INVALID_FILE_SIZE && size < (8u << 20)) {
        out.resize(size);
        DWORD rd = 0;
        if (!ReadFile(f, &out[0], size, &rd, nullptr)) rd = 0;
        out.resize(rd);
    }
    CloseHandle(f);
    return out;
}

// Next JSON / VDF string literal starting at or after pos; handles \\ and \" escapes.
static bool NextQuoted(const std::string &s, size_t &pos, std::string &out)
{
    size_t a = s.find('"', pos);
    if (a == std::string::npos) return false;
    out.clear();
    size_t i = a + 1;
    for (; i < s.size() && s[i] != '"'; ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            out += s[i] == '/' ? '/' : s[i];
        } else {
            out += s[i];
        }
    }
    pos = i + 1;
    return i < s.size();
}

std::wstring FindSteamVR()
{
    std::wstring saved = ReadAppString(L"steamvrPath");
    if (IsSteamVRRoot(saved)) return saved;

    // 1. the runtime OpenVR itself uses
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH * 2);
    if (n > 0 && n < MAX_PATH * 2) {
        std::string j = ReadFileA(std::wstring(buf, n) + L"\\openvr\\openvrpaths.vrpath");
        size_t r = j.find("\"runtime\"");
        size_t a = r == std::string::npos ? r : j.find('[', r);
        size_t z = a == std::string::npos ? a : j.find(']', a);
        if (z != std::string::npos) {
            std::string list = j.substr(a + 1, z - a - 1);
            size_t pos = 0;
            std::string item;
            while (NextQuoted(list, pos, item)) {
                std::wstring w = Widen(item.c_str());
                for (auto &c : w) if (c == L'/') c = L'\\';
                if (IsSteamVRRoot(w)) return w;
            }
        }
    }
    // 2. Steam libraries
    std::vector<std::wstring> libs;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t v[MAX_PATH * 2];
        DWORD sz = sizeof(v), type = 0;
        if (RegQueryValueExW(k, L"SteamPath", nullptr, &type, (BYTE *)v, &sz) == ERROR_SUCCESS && type == REG_SZ) {
            std::wstring p(v);
            for (auto &c : p) if (c == L'/') c = L'\\';
            libs.push_back(p);
        }
        RegCloseKey(k);
    }
    n = GetEnvironmentVariableW(L"ProgramFiles(x86)", buf, MAX_PATH * 2);
    if (n > 0 && n < MAX_PATH * 2) libs.push_back(std::wstring(buf, n) + L"\\Steam");
    const size_t base = libs.size();
    for (size_t i = 0; i < base; ++i) {
        std::string vdf = ReadFileA(libs[i] + L"\\steamapps\\libraryfolders.vdf");
        size_t pos = 0;
        while ((pos = vdf.find("\"path\"", pos)) != std::string::npos) {
            pos += 6;
            std::string item;
            if (!NextQuoted(vdf, pos, item)) break;
            libs.push_back(Widen(item.c_str()));
        }
    }
    for (auto &lib : libs) {
        std::wstring cand = lib + L"\\steamapps\\common\\SteamVR";
        if (IsSteamVRRoot(cand)) return cand;
    }
    return L"";
}

bool IsSteamVRRunning()
{
    wchar_t flag[MAX_PATH];   // self-test: a file that stands for SteamVR's processes
    DWORD fn = GetEnvironmentVariableW(L"VRUPSCALE_TEST_STEAMVR_FLAG", flag, MAX_PATH);
    if (fn > 0 && fn < MAX_PATH) return GetFileAttributesW(flag) != INVALID_FILE_ATTRIBUTES;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    // If enumeration fails, forbid offline installation and settings edits.
    if (snap == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W pe = { sizeof(pe) };
    BOOL ok=Process32FirstW(snap, &pe);
    bool running = !ok;
    for (; ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"vrcompositor.exe") == 0 || _wcsicmp(pe.szExeFile, L"vrserver.exe") == 0 ||
            _wcsicmp(pe.szExeFile, L"vrmonitor.exe") == 0) {
            running = true;
            break;
        }
    }
    if (!ok && GetLastError()!=ERROR_NO_MORE_FILES) running=true;
    CloseHandle(snap);
    return running;
}

DllInfo GetDllInfo(const std::wstring &path)
{
    DllInfo info;
    info.present = FileExists(path);
    if (!info.present) return info;
    DWORD dummy = 0;
    DWORD size = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (!size) return info;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return info;
    struct Lang { WORD lang, cp; } *langs = nullptr;
    UINT len = 0;
    std::wstring block = L"\\StringFileInfo\\040904b0\\";
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void **)&langs, &len) && len >= sizeof(Lang))
        block = Fmt(L"\\StringFileInfo\\%04x%04x\\", langs[0].lang, langs[0].cp);
    wchar_t *v = nullptr;
    if (VerQueryValueW(data.data(), (block + L"ProductName").c_str(), (void **)&v, &len) && v) info.product = v;
    if (VerQueryValueW(data.data(), (block + L"ProductVersion").c_str(), (void **)&v, &len) && v) info.version = v;
    info.ours = info.product == L"VRUpscaleNext" && IsX64Image(path,true) &&
        VerQueryValueW(data.data(),(block+L"InternalName").c_str(),(void **)&v,&len) && v && !wcscmp(v,L"VRUpscaleNext") &&
        VerQueryValueW(data.data(),(block+L"OriginalFilename").c_str(),(void **)&v,&len) && v && !_wcsicmp(v,L"dxgi.dll");
    return info;
}

std::wstring InstalledDllPath(const std::wstring &root) { return root + L"\\bin\\win64\\dxgi.dll"; }
InstallResult Install(const std::wstring &root, std::wstring &msg)
{
    if (IsSteamVRRunning()) {
        msg = L"SteamVR is running. Close it completely (all its windows), then try again.";
        return InstallResult::SteamVRRunning;
    }
    if (!IsX64Image(root+L"\\bin\\win64\\vrcompositor.exe",false)) {
        msg = L"SteamVR compositor is missing or is not a readable x64 executable.";
        return InstallResult::Failed;
    }
    std::wstring src = PayloadPath();
    const auto payload = GetDllInfo(src);
    if (!payload.ours || payload.version != Widen(VU_APP_VERSION)) {
        msg = L"The matching proxy is missing or has the wrong version. Extract the complete ZIP again.";
        return InstallResult::NoPayload;
    }
    std::wstring dst = InstalledDllPath(root);
    DllInfo cur = GetDllInfo(dst);
    if (cur.present && !cur.ours) {
        msg = L"Another tool owns dxgi.dll. Remove it with its own installer first.";
        return InstallResult::ForeignDll;
    }
    const auto temp = dst + L".VRUpscaleNext.new";
    if (!CopyFileW(src.c_str(), temp.c_str(), TRUE)) {
        msg = L"Could not stage the new proxy. Check folder permissions.";
        return InstallResult::Failed;
    }
    if (!MoveFileExW(temp.c_str(), dst.c_str(), (cur.ours ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH)) {
        DWORD e = GetLastError();
        DeleteFileW(temp.c_str());
        msg = Fmt(L"Could not install the proxy (error %lu).", e);
        return e == ERROR_ACCESS_DENIED ? InstallResult::AccessDenied : InstallResult::Failed;
    }
    DllInfo now = GetDllInfo(dst);
    if (!now.ours || now.version != payload.version) {
        msg = L"Could not verify the installed proxy. Keep SteamVR closed and check the installation.";
        return InstallResult::Failed;
    }
    // Keep an explicit library selection for future checks and emergency removal.
    // Always use the controller's real preference store, never a --settings profile.
    const auto settings=DefaultSettingsPath();
    if (!WritePrivateProfileStringW(L"app",L"steamvrPath",root.c_str(),settings.c_str())) {
        msg=L"Installed. Could not remember this folder. Use --steamvr for removal.";
        return InstallResult::Ok;
    }
    msg = Fmt(L"Installed VRUpscale Next %s into SteamVR. Start SteamVR to use it.", now.version.c_str());
    return InstallResult::Ok;
}

InstallResult Uninstall(const std::wstring &root, std::wstring &msg)
{
    if (IsSteamVRRunning()) {
        msg = L"SteamVR is running. Close it completely (all its windows), then try again.";
        return InstallResult::SteamVRRunning;
    }
    std::wstring dst = InstalledDllPath(root);
    DllInfo cur = GetDllInfo(dst);
    if (cur.present && !cur.ours) {
        msg = L"Another tool owns dxgi.dll. Left it in place.";
        return InstallResult::ForeignDll;
    }
    if (!cur.present) {
        const DWORD attr=GetFileAttributesW(dst.c_str());
        if (attr!=INVALID_FILE_ATTRIBUTES || GetLastError()!=ERROR_FILE_NOT_FOUND) {
            msg=L"Could not verify the proxy path. Left it untouched.";
            return InstallResult::Failed;
        }
    }
    if (cur.present && !DeleteFileW(dst.c_str())) {
        DWORD e = GetLastError();
        msg = Fmt(L"Could not remove %s (error %lu).", dst.c_str(), e);
        return e == ERROR_ACCESS_DENIED ? InstallResult::AccessDenied : InstallResult::Failed;
    }
    msg = L"VRUpscale Next removed from SteamVR.";
    return InstallResult::Ok;
}

// ---- channel ----------------------------------------------------------------------------------

bool Channel::Open()
{
    if (sh_) return true;
    mismatch_ = false;
    map_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, g_channelName.c_str());
    if (!map_) return false;
    sh_ = (VuShared *)MapViewOfFile(map_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VuShared));
    if (!sh_ || sh_->magic != kVuMagic || sh_->layout != kVuLayout || sh_->size != sizeof(VuShared)) {
        mismatch_ = sh_ != nullptr && sh_->magic == kVuMagic;
        Close();
        return false;
    }
    return true;
}

void Channel::Close()
{
    if (sh_) UnmapViewOfFile(sh_);
    if (map_) CloseHandle(map_);
    sh_ = nullptr;
    map_ = nullptr;
}

bool Channel::ReadStatus(VuStatus &st) const
{
    if (!sh_) return false;
    for (int tries = 0; tries < 2000; ++tries) {
        int32_t a = sh_->statusSeq;
        if (a & 1) {
            YieldProcessor();
            continue;
        }
        MemoryBarrier();
        memcpy(&st, (const void *)&sh_->status, sizeof(st));
        MemoryBarrier();
        if (sh_->statusSeq == a) {
            if (st.streamCount>kVuMaxStreams || st.texCount>kVuMaxTex ||
                st.current.mode<0 || st.current.mode>kVuModeDlss ||
                st.current.excludeCount<0 || st.current.excludeCount>(int)kVuMaxExclude) return false;
            st.version[sizeof(st.version)-1]=st.adapter[sizeof(st.adapter)-1]=st.driver[sizeof(st.driver)-1]=0;
            st.fallback[sizeof(st.fallback)-1]=st.gaze.calMessage[sizeof(st.gaze.calMessage)-1]=0;
            st.current.runtime[sizeof(st.current.runtime)-1]=0;
            return st.pid!=0;
        }
    }
    return false;
}

int32_t Channel::SendSettings(const VuSettings &s)
{
    if (!sh_) return 0;
    InterlockedIncrement((volatile LONG *)&sh_->settingsSeq);
    MemoryBarrier();
    memcpy((void *)&sh_->settings, &s, sizeof(s));
    MemoryBarrier();
    return (int32_t)InterlockedIncrement((volatile LONG *)&sh_->settingsSeq);
}

void Channel::Pulse()
{
    if (sh_) InterlockedExchange((volatile LONG *)&sh_->heartbeat, GetTickCount());
}

void Channel::SendCommand(uint32_t cmd, uint32_t seconds)
{
    if (!sh_) return;
    sh_->traceSeconds = seconds;
    sh_->command = cmd;
    MemoryBarrier();
    InterlockedIncrement((volatile LONG *)&sh_->commandSeq);
}

std::optional<ImageSize> RecentProxy(const VuStatus &st, DWORD now)
{
    return st.current.mode==kVuModeFsr ? RecentInput(st,now) : std::nullopt;
}

std::optional<ImageSize> RecentInput(const VuStatus &st, DWORD now, uint32_t expectedW, uint32_t expectedH)
{
    const auto &c=st.current;
    if (!c.enabled || !c.referenceW || !c.referenceH || now-st.tick>700) return {};
    const bool alternate=expectedW && expectedH;
    if (!alternate) { expectedW=c.referenceW; expectedH=c.referenceH; }
    const auto factor=VuFactor(c);
    const auto ow=!alternate && c.targetW?c.targetW:(uint32_t)lround(expectedW*factor);
    const auto oh=!alternate && c.targetH?c.targetH:(uint32_t)lround(expectedH*factor);
    std::optional<ImageSize> found;
    for (unsigned i=0;i<st.texCount && i<kVuMaxTex;++i) {
        const auto &t=st.tex[i];
        if (!t.upscaled || !t.lastSeenTick || now-t.lastSeenTick>700) continue;
        if ((c.mode==kVuModeFsr || c.mode==kVuModeBilinear) && (!t.spatialTick || now-t.spatialTick>700)) continue;
        // A padded allocation can hold a smaller scene. Never mix content and
        // allocation dimensions, even during a partially published update.
        ImageSize image{t.w,t.h,t.outW,t.outH};
        if (t.contentW || t.contentH || t.contentOutW || t.contentOutH)
            image={t.contentW,t.contentH,t.contentOutW,t.contentOutH};
        const auto w=image.w, h=image.h, outW=image.outW, outH=image.outH;
        if (!w || !h || !outW || !outH || w>t.w || h>t.h || outW>t.outW || outH>t.outH ||
            fabs(double(w)-expectedW)>16 || fabs(double(h)-expectedH)>16 ||
            fabs(double(outW)-ow)>16 || fabs(double(outH)-oh)>16) continue;
        if (found && (found->w!=w || found->h!=h || found->outW!=outW || found->outH!=outH)) return {};
        // Several swapchain allocations can carry the same active image.
        // Show a backing size only when it is unambiguous.
        if (!found || (found->surfaceW==t.w && found->surfaceH==t.h)) {
            image.surfaceW=t.w; image.surfaceH=t.h;
        }
        if (t.scratchW && t.scratchH && t.scratchW>=outW && t.scratchH>=outH &&
            t.scratchW<=t.outW && t.scratchH<=t.outH &&
            (!found || (found->scratchW==t.scratchW && found->scratchH==t.scratchH))) {
            image.scratchW=t.scratchW; image.scratchH=t.scratchH;
        }
        found=image;
    }
    return found;
}

bool StatusIsLive(const VuStatus &st)
{
    if (!st.pid) return false;
    HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, st.pid);
    if (!p) return false;
    bool alive = WaitForSingleObject(p, 0) == WAIT_TIMEOUT;
    CloseHandle(p);
    return alive && (GetTickCount() - st.tick) < 5000;
}

const wchar_t *FormatLabel(uint32_t f)
{
    switch (f) {
    case 2: return L"RGBA32F";
    case 9: return L"RGBA16 typeless";
    case 10: return L"RGBA16F (HDR)";
    case 24: return L"RGB10A2";
    case 26: return L"R11G11B10F";
    case 27: return L"RGBA8 typeless";
    case 28: return L"RGBA8";
    case 29: return L"RGBA8 sRGB";
    case 87: return L"BGRA8";
    case 88: return L"BGRX8";
    case 90: return L"BGRA8 typeless";
    case 91: return L"BGRA8 sRGB";
    default: return L"other";
    }
}

} // namespace app
