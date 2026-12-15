"""Reproducible, isolated D3D11 trials. Never launch SteamVR or load a real game."""
import argparse
import csv
import ctypes
from ctypes import wintypes as wt
from dataclasses import dataclass
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
import time

root=Path(__file__).resolve().parents[1]
build=root/'build'
lab=build/'experimental'
controls=('bilinear','fsr','temporal','hybrid')

@dataclass(frozen=True)
class Case:
    name:str
    backend:str='fsr2'
    factor:float=1.30
    sampling:str='withheld'
    layout:str='array'
    aa:bool=False
    region:str='full'
    work:float=.50
    history:str='reset'
    motion:str='shader'
    depth:str='hlsl'
    scene:str='mixed'
    @property
    def control(self):
        return self.backend in controls or self.backend=="passthrough"
    @property
    def exe(self):
        return lab/(('control' if self.control else self.backend)+'.exe')
    def options(self):
        return ['--factor',self.factor,'--sampling',self.sampling,'--layout',self.layout,
                '--region',self.region,'--work',self.work,'--history',self.history,
                '--motion',self.motion,'--depth',self.depth,'--scene',self.scene,
                *(['--control',self.backend] if self.control else []),*(['--aa'] if self.aa else [])]
    def config(self,size,passes=False):
        # Only the standard control process has a private copy of the tested proxy.
        # Test target and gaze fields are recognized by selftest.exe only.
        tracked=int(self.region=='tracked')
        enabled=self.backend!='passthrough'
        mode=self.backend if enabled else 'bilinear'
        patch=int(self.region!='full')
        shift=6./math.floor(size/self.factor+.5)
        return (f'[general]\ngpuTiming={int(passes)}\nstatsIntervalSec=0\nhotkeys=0\n'
                f'[match]\nrequireShared=1\nminWidth=128\nminHeight=128\n'
                f'[upscale]\nenabled={int(enabled)}\nmode={mode}\nupscaleFactor={self.factor:.9f}\n'
                f'sharpness={.3 if self.backend=="fsr" else .2}\npatch={patch}\ndedupeMs=0\n'
                f'testTargetW={size}\ntestTargetH={size}\n'
                f'[temporal]\ntemporalArea={.4 if patch else 1}\ngazeArea=.40\n'
                f'[eyes]\nfollowGaze={tracked}\nprocessingArea={self.work}\n'
                f'projection={-1-shift:.9f} {1-shift:.9f} -1 1 {-1+shift:.9f} {1+shift:.9f} -1 1\n')

def cases(suite):
    if suite=='comparison':
        for factor in (1,1.30,1.50):
            yield Case('native' if factor==1 else f'pass{round(factor*100)}','passthrough',factor)
            for mode in (*controls,'fsr2'):
                yield Case(f'{mode}{round(factor*100)}',mode,factor)
            yield Case(f'known{round(factor*100)}',factor=factor,sampling='reference')
            yield Case(f'zero{round(factor*100)}',factor=factor,sampling='unjittered')
        yield Case('hybrid-zero','hybrid',sampling='unjittered')
        yield Case('fsr-zero','fsr',sampling='unjittered')
        for mode in ('fsr','hybrid','fsr2'):
            yield Case(mode+'-aa',mode,aa=True)
    elif suite=='regional':
        for mode in ('hybrid','fsr'):
            yield Case(mode+'-fixed',mode,region='fixed',work=.4)
        yield Case('fsr-tracked','fsr',region='tracked',work=.4)
        for work in (.4,.5,.6):
            tag=str(round(work*100))
            yield Case('hybrid-tracked'+tag,'hybrid',region='tracked',work=work)
            yield Case('fixed'+tag,region='fixed',work=work)
            for history in ('reset','overlap'):
                yield Case(history+tag,region='tracked',work=work,history=history)
    elif suite=='checker':
        for work in (.4,.5,.6):
            for history in ('reset','overlap'):
                yield Case('checker-'+history+str(round(work*100)),region='tracked',work=work,
                           history=history,sampling='unjittered',scene='checker')
    elif suite=='layouts':
        for layout in ('array','separate','sbs'):
            yield Case('full-'+layout,layout=layout)
            yield Case('partial-'+layout,layout=layout,region='tracked',history='overlap')
    elif suite=='acceleration':
        for b in ('inputs','fsr2'):
            for motion in ('shader','nvof-quarter','nvof-half'):
                yield Case(b+'-'+motion,b,motion=motion)
            yield Case(b+'-cuda',b,depth='cuda')
    elif suite=='tensorrt':
        for b in ('inputs','fsr2'):
            yield Case(b+'-tensorrt',b,depth='tensorrt')
    elif suite=='dlss':
        for sampling in ('reference','withheld','unjittered'):
            yield Case('dlss-'+sampling,'dlss',1.50,sampling)
        yield Case('dlss-aa','dlss',1.50,aa=True)
    elif suite=='portable':
        yield Case('inputs','inputs')
        yield Case('inputs-sbs','inputs',layout='sbs')
        yield Case('inputs-separate','inputs',layout='separate')
    else:
        raise ValueError(suite)

