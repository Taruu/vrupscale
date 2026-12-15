#pragma once
#ifndef LAB_TRT_SYNTAX
#error Syntax-only test. Use CUDA headers for the real build.
#endif
#include "cuda_runtime_api.h"
using CUmodule=struct CUmod_st*;
using CUfunction=struct CUfunc_st*;
using CUdeviceptr=unsigned long long;
constexpr int CUDA_SUCCESS=0;
int cuModuleLoadData(CUmodule*,const void*);
int cuModuleUnload(CUmodule);
int cuModuleGetFunction(CUfunction*,CUmodule,const char*);
int cuLaunchKernel(CUfunction,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,cudaStream_t,void**,void**);
int cuMemAlloc(CUdeviceptr*,size_t);
int cuMemsetD8Async(CUdeviceptr,unsigned char,size_t,cudaStream_t);
int cuMemFree(CUdeviceptr);
int cuStreamSynchronize(cudaStream_t);
