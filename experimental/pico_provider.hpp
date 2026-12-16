// Public OpenVR forwarding interfaces for a single opt-in PICO test session.
// The PICO provider keeps its own pose, display, input and controller objects.
#pragma once
#include "pico_direct.hpp"

namespace pico_fsr {
// The one struct-return method below has an explicit Windows x64 result
// buffer in the local build header. Never mix driver revisions or word sizes.
static_assert(sizeof(void*)==8 && sizeof(vr::DriverPose_t)==280 && sizeof(Eye)==144);

class Headset final:public vr::ITrackedDeviceServerDriver {
    Control &control;
    std::optional<Filter> filter;
    Direct *component=nullptr;
public:
    vr::ITrackedDeviceServerDriver *source=nullptr;
    explicit Headset(Control &c):control(c) {}
    void Close() {
        if (filter) { filter->Close(); filter.reset(); }
        component=nullptr;
    }
    vr::EVRInitError Activate(uint32_t id) override { return source->Activate(id); }
    void Deactivate() override { Close(); source->Deactivate(); }
    void EnterStandby() override { source->EnterStandby(); }
    void *GetComponent(const char *version) override {
        void *native=source->GetComponent(version);
        if (!native || !version || std::strcmp(version,vr::IVRDriverDirectModeComponent_Version)) return native;
        if (!component) {
            component=static_cast<Direct*>(native);
            filter.emplace(*component,control);
        }
        return component==native?static_cast<Direct*>(&*filter):native;
    }
    void DebugRequest(const char *request,char *out,uint32_t n) override { source->DebugRequest(request,out,n); }
    vr::DriverPose_t *GetPose(vr::DriverPose_t *result) override {
        return source->GetPose(result);
    }
};

class Context final:public vr::IVRDriverContext,public vr::IVRServerDriverHost {
    vr::IVRServerDriverHost *host=nullptr;
    Headset hmd;
public:
    vr::IVRDriverContext *source=nullptr;
    explicit Context(Control &c):hmd(c) {}
    void Close() { hmd.Close(); }
    void Reset() { hmd.source=nullptr; host=nullptr; source=nullptr; }
    void *GetGenericInterface(const char *name,vr::EVRInitError *error) override {
        void *native=source->GetGenericInterface(name,error);
        if (!native || !name || std::strcmp(name,vr::IVRServerDriverHost_Version)) return native;
        if (!host) host=static_cast<vr::IVRServerDriverHost*>(native);
        return native==host?static_cast<vr::IVRServerDriverHost*>(this):native;
    }
    vr::DriverHandle_t GetDriverHandle() override { return source->GetDriverHandle(); }
    bool TrackedDeviceAdded(const char *serial,vr::ETrackedDeviceClass kind,vr::ITrackedDeviceServerDriver *driver) override {
        if (!driver || kind!=vr::TrackedDeviceClass_HMD || hmd.source)
            return host->TrackedDeviceAdded(serial,kind,driver);
        hmd.source=driver;
        if (host->TrackedDeviceAdded(serial,kind,&hmd)) return true;
        hmd.Close(); hmd.source=nullptr;
        return false;
    }
    void TrackedDevicePoseUpdated(uint32_t i,const vr::DriverPose_t &pose,uint32_t n) override {
        host->TrackedDevicePoseUpdated(i,pose,n);
    }
    void VsyncEvent(double t) override { host->VsyncEvent(t); }
    void VendorSpecificEvent(uint32_t i,vr::EVREventType e,const vr::VREvent_Data_t &data,double age) override {
        host->VendorSpecificEvent(i,e,data,age);
    }
    bool IsExiting() override { return host->IsExiting(); }
    bool PollNextEvent(vr::VREvent_t *e,uint32_t n) override { return host->PollNextEvent(e,n); }
    void GetRawTrackedDevicePoses(float t,vr::TrackedDevicePose_t *poses,uint32_t count) override {
        host->GetRawTrackedDevicePoses(t,poses,count);
    }
    void RequestRestart(const char *reason,const char *exe,const char *args,const char *cwd) override {
        host->RequestRestart(reason,exe,args,cwd);
    }
    uint32_t GetFrameTimings(vr::Compositor_FrameTiming *out,uint32_t n) override { return host->GetFrameTimings(out,n); }
    void SetDisplayEyeToHead(uint32_t i,const vr::HmdMatrix34_t &left,const vr::HmdMatrix34_t &right) override {
        host->SetDisplayEyeToHead(i,left,right);
    }
    void SetDisplayProjectionRaw(uint32_t i,const vr::HmdRect2_t &left,const vr::HmdRect2_t &right) override {
        host->SetDisplayProjectionRaw(i,left,right);
    }
    void SetRecommendedRenderTargetSize(uint32_t i,uint32_t w,uint32_t h) override {
        host->SetRecommendedRenderTargetSize(i,w,h);
    }
};

class Provider final:public vr::IServerTrackedDeviceProvider {
    vr::IServerTrackedDeviceProvider &native;
    Context context;
public:
    Provider(vr::IServerTrackedDeviceProvider &n,Control &c):native(n),context(c) {}
    vr::EVRInitError Init(vr::IVRDriverContext *ctx) override {
        if (!ctx || context.source) return vr::VRInitError_Driver_Failed;
        context.source=ctx;
        auto code=native.Init(&context);
        if (code!=vr::VRInitError_None) { context.Close(); context.Reset(); }
        return code;
    }
    void Cleanup() override {
        if (!context.source) return;
        context.Close(); native.Cleanup(); context.Reset();
    }
    const char *const *GetInterfaceVersions() override { return native.GetInterfaceVersions(); }
    void RunFrame() override { native.RunFrame(); }
    bool ShouldBlockStandbyMode() override { return native.ShouldBlockStandbyMode(); }
    void EnterStandby() override { native.EnterStandby(); }
    void LeaveStandby() override { native.LeaveStandby(); }
};
} // namespace pico_fsr
