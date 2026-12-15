"""Build the separate D3D11 image-only test lab. Does not install into SteamVR."""
import argparse, concurrent.futures, os, re, shutil, subprocess as sp
from pathlib import Path
src=Path(__file__).resolve().parent
repo=src.parent
out=repo/'build/experimental'
out.mkdir(exist_ok=True,parents=True)
sdk=repo/'build/sdk'
compiler=repo/'build/toolchain/mingw64/bin'
if compiler.exists():
    os.environ['PATH']=str(compiler)+os.pathsep+os.environ['PATH']
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('backend',choices=['inputs','control','depth','check-geometry','fsr2','dlss','check-dlss','check-fsr2','trt','check-trt'])
p.add_argument('--fsr2',type=Path,default=sdk/'FidelityFX-FSR2-DX11',help='Path to community port source tree')
p.add_argument('--dlss',type=Path,default=sdk/'DLSS',help='Path to licensed NVIDIA DLSS SDK')
p.add_argument('--ngx-lib',type=Path,help='Path to licensed x64 MSVC static NGX library')
p.add_argument('--nvof-dir',type=Path,help='Optional NVIDIA Optical Flow SDK 5.0 D3D11 include directory')
p.add_argument('--cuda',action='store_true',help='Enable the optional CUDA driver StereoBM and TensorRT loader')
p.add_argument('--trt-dir',type=Path,default=sdk/'tensorrt',help='TensorRT 10 include directory')
p.add_argument('--trt-lib',type=Path,help='MSVC x64 nvinfer_10.lib for the optional companion DLL')
p.add_argument('--cuda-path',type=Path,default=os.getenv('CUDA_PATH'),help='CUDA toolkit root for the companion DLL')
args=p.parse_args()
args.trt_dir=args.trt_dir.resolve()
if args.trt_lib: args.trt_lib=args.trt_lib.resolve()
if args.cuda_path: args.cuda_path=args.cuda_path.resolve()
if args.nvof_dir: args.nvof_dir=args.nvof_dir.resolve()
args.fsr2=args.fsr2.resolve()
args.dlss=args.dlss.resolve()
if args.ngx_lib: args.ngx_lib=args.ngx_lib.resolve()
os.chdir(out)
def run(*a):
    sp.run(list(map(str,a)),check=True)
def patch(path,pattern,replacement,expected):
    text=path.read_text(encoding='utf-8-sig')
    s,n=re.subn(pattern,replacement,text,flags=re.M)
    if n!=expected:
        raise ValueError(f'Source differs from tested revision in {path} ({n} != {expected})')
    path.write_text(s,encoding='utf-8',newline='\n')
def copy_if_changed(a,b):
    if not b.exists() or a.read_bytes()!=b.read_bytes():
        shutil.copyfile(a,b)
copy_if_changed(repo/'src/gen/shaders.bin',out/'shaders.bin')
for hlsl in src.glob('*.hlsl'): copy_if_changed(hlsl,out/hlsl.name)
cxx=os.getenv('CXX','g++')
flags=['-std=c++17','-DNOMINMAX','-D_WIN32_WINNT=0x0A00','-O2','-Wall','-Wno-unknown-pragmas',
       '-D__USE_MINGW_ANSI_STDIO=1','-include','cstdint','-include','locale','-include','windows.h']
libs=['-static','-ld3d11','-ld3dcompiler','-ldxguid','-luuid','-lversion']
nvof_msvc=[]
if args.cuda or args.backend.endswith("trt"):
    from stereo_kernel import kernel
    (out/'stereo_ptx.hpp').write_text('#pragma once\ninline constexpr char stereoPtx[]=R"PTX('+kernel()+')PTX";\n',encoding='ascii')
    flags+=['-DLAB_CUDA','-I'+str(out)]
    nvof_msvc+=['/DLAB_CUDA','/I'+str(out)]
if args.nvof_dir:
    if not (args.nvof_dir/'nvOpticalFlowD3D11.h').is_file(): p.error('Missing Optical Flow D3D11 headers')
    flags+=['-DLAB_NVOF','-I'+str(args.nvof_dir)]
    nvof_msvc+=['/DLAB_NVOF','/I'+str(args.nvof_dir)]
files=[]
exe=args.backend+'.exe'
if args.backend=='check-geometry':
    files=[src/'geometry_test.cpp']
elif args.backend=='depth':
    files=[src/'depth_test.cpp']
elif args.backend=='control':
    if args.cuda or args.nvof_dir: p.error('Standard control builds exclude all vendor options')
    flags+=['-DLAB_CONTROL']
