"""Use invented records in temporary folders. No hardware evidence is created."""
import csv
import math
from pathlib import Path
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import hardware_trials as hw

if not __debug__: raise RuntimeError('Test assertions must be enabled')

def test():
    with tempfile.TemporaryDirectory() as work:
        d=Path(work)
        for k,n in [('quick',12),('standard',45),('patch',51)]:
            p=d/(k+'.csv')
            assert hw.template(p,k)==n
            assert hw.review(p)[1]==1
            try: hw.template(p,k)
            except FileExistsError: pass
            else: raise AssertionError('Template should never overwrite a file')
            with p.open(encoding='utf-8-sig',newline='') as f:
                rows=list(csv.DictReader(f))
            assert len({(r['case'],r['rep']) for r in rows})==n
            assert len({r['case'] for r in rows[::n//3]})==3
            for r in rows:
                dims=str(round(2160*math.sqrt(float(r['pixel_pct'])/100)))
                for key in hw.identity: r[key]='fixture'
                r.update(date='synthetic',refresh_hz='90',warmup_s='5',duration_s='60',
                         total_median_ms='5' if r['case']=='native' else '4',
                         total_p95_ms='6',total_p99_ms='7',missed='0',reprojected='0')
                for e in ('l','r'):
                    r['original_'+e]=r['output_'+e]='2160x2160'
                    r['input_'+e]=dims+'x'+dims
                for field in hw.visual: r[field]='yes'
            def check(data,code,phrase):
                t=d/'fixture.csv'
                with t.open('w',encoding='utf-8',newline='') as f:
                    out=csv.DictWriter(f,hw.fields)
                    out.writeheader()
                    out.writerows(data)
                try: result,rc=hw.review(t)
                except ValueError as exc:
                    result,rc=[str(exc)],2
                assert code==rc and phrase in '\n'.join(result),(k,phrase,result)
            check(rows,0,'+20.0%')
            check(rows[1:],1,'controls are needed')
            check(rows[:-1],1,'of 3 repetitions')
            check(rows+[rows[0]],2,'Repeated case')
            for key,v,code,reason in (
                ('stereo_ok','no',1,'failed stereo_ok'),('restore_ok','N/A',1,'missing restore_ok'),
                ('missed','N/A',1,'unavailable'),('missed','2',1,'more runtime misses'),
                ('input_r','100x200',1,'differs from the intended scale'),
                ('input_l','n/a',2,'width x height'),('scene','different',2,'conditions changed'),
                ('codec','different',2,'conditions changed'),('duration_s','59',2,'60-second'),
                ('total_p99_ms','1',2,'inconsistent'),('total_p95_ms','NaN',2,'Invalid numeric'),
                ('region','different',2,'Configuration changed'),('missed','1.2',2,'frame counts')):
                check([rows[0],dict(rows[1],**{key:v}),*rows[2:]],code,reason)
            print(f'PASS {k} template, blank and duplicate checks, three paired runs and invalid-record tests')
        print('PASS no SteamVR calls, all example measurements were temporary fixtures')

if __name__=='__main__': test()
