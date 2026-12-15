// Optional, separately built TensorRT 10 IPluginV3 adapter. The engine consists
// of one custom CUDA operation. It has no weights, learned model or extra layers.
#include <NvInfer.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include "stereo_ptx.hpp"
#ifndef LAB_TRT_CONTRACT
#include <cuda.h>
#else
#include <cassert>
#endif

namespace {
using namespace nvinfer1;
constexpr auto pluginName="VRUpscaleStereoBM";
constexpr auto pluginVersion="1";
constexpr auto pluginNamespace="VRUpscaleNext";
struct Kernel {
#ifndef LAB_TRT_CONTRACT
    CUmodule module=nullptr;
    CUfunction fn=nullptr;
    Kernel() {
        if(cuModuleLoadData(&module,stereoPtx)!=CUDA_SUCCESS) throw std::runtime_error("PTX module");
        if(cuModuleGetFunction(&fn,module,"stereo_bm")!=CUDA_SUCCESS) {
            cuModuleUnload(module);
            throw std::runtime_error("PTX kernel");
        }
    }
    ~Kernel() {if(module) cuModuleUnload(module);}
#else
    unsigned calls=0;
    cudaStream_t seen=nullptr;
#endif
    bool launch(const void *in1,const void *in2,void *out,unsigned w1,unsigned h1,unsigned w2,unsigned h2,
                cudaStream_t stream) noexcept {
#ifndef LAB_TRT_CONTRACT
        void *args[]={&in1,&in2,&out,&w1,&h1,&w2,&h2};
        return cuLaunchKernel(fn,(w2+15)/16,(h2+7)/8,2,16,8,1,0,stream,args,nullptr)==CUDA_SUCCESS;
#else
        ++calls;
        seen=stream;
        return in1 && in2 && out && w1==831 && h1==831 && w2==416 && h2==416;
#endif
    }
};
bool fits(PluginTensorDesc const &d) {
    return d.type==DataType::kFLOAT && d.format==TensorFormat::kLINEAR;
}
bool dimensions(PluginTensorDesc const &a,PluginTensorDesc const &b,PluginTensorDesc const &c) {
    if(!fits(a) || !fits(b) || !fits(c) || a.dims.nbDims!=3 || b.dims.nbDims!=3 || c.dims.nbDims!=4) return false;
    if(a.dims.d[0]!=2 || b.dims.d[0]!=2 || c.dims.d[0]!=2 || c.dims.d[3]!=2) return false;
    for(int k=1;k<=2;++k) if(a.dims.d[k]<16 || a.dims.d[k]>8192 ||
            (a.dims.d[k]+1)/2!=b.dims.d[k] || b.dims.d[k]!=c.dims.d[k]) return false;
    return true;
}
struct Plugin final:IPluginV3,IPluginV3OneCore,IPluginV3OneBuild,IPluginV3OneRuntime {
    std::shared_ptr<Kernel> kernel;
    PluginFieldCollection fields{};
    explicit Plugin(std::shared_ptr<Kernel> k) noexcept:kernel(std::move(k)) {}
    const char *getPluginName() const noexcept override {return pluginName;}
    const char *getPluginVersion() const noexcept override {return pluginVersion;}
    const char *getPluginNamespace() const noexcept override {return pluginNamespace;}
    IPluginCapability *getCapabilityInterface(PluginCapabilityType t) noexcept override {
        switch(t) {
            case PluginCapabilityType::kCORE: return static_cast<IPluginV3OneCore*>(this);
            case PluginCapabilityType::kBUILD: return static_cast<IPluginV3OneBuild*>(this);
            case PluginCapabilityType::kRUNTIME: return static_cast<IPluginV3OneRuntime*>(this);
        }
        return nullptr;
    }
    IPluginV3 *clone() noexcept override {return new(std::nothrow) Plugin(kernel);}
    int32_t getNbOutputs() const noexcept override { return 1; }
    int32_t getOutputDataTypes(DataType *dst,int32_t nd,const DataType *src,int32_t ns) const noexcept override {
        if(!dst || !src || nd!=1 || ns!=2 || src[0]!=DataType::kFLOAT || src[1]!=DataType::kFLOAT) return 1;
        dst[0]=DataType::kFLOAT; return 0;
    }
    int32_t getOutputShapes(const DimsExprs *in,int32_t n,const DimsExprs *,int32_t ns,
                            DimsExprs *out,int32_t m,IExprBuilder &b) noexcept override {
        if(!in || !out || n!=2 || ns!=0 || m!=1 || in[0].nbDims!=3 || in[1].nbDims!=3) return 1;
        out[0].nbDims=4;
        for(int i=0;i<3;i++) out[0].d[i]=in[1].d[i];
        out[0].d[3]=b.constant(2);
        return out[0].d[3]?0:1;
    }
    bool supportsFormatCombination(int32_t pos,const DynamicPluginTensorDesc *d,int32_t n,int32_t m) noexcept override {
        return d && pos>=0 && pos<3 && n==2 && m==1 && fits(d[pos].desc);
    }
    int32_t configurePlugin(const DynamicPluginTensorDesc *in,int32_t n,
                            const DynamicPluginTensorDesc *out,int32_t m) noexcept override {
        return in && out && n==2 && m==1 && dimensions(in[0].desc,in[1].desc,out[0].desc)?0:1;
    }
    int32_t onShapeChange(const PluginTensorDesc *in,int32_t n,const PluginTensorDesc *out,int32_t m) noexcept override {
        return in && out && n==2 && m==1 && dimensions(in[0],in[1],out[0])?0:1;
    }
    int32_t enqueue(const PluginTensorDesc *in,const PluginTensorDesc *out,void const *const *inputs,
                    void *const *outputs,void *,cudaStream_t stream) noexcept override {
        if(!kernel || !inputs || !inputs[0] || !inputs[1] || !outputs || !outputs[0] || onShapeChange(in,2,out,1)) return 1;
        return kernel->launch(inputs[0],inputs[1],outputs[0],unsigned(in[0].dims.d[2]),unsigned(in[0].dims.d[1]),
                unsigned(in[1].dims.d[2]),unsigned(in[1].dims.d[1]),stream)?0:1;
    }
    IPluginV3 *attachToContext(IPluginResourceContext *) noexcept override {return clone();}
    const PluginFieldCollection *getFieldsToSerialize() noexcept override {return &fields;}
};
struct Creator final:IPluginCreatorV3One {
    std::shared_ptr<Kernel> kernel=std::make_shared<Kernel>();
    PluginFieldCollection fields{};
    const char *getPluginName() const noexcept override {return pluginName;}
    const char *getPluginVersion() const noexcept override {return pluginVersion;}
    const char *getPluginNamespace() const noexcept override {return pluginNamespace;}
    const PluginFieldCollection *getFieldNames() noexcept override {return &fields;}
    IPluginV3 *createPlugin(const char *,const PluginFieldCollection *values,TensorRTPhase) noexcept override {
        if(values && values->nbFields) return nullptr;
        return new(std::nothrow) Plugin(kernel);
    }
};
#ifndef LAB_TRT_CONTRACT
struct Logger final:ILogger {
    void log(Severity severity,const char *msg) noexcept override {
        if(severity<=Severity::kWARNING) fprintf(stderr,"TensorRT %s\n",msg);
    }
};
struct Registration {
    Creator creator;
    Registration() {
        if(!getPluginRegistry() || !getPluginRegistry()->registerCreator(creator,pluginNamespace))
            throw std::runtime_error("TensorRT plugin registration");
    }
    ~Registration(){getPluginRegistry()->deregisterCreator(creator);}
};
struct Engine {
    Logger logger;
    Registration registration;
    std::unique_ptr<IRuntime> runtime;
    std::unique_ptr<ICudaEngine> engine;
    std::unique_ptr<IExecutionContext> context;
    bool run(uint64_t a,uint64_t b,uint64_t c,cudaStream_t stream) noexcept {
        return context->setTensorAddress("halfLuma",reinterpret_cast<void*>(a)) &&
               context->setTensorAddress("quarterLuma",reinterpret_cast<void*>(b)) &&
               context->setTensorAddress("disparity",reinterpret_cast<void*>(c)) && context->enqueueV3(stream);
    }
    bool init(int w1,int h1,int w2,int h2,cudaStream_t stream) {
        printf("TensorRT headers %d.%d.%d, runtime %d\n",NV_TENSORRT_MAJOR,NV_TENSORRT_MINOR,NV_TENSORRT_PATCH,getInferLibVersion());
        std::unique_ptr<IBuilder> builder(createInferBuilder(logger));
        if(!builder) return false;
        std::unique_ptr<INetworkDefinition> network(builder->createNetworkV2(0));
        std::unique_ptr<IBuilderConfig> config(builder->createBuilderConfig());
        if(!config || !network) return false;
        config->setMemoryPoolLimit(MemoryPoolType::kWORKSPACE,64ull*1024*1024);
        ITensor *inputs[]={network->addInput("halfLuma",DataType::kFLOAT,Dims3{2,h1,w1}),
                           network->addInput("quarterLuma",DataType::kFLOAT,Dims3{2,h2,w2})};
        if(!inputs[0] || !inputs[1]) return false;
        Plugin layer(registration.creator.kernel);
        auto op=network->addPluginV3(inputs,2,nullptr,0,layer);
        if(!op || !op->getOutput(0)) return false;
        op->getOutput(0)->setName("disparity");
        network->markOutput(*op->getOutput(0));
        std::unique_ptr<IHostMemory> plan(builder->buildSerializedNetwork(*network,*config));
        runtime.reset(createInferRuntime(logger));
        if(!plan || !runtime) return false;
        engine.reset(runtime->deserializeCudaEngine(plan->data(),plan->size()));
        if(!engine || engine->getNbIOTensors()!=3) return false;
        context.reset(engine->createExecutionContext());
        if(!context) return false;
        // A single, untimed initialization on a worker. No synchronization in enqueue.
        const size_t bytes[]={8ull*w1*h1,8ull*w2*h2,16ull*w2*h2};
        CUdeviceptr tmp[3]{};
        bool valid=true;
        for(int i=0;i<3 && valid;++i)
            valid=cuMemAlloc(&tmp[i],bytes[i])==CUDA_SUCCESS && cuMemsetD8Async(tmp[i],0,bytes[i],stream)==CUDA_SUCCESS;
        valid=valid && run(tmp[0],tmp[1],tmp[2],stream);
        valid=cuStreamSynchronize(stream)==CUDA_SUCCESS && valid;
        for(auto p:tmp) if(p) cuMemFree(p);
        return valid;
    }
};
#endif
}
#ifndef LAB_TRT_CONTRACT
extern "C" __declspec(dllexport) void *StereoCreate(unsigned w1,unsigned h1,unsigned w2,unsigned h2,void *stream) {
    try {
        auto e=std::make_unique<Engine>();
        if(!e->init(w1,h1,w2,h2,static_cast<cudaStream_t>(stream))) return nullptr;
        return e.release();
    } catch(...) {return nullptr;}
}
extern "C" __declspec(dllexport) bool StereoEnqueue(void *e,uint64_t a,uint64_t b,uint64_t c,void *stream) {
    return e && static_cast<Engine*>(e)->run(a,b,c,static_cast<cudaStream_t>(stream));
}
extern "C" __declspec(dllexport) void StereoDestroy(void *e) {delete static_cast<Engine*>(e);}
#else
int main() {
    Creator creator;
    std::unique_ptr<IPluginV3> op(creator.createPlugin("test",creator.getFieldNames(),TensorRTPhase::kBUILD));
    assert(op && op->getCapabilityInterface(PluginCapabilityType::kCORE));
    assert(op->getCapabilityInterface(PluginCapabilityType::kBUILD));
    auto runtime=static_cast<IPluginV3OneRuntime*>(op->getCapabilityInterface(PluginCapabilityType::kRUNTIME));
    assert(runtime && !runtime->getFieldsToSerialize()->nbFields);
    std::unique_ptr<IPluginV3> clone(runtime->attachToContext(nullptr));
    assert(clone && clone.get()!=op.get());
    PluginTensorDesc in[2]{},out{};
    in[0].dims=Dims3{2,831,831}; in[1].dims=Dims3{2,416,416}; out.dims=Dims4{2,416,416,2};
    assert(runtime->onShapeChange(in,2,&out,1)==0);
    int dummy[4]{};
    const void *a[]={dummy,dummy+1}; void *b[]={dummy+2};
    auto stream=reinterpret_cast<cudaStream_t>(dummy+3);
    assert(runtime->enqueue(in,&out,a,b,nullptr,stream)==0 && creator.kernel->seen==stream && creator.kernel->calls==1);
    in[0].dims.d[0]=1;
    assert(runtime->enqueue(in,&out,a,b,nullptr,stream)!=0 && creator.kernel->calls==1);
    in[0].dims.d[0]=2; out.type=DataType::kHALF;
    assert(runtime->onShapeChange(in,2,&out,1)!=0);
    puts("PASS IPluginV3 contract with opaque CUDA stubs. Shape, type, clone, stereo, stream and error checks. No engine execution.");
}
#endif
