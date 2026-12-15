"""Offline test of trial validation and safe continuation. Uses short WARP draws only."""
import csv
from pathlib import Path
import subprocess as sp
import sys
import tempfile
from measure import lab, root, steamvr_active
from summary import read_group,report

if not __debug__:
    raise RuntimeError('Use Python with assertions enabled')

def trial(args,*extra,expect=''):
    p=sp.run([sys.executable,root/'experimental/measure.py',*args,*extra],cwd=root,
             capture_output=True,text=True,timeout=240)
    if expect:
        assert p.returncode and expect in p.stderr,p.stdout+p.stderr
        return None
    assert p.returncode==0 and 'PASS' in p.stdout,p.stdout+p.stderr
    folder=lab/p.stdout.splitlines()[0]
    assert folder.parent==lab and folder.name.startswith('trials-')
    return folder

def main():
    if steamvr_active(): raise SystemExit('SteamVR active. Skipping the lab.')
    options=['--warp','--size','960','--frames','8','--start-frame','86']
    selection=['comparison','layouts',*options,'--only','hybrid130,fsr2130,partial-sbs']
    original=trial(selection)
    data=(original/'results.csv').read_bytes()
    quality=read_group([original/'results.csv'],'quality',True)
    assert 'Partial functional test' in report(quality,{},{},{},True)
    print('PASS WARP trial parsing, presentation, stereo, scoring and fallback labels')
    branch=Path(tempfile.mkdtemp(dir=lab,prefix='trials-'))
    (branch/'run.txt').write_bytes((original/'run.txt').read_bytes())
    # A kill can leave an uncommitted trailing row. Only checkpointed rows count.
    (branch/'results.csv').write_bytes(data)
    marks=(original/'completed.txt').read_text().splitlines()
    (branch/'completed.txt').write_text('\n'.join(marks[:2])+'\n')
    continued=trial(selection,'--resume',branch.name)
    assert (continued/'resumed.txt').read_text().strip()==branch.name+' 2'
    assert (continued/'partial-sbs-1.txt').is_file() and not (continued/'fsr2130-1.txt').exists()
    assert (branch/'results.csv').read_bytes()==data
    q=read_group([continued/'results.csv'],'quality',True)
    assert len(q)==3 and q['fsr2130']==quality['fsr2130'] and q['hybrid130']==quality['hybrid130']
    done=trial(selection,'--resume',continued.name)
    assert (done/'results.csv').read_bytes()==(continued/'results.csv').read_bytes()
    print('PASS interrupted suite resumed into a fresh directory, completed measurements unchanged')
    trial(selection,'--resume',branch.name,'--warmup','3',expect='Trial settings or inputs changed')
    (branch/'completed.txt').write_text('0'*64+'\n')
    trial(selection,'--resume',branch.name,expect='Incomplete or changed result')
    print('PASS changed options and invalid checksums rejected')
    def bad(test,reason):
        with (original/'results.csv').open(newline='') as stream:
            rows=list(csv.DictReader(stream))
        test(rows)
        path=branch/'rejected.csv'
        with path.open('w',newline='') as stream:
            w=csv.DictWriter(stream,list(rows[0]))
            w.writeheader()
            w.writerows(rows)
        try:
            read_group([path],'quality',True)
        except ValueError as e:
            assert reason in str(e),e
            return
        raise AssertionError(reason)
    bad(lambda x:x.append(x[0]),'repetitions')
    bad(lambda x:x[1].update(total_ms='nan'),'nonfinite')
    bad(lambda x:x[1].update(backend='dlss'),'mismatched backend')
    bad(lambda x:x[1].update(motion_failures='1'),'substitution')
    bad(lambda x:x[1].update(measured='100'),'incomplete counters')
    bad(lambda x:x[1].update(motion_pct='0',motion_epe='-1'),'invalid motion')
    bad(lambda x:x[1].update(valid_pct='0',disparity_mae='-1'),'insufficient stereo matches')
    bad(lambda x:x[1].update(processing_p95='0'),'invalid percentiles')
    bad(lambda x:x[2].update(outside_bad_pct='.001'),'outside error')
    bad(lambda x:x[2].update(analysis_w=x[2]['input_w']),'full-eye regional matching')
    print('PASS rejected duplicate, nonfinite, mislabeled, incomplete and inconsistent trials, missing motion, invalid stereo and incorrect bounds')
    negative=trial(['acceleration','tensorrt',*options,'--allow-fallback','--only',
                    'inputs-cuda,inputs-tensorrt,inputs-nvof-half,inputs-nvof-quarter'])
    with (negative/'results.csv').open(newline='') as f:
        rows=list(csv.DictReader(f))
    assert len(rows)==4 and all(r['depth_backend']=='hlsl' and r['motion']=='shader' and
        int(r['depth_failures'])+int(r['motion_failures'])==1 for r in rows)
    print('PASS non-NVIDIA WARP trials fall back explicitly for CUDA, TensorRT and both NVOFA sizes')

if __name__=='__main__':
    main()

