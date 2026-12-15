#pragma once
#include "gpu.hpp"
#include "stereo_ptx.hpp"

namespace lab {
// Small x64 loader for the documented CUDA Driver API. This is built only by the
// optional lab. It never uses the CUDA runtime, a GPU ordinal guess, or host pixels.
class Driver {
    HMODULE library=nullptr;
    using H=void*;
    using P=uint64_t;
    static_assert(sizeof(void*)==8);
    using Code=int;
    template<class T> void symbol(T &dst,const char *name) {
        dst=reinterpret_cast<T>(GetProcAddress(library,name));
        if(!dst) throw std::runtime_error(std::string("CUDA driver is missing ")+name);
    }
    void checkCode(int code,const char *op) const {
        if(!code) return;
        const char *why=nullptr;
        if(cuGetErrorName) cuGetErrorName(code,&why);
        throw std::runtime_error(std::string("CUDA ")+op+" failed ("+(why?why:std::to_string(code))+")");
    }
    int device=0;
    H primary=nullptr,module=nullptr,fn=nullptr,stream=nullptr;
    std::array<H,3> resources{};
    bool mapped=false;
    Code (WINAPI *cuGetErrorName)(int,const char**)=nullptr;
    Code (WINAPI *cuInit)(unsigned)=nullptr;
    Code (WINAPI *cuDriverGetVersion)(int*)=nullptr;
    Code (WINAPI *cuD3D11GetDevices)(unsigned*,int*,unsigned,ID3D11Device*,int)=nullptr;
    Code (WINAPI *cuDevicePrimaryCtxRetain)(H*,int)=nullptr;
    Code (WINAPI *cuDevicePrimaryCtxRelease_v2)(int)=nullptr;
    Code (WINAPI *cuCtxPushCurrent_v2)(H)=nullptr;
    Code (WINAPI *cuCtxPopCurrent_v2)(H*)=nullptr;
    Code (WINAPI *cuStreamCreate)(H*,unsigned)=nullptr;
    Code (WINAPI *cuStreamDestroy_v2)(H)=nullptr;
    Code (WINAPI *cuModuleLoadDataEx)(H*,const void*,unsigned,int*,void**)=nullptr;
    Code (WINAPI *cuModuleGetFunction)(H*,H,const char*)=nullptr;
    Code (WINAPI *cuModuleUnload)(H)=nullptr;
    Code (WINAPI *cuLaunchKernel)(H,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,H,void**,void**)=nullptr;
    Code (WINAPI *cuGraphicsD3D11RegisterResource)(H*,ID3D11Resource*,unsigned)=nullptr;
    Code (WINAPI *cuGraphicsUnregisterResource)(H)=nullptr;
    Code (WINAPI *cuGraphicsMapResources)(unsigned,H*,H)=nullptr;
    Code (WINAPI *cuGraphicsUnmapResources)(unsigned,H*,H)=nullptr;
    Code (WINAPI *cuGraphicsResourceGetMappedPointer_v2)(P*,size_t*,H)=nullptr;
    struct Current {
        Driver &d;
        explicit Current(Driver &owner):d(owner) {
            d.checkCode(d.cuCtxPushCurrent_v2(d.primary),"push context");
        }
        ~Current() { H h=nullptr; d.cuCtxPopCurrent_v2(&h); }
        Current(const Current&)=delete;
    };
public:
    Driver()=default;
    Driver(const Driver&)=delete;
    ~Driver() {
        if(primary) {
            if(cuCtxPushCurrent_v2(primary)==0) {
                if(mapped) cuGraphicsUnmapResources(3,resources.data(),stream);
                for(auto r:resources) if(r) cuGraphicsUnregisterResource(r);
                if(module) cuModuleUnload(module);
                if(stream) cuStreamDestroy_v2(stream);
                H h=nullptr;
                cuCtxPopCurrent_v2(&h);
            }
            cuDevicePrimaryCtxRelease_v2(device);
        }
        if(library) FreeLibrary(library);
    }
    void init(ID3D11Device *d,UINT vendor,bool direct) {
        if(vendor!=0x10de) throw std::runtime_error("NVIDIA adapter required. CUDA load skipped.");
        library=LoadLibraryExW(L"nvcuda.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!library) throw std::runtime_error("CUDA driver unavailable");
#define LOAD_CUDA(f) symbol(f,#f)
        LOAD_CUDA(cuGetErrorName); LOAD_CUDA(cuInit); LOAD_CUDA(cuDriverGetVersion);
        LOAD_CUDA(cuD3D11GetDevices); LOAD_CUDA(cuDevicePrimaryCtxRetain); LOAD_CUDA(cuDevicePrimaryCtxRelease_v2);
        LOAD_CUDA(cuCtxPushCurrent_v2); LOAD_CUDA(cuCtxPopCurrent_v2); LOAD_CUDA(cuStreamCreate);
        LOAD_CUDA(cuStreamDestroy_v2); LOAD_CUDA(cuModuleLoadDataEx); LOAD_CUDA(cuModuleGetFunction);
        LOAD_CUDA(cuModuleUnload); LOAD_CUDA(cuLaunchKernel); LOAD_CUDA(cuGraphicsD3D11RegisterResource);
        LOAD_CUDA(cuGraphicsUnregisterResource); LOAD_CUDA(cuGraphicsMapResources);
        LOAD_CUDA(cuGraphicsUnmapResources); LOAD_CUDA(cuGraphicsResourceGetMappedPointer_v2);
#undef LOAD_CUDA
        checkCode(cuInit(0),"initialization");
        unsigned count=0;
        int devices[8]{},version=0;
        checkCode(cuD3D11GetDevices(&count,devices,8,d,1),"identify active D3D11 device");
        if(count!=1) throw std::runtime_error("Ambiguous CUDA adapter mapping");
        device=devices[0];
        checkCode(cuDriverGetVersion(&version),"version");
        printf("CUDA driver API %d, one matching D3D11 adapter\n",version);
        checkCode(cuDevicePrimaryCtxRetain(&primary,device),"retain primary context");
        Current c(*this);
        checkCode(cuStreamCreate(&stream,1),"create non-blocking stream");
        if(direct) {
            int opts[2]={5,6};
            char log[4096]{};
            void *values[2]={log,reinterpret_cast<void*>(sizeof(log)-1)};
            auto rc=cuModuleLoadDataEx(&module,stereoPtx,2,opts,values);
            if(rc) fprintf(stderr,"PTX compiler %s\n",log);
            checkCode(rc,"compile StereoBM");
            checkCode(cuModuleGetFunction(&fn,module,"stereo_bm"),"resolve StereoBM");
        }
    }
    template<class F> void withContext(F f) {
        Current c(*this);
        f(stream);
    }
    void link(Buffer &one,Buffer &two,Buffer &out) {
        Current c(*this);
        ID3D11Resource *src[3]={one.b.Get(),two.b.Get(),out.b.Get()};
        for(unsigned i=0;i<3;i++)
            checkCode(cuGraphicsD3D11RegisterResource(&resources[i],src[i],0),"register D3D11 raw buffer");
    }
    template<class F> void dispatch(unsigned w1,unsigned h1,unsigned w2,unsigned h2,F plugin) {
        Current c(*this);
        checkCode(cuGraphicsMapResources(3,resources.data(),stream),"map D3D11 buffers");
        mapped=true;
        const size_t n[]={8ull*w1*h1,8ull*w2*h2,16ull*w2*h2};
        P ptr[3]{};
        try {
            for(unsigned i=0;i<3;++i) {
                size_t len=0;
                checkCode(cuGraphicsResourceGetMappedPointer_v2(&ptr[i],&len,resources[i]),"map pointer");
                if(!ptr[i] || len<n[i]) throw std::runtime_error("Undersized CUDA image buffer");
            }
            if(fn) {
                void *args[]={&ptr[0],&ptr[1],&ptr[2],&w1,&h1,&w2,&h2};
                checkCode(cuLaunchKernel(fn,ceilDiv(w2,16),ceilDiv(h2,8),2,16,8,1,0,stream,args,nullptr),"StereoBM");
            } else plugin(ptr,stream);
        } catch(...) {
            if(!cuGraphicsUnmapResources(3,resources.data(),stream)) mapped=false;
            throw;
        }
        checkCode(cuGraphicsUnmapResources(3,resources.data(),stream),"return D3D11 ownership");
        mapped=false;
    }
};
} // namespace lab