def steamvr_active():
    # A running headset session takes priority over an unattended lab trial.
    # Only process names are inspected. Nothing about other processes is recorded.
    class Process(ctypes.Structure):
        _fields_=[('size',wt.DWORD),('usage',wt.DWORD),('pid',wt.DWORD),
                  ('heap',ctypes.c_size_t),('module',wt.DWORD),('threads',wt.DWORD),
                  ('parent',wt.DWORD),('base',wt.LONG),('flags',wt.DWORD),('name',wt.WCHAR*260)]
    api=ctypes.WinDLL('kernel32',use_last_error=True)
    api.CreateToolhelp32Snapshot.restype=wt.HANDLE
    api.CreateToolhelp32Snapshot.argtypes=[wt.DWORD,wt.DWORD]
    for f in (api.Process32FirstW,api.Process32NextW):
        f.argtypes=[wt.HANDLE,ctypes.POINTER(Process)]
        f.restype=wt.BOOL
    api.CloseHandle.argtypes=[wt.HANDLE]
    handle=api.CreateToolhelp32Snapshot(2,0)
    if handle==wt.HANDLE(-1).value: raise ctypes.WinError(ctypes.get_last_error())
    p=Process()
    p.size=ctypes.sizeof(p)
    try:
        if not api.Process32FirstW(handle,ctypes.byref(p)): raise ctypes.WinError(ctypes.get_last_error())
        while True:
            if p.name.lower() in ('vrcompositor.exe','vrserver.exe','vrmonitor.exe','vrupscale.exe'): return True
            if not api.Process32NextW(handle,ctypes.byref(p)):
                if ctypes.get_last_error()!=18: raise ctypes.WinError(ctypes.get_last_error())
                return False
    finally:
        api.CloseHandle(handle)

def require(condition,message):
    if not condition: raise ValueError(message)

