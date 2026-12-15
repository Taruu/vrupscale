"""Summarize matched standard timing and Hybrid quality runs. Reads only saved CSVs."""
from pathlib import Path
import argparse, csv, io, sys, itertools, math
from statistics import median

if not __debug__: raise RuntimeError('Run the report with Python assertions enabled')
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('upstream',type=Path)
p.add_argument('fork',type=Path)
p.add_argument('sweep',type=Path)
p.add_argument('--seconds',type=int,default=60)
p.add_argument('--repeats',type=int,default=3)
p.add_argument('--report',type=Path,help='Save a full markdown report instead of just printing tables')
args=p.parse_args()
def load(path):
    with path.open(newline='') as f: return list(csv.DictReader(f))
def scenarios(path):
    groups={}
    for row in load(path):
        assert int(row['target'])==2160 and int(row['seconds'])==args.seconds
        assert int(row['valid'])>=.9*int(row['frames']) and int(row['valid'])>0
        assert float(row['total_median'])<=float(row['total_p95'])<=float(row['total_p99'])
        assert 0<float(row['eyes_median'])<=float(row['eyes_p95'])<=float(row['eyes_p99'])
        assert 0<float(row['game_median'])<=float(row['game_p95'])
        assert 0<float(row['copy_median'])<=float(row['copy_p95'])
        assert abs(float(row['simulated_fps'])*args.seconds-int(row['frames']))<=1
        name=row['case']
        expected=(1527 if name.endswith('Pixels50') else 1807 if name.endswith('Pixels70') else
                  2160 if name=='native' or name.endswith('100') else 1440 if name.endswith('150') else 1662)
        assert int(row['input'])==expected,name
        assert all(math.isfinite(float(v)) for k,v in row.items() if k!='case')
        assert 0<=int(row['over_72hz'])<=int(row['over_90hz'])<=int(row['valid'])<=int(row['frames'])
        assert int(row['iterations'])>0 and float(row['total_median'])>0
        groups.setdefault(row['case'],[]).append(row)
    for name,rows in groups.items():
        assert sorted(int(r['rep']) for r in rows)==list(range(1,args.repeats+1)),name
        assert len({(r['input'],r['iterations']) for r in rows})==1
    return groups
base,fork=scenarios(args.upstream),scenarios(args.fork)
controls={'native','pass130','pass150'}|{name+s for name in ('bilinear','fsr','temporal') for s in ('100','130','150')}
extra={'hybrid100','hybrid130','hybrid150','fsrFull','hybridFull','fsrFixed','hybridFixed','fsrTracked',
       'hybrid40','hybrid50','hybrid60','fsrPixels50','fsrPixels70','trackedPixels50','trackedPixels70'}
assert set(base)==controls and set(fork)==controls|extra
assert len({r['iterations'] for table in (base,fork) for rows in table.values() for r in rows})==1
for name,rows in fork.items():
    passthrough=name=='native' or name.startswith('pass')
    temporal=name.startswith(('temporal','hybrid','tracked'))
    patch=name.endswith(('Fixed','Tracked')) or name.startswith('tracked') or name in ('hybrid40','hybrid50','hybrid60')
    for r in rows:
        n=int(r['frames'])*2
        assert int(r['new_eye_updates'])==(n if temporal else 0),name
        assert int(r['temporal_jobs'])==(n if temporal else 0),name
        assert int(r['spatial_jobs'])==(n if not temporal and not passthrough else 0),name
        assert int(r['compositions'])==(n if patch else 0),name
quality=load(args.sweep)
assert len(quality)==84
assert all(math.isfinite(float(v)) for row in quality for k,v in row.items() if k!='method')
def chosen(scale,area,method):
    return next(r for r in quality if (r['factor'],r['area'],r['method'])==(scale,area,method) and
                (method!='hybrid' or (r['moving'],r['tolerance'])==('0.00','0.75')))
def difference(scale,key,area='0.60'):
    return float(chosen(scale,area,'hybrid')[key])-float(chosen(scale,area,'fsr')[key])
