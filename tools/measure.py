"""Synthetic D3D11 tests. Run each GPU workload alone. Only private files under build/ are changed."""
import argparse, csv, hashlib, io, os, shutil, subprocess as sp, tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
build = root/'build'
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument('suite',choices=('bench','sweep','regression'))
ap.add_argument('--dll',type=Path,default=build/'dxgi.dll')
ap.add_argument('--upstream',action='store_true',help='Use only controls common to both DLLs')
ap.add_argument('--seconds',type=int,default=60)
ap.add_argument('--repeats',type=int,default=3)
ap.add_argument('--iterations',type=int,default=1024)
ap.add_argument('--filter',default='')
args=ap.parse_args()
assert args.seconds>0 and args.repeats>0 and args.iterations>0
out=Path(tempfile.mkdtemp(prefix=args.suite+'-',dir=build))
print(out.name,flush=True)
env={k:v for k,v in os.environ.items() if not k.startswith('VRUPSCALE_')}
env.update(VRUPSCALE_FORCE="1",LOCALAPPDATA=str(out))
dll=args.dll.resolve()
for src in (build/'selftest.exe',dll):
    shutil.copyfile(src,out/('selftest.exe' if src.suffix=='.exe' else 'dxgi.dll'))
    print(src.name,hashlib.sha256(src.read_bytes()).hexdigest(),flush=True)
def run(name,**settings):
    path=out/(name+'.txt')
    with path.open('w') as log:
        proc=sp.run([out/'selftest.exe'],cwd=out,env=env|settings|dict(VRUPSCALE_LOG=str(out/(name+'.log'))),
                    stdout=log,stderr=sp.STDOUT)
    lines=path.read_text(errors='replace').splitlines()
    if proc.returncode:
        print('\n'.join(lines[-4:]),flush=True)
        raise SystemExit(f'{name} failed with {proc.returncode}')
    print(name,lines[-1],flush=True)
    return lines

if args.suite=='regression':
    for mode in ('immediate','deferred'):
        rows=run(mode,VRUPSCALE_TEST_DEFERRED=str(int(mode=='deferred')))
        assert '0 failed' in rows[-1]
elif args.suite=='sweep':
    header=None
    with (out/'hybrid-sweep.csv').open('w',newline='') as f:
        for factor in ('1.30','1.50','1.00'):
            rows=run('sweep-'+factor,VRUPSCALE_TEST_ONLY='sweep',VRUPSCALE_TEST_FACTOR=factor)
            if not header:
                header=next(row for row in rows if row.startswith('factor,'))
                print(header,file=f)
            for row in rows:
                if row.startswith('1.') and row.count(',')==header.count(','): print(row,file=f)
else:
    controls='native,bilinear100,fsr100,temporal100,pass130,bilinear130,fsr130,temporal130,pass150,bilinear150,fsr150,temporal150'
    selected=args.filter or (controls if args.upstream else '')
    if args.upstream and not set(selected.split(',')).issubset(controls.split(',')):
        ap.error("Unsupported upstream case")
    rows=run('timeline',VRUPSCALE_BENCH_SECONDS=str(args.seconds), VRUPSCALE_BENCH_REPS=str(args.repeats),
             VRUPSCALE_BENCH_ITERATIONS=str(args.iterations),VRUPSCALE_BENCH_FILTER=selected)
    start=next(i for i,row in enumerate(rows) if row.startswith('case,'))
    result='\n'.join(rows[start:])+'\n'
    records=list(csv.DictReader(io.StringIO(result)))
    names=set(selected.split(',')) if selected else set(r['case'] for r in records)
    assert names and len(records)==len(names)*args.repeats
    assert {(r['case'],int(r['rep'])) for r in records}=={(n,i+1) for n in names for i in range(args.repeats)}
    assert all(int(r['valid'])>=.9*int(r['frames']) and float(r['total_p95'])>0 for r in records)
    (out/'timeline.csv').write_text(result,newline='')
