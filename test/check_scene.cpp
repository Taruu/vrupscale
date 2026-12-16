// Run the production scene loop against the real test proxy and a private OpenVR fixture.
#define wmain StandaloneMain
#include "../app/stereo_check.cpp"
#undef wmain
int wmain()
{
    wchar_t channel[160]{};
    DWORD n=GetEnvironmentVariableW(L"VRUPSCALE_CONTROL",channel,160);
    if (!n || n>=160 || wcsncmp(channel,L"Local\\Next.Check.",17)) return 8;
    app::g_channelName=channel;
    check::Renderer init;
    if (!init.Open(0,false)) return 9;
    app::Channel monitor;
    VuStatus st{};
    for (int i=0;i<100;++i) {
        ID3D11ShaderResourceView *empty=nullptr;
        init.ctx->PSSetShaderResources(0,1,&empty);
        if (monitor.Open() && monitor.ReadStatus(st) && st.hooksInstalled) break;
        Sleep(25);
    }
    if (!st.hooksInstalled) return 10;
    check::RunLog log;
    auto mode=GetEnvironmentVariableA("STUB_COMPARE",nullptr,0)?check::Mode::Compare:
              GetEnvironmentVariableA("STUB_FSR",nullptr,0)?check::Mode::SceneFsr:
              GetEnvironmentVariableA("STUB_PROXY",nullptr,0)?check::Mode::ProxyFsr:check::Mode::Native;
    int result=check::Run(mode,log);
    if (result!=2) log.Save();
    if (!monitor.ReadStatus(st) || st.current.enabled || st.eyes[0].w || st.eyes[1].w) return 11;
    puts("PASS proxy is in passthrough with empty measurements");
    return result;
}