def mid(rows,key): return median(float(r[key]) for r in rows)
def count(rows,key): return sum(int(r[key]) for r in rows)
def all_count(table,key): return sum(count(rows,key) for rows in table.values())
if args.report:
    stream=io.StringIO()
    sys.stdout=stream
    native=mid(fork['native'],'total_median')
    def key_stat(name):
        t=mid(fork[name],'total_median')
        return f'{t:.3f} ms ({100*(1-t/native):.1f}% below native)'
    print(f"""# Standard build · RTX 3080 software results

**Keep FSR 1 as the default.** On this synthetic scene native passthrough took {native:.3f} ms for both eyes. FSR 1 at 1.30× took {key_stat('fsr130')}. At 1.50× it took {key_stat('fsr150')}. These are the total GPU costs of this specific workload, including the game simulation, copy and presentation.

Hybrid remains opt-in. The tuned preset reduced trailing error on the two reduced-resolution fixtures. At native size the FSR 1 control was more stable and left fewer trails. At 1.30× the 90 Hz interval exceedance counts were {count(fork['hybrid130'],'over_90hz')} for Hybrid and {count(fork['fsr130'],'over_90hz')} for FSR 1. At 1.50× they were {count(fork['hybrid150'],'over_90hz')} and {count(fork['fsr150'],'over_90hz')}. These counts vary across trials. Headset presentation, encoding and user comfort still require the [hardware checks](HARDWARE.md).

## Method

- Windows x64, GeForce RTX 3080, driver 32.0.16.2101 (621.01), D3D11 immediate context. The packaged regressions separately exercise deferred command lists.
- The upstream control uses unmodified [0.6.7 at 85d758a](https://github.com/Zakhazerd/vrupscale/tree/85d758aed199e8a4f799ce47dcdc18c0f6e0aca2). Its own packaged tests passed 193 immediate and 195 deferred checks. The same timing workload was run with the upstream and preview DLLs, in separate rounds.
- A fixed {fork['native'][0]['iterations']}-iteration synthetic pixel workload draws two eyes. A texture-array copy simulates submission. Two compositor draws consume the real proxy at a 2160 × 2160 target per eye. At 1.30× rounding 1662 × 1.30 can give the upstream proxy 2161 pixels before the common final draw. The fork uses the explicit target. The target stays fixed even for reduced passthrough.
- Each case gets 2 seconds of warm-up and {args.repeats} × {args.seconds} seconds of measurements at a nominal 90 Hz. The order rotates across repetitions. Valid frames totaled {all_count(base,'valid'):,} / {all_count(base,'frames'):,} upstream and {all_count(fork,'valid'):,} / {all_count(fork,'frames'):,} in the fork. The timing loop checks updates and exclusive dispatch counts.
- Each time column shows the median of the per-run statistic in milliseconds. Whole-frame totals come from enclosing timestamps. Individual medians need not sum to the total. The eye column includes reconstruction, any composition and presentation of both eyes. Over-budget columns sum measured frames exceeding 11.11 ms or 13.89 ms. These are synthetic GPU intervals. Runtime frame misses, reprojection, game FPS, CPU simulation, encoder cost and motion-to-photon latency are unavailable.
- The timings include normal desktop scheduling, variable clocks and background CPU activity, including builds and short software-renderer checks during the fork pass. The long GPU suites ran sequentially. Even identical game workload stages can change across runs. Compare eye-draw times and total percentiles together. Small deltas alone do not establish a performance improvement over upstream.
- Numeric suffixes 100, 130 and 150 denote native, 1.30× and 1.50×. The ordinary controls use a 60% central region. The timing fixture sets FSR 1 sharpness to 0.30 and Temporal and Hybrid to 0.20. The legacy Temporal profile preset retains its original sharpness. Full, Fixed and tracked variants at 1.30× respectively use whole-eye processing, a 40% center patch and a moving 40% patch. Hybrid 40, 50 and 60 vary the tracked work extent. Pixels50 and Pixels70 select a fraction of original pixels, independently of patch size.
- Patch mode fills the entire proxy once. Outside the visible region it samples the original input directly. All times include this cost. The tracked fixture uses a private gaze simulator. The geometry is synthetic and there is no verified two-texture streamer path.
""")
print('## Synthetic GPU results\n')
print('| Case | Input | Game | Copy | Eye draws | Total | P95 | P99 | Native saving | Over 90 / 72 Hz |')
print('|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|')
native=mid(fork['native'],'total_median')
for name,rows in fork.items():
    timings=[mid(rows,k) for k in ('game_median','copy_median','eyes_median','total_median','total_p95','total_p99')]
    saving=(1-timings[3]/native)*100
    print('|',name,'|',rows[0]['input'],'|',' | '.join(f'{v:.3f}' for v in timings),'|',f'{saving:+.1f}% |',
          f"{count(rows,'over_90hz')} / {count(rows,'over_72hz')} |")
print('\n## Matched controls\n')
print('| Case | Upstream total | Fork total | Upstream P95 | Fork P95 | Upstream over 90 Hz | Fork over 90 Hz |')
print('|---|---:|---:|---:|---:|---:|---:|')
for name,rows in base.items():
    other=fork[name]
    assert all(rows[0][key]==other[0][key] for key in ('input','iterations','target'))
    print('|',name,'|',' | '.join(f'{mid(r,k):.3f}' for k in ('total_median','total_p95') for r in (rows,other)),'|',
          count(rows,'over_90hz'),'|',count(other,'over_90hz'),'|')
