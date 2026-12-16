// VRUpscale Next. A single native window and a background OpenVR controller.
#include "controller.h"
#include "vrlink.h"
#include "gameres.h"
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>

using namespace app;
using std::wstring;

static std::string Utf8(const wstring &v)
{
    std::string out(WideCharToMultiByte(CP_UTF8,0,v.data(),v.size(),nullptr,0,nullptr,nullptr),0);
    if (!out.empty()) WideCharToMultiByte(CP_UTF8,0,v.data(),v.size(),out.data(),out.size(),nullptr,nullptr);
    return out;
}

static wstring Absolute(const wstring &v)
{
    wchar_t p[2048];
    DWORD n=GetFullPathNameW(v.c_str(),2048,p,nullptr);
    return n && n<2048 ? p : L"";
}

static HANDLE owner;
static bool OwnController()
{
    owner=CreateMutexW(nullptr,TRUE,L"Local\\VRUpscaleNext.controller");
    return owner && GetLastError()!=ERROR_ALREADY_EXISTS;
}

// No OpenVR calls, recovery, controller startup, file replacement or profile creation.
static int Preflight(int argc,wchar_t **argv)
{
    wstring root,report;
    for(int i=2;i<argc;i+=2) {
        if(i+1>=argc || !*argv[i+1] || !wcsncmp(argv[i+1],L"--",2)) return 2;
        wstring a=argv[i],path=Absolute(argv[i+1]);
        if(path.empty()) return 2;
        if(a==L"--steamvr" && root.empty()) root=path;
        else if(a==L"--report" && report.empty()) report=path;
        else return 2;
    }
    g_settingsPath=DefaultSettingsPath(false);
    if(root.empty()) root=FindSteamVR();
    std::string out="VRUpscale Next " VU_APP_VERSION "  |  Installation checks\r\n";
    bool ready=true;
    auto check=[&](bool ok,const char *label) {
        out+=ok?"[OK]    ":"[CHECK] ";
        out+=label;
        out+="\r\n";
        ready &= ok;
    };
    auto payload=GetDllInfo(PayloadPath());
    bool match=payload.ours && payload.version==Widen(VU_APP_VERSION);
    check(match,match?"Controller and proxy versions match.":"Extract the complete matching ZIP.");
    bool dll=IsX64Image(ExeDir()+L"\\openvr_api.dll",true);
    check(dll,dll?"OpenVR client library present.":"Restore openvr_api.dll from the ZIP.");
    bool valid=IsSteamVRRoot(root);
    bool x64=valid && IsX64Image(root+L"\\bin\\win64\\vrcompositor.exe",false);
    check(x64,x64?"SteamVR x64 compositor found.":valid?"Compositor is not a readable x64 executable.":
        "SteamVR folder not found. Check the --steamvr root.");
    bool running=IsSteamVRRunning();
    check(!running,running?"Close SteamVR before installing.":"SteamVR closed.");
    auto lock=OpenMutexW(SYNCHRONIZE,FALSE,L"Local\\VRUpscaleNext.controller");
    bool free=!lock && GetLastError()==ERROR_FILE_NOT_FOUND;
    if(lock) CloseHandle(lock);
    check(free,free?"Controller closed.":"Close the other controller first.");
    if(valid) {
        const auto dst=InstalledDllPath(root);
        auto info=GetDllInfo(dst);
        bool absent=!info.present && GetFileAttributesW(dst.c_str())==INVALID_FILE_ATTRIBUTES &&
                    GetLastError()==ERROR_FILE_NOT_FOUND;
        check(absent || info.ours,absent?"No existing compositor proxy.":
              !info.ours?"Unknown or inaccessible dxgi.dll. Leave it untouched.":
              info.version==Widen(VU_APP_VERSION)?"Matching VRUpscale Next proxy installed.":
              "Other VRUpscale Next version installed. Update before testing.");
        bool staged=GetFileAttributesW((dst+L".VRUpscaleNext.new").c_str())!=INVALID_FILE_ATTRIBUTES;
        if(staged) check(false,"A staged proxy is present. See docs\\RECOVERY.md.");
    }
    bool pending=ResolutionPending();
    check(!pending,pending?"Pending resolution change. See docs\\RECOVERY.md.":"No pending resolution change.");
    out+=ready?"Installation checks passed. Verify the destination in Profiles.\r\n":
               "Resolve the items above before installing.\r\n";
    if(!report.empty()) {
        // Do not allow even an explicitly supplied report path to replace a file.
        HANDLE f=CreateFileW(report.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(f==INVALID_HANDLE_VALUE) return 6;
        DWORD n=0;
        bool written=WriteFile(f,out.data(),(DWORD)out.size(),&n,nullptr) && n==out.size();
        CloseHandle(f);
        if(!written) return 6;
    }
    return ready?0:8;
}

static int CommandLine(int argc,wchar_t **argv)
{
    bool install=false,uninstall=false,restore=false,reset=false,explicitPath=false;
    int wait=3000,trace=-1,run=0;
    wstring report,status,zip,root,msg;
    std::string key;
    std::vector<wstring> sets;
    int code=0;
    for(int i=1;i<argc;++i) {
        wstring a=argv[i];
        if(a==L"--restore-resolution") restore=true;
        else if(a==L"--install") install=true;
        else if(a==L"--uninstall") uninstall=restore=true;
        else if(a==L"--reset-history") reset=true;
        else if(a==L"--test-game-resolution") code|=GameResSelfTest(msg);
        else if(a==L"--test-steamvr-link") code|=VrLinkSelfTest(msg);
        else if(a==L"--trace-seconds" && (i+1==argc || argv[i+1][0]==L'-')) trace=60;
        else {
            if (++i>=argc || !*argv[i]) return 2;
            wstring value=argv[i];
            if(a==L"--settings") { g_settingsPath=Absolute(value); explicitPath=true; }
            else if(a==L"--channel") g_channelName=value;
            else if(a==L"--steamvr") root=Absolute(value);
            else if(a==L"--profile") { key=Utf8(value); if (!ValidKey(key)) return 2; }
            else if(a==L"--status-file") status=Absolute(value);
            else if(a==L"--export-report") zip=Absolute(value);
            else if(a==L"--report") report=Absolute(value);
            else if(a==L"--set") sets.push_back(value);
            else if(a==L"--wait-ms" || a==L"--trace-seconds" || a==L"--run-seconds") {
                wchar_t *end;
                long n=wcstol(value.c_str(),&end,10);
                if (*end || n<0 || n>86400) return 2;
                if(a==L"--wait-ms") wait=n;
                if(a==L"--trace-seconds") trace=std::min(n,600L);
                if(a==L"--run-seconds") run=n;
            } else return 2;
        }
    }
    if ((install && uninstall) || (explicitPath && !key.empty())) return 2;
    if ((install || restore || run) && !OwnController()) return 3;
    // Reject invalid settings before installation or restoration can mutate files.
    Profile settings{};
    wstring profilePath;
    if (!sets.empty()) {
        if(key.empty() && !explicitPath && g_channelName==VU_CONTROL_NAME && IsSteamVRRunning()) key=CurrentScene().key;
        profilePath=key.empty()?g_settingsPath:ProfilePath(key);
        if(key.empty()) LoadSettings(profilePath,settings);
        else LoadProfileOrDefaults(profilePath,settings);
        // An explicitly supplied value wins over an algorithm preset in either argument order.
        std::stable_partition(sets.begin(),sets.end(),[](const wstring &a){ return a.rfind(L"mode=",0)==0; });
        for(auto &kv:sets) {
            auto pos=kv.find(L'=');
            if(pos==wstring::npos || !SetSettingByName(settings,kv.substr(0,pos),kv.substr(pos+1))) return 2;
        }
        VuValidate(settings);
        if (!explicitPath && key.empty() && g_channelName==VU_CONTROL_NAME) {
            if (settings.enabled) return 2;  // require a game key for opt-in
            msg=L"Saved defaults for new games. Opt-in remains per game.";
        }
    }
    if (restore) {
        auto r=SetGlobalResolution("",{true});
        msg=r.ok?L"SteamVR resolution restored or already clear.":r.error;
        if(!r.ok) code=4;
    }
    if ((install || uninstall) && !ResolutionPending()) {
        if(root.empty()) root=FindSteamVR();
        if(!IsSteamVRRoot(root)) { msg=L"SteamVR folder not found."; code=5; }
        else if((install?Install(root,msg):Uninstall(root,msg))!=InstallResult::Ok) code=5;
    } else if(install || uninstall) code=4;
    Channel ch;
    VuStatus st{};
    if (!sets.empty()) {
        if(!SaveSettings(profilePath,settings)) return 6;
        // A production scene is exclusively controlled by the running controller.
        if (key.empty() && g_channelName!=VU_CONTROL_NAME && ch.Open()) ch.SendSettings(settings);
    }
    Snapshot snapshot;
    if (run) {
        Controller controller;
        auto until=GetTickCount64()+1000ull*run;
        ULONGLONG nextCommand=0;
        do {
            const auto &v=controller.Tick();
            if (v.quit) break;
            snapshot=v;
            st=v.status;
            msg=v.message;
            // This channel has one command slot. Never overwrite a reset
            // with a trace request in the same controller iteration.
            if (v.live && (reset || trace>=0) && GetTickCount64()>=nextCommand && ch.Open()) {
                if(reset) {
                    ch.SendCommand(kVuCmdResetHistory);
                    reset=false;
                    nextCommand=GetTickCount64()+500;
                } else {
                    ch.SendCommand(kVuCmdTrace,trace);
                    trace=-1;
                }
            }
            Sleep(200);
        } while(GetTickCount64()<until);
        if (!controller.Close()) code=4;
    } else if (!status.empty() || !zip.empty() || reset || trace>=0) {
        auto until=GetTickCount64()+wait;
        for(;;) {
            if(ch.Open() && ch.ReadStatus(st) && StatusIsLive(st)) break;
            st={};
            if(GetTickCount64()>=until) break;
            Sleep(50);
        }
        if (st.pid) {
            if(reset) ch.SendCommand(kVuCmdResetHistory);
            if(trace>=0) {
                if(reset) Sleep(550);
                ch.SendCommand(kVuCmdTrace,trace);
            }
        } else if(!status.empty() || reset || trace>=0) code=1;
    }
    if(!status.empty() && !WriteTextFile(status,StatusText(st))) code=6;
    if(!zip.empty() && !ExportReport(zip,st,run?&snapshot:nullptr)) code=6;
    if(!report.empty() && !WriteTextFile(report,Utf8(msg))) code=6;
    return code;
}

namespace {
enum Id {
    Tabs=101, SceneName, State, Enable, Algorithm, Render, Scale, Auto, Area, Size, Sharp, Compare, Advanced,
    Patch, Processing, Fx, Moving, Tolerance, Weight, Debug, Tint, Show, Calibrate, Reset, Hint, Dimensions,
    Profiles, ApplyProfile, ProfileEnable, ProfileText, SteamPath, InstallBtn, RemoveBtn, RestoreBtn,
    Diagnostics, Trace, Export, ResetHist, Result, Product, Trial, TraceStop, StartTitle, StartSteps, GoProfiles, LogLevel, OpenFolder, LiveRender, LiveInfo, LiveScale, Label=300
};
HWND win;
HFONT font,bold,title;
HBRUSH bg;
int page=0,labels=Label,dpi=96;
bool advanced=false;
HANDLE stopEvent,thread;
volatile LONG comparing=0;
constexpr UINT WM_SNAPSHOT=WM_APP+2;
Snapshot view{};
Profile config{}, preview=DefaultSettings();
std::vector<std::pair<int,int>> widgets;
std::vector<std::string> keys;
wstring root;
bool closing=false;
DWORD lastSave=0;

DWORD WINAPI Worker(void*)
{
    Controller controller;
    do {
        auto *s=new Snapshot(controller.Tick(comparing!=0));
        bool quit=s->quit;
        if(!PostMessageW(win,WM_SNAPSHOT,0,(LPARAM)s)) delete s;
        if(quit) break;
    } while(WaitForSingleObject(stopEvent,220)==WAIT_TIMEOUT);
    bool ok=controller.Close();
    PostMessageW(win,WM_APP+3,ok,0);
    return 0;
}

int Px(int n) { return MulDiv(n,dpi,96); }
HWND Item(int id) { return GetDlgItem(win,id); }
void Text(int id,const wstring &s) {
    wchar_t b[4096];
    GetWindowTextW(Item(id),b,4096);
    if(s!=b) SetWindowTextW(Item(id),s.c_str());
}
void Add(int tab,int id,const wchar_t *kind,const wchar_t *text,int x,int y,int w,int h,DWORD style=0,HFONT f=nullptr)
{
    HWND c=CreateWindowExW(0,kind,text,WS_CHILD|style,Px(x),Px(y),Px(w),Px(h),win,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(c,WM_SETFONT,(WPARAM)(f?f:font),TRUE);
    widgets.emplace_back(id,tab);
}
void LabelAt(int tab,int id,const wchar_t *s,int x,int y,int w,int h,HFONT f=nullptr) {
    Add(tab,id,L"STATIC",s,x,y,w,h,SS_NOPREFIX,f);
}
void Button(int tab,int id,const wchar_t *s,int x,int y,int w,bool check=false) {
    Add(tab,id,L"BUTTON",s,x,y,w,30,WS_TABSTOP|(check?BS_AUTOCHECKBOX:BS_PUSHBUTTON));
}
void Combo(int tab,int id,const wchar_t *label,int x,int y,int w,std::initializer_list<const wchar_t*> choices) {
    LabelAt(tab,labels++,label,x,y,w,21,bold);
    Add(tab,id,L"COMBOBOX",L"",x,y+23,w,320,WS_TABSTOP|CBS_DROPDOWNLIST|CBS_HASSTRINGS|CBS_OWNERDRAWFIXED|WS_VSCROLL);
    for(auto c:choices) SendMessageW(Item(id),CB_ADDSTRING,0,(LPARAM)c);
}
void Sel(int id,int n) {
    auto h=Item(id);
    if(!SendMessageW(h,CB_GETDROPPEDSTATE,0,0) && (int)SendMessageW(h,CB_GETCURSEL,0,0)!=n)
        SendMessageW(h,CB_SETCURSEL,n,0);
}
bool PaintChoice(const DRAWITEMSTRUCT &d)
{
    if (d.CtlType!=ODT_COMBOBOX) return false;
    bool unsupported=d.CtlID==Algorithm && d.itemID!=UINT(-1) && d.itemID>3;
    bool selected=(d.itemState&ODS_SELECTED) && !unsupported;
    bool disabled=unsupported || (d.itemState&ODS_DISABLED) || !IsWindowEnabled(d.hwndItem);
    int save=SaveDC(d.hDC);
    FillRect(d.hDC,&d.rcItem,GetSysColorBrush(selected?COLOR_HIGHLIGHT:disabled?COLOR_BTNFACE:COLOR_WINDOW));
    if (d.itemID!=UINT(-1)) {
        auto n=SendMessageW(d.hwndItem,CB_GETLBTEXTLEN,d.itemID,0);
        if(n>0 && n<1024) {
            wchar_t name[1024]{};
            SendMessageW(d.hwndItem,CB_GETLBTEXT,d.itemID,(LPARAM)name);
            RECT r=d.rcItem;
            r.left+=Px(6);
            SetTextColor(d.hDC,GetSysColor(selected?COLOR_HIGHLIGHTTEXT:disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT));
            SetBkMode(d.hDC,TRANSPARENT);
            SelectObject(d.hDC,font);
            DrawTextW(d.hDC,name,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        }
    }
    if ((d.itemState&ODS_FOCUS) && !(d.itemState&ODS_NOFOCUSRECT)) DrawFocusRect(d.hDC,&d.rcItem);
    RestoreDC(d.hDC,save);
    return true;
}
int Choice(int id) { return (int)SendMessageW(Item(id),CB_GETCURSEL,0,0); }
bool Checked(int id) { return IsDlgButtonChecked(win,id)==BST_CHECKED; }
void RefreshList()
{
    keys.clear();
    auto dir=DataDir()+L"\\profiles\\";
    SendMessageW(Item(Profiles),CB_RESETCONTENT,0,0);
    WIN32_FIND_DATAW f{};
    HANDLE h=FindFirstFileW((dir+L"*.ini").c_str(),&f);
    if(h!=INVALID_HANDLE_VALUE) {
        do {
            wstring n=f.cFileName;
            if(n.size()<=13) continue;
            auto key=Utf8(n.substr(9,n.size()-13));
            if(!ValidKey(key) || ProfilePath(key)!=dir+n) continue;
            keys.push_back(key);
            SendMessageW(Item(Profiles),CB_ADDSTRING,0,(LPARAM)Widen(key.c_str()).c_str());
        } while(FindNextFileW(h,&f));
        FindClose(h);
    }
    Sel(Profiles,0);
    EnableWindow(Item(ApplyProfile),!keys.empty());
    EnableWindow(Item(ProfileEnable),!keys.empty());
    if(!keys.empty()) {
        Profile p;
        LoadSettings(ProfilePath(keys[0]),p);
        CheckDlgButton(win,ProfileEnable,p.enabled);
    }
}

void Layout()
{
    for(auto [id,tab]:widgets)
        ShowWindow(Item(id),tab<0 || page==tab || (tab==3 && !page && advanced) ? SW_SHOWNA : SW_HIDE);
    Text(Advanced,advanced?L"Hide advanced":L"Advanced…");
    if(page==1) RefreshList();
    bool intro=!page && !advanced && !view.scene.pid;
    for(int id:{StartTitle,StartSteps,GoProfiles}) ShowWindow(Item(id),intro?SW_SHOWNA:SW_HIDE);
    for(int id:{LiveRender,LiveInfo,LiveScale}) ShowWindow(Item(id),!page && !advanced && view.scene.pid?SW_SHOWNA:SW_HIDE);
    InvalidateRect(win,nullptr,TRUE);
}

void InstallState()
{
    root=FindSteamVR();
    auto info=root.empty()?DllInfo{}:GetDllInfo(InstalledDllPath(root));
    const bool foreign=info.present && !info.ours;
    wstring state=foreign?L"Existing proxy belongs to another tool":!info.present?L"Proxy absent":
        info.version==Widen(VU_APP_VERSION)?L"VRUpscale Next " + info.version + L" installed":L"VRUpscale Next needs an update";
    Text(SteamPath,root.empty()?L"SteamVR folder not found.":L"SteamVR  |  "+state+L"\n"+root);
    EnableWindow(Item(InstallBtn),!root.empty() && !foreign);
    EnableWindow(Item(RemoveBtn),info.ours);
}

constexpr int renderPixels[]={0,100,80,70,60,50,45,40,35,30,25,20,16,12};
void Init()
{
    auto face=[](int n,int weight) {
        return CreateFontW(-Px(n),0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    };
    font=face(15,400); bold=face(15,600); title=face(23,600);
    LabelAt(-1,Product,L"VRUpscale Next",22,13,215,34,title);
    LabelAt(-1,SceneName,L"Connecting…",250,21,418,23,bold);
    Add(-1,Tabs,WC_TABCONTROLW,L"",16,56,652,31,WS_TABSTOP|TCS_BUTTONS|TCS_FLATBUTTONS);
    for(auto t:{L"Upscaling",L"Profiles",L"Diagnostics"}) {
        TCITEMW it{}; it.mask=TCIF_TEXT; it.pszText=(LPWSTR)t;
        TabCtrl_InsertItem(Item(Tabs),TabCtrl_GetItemCount(Item(Tabs)),&it);
    }
    LabelAt(-1,State,L"",24,96,636,41,bold);
    Button(0,Enable,L"Enable for this game",24,136,208,true);
    Button(0,Auto,L"Automatic resolution",240,136,210,true);
    Button(0,Compare,L"Bypass upscaling",462,136,185,true);
    Combo(0,Render,L"Real render · pixels",24,181,192,{L"Match upscale"});
    for (int percent:renderPixels) if (percent)
        SendMessageW(Item(Render),CB_ADDSTRING,0,(LPARAM)Fmt(L"%d%%",percent).c_str());
    Combo(0,Scale,L"Upscale level",232,181,202,{L"1.00×  ·  Native",L"1.30×  ·  Ultra Quality",L"1.50×  ·  Quality",L"1.72×  ·  Balanced",L"2.00×  ·  Performance"});
    Combo(0,Algorithm,L"Reconstruction",450,181,206,{L"Temporal",L"FSR 1",L"Bilinear",L"Hybrid  ·  preview",L"FSR 2  ·  unavailable",L"DLSS SR  ·  unavailable"});
    LabelAt(0,Hint,L"",24,240,632,39);
    Combo(0,Area,L"Region",24,286,215,{L"Full frame",L"Fixed center",L"Follow gaze"});
    Combo(0,Size,L"Visible per axis",255,286,184,{});
    Combo(0,Sharp,L"Sharpness",455,286,201,{});
    Button(0,Patch,L"Gaze-only patch  ·  full-size proxy composition",24,343,424,true);
    Button(0,Advanced,L"Advanced…",472,343,184);
    LabelAt(0,Dimensions,L"",24,383,636,54);
    LabelAt(4,StartTitle,L"Get started",24,449,370,23,bold);
    LabelAt(4,StartSteps,L"1. With SteamVR closed, install from Profiles.\n2. Start SteamVR and open your game.\n3. Enable its profile here and keep this window open.",24,478,630,82);
    Button(4,GoProfiles,L"Open Profiles",24,565,160);
    Button(5,LiveRender,L"Live SteamVR request",24,446,214,true);
    LabelAt(5,LiveScale,L"",242,451,414,45,bold);
    LabelAt(5,LiveInfo,L"",24,501,632,108);
    Combo(3,Processing,L"Tracked work area",24,444,180,{});
    Combo(3,Fx,L"FXAA",223,444,153,{L"Off",L"Before",L"After"});
    Combo(3,Debug,L"Temporal debug",395,444,261,{L"Off",L"Accepted history",L"Rejection",L"Motion confidence"});
    Combo(3,Moving,L"Moving objects",24,509,180,{L"0",L"0.35",L"0.70",L"1.00"});
    Combo(3,Tolerance,L"Motion tolerance",223,509,153,{L"0.75",L"1.00",L"1.50"});
    Combo(3,Weight,L"History strength",395,509,261,{L"0.5",L"1.0",L"2.0",L"4.0"});
    for(int i=0;i<=20;i++) {
        if(i>=6) for(int id:{Size,Processing}) SendMessageW(Item(id),CB_ADDSTRING,0,(LPARAM)Fmt(L"%d%%",i*5).c_str());
        SendMessageW(Item(Sharp),CB_ADDSTRING,0,(LPARAM)Fmt(L"%.2f",.05*i).c_str());
    }
    Button(3,Tint,L"Tint",24,577,91,true); Button(3,Show,L"Gaze ring",118,577,119,true);
    Button(3,Calibrate,L"Calibrate",248,577,121); Button(3,Reset,L"Reset profile",396,577,162);
    Combo(1,Profiles,L"Saved games",24,147,410,{});
    Button(1,ProfileEnable,L"Enabled",455,167,140,true);
    Button(1,ApplyProfile,L"Save selection",24,215,172);
    LabelAt(1,ProfileText,L"New games start in passthrough. Open a game in SteamVR, then use Upscaling to set up its profile. Keep this controller open while playing.",24,268,620,64);
    LabelAt(1,SteamPath,L"",24,342,628,70);
    Button(1,InstallBtn,L"Install / update",24,428,174);
    Button(1,RemoveBtn,L"Uninstall",213,428,138);
    Button(1,RestoreBtn,L"Restore and close",367,428,200);
    LabelAt(1,Trial,L"Close SteamVR before installing or uninstalling. A proxy owned by another tool will be left in place.",24,475,630,56);
    LabelAt(2,Diagnostics,L"",24,147,640,322);
    Button(2,Trace,L"Trace 60 seconds",24,482,175); Button(2,TraceStop,L"Stop trace",211,482,135);
    Button(2,ResetHist,L"Reset history",360,482,135); Button(2,Export,L"Export ZIP",508,482,148);
    Combo(2,LogLevel,L"Profile log level",24,537,176,{L"Error",L"Info",L"Debug"});
    LabelAt(2,labels++,L"Batch times cover sampled GPU work. Whole-frame and headset results require a separate capture.",220,542,436,70);
    Button(2,OpenFolder,L"Open report folder",24,589,176);
    LabelAt(-1,Result,L"",24,623,636,55);
    InstallState();
    Layout();
}


constexpr float moving[]={0,.35f,.7f,1}, tolerances[]={.75f,1,1.5f}, weights[]={.5f,1,2,4};
template<size_t N> int Find(const float (&a)[N],float f)
{
    for(size_t i=0;i<N;++i) if(fabsf(f-a[i])<.001f) return (int)i;
    return -1;
}

// Keep exact custom CLI values and legacy percentage profiles visible.
void SelectValue(int id,int index,int count,const wstring &custom)
{
    HWND c=Item(id);
    if (SendMessageW(c,CB_GETDROPPEDSTATE,0,0)) return;
    if (SendMessageW(c,CB_GETCOUNT,0,0)>count) {
        if (index<0 && SendMessageW(c,CB_FINDSTRINGEXACT,-1,(LPARAM)custom.c_str())==count) {
            Sel(id,count);
            return;
        }
        SendMessageW(c,CB_DELETESTRING,count,0);
    }
    if (index<0) index=(int)SendMessageW(c,CB_ADDSTRING,0,(LPARAM)custom.c_str());
    Sel(id,index);
}
void Refresh()
{
    auto &s=view.status;
    bool game=view.scene.pid!=0;
    if (!game) config=preview;
    Text(SceneName,game?Widen(view.scene.key.c_str()):L"No active game");
    Text(State,view.message);
    for(auto [id,tab]:widgets) if((tab==0 || tab==3) && id<Label && id!=Hint && id!=Dimensions)
        EnableWindow(Item(id),game || id==Advanced || id==Scale || id==Render);
    for(int id:{StartTitle,StartSteps,GoProfiles}) ShowWindow(Item(id),!game && !page && !advanced?SW_SHOWNA:SW_HIDE);
    for(int id:{LiveRender,LiveInfo,LiveScale}) ShowWindow(Item(id),game && !page && !advanced?SW_SHOWNA:SW_HIDE);
    EnableWindow(Item(LogLevel),game);
    Sel(LogLevel,config.logLevel);
    EnableWindow(Item(Compare),game && config.enabled && view.live);
    for(auto id:{Trace,TraceStop,ResetHist}) EnableWindow(Item(id),view.live);
    for(auto id:{Moving,Weight,Tolerance,Debug}) EnableWindow(Item(id),game && (config.mode==0 || config.mode==3));
    EnableWindow(Item(Fx),game && !config.patch);
    EnableWindow(Item(Processing),game && config.gazeFollow && config.patch && (config.mode==0 || config.mode==3));
    EnableWindow(Item(Size),game && (config.gazeFollow || config.temporalArea<1));
    EnableWindow(Item(Patch),game && config.mode!=kVuModeBilinear && (config.gazeFollow || config.temporalArea<1));
    EnableWindow(Item(Calibrate),game && s.gaze.live && s.current.enabled);
    CheckDlgButton(win,Enable,config.enabled);
    CheckDlgButton(win,Compare,comparing);
    CheckDlgButton(win,Auto,config.automatic);
    CheckDlgButton(win,LiveRender,config.liveRender);
    CheckDlgButton(win,Tint,config.tint);
    CheckDlgButton(win,Show,config.gazeShow);
    CheckDlgButton(win,Patch,config.patch);
    Sel(Algorithm,config.mode);
    int render=-1;
    for (int i=0;i<(int)std::size(renderPixels);++i) if (renderPixels[i]==config.renderPercent) render=i;
    SelectValue(Render,render,(int)std::size(renderPixels),Fmt(L"%d%%",config.renderPercent));
    SelectValue(Scale,VuScalePreset(VuFactor(config)),kVuScaleCount,Fmt(L"%.3f×  ·  Custom",VuFactor(config)));
    const bool manage=config.automatic || config.liveRender;
    EnableWindow(Item(Render),manage);
    Sel(Area,config.gazeFollow?2:config.temporalArea==1?0:1);
    Sel(Size,lroundf((config.gazeFollow?config.gazeArea:config.temporalArea)*20)-6);
    Sel(Processing,lroundf(config.processingArea*20)-6);
    Sel(Sharp,lroundf(config.sharpness*20));
    Sel(Fx,config.patch?0:config.fxaa); Sel(Debug,config.debugView);
    Sel(Moving,Find(moving,config.localTrust)); Sel(Weight,Find(weights,config.maxWeight)); Sel(Tolerance,Find(tolerances,config.residualTol));
    const bool fitting=game && view.scene.route!=StreamRoute::Unknown && config.mode==kVuModeFsr && VuFactor(config)>1;
    if (config.mode>3) Text(Hint,L"This SDK is unavailable in the standard package. FSR 1 will run for this session.");
    else if (fitting && manage && RenderRatio(config)>=.999f)
        Text(Hint,L"100% game pixels. Raising Upscale level adds FSR work. Select 25% with 2.00× to request half the width and height.");
    else if (fitting && !manage)
        Text(Hint,L"SteamVR sets the input. FSR 1 works at the selected scale, then fits the original stream surface.");
    else if (!manage) Text(Hint,L"SteamVR controls the input. Choose Automatic resolution or Live SteamVR request to change it.");
    else {
        const auto &base=view.original[0];
        const double appRatio=view.scene.appPercent?sqrt(view.scene.appPercent/100.):1.;
        const UINT w=!game?2160:view.request.baseW?view.request.baseW:base.w?base.w:(UINT)lround(view.scene.w*appRatio);
        const UINT h=!game?2160:view.request.baseH?view.request.baseH:base.h?base.h:(UINT)lround(view.scene.h*appRatio);
        const double r=sqrt(RenderRatio(config));
        if (w && h && fitting)
            Text(Hint,Fmt(L"Plan   %.1f%% pixels   ·   %u×%u input   →   %u×%u FSR   ·   Stream keeps its original size",
                r*r*100,(unsigned)lround(w*r),(unsigned)lround(h*r),OutputAxis(w,config),OutputAxis(h,config)));
        else if (w && h) Text(Hint,Fmt(L"%s   %.1f%% pixels   ·   %u×%u render   →   %u×%u output",
             game?L"Plan per eye":L"Preview · 2160²",r*r*100,(unsigned)lround(w*r),(unsigned)lround(h*r),
             OutputAxis(w,config),OutputAxis(h,config)));
        else Text(Hint,L"Waiting for the original render size.");
    }
    wstring dims;
    for(int i=0;i<2;++i) {
        auto &e=s.eyes[i]; auto &o=view.original[i];
        auto size=[](uint32_t x,uint32_t y){return x?Fmt(L"%u×%u",x,y):wstring(L"N/A");};
        dims+=Fmt(L"%s     Original %s     Input %s     %s %s\n",i?L"Right":L"Left   ",size(o.w,o.h).c_str(),
             size(e.w,e.h).c_str(),s.current.fitStream?L"FSR":L"Output",size(e.outW,e.outH).c_str());
    }
    if (game && view.input && (!s.eyes[0].w || !s.eyes[1].w)) {
        const auto &t=*view.input;
        dims=Fmt(L"Active picture   %u×%u     ·     Working image   %u×%u     ·     Stereo unverified\n",
                 t.w,t.h,t.outW,t.outH);
        dims+=t.surfaceW ? Fmt(L"Game texture   %u×%u%s",t.surfaceW,t.surfaceH,
            t.scratchW ? Fmt(L"     ·     FSR buffer   %u×%u     ·     Fitted output",t.scratchW,t.scratchH).c_str() :
            s.current.fitStream ? L"     ·     Output fitted to this surface" : L"") :
            L"Game texture size varies across frames.";
    } else if (game && view.originalInput) {
        dims=Fmt(L"Estimated request   %u×%u     ·     Original-size input   %u×%u\nThe game may use its own render scale or only read SteamVR settings on launch.",
            view.request.inputW,view.request.inputH,view.originalInput->w,view.originalInput->h);
    } else if (game && view.request.applied && !s.eyes[0].w && !s.eyes[1].w) {
        dims=Fmt(L"Estimated request   %u×%u per eye\nNo matching input observed. Game resolution unconfirmed.",
            view.request.inputW,view.request.inputH);
    }
    const float scale=view.request.base ? view.request.base : view.automaticBase ? view.automaticBase : view.scene.globalScale;
    const float requested=RequestedScale(scale,RenderRatio(config));
    if (!scale || !view.scene.appPercent) Text(LiveScale,L"SteamVR scale unavailable");
    else if (manage && RenderRatio(config)<.999f)
        Text(LiveScale,Fmt(L"%s global %.1f%% → %.1f%%   ·   Game %d%%",
             view.request.applied || view.verified ? L"Live" : L"Planned",
             scale*100.,requested*100.,view.scene.appPercent));
    else Text(LiveScale,Fmt(L"Global %.1f%%   ·   Game multiplier %d%%",scale*100.,view.scene.appPercent));
    wstring info=L"Live request temporarily changes SteamVR’s global scale without waiting for eye labels. It replaces Automatic resolution for this profile. Leaving the game or closing the controller restores the previous scale.";
    if (manage && scale && RenderRatio(config)<.999f && requested>5.f)
        info=L"Requested global scale exceeds 500%. Select a smaller pixel share or 100% to leave the input unchanged.\n"+info;
    else if (manage && scale && RenderRatio(config)<.999f && requested<.2f)
        info=Fmt(L"The requested global scale is outside 20–500%%. For %.1f%% game pixels, start at %.1f%% global or higher. Choose 100%% to keep the current input.\n",
            100.*RenderRatio(config),20./RenderRatio(config))+info;
    else if (view.scene.route==StreamRoute::Pico)
        info+=L"\nPICO Connect may skip the proxy. The game can render fewer pixels without FSR reaching the headset.";
    else if (view.scene.route==StreamRoute::SteamLink)
        info+=L"\nSteam Link keeps its stream size. A matching input cannot confirm both eyes or the encoder resolution.";
    Text(LiveInfo,info);
    Text(Dimensions,game?dims:L"Preview only. These choices do not change SteamVR or game profiles.\nOpen a game to edit its saved settings.");
    auto &e=s.eyes[0];
    wstring diag=Fmt(L"Requested   %s       Active   %s\n%s\n%s     Driver %s\nSteamVR %s     %s     Target %s per eye\n\n",
        ModeLabel(config.mode),!view.live?L"N/A":s.current.enabled?ModeLabel(s.current.mode):L"passthrough",
        Widen(s.fallback).c_str(),s.adapter[0]?Widen(s.adapter).c_str():L"GPU N/A",s.driver[0]?Widen(s.driver).c_str():L"N/A",
        view.scene.runtime.empty()?L"N/A":Widen(view.scene.runtime.c_str()).c_str(),view.scene.hz?Fmt(L"%.1f Hz",view.scene.hz).c_str():L"N/A",
        view.scene.w && view.scene.h?Fmt(L"%u×%u",view.scene.w,view.scene.h).c_str():L"N/A");
    diag+=s.gpuSamples ? Fmt(L"Batch GPU     median %.3f     P95 %.3f     P99 %.3f ms     (%u samples)\n",s.median,s.p95,s.p99,s.gpuSamples) : L"Batch GPU     N/A\n";
    diag+=Fmt(L"Spatial jobs %u     Temporal %u     Composition %u     Resets %u\n",s.spatial,s.temporal,s.compositions,s.resets);
    diag+=s.pairSamples ? Fmt(L"Both eyes     median %.3f    P95 %.3f    P99 %.3f ms\n",s.pairMedian,s.pairP95,s.pairP99) : L"Both-eye GPU     N/A\n";
    diag+=Fmt(L"Missed deadlines     N/A     Dropped GPU records     %u\n",s.lostDecisions);
    if (e.visibleW) diag+=Fmt(L"Visible %u×%u      Processing %u×%u      %s\n",e.visibleW,e.visibleH,e.workW,e.workH,
           s.current.patch?L"Full proxy composition":L"Standard filters");
    else diag+=L"Visible and processing sizes     N/A\n";
    diag+=Fmt(L"%s   •   %s   •   age %s\n%s\nTrace %u s remaining      Dropped records %u\n",
        s.gaze.source?L"Beyond 2e":L"No tracker",s.gaze.following?L"Follow gaze":config.gazeFollow?L"Fixed center (no valid gaze)":config.temporalArea==1?L"Full frame":L"Fixed center",
        s.gaze.ageMs==UINT32_MAX || !s.gaze.source?L"N/A":Fmt(L"%u ms",s.gaze.ageMs).c_str(),Widen(s.gaze.calMessage).c_str(),s.traceLeft,s.drops);
    if(s.streamCount) diag+=Fmt(L"New frames per second   %.1f / %s",s.streams[0].runsPerSec,s.streamCount>1?Fmt(L"%.1f",s.streams[1].runsPerSec).c_str():L"N/A");
    else diag+=L"New frames per second   N/A";
    Text(Diagnostics,diag);
}

void Save()
{
    VuValidate(config);
    if(!view.scene.pid || !SaveSettings(ProfilePath(view.scene.key),config)) Text(Result,L"Could not save this game profile.");
    else { lastSave=GetTickCount(); Text(Result,L"Profile saved."); }
    Refresh();
}

void Command(int id,int event)
{
    if(id==Tabs) return;
    if(id==GoProfiles) { page=1; TabCtrl_SetCurSel(Item(Tabs),page); Layout(); SetFocus(Item(Profiles)); return; }
    if(id==Advanced) { advanced=!advanced; Layout(); return; }
    if(id==Compare) { InterlockedExchange(&comparing,Checked(id)); return; }
    if(id==Profiles && event==CBN_SELCHANGE && Choice(id)>=0) {
        Profile p;
        LoadSettings(ProfilePath(keys.at(Choice(id))),p);
        CheckDlgButton(win,ProfileEnable,p.enabled);
        return;
    }
    if(id==ApplyProfile && Choice(Profiles)>=0) {
        auto p=ProfilePath(keys.at(Choice(Profiles)));
        Profile s;
        LoadSettings(p,s);
        s.enabled=Checked(ProfileEnable);
        Text(Result,SaveSettings(p,s)?L"Saved profile.":L"Save failed.");
        return;
    }
    if(id==InstallBtn || id==RemoveBtn) {
        wstring msg;
        if(root!=FindSteamVR()) msg=L"SteamVR location changed. Check the updated folder before retrying.";
        else if(root.empty()) msg=L"SteamVR folder not found.";
        else if(ResolutionPending()) msg=L"Close the controller to restore resolution first.";
        else if(id==InstallBtn) Install(root,msg);
        else Uninstall(root,msg);
        InstallState();
        Text(Result,msg); return;
    }
    if(id==RestoreBtn) { PostMessageW(win,WM_CLOSE,0,0); return; }
    if(id==OpenFolder) {
        if((INT_PTR)ShellExecuteW(win,L"open",DataDir().c_str(),nullptr,nullptr,SW_SHOWNORMAL)<=32)
            Text(Result,L"Could not open the report folder.");
        return;
    }
    if(id==Export) {
        auto path=DataDir()+Fmt(L"\\report-%llu.zip",GetTickCount64());
        Text(Result,ExportReport(path,view.status,&view)?L"Exported "+path:L"Export failed.");
        return;
    }
    if(id==Trace || id==TraceStop || id==ResetHist || id==Calibrate) {
        Channel ch;
        if(ch.Open()) ch.SendCommand(id==ResetHist?kVuCmdResetHistory:id==Calibrate?kVuCmdCalibrateGaze:kVuCmdTrace,id==TraceStop?0:60);
        return;
    }
    if(!view.scene.pid && (event!=CBN_SELCHANGE || (id!=Render && id!=Scale))) return;
    if(event==CBN_SELCHANGE) {
        int n=Choice(id);
        if(n<0) return;
        switch(id) {
        case Algorithm:
            if(n>3) { SendMessageW(Item(id),CB_SETCURSEL,config.mode,0); Text(Result,L"Experimental adapters are limited to the separate harness."); return; }
            VuPreset(config,n); if(n==2) config.patch=0; break;
        case Render:
            if((!config.automatic && !config.liveRender) || n>=(int)std::size(renderPixels)) return;
            config.renderPercent=renderPixels[n]; break;
        case Scale:
            if(n>=kVuScaleCount) return;
            config.pixelPercent=0; config.upscaleFactor=kVuScaleFactor[n]; break;
        case Area: config.gazeFollow=n==2; if(n==0) { config.temporalArea=1; config.patch=0; }
                   if(n==1 && config.temporalArea==1) config.temporalArea=config.sharpArea=.6f;
                   break;
        case Size: if(config.gazeFollow) config.gazeSharpArea=config.gazeArea=(n+6)*.05f;
                   else config.sharpArea=config.temporalArea=(n+6)*.05f;
                   break;
        case Processing: config.processingArea=(n+6)*.05f; break;
        case Sharp: config.sharpness=n*.05f; break;
        case LogLevel: config.logLevel=n; break;
        case Fx: config.fxaa=n; break;
        case Moving: config.localTrust=moving[n]; break;
        case Tolerance: config.residualTol=tolerances[n]; break;
        case Weight: config.maxWeight=weights[n]; break;
        case Debug: config.debugView=n; break;
        default: return;
        }
    } else if(event==BN_CLICKED) {
        switch(id) {
        case Enable: config.enabled=Checked(id); if(!config.enabled) InterlockedExchange(&comparing,0); break;
        case Auto: config.automatic=Checked(id); if(config.automatic) config.liveRender=0; break;
        case LiveRender: config.liveRender=Checked(id); if(config.liveRender) config.automatic=0; break;
        case Patch: config.patch=Checked(id); break;
        case Tint: config.tint=Checked(id); break;
        case Show: config.gazeShow=Checked(id); break;
        case Reset: config=DefaultSettings(); InterlockedExchange(&comparing,0); break;
        default:return;
        }
    } else return;
    if (!view.scene.pid) { preview=config; Refresh(); return; }
    Save();
}

LRESULT CALLBACK Window(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
    switch(m) {
    case WM_CREATE:
        win=h;
        Init();
        stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!stopEvent || !(thread=CreateThread(nullptr,0,Worker,nullptr,0,nullptr))) return -1;
        return 0;
    case WM_DRAWITEM: return PaintChoice(*(const DRAWITEMSTRUCT*)lp);
    case WM_MEASUREITEM: {
        auto &d=*(MEASUREITEMSTRUCT*)lp;
        if(d.CtlType==ODT_COMBOBOX) { d.itemHeight=Px(23); return TRUE; }
        break;
    }
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp,RGB(246,248,251));
        SetTextColor((HDC)wp,(HWND)lp==Item(State)?RGB(0,104,97):RGB(23,40,64));
        return (LRESULT)bg;
    case WM_NOTIFY:
        if(wp==Tabs && ((NMHDR*)lp)->code==TCN_SELCHANGE) { page=TabCtrl_GetCurSel(Item(Tabs)); Layout(); }
        return 0;
    case WM_COMMAND: if(!closing) Command(LOWORD(wp),HIWORD(wp)); return 0;
    case WM_SNAPSHOT: {
        auto *s=(Snapshot*)lp;
        if(view.scene.key!=s->scene.key || view.scene.pid!=s->scene.pid) { InterlockedExchange(&comparing,0); lastSave=0; Text(Result,L""); }
        view=*s; delete s;
        if(!lastSave || GetTickCount()-lastSave>900 || SameSettings(config,view.profile)) {
            config=view.profile;
            lastSave=0;
        }
        Refresh();
        if(view.quit) PostMessageW(h,WM_CLOSE,0,0);
        return 0;
    }
    case WM_CLOSE:
        if(!closing) { closing=true; SetEvent(stopEvent); Text(State,L"Restoring resolution…"); }
        return 0;
    case WM_APP+3:
        if(!wp && ResolutionPending()) MessageBoxW(h,L"Recovery remains pending. Retry Restore.cmd when SteamVR is available.",L"VRUpscale Next",MB_ICONWARNING);
        DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h,m,wp,lp);
}
}

int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,LPWSTR,int show)
{
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv) return 2;
    if(argc>1 && !wcscmp(argv[1],L"--preflight")) {
        int result=Preflight(argc,argv);
        LocalFree(argv);
        return result;
    }
    for(int i=2;i<argc;++i) if(!wcscmp(argv[i],L"--preflight")) { LocalFree(argv); return 2; }
    g_settingsPath=DefaultSettingsPath();
    if(argc>1 && wcscmp(argv[1],kLaunchArg)) {
        int result=CommandLine(argc,argv);
        LocalFree(argv);
        return result;
    }
    LocalFree(argv);
    if(!OwnController()) {
        auto prev=FindWindowW(L"VRUpscaleNext",nullptr);
        if(prev) { ShowWindow(prev,SW_RESTORE); SetForegroundWindow(prev); }
        return 0;
    }
    INITCOMMONCONTROLSEX c{sizeof(c),ICC_TAB_CLASSES|ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&c);
    bg=CreateSolidBrush(RGB(246,248,251));
    WNDCLASSW w{};
    w.lpfnWndProc=Window; w.hInstance=inst; w.hbrBackground=bg;
    w.hCursor=LoadCursorW(nullptr,IDC_ARROW); w.hIcon=LoadIconW(inst,MAKEINTRESOURCEW(1));
    w.lpszClassName=L"VRUpscaleNext";
    RegisterClassW(&w);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    dpi=std::min((int)GetDpiForSystem(),std::max(72,(int)((work.bottom-work.top-54)*96/680)));
    RECT r{0,0,Px(682),Px(680)};
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
    AdjustWindowRect(&r,style,FALSE);
    auto h=CreateWindowW(w.lpszClassName,L"VRUpscale Next",style,CW_USEDEFAULT,CW_USEDEFAULT,
        r.right-r.left,r.bottom-r.top,nullptr,nullptr,inst,nullptr);
    if(!h) return 7;
    ShowWindow(h,show);
    MSG m;
    while(GetMessageW(&m,nullptr,0,0)>0) if(!IsDialogMessageW(h,&m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    WaitForSingleObject(thread,INFINITE);
    CloseHandle(thread); CloseHandle(stopEvent);
    for(auto f:{font,bold,title}) DeleteObject(f);
    DeleteObject(bg);
    return 0;
}