elif args.backend.endswith('trt'):
    if not (args.trt_dir/'NvInfer.h').is_file(): p.error('Pass --trt-dir with the TensorRT 10 include folder')
    if args.backend=='trt':
        if not args.cuda_path or not args.trt_lib or not shutil.which('cl'):
            p.error('Use x64 MSVC with --cuda-path and --trt-lib')
        run('cl','/nologo','/std:c++17','/EHsc','/MD','/O2','/LD','/DNOMINMAX',
            '/I'+str(args.cuda_path/'include'),'/I'+str(args.trt_dir),'/I'+str(out),
            src/'stereo_trt.cpp','/Fe:stereobm_trt.dll','/link',args.trt_lib,args.cuda_path/'lib/x64/cuda.lib')
        raise SystemExit(0)
    # This target compiles against the real TensorRT C++ headers but never links to it.
    flags+=['-Wno-deprecated-declarations','-I'+str(src/'test_stub'),'-I'+str(args.trt_dir)]
    files=[src/'stereo_trt.cpp']
    run(cxx,*flags,'-DLAB_TRT_SYNTAX','-fsyntax-only',*files)
    flags+=['-DLAB_TRT_CONTRACT']
elif 'fsr2' in args.backend:
    # 3bcfa119fd2429e5e4b4413143db6b973c8624c3. Work on a private staging copy.
    original=args.fsr2/'src/ffx-fsr2-api'
    api=out/'fsr2'
    if not (original/'dx11/ffx_fsr2_dx11.cpp').is_file(): p.error('Pass --fsr2 with the source checkout')
    shutil.copytree(original,api,dirs_exist_ok=True)
    shutil.copyfile(args.fsr2/'LICENSE.txt',api/'LICENSE.txt')
    dx=api/'dx11/ffx_fsr2_dx11.cpp'
    patch(dx,r'^.*->SetPrivateData\(WKPDID_D3DDebugObjectNameW,.*$','',4)
    patch(dx,r'        FFX_ASSERT\(hr == S_OK\);',r'        if (FAILED(hr)) { delete pipeline; return FFX_ERROR_BACKEND_API_ERROR; }',1)
    patch(dx,r'D3D11_BUFFER_DESC bufDesc;',r'D3D11_BUFFER_DESC bufDesc; bufDesc={};',2)
    patch(api/'ffx_fsr2.cpp',r'^    (patchResourceBindings\(.*\));$',r'    FFX_VALIDATE(\1);',9)
    flags+=['-DFFX_GCC','-DLAB_FSR2','-Ifsr2','-Wno-deprecated-declarations']
    files=[src/'fsr2_shaders.cpp',api/'ffx_fsr2.cpp',api/'ffx_assert.cpp',dx]
    if args.backend=='check-fsr2':
        flags+=['-DCHECK_SHADERS']
    else:
        files+=[src/'fsr2_adapter.cpp']
elif 'dlss' in args.backend:
    inc=args.dlss/'include'
    if not (inc/'nvsdk_ngx_helpers_d3d.h').is_file(): p.error('Pass --dlss with the SDK checkout')
    flags+=['-DLAB_DLSS','-I'+str(inc)]
    files=[src/'dlss_adapter.cpp']
    if args.backend=='check-dlss': files.append(src/'ngx_test.cpp')
    if args.backend=='dlss':
        if not args.ngx_lib or not args.ngx_lib.is_file(): p.error('Pass --ngx-lib for a licensed NVIDIA NGX library')
        if not shutil.which('cl'): p.error('Use the x64 MSVC developer command prompt for NGX')
        run('cl','/nologo','/std:c++17','/EHsc','/MT','/O2','/DNOMINMAX','/DLAB_DLSS',
            '/I'+str(inc),*nvof_msvc,*files,src/'lab.cpp','/Fe:'+exe,'/link',args.ngx_lib,
            'd3d11.lib','d3dcompiler.lib','dxguid.lib','ole32.lib','advapi32.lib','shell32.lib','user32.lib','version.lib')
        raise SystemExit(0)
if not args.backend.startswith('check-') and args.backend!='depth': files+=[src/'lab.cpp']
def compile_object(f):
    obj=out/(args.backend+'-'+f.stem+'.o')
    extra=['-w'] if f.parent!=src else []
    run(cxx,*flags,*extra,'-c',f,'-o',obj)
    return obj
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
    objects=list(pool.map(compile_object,files))
run(cxx,*objects,'-o',exe,*libs)
if args.backend.startswith('check-'): run(out/exe)
print('Built',args.backend,flush=True)
