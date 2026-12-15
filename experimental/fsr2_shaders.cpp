// Runtime compiler for the small SM5 subset of the community D3D11 port that the
// harness uses. No prebuilt SDK tools and no vendor code in the standard package.
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>
#include <string>
#include <cstdio>
#include <utility>
#include "dx11/shaders/ffx_fsr2_shaders_dx11.h"
using Microsoft::WRL::ComPtr;
namespace {
const wchar_t *names[] = {L"depth_clip",L"reconstruct_previous_depth",L"lock",L"accumulate",
    L"accumulate", L"rcas", L"compute_luminance_pyramid", L"autogen_reactive", L"tcr_autogen"};
static_assert(sizeof(names)/sizeof(names[0])==FFX_FSR2_PASS_COUNT,"unexpected FSR2 pass table");

struct Bindings {
    std::vector<std::pair<UINT,std::string>> info;
    std::vector<const char*> names;
    std::vector<UINT> slots;
    void finish(UINT max) {
        std::sort(info.begin(),info.end());
        for (auto &item:info) {
            if (item.first>=max || item.second.size()>=63) throw std::runtime_error("Invalid FSR2 resource "+item.second+" slot "+std::to_string(item.first)+" limit "+std::to_string(max));
            names.push_back(item.second.c_str());
            slots.push_back(item.first);
        }
    }
};
struct Permutation {
    ComPtr<ID3DBlob> code;
    Bindings uav,srv,cb;
    void build(FfxFsr2Pass pass,UINT flags)
    {
        if (unsigned(pass)>=FFX_FSR2_PASS_COUNT) throw std::runtime_error("Invalid FSR2 pass");
        auto flag=[flags](unsigned bit){return (flags & (1u<<bit)) ? "1" : "0";};
        D3D_SHADER_MACRO defs[]={
            {"FFX_GPU","1"},{"FFX_HLSL","1"},{"FFX_HLSL_5_0","1"},{"SPD_NO_WAVE_OPERATIONS","1"},{"FFX_HALF","0"},
            {"FFX_FSR2_OPTION_UPSAMPLE_SAMPLERS_USE_DATA_HALF","0"},
            {"FFX_FSR2_OPTION_ACCUMULATE_SAMPLERS_USE_DATA_HALF","0"},
            {"FFX_FSR2_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF","1"},
            {"FFX_FSR2_OPTION_POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF","0"},
            {"FFX_FSR2_OPTION_UPSAMPLE_USE_LANCZOS_TYPE","2"},
            {"FFX_FSR2_OPTION_REPROJECT_USE_LANCZOS_TYPE",flag(0)},
            {"FFX_FSR2_OPTION_HDR_COLOR_INPUT",flag(1)},
            {"FFX_FSR2_OPTION_LOW_RESOLUTION_MOTION_VECTORS",flag(2)},
            {"FFX_FSR2_OPTION_JITTERED_MOTION_VECTORS",flag(3)},
            {"FFX_FSR2_OPTION_INVERTED_DEPTH",flag(4)},
            {"FFX_FSR2_OPTION_APPLY_SHARPENING",flag(5)},{nullptr,nullptr}};
        const auto path=std::wstring(L"fsr2/shaders/ffx_fsr2_")+names[pass]+L"_pass.hlsl";
        ComPtr<ID3DBlob> errors;
        HRESULT hr=D3DCompileFromFile(path.c_str(),defs,D3D_COMPILE_STANDARD_FILE_INCLUDE,
            "CS","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);
        if (FAILED(hr)) {
            if (errors) fprintf(stderr,"%s\n",(const char*)errors->GetBufferPointer());
            throw std::runtime_error("Cannot compile FSR2 SM5 permutation");
        }
        ComPtr<ID3D11ShaderReflection> reflection;
        if (FAILED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_ID3D11ShaderReflection,
                              (void**)reflection.GetAddressOf()))) throw std::runtime_error("D3DReflect failed");
        D3D11_SHADER_DESC desc{};
        if (FAILED(reflection->GetDesc(&desc))) throw std::runtime_error("Cannot get shader description");
        for (UINT i=0;i<desc.BoundResources;++i) {
            D3D11_SHADER_INPUT_BIND_DESC b{};
            if (FAILED(reflection->GetResourceBindingDesc(i,&b)) || b.BindCount!=1) throw std::runtime_error("Unexpected binding");
            switch(b.Type) {
                case D3D_SIT_CBUFFER: cb.info.emplace_back(b.BindPoint,b.Name); break;
                case D3D_SIT_SAMPLER: break;
                case D3D_SIT_TEXTURE: case D3D_SIT_STRUCTURED: case D3D_SIT_BYTEADDRESS:
                    srv.info.emplace_back(b.BindPoint,b.Name); break;
                case D3D_SIT_UAV_RWTYPED: case D3D_SIT_UAV_RWSTRUCTURED: case D3D_SIT_UAV_RWBYTEADDRESS:
                    uav.info.emplace_back(b.BindPoint,b.Name); break;
                default: throw std::runtime_error("Unknown FSR2 binding type");
            }
        }
        if (uav.info.size()>FFX_MAX_NUM_UAVS || srv.info.size()>FFX_MAX_NUM_SRVS || cb.info.size()>FFX_MAX_NUM_CONST_BUFFERS)
            throw std::runtime_error("Too many shader bindings");
        uav.finish(D3D11_PS_CS_UAV_REGISTER_COUNT);
        srv.finish(D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT);
        cb.finish(FFX_MAX_NUM_CONST_BUFFERS);
        printf("SM5 pass %u flags %u, %zu bytes, %zu SRVs, %zu UAVs, %zu CBs\n",
               unsigned(pass),flags,code->GetBufferSize(),srv.info.size(),uav.info.size(),cb.info.size());
    }
};
}

extern "C" Fsr2ShaderBlobDX11 fsr2GetPermutationBlobByIndexDX11(FfxFsr2Pass pass, uint32_t options)
{
    // One instance per compiled permutation shared by the two independently owned contexts.
    // The portable experiment always compiles 32-bit SM5 arithmetic, including on RTX.
    const UINT flags=options&63u;
    static std::map<UINT,Permutation> cache;
    auto &p=cache[unsigned(pass)*64+flags];
    if (!p.code) p.build(pass,flags);
    return {(const uint8_t*)p.code->GetBufferPointer(),(uint32_t)p.code->GetBufferSize(),
            (UINT)p.uav.names.size(),(UINT)p.srv.names.size(),(UINT)p.cb.names.size(),
            p.uav.names.data(),p.uav.slots.data(),p.srv.names.data(),p.srv.slots.data(),
            p.cb.names.data(),p.cb.slots.data()};
}

#ifdef CHECK_SHADERS
int main()
{
    try {
        for(int i=0;i<FFX_FSR2_PASS_COUNT;++i)
            fsr2GetPermutationBlobByIndexDX11(FfxFsr2Pass(i),5|(i==FFX_FSR2_PASS_ACCUMULATE_SHARPEN ? 32 : 0));
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr,"%s\n",e.what()); return 1;
    }
}
#endif
