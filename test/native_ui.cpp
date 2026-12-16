// Render the real controls into a memory DC. No desktop capture, OpenVR session or visible window.
#include "../app/main.cpp"
#include <objidl.h>
#include <gdiplus.h>

static int failures;
static void check(bool ok,const char *label) {
    printf("%s %s\n",ok ? "PASS" : "FAIL",label);
    failures+=!ok;
}
static LRESULT CALLBACK Offline(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
    if (m==WM_CREATE) { win=h; Init(); return 0; }
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    if (m==WM_COMMAND || m==WM_NOTIFY) return DefWindowProcW(h,m,wp,lp);
    return Window(h,m,wp,lp);
}
static void Capture(const wchar_t *path)
{
    RECT r{};
    GetClientRect(win,&r);
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO b{};
    b.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    b.bmiHeader.biWidth=r.right;
    b.bmiHeader.biHeight=-r.bottom;
    b.bmiHeader.biPlanes=1;
    b.bmiHeader.biBitCount=32;
    void *pixels=nullptr;
    auto bmp=CreateDIBSection(dc,&b,DIB_RGB_COLORS,&pixels,nullptr,0);
    auto prev=SelectObject(dc,bmp);
    FillRect(dc,&r,bg);
    for(auto [id,t]:widgets) {
        HWND child=Item(id);
        if (!(GetWindowLongW(child,GWL_STYLE)&WS_VISIBLE)) continue;
        RECT rc{};
        GetWindowRect(child,&rc);
        MapWindowPoints(nullptr,win,(POINT*)&rc,2);
        if (rc.left<0 || rc.top<0 || rc.right>r.right || rc.bottom>r.bottom) {
            printf("FAIL control %d exceeds window bounds\n",id); ++failures;
        }
        int saved=SaveDC(dc);
        SetViewportOrgEx(dc,rc.left,rc.top,nullptr);
        IntersectClipRect(dc,0,0,rc.right-rc.left,rc.bottom-rc.top);
        SendMessageW(child,WM_PRINT,(WPARAM)dc,PRF_CLIENT|PRF_NONCLIENT|PRF_CHILDREN|PRF_ERASEBKGND);
        // The hidden native combobox only prints its border. Send its selection to
        // the same owner-draw handler that paints it in a visible window.
        wchar_t cls[64];
        GetClassNameW(child,cls,64);
        if (!_wcsicmp(cls,L"ComboBox") && Choice(id)>=0) {
            DRAWITEMSTRUCT d{};
            d.CtlType=ODT_COMBOBOX; d.CtlID=id; d.itemID=Choice(id); d.hDC=dc;
            d.hwndItem=child; d.rcItem={2,2,rc.right-rc.left-20,rc.bottom-rc.top-2};
            if(!SendMessageW(win,WM_DRAWITEM,id,(LPARAM)&d)) ++failures;
        }
        RestoreDC(dc,saved);
    }
    GdiFlush();
    SelectObject(dc,prev);
    const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    {
        Gdiplus::Bitmap image(bmp,nullptr);
        check(image.Save(path,&png,nullptr)==Gdiplus::Ok,"native controls captured");
    }
    DeleteObject(bmp);
    DeleteDC(dc);
}
int main()
{
    auto inst=GetModuleHandleW(nullptr);
    INITCOMMONCONTROLSEX c{sizeof(c),ICC_TAB_CLASSES|ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&c);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token;
    Gdiplus::GdiplusStartup(&token,&input,nullptr);
    bg=CreateSolidBrush(RGB(246,248,251));
    WNDCLASSW w{};
    w.lpfnWndProc=Offline; w.hInstance=inst; w.hbrBackground=bg;
    w.lpszClassName=L"VRUpscaleNext.ArchiveTest";
    RegisterClassW(&w);
    if (!CreateWindowW(w.lpszClassName,L"",WS_POPUP,0,0,682,680,nullptr,nullptr,inst,nullptr)) return 3;
    config=view.profile;
    view.message=L"Waiting for the compositor.";
    Refresh();
    check(TabCtrl_GetItemCount(Item(Tabs))==3 && !IsWindowEnabled(Item(Enable)) &&
          Choice(Algorithm)==1 && Choice(Render)==0 && Choice(Scale)==1 && Choice(Sharp)==6,"three tabs and safe initial choices");
    Capture(L"initial.png");
    Sel(Render,10); Command(Render,CBN_SELCHANGE);
    Sel(Scale,4); Command(Scale,CBN_SELCHANGE);
    config=view.profile; Refresh();
    check(IsWindowEnabled(Item(Render)) && IsWindowEnabled(Item(Scale)) && Choice(Render)==10 &&
          Choice(Scale)==4 && OutputAxis(2160,preview)==2160 && !lastSave && !view.profile.renderPercent,
          "no-game preview survives refresh without saving a profile");
    config=view.profile;
    view.scene.key="steam.app.123";
    view.scene.runtime="2.15.0";
    view.scene.w=view.scene.h=2160;
    view.scene.pid=42;
    view.scene.hz=90;
    view.live=true;
    config.renderPercent=25;
    config.upscaleFactor=1.5f;
    Refresh();
    check(IsWindowEnabled(Item(Render)) && Choice(Render)==10 && Choice(Scale)==2 &&
          RenderRatio(config)==.25f && OutputAxis(2160,config)==1620,"independent render and upscale controls");
    Capture(L"independent.png");
    config.automatic=0;
    Refresh();
    check(!IsWindowEnabled(Item(Render)) && IsWindowEnabled(Item(Scale)),"manual resolution preserves control of output only");
    config.liveRender=config.enabled=1;
    config.upscaleFactor=2;
    view.scene.route=StreamRoute::SteamLink;
    view.scene.globalScale=.25f;
    view.scene.appPercent=100;
    view.request={1,.25f,100,2160,2160,1080,1080};
    view.input=ImageSize{1080,1080,2160,2160,2900,2900,2256,2256};
    view.status.current.fitStream=1;
    view.message=L"SteamVR accepted 100.0% → 25.0%. Matching input 1080×1080. Stereo unverified.";
    Refresh();
    auto label=[](int id) { wchar_t buf[2048]{}; GetWindowTextW(Item(id),buf,2048); return std::wstring(buf); };
    check(Checked(LiveRender) && !Checked(Auto) && IsWindowEnabled(Item(Render)) &&
          label(Hint).find(L"1080×1080")!=wstring::npos && label(Dimensions).find(L"2900×2900")!=wstring::npos &&
          label(LiveScale).find(L"100.0%")!=wstring::npos,"live render uses the original baseline once and shows the padded game texture");
    Capture(L"live.png");
    view.request={}; view.input.reset();
    view.scene.globalScale=.2f;
    view.scene.appPercent=90;
    view.message=L"SteamVR 20.0% × 25.0% pixels = 5.0%. Supported global range is 20–500%. Resolution unchanged.";
    Refresh();
    check(label(LiveInfo).find(L"80.0%")!=wstring::npos,"live render shows minimum usable baseline");
    Capture(L"floor.png");
    view.scene.globalScale=.2f;
    view.automaticBase=1;
    config.liveRender=0; config.automatic=1; config.renderPercent=20;
    Refresh();
    check(RequestedScale(1,RenderRatio(config))==.2f && label(LiveScale).find(L"100.0% → 20.0%")!=wstring::npos &&
          label(LiveInfo).find(L"outside")==wstring::npos,"automatic mode keeps its original baseline at the 20% boundary");
    view.automaticBase=0;
    view.scene.globalScale=0; view.scene.appPercent=0; view.scene.route=StreamRoute::Unknown;
    config=DefaultSettings();
    config.pixelPercent=50;
    Refresh();
    check(Choice(Scale)==kVuScaleCount && Choice(Render)==0 && OutputAxis(2160,config)==2160,
          "linked legacy custom scale remains visible");
    config=DefaultSettings();
    view.message=L"Verified both eyes • 59.2% / 59.2% of original pixels";
    VuPreset(config,kVuModeHybrid);
    config.enabled=config.gazeFollow=config.patch=1;
    for(int i=0;i<2;++i) {
        view.original[i].w=view.original[i].h=2160;
        view.status.eyes[i]={1662,1662,2160,2160,1,1,864,864,1088,1088};
    }
    auto &s=view.status;
    s.current=config; s.pid=1; s.hooksInstalled=1; s.requestedMode=config.mode;
    strcpy(s.adapter,"NVIDIA GeForce RTX 3080");
    strcpy(s.driver,"32.0.15.1234");
    s.gpuSamples=1024; s.pairSamples=512;
    s.median=.442f; s.p95=.606f; s.p99=.782f;
    s.pairMedian=.846f; s.pairP95=1.124f; s.pairP99=1.432f;
    s.gaze.source=s.gaze.live=s.gaze.following=1;
    s.streamCount=2; s.streams[0].runsPerSec=s.streams[1].runsPerSec=90;
    strcpy(s.gaze.calMessage,"Calibration complete.");
    s.traceLeft=39;
    s.temporal=147821; s.compositions=12481;
    view.scene.state=SceneState::Eligible;
    view.profile=config; view.verified=true;
    check(ExportReport(L"ui-report.zip",s,&view),"native diagnostic export");
    advanced=true;
    Layout(); Refresh();
    check(IsWindowEnabled(Item(Processing)) && !IsWindowEnabled(Item(Fx)) &&
          Choice(Debug)==0 && Choice(Algorithm)==3 && Choice(Moving)==0,"advanced patch controls");
    Capture(L"advanced.png");
    for (page=1; page<=2; ++page) {
        TabCtrl_SetCurSel(Item(Tabs),page);
        Layout(); Refresh();
        if (page==1) Text(SteamPath,L"SteamVR folder not found.");
        Capture(page==1?L"profiles.png":L"diagnostics.png");
    }
    VuStatus sample{};
    sample.tick=1000;
    sample.current=DefaultSettings();
    sample.current.enabled=1;
    sample.current.referenceW=sample.current.referenceH=1551;
    sample.texCount=1;
    sample.tex[0]={1551,1551,1,29,2016,2016,1,950};
    check(!RecentProxy(sample,1000),"a PS binding alone cannot imply spatial work");
    sample.tex[0].spatialTick=950;
    check(RecentProxy(sample,1000).has_value() && !sample.eyes[0].w && !sample.eyes[1].w,
          "recent FSR binding does not assign an eye");
    check(!RecentProxy(sample,1651),"old binding expires even if status is fresh");
    sample.texCount=2;
    sample.tex[1]={1552,1552,1,29,2018,2018,1,995};
    sample.tex[1].spatialTick=995;
    check(!RecentProxy(sample,1000),"mixed dimensions cannot imply an FSR binding");
    sample.tex[1].w=1344;
    check(RecentProxy(sample,1000).has_value(),"ignore a smaller stream surface");
    sample.current.referenceW=sample.current.referenceH=2880;
    sample.current.upscaleFactor=2;
    auto &pad=sample.tex[0];
    pad={3068,3068,1,29,6136,6136,1,960};
    pad.spatialTick=960;
    pad.contentW=pad.contentH=2880;
    pad.contentOutW=pad.contentOutH=5760;
    auto match=RecentProxy(sample,1000);
    check(match && match->w==2880 && match->h==2880 && match->outW==5760 && match->outH==5760,
          "Steam Link uses active content inside padded textures");
    check(match && match->surfaceW==3068 && match->surfaceH==3068,"active input retains original surface dimensions");
    sample.tex[1]=pad;
    sample.tex[1].w=3100;
    match=RecentProxy(sample,1000);
    check(match && !match->surfaceW && !match->surfaceH,"mixed padded allocations cannot claim a single backing size");
    sample.texCount=1;
    pad.contentOutW=0;
    check(!RecentProxy(sample,1000),"partial content metadata fails closed");
    pad.contentOutW=5760;
    pad.w=2800;
    check(!RecentProxy(sample,1000),"reject content larger than allocation");
    pad.w=3068;
    pad.contentOutH=2880;
    check(!RecentProxy(sample,1000),"reject incorrect content output");
    pad.contentOutH=5760;
    sample.current.enabled=0;
    check(!RecentProxy(sample,1000),"passthrough ignores old FSR bindings");
    DestroyWindow(win);
    Gdiplus::GdiplusShutdown(token);
    return failures?1:0;
}
