#pragma once
#ifdef LAB_CUDA
#include "cuda_driver.hpp"
#include <future>
namespace lab {
// Inference code is an optional companion DLL with a narrow C boundary.
// The default lab and the Windows package do not import CUDA or TensorRT.
struct CudaDepth {
    using Create=void* (*)(unsigned,unsigned,unsigned,unsigned,void*);
    using Enqueue=bool (*)(void*,uint64_t,uint64_t,uint64_t,void*);
    using Release=void (*)(void*);
    Buffer first,second,output;
    Driver cuda;
    HMODULE library=nullptr;
    void *engine=nullptr;
    Enqueue enqueue=nullptr;
    Release release=nullptr;
    unsigned w1=0,h1=0,w2=0,h2=0;
    enum {Pack=280,Unpack};
    ~CudaDepth() {
        if(engine && release) {
            try {cuda.withContext([&](void*){release(engine);});} catch(...) {}
        }
        if(library) FreeLibrary(library);
    }
    void create(Gpu &g,const Surface &one,const Surface &two,bool trt) {
        if(g.desc.VendorId!=0x10de) throw std::runtime_error("NVIDIA adapter required. Acceleration skipped.");
        w1=one.w; h1=one.h; w2=two.w; h2=two.h;
        // No rendering-thread startup in this lab. Finish initialization and
        // engine warm-up before the first timed submission.
        auto load=std::async(std::launch::async,[&]() {
            cuda.init(g.d.Get(),g.desc.VendorId,!trt);
            if(!trt) return;
            wchar_t path[32768];
            DWORD n=GetModuleFileNameW(nullptr,path,32768);
            if(!n || n>=32768) throw std::runtime_error("Cannot locate TensorRT adapter");
            auto file=std::wstring(path,n);
            file.resize(file.find_last_of(L"\\/")+1);
            file+=L"stereobm_trt.dll";
            library=LoadLibraryExW(file.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
            if(!library) throw std::runtime_error("TensorRT adapter or a dependency is missing");
            auto createEngine=reinterpret_cast<Create>(GetProcAddress(library,"StereoCreate"));
            enqueue=reinterpret_cast<Enqueue>(GetProcAddress(library,"StereoEnqueue"));
            release=reinterpret_cast<Release>(GetProcAddress(library,"StereoDestroy"));
            if(!createEngine || !release || !enqueue) throw std::runtime_error("Incompatible TensorRT adapter");
            cuda.withContext([&](void *stream){engine=createEngine(w1,h1,w2,h2,stream);});
            if(!engine) throw std::runtime_error("TensorRT construction or warm-up failed");
        });
        g.load(Pack,L"interop.hlsl","UNPACK",false);
        g.load(Unpack,L"interop.hlsl","UNPACK",true);
        first=g.raw(8*w1*h1); second=g.raw(8*w2*h2); output=g.raw(16*w2*h2);
        load.get();
        cuda.link(first,second,output);
    }
    void run(Gpu &g,Surface &one,Surface &two,Surface &match) {
        unsigned dims[]={w1,h1,w2,h2};
        g.constants(dims);
        g.run(Pack,w1,h1,2,{one.srv.Get(),two.srv.Get()},{first.uav.Get(),second.uav.Get()});
        cuda.dispatch(w1,h1,w2,h2,[&](const uint64_t *p,void *stream){
            if(!engine || !enqueue(engine,p[0],p[1],p[2],stream)) throw std::runtime_error("TensorRT dispatch failed");
        });
        g.constants(dims);
        g.run(Unpack,w2,h2,2,{output.srv.Get()},{match.uav.Get()});
    }
};
}
#endif
