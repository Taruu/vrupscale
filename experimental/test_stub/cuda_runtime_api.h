#pragma once
// Compile-only placeholder for the two opaque types referenced in NvInfer.h.
// This folder is never in the include path of the runtime build.
#if !defined(LAB_TRT_CONTRACT) && !defined(LAB_TRT_SYNTAX)
#error Compile test only
#endif
using cudaStream_t=struct CUstream_st*;
using cudaEvent_t=struct CUevent_st*;
