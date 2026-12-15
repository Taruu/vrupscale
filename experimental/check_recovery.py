"""Exercise GPU budget lockout, unsupported crops and paired optical-flow recovery in the isolated lab."""
import argparse
import csv
import os
from pathlib import Path
import subprocess as sp
import tempfile
import time
from measure import lab,require,steamvr_active

def run(folder,name,arguments,code,expected):
    require(not steamvr_active(),'SteamVR or the desktop controller is active')
    env={k:v for k,v in os.environ.items() if not k.startswith(('VRUPSCALE_','STUB_'))}
    log=folder/(name+'.txt')
    with log.open('wb') as stream:
        process=sp.Popen([lab/'fsr2.exe','--checks','--warmup','0','--frames','16',
                          '--size','2160','--factor','1.30',*arguments],
                         cwd=lab,env=env,stdout=stream,stderr=sp.STDOUT)
        limit=time.monotonic()+90
        try:
            while process.poll() is None:
                try: process.wait(.5)
                except sp.TimeoutExpired:
                    require(not steamvr_active(),'Desktop controller or SteamVR started')
                    require(time.monotonic()<limit,'Lab timeout')
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)
    text=log.read_text(encoding='utf-8',errors='replace')
    require(process.returncode==code and expected in text,f'{name} failed. See {folder.name}/{log.name}')
    if code:
        require('sampling,layout,' not in text,'A failed case was recorded as a successful comparison')
    print('PASS',name,expected,flush=True)
    return text

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--nvof',action='store_true',help='Use active optical flow in a right-eye failure test')
    parser.add_argument('--cuda',action='store_true',help='Repeat the failure test with direct CUDA depth')
    args=parser.parse_args()
    require(not args.cuda or args.nvof,'--cuda requires --nvof')
    require((lab/'fsr2.exe').is_file() and not (lab/'dxgi.dll').exists(),'Use the separate FSR 2 build folder')
    folder=Path(tempfile.mkdtemp(prefix='recovery-',dir=lab))
    print(folder.name,flush=True)
    run(folder,'budget',['--budget-ms','0.0001'],5,'ORIGINAL PAIR. three consecutive measured budget violations')
    for name,args_,reason in (
            ('reference-crop',['--sampling','reference'],'Regional trials use color only'),
            ('hardware-motion-crop',['--motion','nvof-half'],'Regional inputs require local HLSL analysis'),
            ('hardware-depth-crop',['--depth','cuda'],'Regional inputs require local HLSL analysis')):
        run(folder,name,['--region','tracked',*args_],2,reason)
    if args.nvof:
        rows=[]
        for depth in (('hlsl','cuda') if args.cuda else ('hlsl',)):
            text=run(folder,'right-eye-'+depth,['--fail-right-motion','--motion','nvof-half','--depth',depth],0,
                     'PASS simulated right-eye motion error reset both histories and resumed with shader flow')
            row=next(csv.DictReader(text.splitlines()[-2:]))
            require(row['depth_backend']==depth and row['motion']=='shader' and row['motion_failures']=='1'
                    and row['depth_failures']=='0' and row['measured']==row['submitted']=='16'
                    and row['resets']=='2' and float(row['motion_pct'])>15,'Unexpected fallback or missing vectors')
            rows.append(row)
        if args.cuda:
            for k in ('motion_pct','motion_epe','disparity_mae'):
                require(abs(float(rows[0][k])-float(rows[1][k]))<=.01,'Depth interop changed '+k)
            print('PASS restored shader flow after both depth backends')

if __name__=='__main__':
    main()
