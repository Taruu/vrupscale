// Optional OpenVR server provider for a single explicitly requested session.
// Loads the signed PICO driver by its full installed path, never via PATH.
#include "pico_provider.hpp"
#include "../src/utc.h"
#include <shlobj.h>
#include <cstdio>

namespace {
using namespace pico_fsr;
class Session final:public Control {
    HANDLE mapping=nullptr, file=INVALID_HANDLE_VALUE;
    const VuShared *shared=nullptr;
    DWORD lastOpen=0,lastWrite=0;
    bool allowGames=false;
    void CloseMap() {
        if (shared) UnmapViewOfFile(shared);
        if (mapping) CloseHandle(mapping);
        shared=nullptr; mapping=nullptr;
    }
    void Write(const char *msg) {
        if (file==INVALID_HANDLE_VALUE) return;
        char line[512];
        const int n=std::snprintf(line,sizeof(line),"%s %s\r\n",vu::UtcStamp{}.iso,msg);
        DWORD written=0;
        if (n>0 && n<int(sizeof(line))) WriteFile(file,line,DWORD(n),&written,nullptr);
    }
public:
    explicit Session(bool games):allowGames(games) {
        wchar_t base[MAX_PATH]{},path[MAX_PATH]{};
        if (FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,base))) return;
        if (swprintf(path,MAX_PATH,L"%ls\\VRUpscaleNext",base)<0) return;
        CreateDirectoryW(path,nullptr);
        const auto t=vu::UtcStamp{}.time;
        if (swprintf(path,MAX_PATH,L"%ls\\VRUpscaleNext\\pico-direct-%04u%02u%02u-%02u%02u%02u-%03uZ.txt",
               base,t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds)<0) return;
        file=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        Write(allowGames?"OpenVR 008 PICO experiment, enabled game profiles allowed":
                         "OpenVR 008 PICO experiment, StereoCheck only");
    }
    ~Session() {
        CloseMap();
        if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    }
    Request Get() override {
        const auto now=GetTickCount();
        if (!shared && (!lastOpen || now-lastOpen>1000)) {
            lastOpen=now;
            mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,VU_CONTROL_NAME);
            if (mapping) shared=static_cast<const VuShared*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(VuShared)));
            if (!shared) CloseMap();
        }
        auto request=ReadRequest(shared,now,allowGames);
        if (shared && now-shared->status.tick>3000) CloseMap();
        return request;
    }
    void Observe(const Report &r) override {
        const auto now=GetTickCount();
        if (lastWrite && now-lastWrite<1000) return;
        lastWrite=now;
        char message[320];
        std::snprintf(message,sizeof(message),
            "state=%s presents=%u requested=%u stereoPairs=%u active=%ux%u output=%ux%u grid=%d "
            "expected=%ux%u layers=%u ownedEyes=%u format=%u samples=%u",
            r.state,r.presents,r.active,r.pairs,r.iw,r.ih,r.ow,r.oh,int(r.grid),
            r.expectedW,r.expectedH,r.layers,r.ownedEyes,r.format,r.samples);
        Write(message);
    }
};

using Factory=void* (__cdecl*)(const char*,int*);
Factory InstalledFactory() {
    constexpr wchar_t installed[]=LR"(C:\Program Files\PICO Connect\openvr_driver\bin\win64\driver_pico.dll)";
    // The launcher verifies this build's SHA-256 and Authenticode signature.
    // The installed module remains loaded through the provider's final callbacks.
    HMODULE dll=LoadLibraryExW(installed,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return nullptr;
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(dll,path,MAX_PATH) || _wcsicmp(path,installed)) return nullptr;
    auto p=GetProcAddress(dll,"HmdDriverFactory");
    Factory f{};
    static_assert(sizeof(f)==sizeof(p));
    std::memcpy(&f,&p,sizeof(f));
    return f;
}
} // namespace

extern "C" __declspec(dllexport) void *HmdDriverFactory(const char *name,int *error) {
    wchar_t mode[24]{};
    const DWORD n=GetEnvironmentVariableW(L"VRUPSCALE_PICO_SESSION",mode,DWORD(std::size(mode)));
    if (!name || !n || n>=std::size(mode) || (wcscmp(mode,L"standalone") && wcscmp(mode,L"games")) ||
        !GetEnvironmentVariableW(L"VR_PATHREG_OVERRIDE",nullptr,0)) {
        if (error) *error=vr::VRInitError_Driver_Failed;
        return nullptr;
    }
    static const Factory factory=InstalledFactory();
    if (!factory) {
        if (error) *error=vr::VRInitError_Driver_Failed;
        return nullptr;
    }
    auto native=factory(name,error);
    if (!native || std::strcmp(name,vr::IServerTrackedDeviceProvider_Version)) return native;
    static Session control(!wcscmp(mode,L"games"));
    static Provider provider(*static_cast<vr::IServerTrackedDeviceProvider*>(native),control);
    return static_cast<vr::IServerTrackedDeviceProvider*>(&provider);
}