if args.report:
    print('\n## Repeatability at the default scale\n')
    print('Each row below covers one repetition. Ranges across runs help identify changes in clock or scheduling conditions. Times include the two eyes and are in milliseconds.\n')
    print('| Case | Run | Scene median | Copy median | Eye median | Total median | P95 | P99 | Over 90 Hz |')
    print('|---|---:|---:|---:|---:|---:|---:|---:|---:|')
    for name in ('native','pass130','bilinear130','fsr130','temporal130','hybrid130','fsrFixed','fsrTracked','hybrid50'):
        for r in fork[name]:
            timing=('game_median','copy_median','eyes_median','total_median','total_p95','total_p99')
            print('|',name,'|',r['rep'],'|',' | '.join(f'{float(r[k]):.3f}' for k in timing),'|',r['over_90hz'],'|')
    print('\n## Submission and both-eye timing\n')
    print('CPU values cover the harness submitting graphics commands. GPU work may overlap CPU execution. Synchronization and compositor wait time are unavailable. The final column is the paced harness submission rate.\n')
    print('| Case | CPU game median | CPU frame P95 | GPU eyes P95 | GPU eyes P99 | Submitted/s |')
    print('|---|---:|---:|---:|---:|---:|')
    for name,group in fork.items():
        fields=('cpu_game_submit_median','cpu_frame_submit_p95','eyes_p95','eyes_p99','simulated_fps')
        print('|',name,'|',' | '.join(f'{mid(group,k):.4f}' for k in fields),'|')
print('\n## Hybrid sweep\n')
if args.report:
    print(f"""A separate 24-frame sequence uses 400 × 440 input per eye, two eyes and eight warm-up frames. Each scale and region has a matched FSR 1 control, original Temporal and twelve Hybrid settings. RCAS stays at 0.20 for all methods. FXAA and Sharp history are off. Each candidate starts with fresh history.

All scores are in dB. Higher is better. Stationary detail uses the fine grating. Stability measures changes in left-eye background error after compensating camera motion. Trail measures error in the previous eight positions of the moving object, excluding its current neighborhood. These proxies cannot establish headset legibility or binocular comfort.

The table shows only the controls and selected Hybrid values. Moving objects 0 and tolerance 0.75 gave the lowest trailing error among Hybrid candidates in all six groups. At 60% area the measured stability and trail differences against FSR 1 were {difference('1.30','stability_db'):+.2f} and {difference('1.30','trail_db'):+.2f} dB at 1.30×, {difference('1.50','stability_db'):+.2f} and {difference('1.50','trail_db'):+.2f} dB at 1.50×, and {difference('1.00','stability_db'):+.2f} and {difference('1.00','trail_db'):+.2f} dB at native. Check the full grid in the source distribution before changing the preset.
""")
print('| Scale | Area | Method | Stationary detail | Stability | Trail | Moving object | Full image |')
print('|---|---|---|---:|---:|---:|---:|---:|')
rows=quality
for scale in ('1.00','1.30','1.50'):
    for area in ('0.60','1.00'):
        group=[r for r in rows if (r['factor'],r['area'])==(scale,area)]
        assert len(group)==14
        candidates=[r for r in group if r['method']=='hybrid']
        assert {(r['moving'],r['tolerance']) for r in candidates}==set(itertools.product(('0.00','0.35','0.70','1.00'),('0.75','1.00','1.50')))
        assert sorted(r['method'] for r in group if r['method']!='hybrid')==['fsr','temporal']
        choice=next(r for r in candidates if (r['moving'],r['tolerance'])==('0.00','0.75'))
        if args.report: assert float(choice['trail_db'])>=max(float(r['trail_db']) for r in candidates)-.0001
        for r in group:
            if r['method']=='hybrid' and (r['moving'],r['tolerance'])!=('0.00','0.75'): continue
            print('|',scale,'|',area,'|',r['method'],'|',
                  ' | '.join(f'{float(r[k]):.2f}' for k in ('grating_db','stability_db','trail_db','object_db','whole_db')),'|')

if args.report:
    print("""
## Evidence

The source archive includes the raw timelines, Hybrid sweep, test logs and an example diagnostic export under `docs/results`. The example uses a stub OpenVR runtime. It is unrelated to real SteamVR settings. See [BUILD.md](BUILD.md) for reproduction and [EXPERIMENTS.md](EXPERIMENTS.md) for the separate synthetic stereo lab.""")
    sys.stdout=sys.__stdout__
    args.report.write_text(stream.getvalue(),encoding='utf-8',newline='\n')
    print(f'Validated {len(base)} upstream, {len(fork)} fork cases, {len(rows)} quality measurements')