def execute(case,rep,args,folder):
    label=case.name+'-'+str(rep)
    if steamvr_active(): raise SystemExit('SteamVR or the desktop controller is active. Lab left idle.')
    env={k:v for k,v in os.environ.items() if not k.startswith(('VRUPSCALE_','STUB_'))}
    exe=case.exe
    if case.control:
        sub=folder/label
        sub.mkdir()
        shutil.copyfile(exe,sub/'selftest.exe')
        shutil.copyfile(build/'dxgi.dll',sub/'dxgi.dll')
        exe=sub/'selftest.exe'
        ini=sub/'vrupscale.ini'
        ini.write_text(case.config(args.size,args.passes),encoding='ascii')
        env.update(VRUPSCALE_INI=str(ini),VRUPSCALE_LOG=str(sub/'compositor.log'),
                   VRUPSCALE_FORCE='1',LOCALAPPDATA=str(sub))
    command=[exe,'--checks','--size',args.size,'--warmup',args.warmup,
             '--start-frame',args.start_frame,'--score-every',args.score_every,
             '--seconds',args.seconds,'--frames',args.frames,*case.options()]
    if args.warp: command.append('--warp')
    if args.passes: command.append('--passes')
    log=folder/(label+'.txt')
    with log.open('wb') as stream:
        process=sp.Popen(list(map(str,command)),cwd=lab,env=env,stdout=stream,stderr=sp.STDOUT)
        limit=time.monotonic()+max(120,args.seconds*2+90,args.frames//15+90)
        try:
            while process.poll() is None:
                try: process.wait(1)
                except sp.TimeoutExpired:
                    if steamvr_active(): raise SystemExit('SteamVR or the desktop controller started. Stopping only the lab trial.')
                    if time.monotonic()>limit: raise TimeoutError(label)
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(15)
    lines=log.read_text(errors='replace').splitlines()
    if process.returncode:
        print('\n'.join(row for row in lines[-7:] if not row.startswith('sampling,')),flush=True)
        raise RuntimeError(f'{label} failed, code {process.returncode}')
    adapter=next(row for row in lines if row.startswith('Adapter '))
    require('PASS state restored' in '\n'.join(lines),'Missing graphics checks')
    first=next(i for i,row in enumerate(lines) if row.startswith('sampling,'))
    row=next(csv.DictReader(lines[first:first+2]))
    require(None not in row and None not in row.values(),'Malformed CSV row')
    f=lambda k:float(row[k])
    require(all(math.isfinite(f(k)) for k in row if k not in
                ('sampling','layout','motion','depth_backend','region','history','scene')),'Nonfinite number')
    if not args.warp:
        require(f('submitted')*.95<=f('measured')<=f('submitted') and f('total_p95')>0,'Missing GPU samples')
        require(f('submitted')==f('measured')+f('disjoint')+f('lost'),'Incorrect sample accounting')
        for prefix in ('processing','total'):
            require(0<f(prefix+'_ms')<=f(prefix+'_p95')<=f(prefix+'_p99'),'Invalid time distribution')
        require(0<f('submitted_hz') and 0<=f('cpu_game_submit_ms')<=f('cpu_frame_submit_ms')<=f('cpu_frame_submit_p95'),
                'Missing CPU timings')
        if args.seconds:
            require(args.seconds-.1<=f('seconds')<=args.seconds+1,'Unexpected measured duration')
        else:
            require(f('submitted')==args.frames,'Missing submitted frames')
    require(row['sampling']==case.sampling and row['layout']==case.layout and row['region']==case.region
            and row['history']==case.history and row['scene']==case.scene and int(row['aa'])==int(case.aa),'Case differs from request')
    require(f('input_w')==math.floor(args.size/case.factor+.5) and f('target_w')==args.size,'Unexpected geometry')
    if not case.control and case.sampling!='reference':
        fallback=(row['motion']!=case.motion or row['depth_backend']!=case.depth or f('depth_failures')!=0 or f('motion_failures')!=0)
        if fallback and not args.allow_fallback:
            raise ValueError(f'{label} used {row["motion"]}/{row["depth_backend"]} instead of the requested backends')
    if case.backend!='inputs':
        require(f('psnr')>0 and f('linear_psnr')>0 and f('stereo_residual_db')>0,'Missing ground truth result')
        if not args.seconds and args.frames>3 and args.score_every==1:
            require(f('temporal_residual_db')>0,'Missing consecutive scores')
        if case.backend in ('bilinear','passthrough'):
            require(abs(f('psnr')-f('linear_psnr'))<.2,'Presentation differs from independently sampled source')
    if case.region!='full' and not (case.control and case.region=='tracked'):
        require(f('outside_bad_pct')==0,'Unexpected difference outside selected region')
    if case.control:
        # Stage 6 in the control process contains the proxy and final draw.
        # Its internal memory and work rectangles are measured in the standard suite.
        for k in ('fixed_fallback_pairs','analysis_w','analysis_h','work_w','work_h','resets','overlap_pct','shifts','hard_shifts','losses','locked',
                  'pyramid_ms','stereo_ms','motion_ms','convert_ms','compose_ms','cache_ms','present_ms'):
            row[k]='-1'
        if case.region=='tracked':
            for k in ('region_psnr','region_linear_psnr','seam_psnr','outside_bad_pct','stable_db','stable_n',*(f'shift_{i}' for i in range(9)),*(f'shift_n{i}' for i in range(9))):
                row[k]='-1'
    if not case.control and case.region=='tracked' and int(row['locked']):
        print(f'{label} tracking rejected. Fixed center used for {row["fixed_fallback_pairs"]} pairs.',flush=True)
    if case.backend=='inputs':
        for k in ('both_ms','compose_ms','cache_ms','present_ms'): row[k]='-1'
    if args.passes:
        j=next(i for i,row in enumerate(lines) if row.startswith('timed_updates,'))
        detail=next(csv.DictReader(lines[j:j+2]))
        require(int(detail['timed_updates'])>0 and float(detail['output_ms'])>0,'Missing standard pass timing')
        row.update({'sample_'+k:v for k,v in detail.items()})
    return dict(case=case.name,rep=rep,backend=case.backend,factor=case.factor,
                requested_motion=case.motion,requested_depth=case.depth,warmup=args.warmup,
                score_every=args.score_every,start_frame=args.start_frame,adapter=adapter,**row)

def fingerprint(a,selections):
    # A resumed trial must use identical binaries, runtime shader sources, runner
    # and options. Include the community backend's dynamically compiled headers.
    inputs={c.exe for c in selections}|{lab/'shaders.bin',*lab.glob('*.hlsl')}
    if any(c.control for c in selections): inputs.add(build/'dxgi.dll')
    if any(c.backend=='dlss' for c in selections): inputs.update(lab.glob('nvngx*.dll'))
    if any(c.depth=='tensorrt' for c in selections) and (lab/'stereobm_trt.dll').is_file():
        inputs.add(lab/'stereobm_trt.dll')
    recipe={k:v for k,v in vars(a).items() if k not in ('resume','list','only')}
    recipe['cases']=[c.name for c in selections]
    data=['recipe '+json.dumps(recipe,sort_keys=True,separators=(',',':')),
          'runner '+hashlib.sha256(Path(__file__).read_bytes()).hexdigest()]
    for path in sorted(inputs):
        data.append(path.name+' '+hashlib.sha256(path.read_bytes()).hexdigest())
    if any(c.backend=='fsr2' for c in selections):
        source=lab/'fsr2'/'shaders'
        files=sorted(p for p in source.rglob('*') if p.is_file())
        require(bool(files),'Missing FSR 2 runtime shader source')
        digest=hashlib.sha256()
        for p in files:
            digest.update(p.relative_to(source).as_posix().encode()+b'\0'+hashlib.sha256(p.read_bytes()).digest())
        data.append('FSR2-shaders '+digest.hexdigest())
    return '\n'.join(data)+'\n'

def sequence(selections,repeats):
    for rep in range(1,repeats+1):
        start=((rep-1)*max(1,len(selections)//3))%len(selections)
        for c in selections[start:]+selections[:start]:
            yield c,rep

def row_digest(row):
    canonical=json.dumps({k:str(v) for k,v in row.items()},sort_keys=True,separators=(',',':'))
    return hashlib.sha256(canonical.encode()).hexdigest()

def verified_prefix(folder,proof,order):
    if folder is None: return []
    require(folder.resolve().parent==lab.resolve() and folder.name.startswith('trials-') and folder.is_dir(),
            'Choose a previous trials-* folder in build/experimental')
    saved=(folder/'run.txt').read_text(encoding='utf-8')
    require(saved.split('\n',1)[1]==proof,'Trial settings or inputs changed. Start a fresh run.')
    checks=(folder/'completed.txt').read_text(encoding='ascii').splitlines()
    result=[]
    with (folder/'results.csv').open(encoding='utf-8',newline='') as fp:
        rows=csv.DictReader(fp)
        for i,check in enumerate(checks):
            require(i<len(order),'Too many recorded trials')
            case,rep=order[i]
            row=next(rows,None)
            require(row and row['case']==case.name and int(row['rep'])==rep and row_digest(row)==check,
                    f'Incomplete or changed result at trial {i+1}')
            result.append(row)
    return result

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('suites',nargs='+',choices=['comparison','regional','checker','layouts','acceleration','tensorrt','dlss','portable'])
    parser.add_argument('--seconds',type=int,default=0,help='Timed run, e.g. 60. Otherwise use --frames')
    parser.add_argument('--frames',type=int,default=360)
    parser.add_argument('--repeats',type=int)
    parser.add_argument('--warmup',type=int)
    parser.add_argument('--score-every',type=int)
    parser.add_argument('--size',type=int,default=2160)
    parser.add_argument('--start-frame',type=int,default=0)
    parser.add_argument('--only',default='',help='Comma separated case names')
    parser.add_argument('--passes',action='store_true',help='Collect diagnostic temporal timings in a separate trial')
    parser.add_argument('--warp',action='store_true',help='Short software smoke test only')
    parser.add_argument('--allow-fallback',action='store_true',help='Treat explicit fallback as a functional test')
    parser.add_argument('--resume',type=Path,help='Resume from an earlier trials-* directory with the same options')
    parser.add_argument('--list',action='store_true')
    a=parser.parse_args()
    if a.warp and (a.seconds or a.frames>10 or a.size>1024):
        parser.error('Use --warp with --size 960 --frames 8 for functional checks')
    if a.warmup is None: a.warmup=180 if a.seconds else (2 if a.warp else 24)
    if a.score_every is None: a.score_every=29 if a.seconds else 1
    if a.repeats is None: a.repeats=3 if a.seconds else 1
    if not (0<=a.seconds<=600 and 0<=a.warmup<=1000 and a.score_every>0 and
            1<=a.frames<=100000 and 1<=a.repeats<=100 and 256<=a.size<=8192 and 0<=a.start_frame<=100000):
        parser.error('Invalid geometry or sample count')
    selections=[c for suite in a.suites for c in cases(suite)]
    if a.only:
        requested=set(a.only.split(','))
        selections=[c for c in selections if c.name in requested]
        if {c.name for c in selections}!=requested: parser.error('Unknown case for the selected suites')
    if len({c.name for c in selections})!=len(selections): parser.error('Duplicate case')
    if a.passes and any(c.backend not in ('hybrid','temporal') for c in selections):
        parser.error('Use --only to select only temporal/Hybrid controls')
    if a.list:
        for c in selections: print(c.name,c.backend,*c.options())
        return
    if os.name!='nt': parser.error('Use Windows x64')
    if (lab/'dxgi.dll').exists(): parser.error('Keep dxgi.dll outside the vendor lab directory')
    if steamvr_active(): parser.error('SteamVR or the desktop controller is active. No tests started.')
    proof=fingerprint(a,selections)
    order=list(sequence(selections,a.repeats))
    resume=a.resume
    if resume and resume.parent==Path('.'): resume=lab/resume
    completed=verified_prefix(resume,proof,order)
    folder=Path(tempfile.mkdtemp(dir=lab,prefix='trials-'))
    print(folder.name,flush=True)
    # Construct a reproducible command without recording absolute paths.
    args=[*a.suites,'--seconds',a.seconds,'--frames',a.frames,'--repeats',a.repeats,
          '--warmup',a.warmup,'--score-every',a.score_every,'--size',a.size,'--start-frame',a.start_frame]
    if a.only: args.extend(('--only',','.join(c.name for c in selections)))
    if a.passes: args.append('--passes')
    if a.warp: args.append('--warp')
    if a.allow_fallback: args.append('--allow-fallback')
    command='python experimental/measure.py '+' '.join(map(str,args))
    (folder/'run.txt').write_text(command+'\n'+proof,encoding='utf-8',newline='\n')
    if completed:
        print(f'Reusing {len(completed)} verified trials. The previous directory is unchanged.',flush=True)
        (folder/'resumed.txt').write_text(f'{resume.name} {len(completed)}\n',encoding='utf-8')
    with (folder/'results.csv').open('w',newline='',encoding='utf-8') as result, \
         (folder/'completed.txt').open('w',encoding='ascii') as records:
        writer=None
        adapter=None
        for n,(c,rep) in enumerate(order,1):
            row=completed[n-1] if n<=len(completed) else execute(c,rep,a,folder)
            if writer is None:
                writer=csv.DictWriter(result,list(row))
                writer.writeheader()
                adapter=row['adapter']
            require(row['adapter']==adapter,'Device or driver changed during the suite')
            writer.writerow(row)
            result.flush()
            records.write(row_digest(row)+'\n')
            records.flush()
            if n>len(completed):
                print(f'{n}/{len(order)} {c.name} rep {rep} {row["measured"]} samples '
                      f'P95 {row["total_p95"]} ms, PSNR {row["psnr"]} dB, {row["motion"]}/{row["depth_backend"]}',flush=True)
        print(f'PASS {len(order)} trials',flush=True)

if __name__=='__main__':
    main()
