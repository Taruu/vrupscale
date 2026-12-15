"""Check recorded stereo lab results and write a Markdown comparison. No SDK required."""
from pathlib import Path
from statistics import median
import argparse
import csv
import math
import re
import sys
from measure import cases

PRIMARY=('comparison','regional','checker','layouts','acceleration')
TIMED=('comparison','regional','acceleration')
PASS_CASES=('hybrid130','hybrid-fixed','hybrid-tracked40','hybrid-tracked50','hybrid-tracked60')
SUITES={suite:{case.name:case for case in cases(suite)}
        for suite in (*PRIMARY,'tensorrt','dlss','portable')}
ALL={key:case for suite in SUITES.values() for key,case in suite.items()}
STRINGS={'case','backend','adapter','requested_motion','requested_depth','sampling',
         'layout','motion','depth_backend','region','history','scene'}

def require(test,reason):
    if not test:
        raise ValueError(reason)

def read_group(paths,kind,smoke=False):
    """Output rows keyed by case. Keep diagnostic timings and fallback runs separate."""
    groups={}
    timed=kind in ('timings','passes')
    for path in paths:
        with path.open(newline='',encoding='utf-8-sig') as file:
            table=csv.DictReader(file)
            require(table.fieldnames and len(set(table.fieldnames))==len(table.fieldnames),'Invalid header')
            for i,r in enumerate(table,2):
                label=f'{path.name} line {i}'
                def check(ok,why):
                    require(ok,f'{label} {why}')
                check(None not in r and all(r.values()),'malformed row')
                name=r['case']
                check(name in ALL,'unrecognized trial')
                c=ALL[name]
                check(bool('sample_timed_updates' in r)==(kind=='passes'),'wrong timing mode')
                check(re.fullmatch(r'Adapter [^|\r\n<>]{1,160}',r['adapter']),'invalid adapter')
                for k,v in r.items():
                    if k not in STRINGS:
                        r[k]=float(v)
                        check(math.isfinite(r[k]),'nonfinite '+k)
                for k in ('backend','factor','sampling','layout','scene','region','history','aa'):
                    check(r[k]==getattr(c,k),'mismatched '+k)
                check((r['requested_motion'],r['requested_depth'])==(c.motion,c.depth),'wrong selection')
                if c.control:
                    expected=('none','none')
                elif c.sampling=='reference':
                    expected=('reference','reference')
                else:
                    expected=(c.motion,c.depth)
                if kind=='fallback':
                    check(c.depth=='tensorrt' and r['depth_failures']==1 and r['depth_backend']=='hlsl'
                          and r['motion']=='shader','missing explicit negative test')
                else:
                    check((r['motion'],r['depth_backend'])==expected and r['depth_failures']==r['motion_failures']==0,
                          'substitution or failure in comparison')
                check(r['target_w']==r['target_h'] and
                      r['input_w']==r['input_h']==math.floor(r['target_w']/c.factor+.5),'bad dimensions')
                n=r['measured']
                check(0<n<=r['submitted'] and n+r['lost']+r['disjoint']==r['submitted'],'incomplete counters')
                check(0<=r['over_72hz']<=r['over_90hz']<=n,'budget counts')
                check(r['lab_bytes']>0 and r['seconds']>0,'empty trial')
                for p in ('processing','total'):
                    check(0<=r[p+'_ms']<=r[p+'_p95']<=r[p+'_p99'],'invalid percentiles')
                for k in ('ms','p95','p99'):
                    check(r['processing_'+k]<=r['total_'+k],'processing exceeds frame')
                if c.backend!='inputs':
                    check(r['psnr']>0 and r['linear_psnr']>0 and r['stereo_residual_db']>0 and r['scored_pixels']>0,
                          'missing scores')
                    if c.backend in ('bilinear','passthrough'):
                        check(abs(r['psnr']-r['linear_psnr'])<.2,'bilinear cross-check')
                    if kind=='quality':
                        check(r['temporal_residual_db']>0,'missing consecutive frames')
                    if c.region!='full' and not (c.control and c.region=='tracked'):
                        check(r['outside_bad_pct']==0 and min(r['seam_psnr'],r['region_psnr'])>0,'patch or outside error')
                if not c.control:
                    check(0<=r['valid_pct']<=100 and 0<=r['motion_pct']<=100,'bad validity')
                    # The moving scene requires usable vectors after depth preparation.
                    # Identical matches alone cannot detect a clobbered motion constant buffer.
                    if c.scene=='mixed':
                        check(r['valid_pct']>=35 and 0<=r['disparity_mae']<=3,'insufficient stereo matches')
                        if n>2:
                            check(r['motion_pct']>=15 and 0<=r['motion_epe']<=4,'missing or invalid motion')
                        if c.sampling=='reference':
                            check(r['valid_pct']>=99.9 and r['disparity_mae']<=.03,'incorrect reference geometry')
                    if c.region!='full':
                        check(r['work_w']<=r['analysis_w']<r['input_w'] and
                              r['work_h']<=r['analysis_h']<r['input_h'],'full-eye regional matching')
                        check(r['patch_w']==r['patch_h']==16*math.ceil((c.work*r['target_w']-.0001)/16),'patch size')
                    if c.region=='tracked' and not smoke:
                        check(r['shifts']>0 and ((r['locked']==1 and r['fixed_fallback_pairs']>0)
                              or (r['locked']==0 and r['losses'] and r['hard_shifts'])),'tracking script incomplete')
                if c.backend!='inputs' and not (c.control and c.region=='tracked'):
                    counts=sum(r['shift_n'+str(j)] for j in range(9))+r['stable_n']
                    check(0<counts<=n,'invalid number of quality samples')
                    if kind=='quality':
                        check(counts==n,'missing per-frame scores')
                if not smoke:
                    check('Microsoft Basic Render' not in r['adapter'] and r['target_w']==2160 and
                          r['start_frame']==0 and n>=.95*r['submitted'],'unexpected device, size or sample loss')
                    if timed:
                        check(59.9<=r['seconds']<=61 and r['warmup']==180 and r['score_every']==29,
                              'timed trials need 60 seconds after warm-up')
                    elif kind=='quality':
                        check(r['score_every']==1 and r['warmup']==24 and r['submitted']==360,
                              'quality trials need 360 scored frames after warm-up')
                if kind=='passes':
                    check(c.backend in ('hybrid','temporal') and min(r['sample_output_ms'],
                          r['sample_history_copy_ms'],r['sample_timed_updates'])>0,'empty instrumented trial')
                groups.setdefault(name,[]).append(r)
    for name,rows in groups.items():
        reps=sorted(r['rep'] for r in rows)
        require(reps==list(range(1,1+len(rows))),name+' repetitions missing or duplicated')
        if not smoke:
            require(len(rows)==(3 if timed else 1),name+' unexpected repetitions')
    if paths and not smoke:
        required={'quality':{n for s in PRIMARY for n in SUITES[s]},
                  'timings':{n for s in TIMED for n in SUITES[s]},
                  'passes':set(PASS_CASES),'fallback':set(SUITES['tensorrt'])}[kind]
        require(required<=groups.keys(),f'{kind} missing cases {sorted(required-groups.keys())}')
    return groups

def mid(rows,key):
    return median(r[key] for r in rows)

def value(v,places=2):
    if v<0:
        return '—'
    return f'{v:.{places}f}'

def included(groups,suite):
    return [k for k in SUITES[suite] if k in groups]

def state(r):
    if r['locked']>0:
        return 'center fallback'
    if r['region']=='tracked':
        return 'moving'
    return r['region']

def recovery(row):
    # Descriptive only. Give two successive bins within 0.5 dB of the
    # long-dwell mean. This cannot establish recovery on a specific jump.
    if row['locked'] or row['stable_n']<2:
        return '—'
    for i in range(8):
        if all(row['shift_n'+str(j)]>=2 and abs(row['shift_'+str(j)]-row['stable_db'])<=.5
               for j in (i,i+1)):
            return str(i)
    return 'unresolved'


def report(q,t,p,f,smoke=False):
    lines=[]
    def text(*items):
        lines.extend(items)
        lines.append('')
    def table(labels,records):
        lines.append('| '+' | '.join(labels)+' |')
        lines.append('|---'+'|---:'*(len(labels)-1)+'|')
        for record in records:
            require(len(record)==len(labels),'wrong table width')
            lines.append('| '+' | '.join(map(str,record))+' |')
        lines.append('')
    def total(group,key):
        return int(sum(r[key] for run in group.values() for r in run))
    all_rows=[r for group in (q,t,p,f) for rows in group.values() for r in rows]
    adapters={r['adapter'] for r in all_rows}
    require(len(adapters)==1,'Keep adapter and driver fixed')
    target={r['target_w'] for r in all_rows}
    require(len(target)==1,'Keep output size fixed')
    side=int(next(iter(target)))
    text('# Stereo lab · image-only D3D11 trials')
    if smoke:
        text('**Partial functional test.** Timing and image scores from this run cannot support a performance or quality decision.')
    text(f'{next(iter(adapters))[8:]}. Output {side} × {side} per eye. These measurements cover an isolated renderer. No game, headset, SteamVR compositor or encoder participated.')
    if not smoke:
        text('**Keep FSR 2 in the lab.** The known-input control supplies synthetic motion, depth and jitter. Only the withheld and unjittered variants represent image-only inputs. More detail in [experimental setup](../EXPERIMENTS.md).')
        if 'dlss-withheld' not in q:
            text('DLSS SR has a mock interface test only. Runtime, model, frame cost and image quality remain unverified. A mock dispatch contributes no rows.')
        if 'inputs-tensorrt' not in q:
            text('TensorRT has no engine measurement. The engine is optional and its operator contract is tested separately. The direct CUDA experiment uses the same block matcher without an engine.')
        def delta(a,b,k):
            return mid(q[a],k)-mid(q[b],k)
        text('## Decisions and matched differences')
        text(f"At 1.30× the image-only FSR 2 result scored {mid(q['fsr2130'],'psnr'):.2f} dB for the whole image. The known-input SDK control scored {mid(q['known130'],'psnr'):.2f} dB, Hybrid {mid(q['hybrid130'],'psnr'):.2f} dB and FSR 1 {mid(q['fsr130'],'psnr'):.2f} dB. The same FSR 2 trial differed from Hybrid by {delta('fsr2130','hybrid130','glyph_db'):+.2f} dB on UI and {delta('fsr2130','hybrid130','trail_db'):+.2f} dB behind moving objects.")
        text(f"With no source jitter at 1.30×, FSR 2 scored {mid(q['zero130'],'psnr'):.2f} dB and Hybrid {mid(q['hybrid-zero'],'psnr'):.2f} dB. With four source samples and withheld jitter, FSR 2 scored {mid(q['fsr2-aa'],'psnr'):.2f} dB and Hybrid {mid(q['hybrid-aa'],'psnr'):.2f} dB. These controls use the same scene and input resolution.")
        if t:
            text(f"At 1.30× the median whole-frame P95 was {mid(t['fsr2130'],'total_p95'):.3f} ms for image-only FSR 2, {mid(t['hybrid130'],'total_p95'):.3f} ms for Hybrid and {mid(t['fsr130'],'total_p95'):.3f} ms for FSR 1. Native passthrough took {mid(t['native'],'total_p95'):.3f} ms at P95. The lab scene is deliberately inexpensive to render. Use the separate [standard benchmark](../BENCHMARKS.md) to compare a heavier synthetic pixel workload.")
        text('The table subtracts the named control from image-only FSR 2 on the same jittered source. Positive dB means lower error. Positive milliseconds mean slower execution. Only repeated timing trials contribute to the last column.')
        comparisons=[]
        for scale in ('100','130','150'):
            a='fsr2'+scale
            for b in ('known'+scale,'bilinear'+scale,'fsr'+scale,'hybrid'+scale):
                diff=f"{mid(t[a],'total_p95')-mid(t[b],'total_p95'):+.3f}" if a in t and b in t else '—'
                comparisons.append((a,b,*(f'{delta(a,b,k):+.2f}' for k in ('psnr','trail_db','glyph_db','stereo_residual_db')),diff))
        table(('FSR 2','Control','Image dB','Trail dB','UI dB','Stereo dB','P95 ms'),comparisons)
        text('The reference gap combines the effects of missing sampling offsets, depth and motion. The matched zero-offset cases below isolate a source with no jitter. The scores do not resolve subjective legibility, comfort or streamed image quality.')
    text('## Image quality')
    text(f'{sum(map(len,q.values()))} trials, {total(q,"measured"):,} of {total(q,"submitted"):,} pairs measured. Reconstruction and passthrough trials score presented pairs against a separate high-resolution render. Input-only trials score depth and motion. Scores are in dB. Higher is better. A dash means unavailable.')
    text('The numeric suffix 100, 130 or 150 is the scale times 100. In the native and reduced passthrough controls, a disabled standard proxy leaves the final sampling to the common presentation draw. These trials require zero texture replacements and zero reconstruction jobs. `known` uses analytical inputs, `zero` has no jitter, and `aa` uses four source samples. `fsr` denotes FSR 1 and `fsr2` denotes FSR 2.2.1. The FSR 1 and Hybrid controls run the standard proxy in a private process. Full controls process both entire eyes. Region controls use a 40% visible patch.')
    fields=('psnr','linear_psnr','foreground_psnr','trail_db','glyph_db','stereo_residual_db','temporal_residual_db')
    table(('Trial','Input','Sampling','Image','Bilinear','Object','Trail','UI','Stereo','Temporal'),
          ((name,int(rows[0]['input_w']),rows[0]['sampling'],*(value(mid(rows,k)) for k in fields))
           for name,rows in q.items() if rows[0]['backend']!='inputs' and rows[0]['scene']=='mixed'))
    text('The object and trailing scores use the moving silhouette and the background exposed after it moved. UI covers the digit panels. Stereo measures the residual between corresponding eyes after accounting for the reference. Temporal measures changes in consecutive luminance errors. The test samples a grid in each eye and reads back aggregate counters only.')
    regional=included(q,'regional')+included(q,'checker')
    if regional:
        text('## Patch and tracking')
        text('Extents are in pixels per eye. Work is low-resolution input, SDK is the padded output, and analysis includes search margins. Memory counts explicit lab allocations including the renderer, output and scoring resources. It omits opaque SDK or driver storage. Internal proxy resources are excluded, so control memory is omitted. Outside counts differences from the original bilinear sample above 0.012 per channel.')
        def size(r,key):
            if r[key+'_w']<0:
                return '—'
            return f"{int(r[key+'_w'])}×{int(r[key+'_h'])}"
        def region_rows():
            for n in regional:
                r=q[n][0]
                yield (n,state(r),size(r,'work'),size(r,'patch') if not ALL[n].control else '—',size(r,'analysis'),
                       value(r['lab_bytes']/2**20,1) if not ALL[n].control else '—',
                       *(value(r[k]) for k in ('region_psnr','region_linear_psnr','seam_psnr','outside_bad_pct')))
        table(('Trial','Placement','Work','SDK','Analysis','MiB','Patch dB','Linear dB','Edge dB','Outside %'),region_rows())
        tracked=[n for n in regional if ALL[n].region=='tracked' and not ALL[n].control]
        if tracked:
            text('### Moving work windows')
            rejected=[n for n in tracked if q[n][0]['locked']>0]
            if rejected:
                text('**Tracking rejected for '+', '.join(rejected)+'.** The trial exceeded the reset limit. Its fixed-center frames remain in the data. Use the other rows to assess sustained tracking.')
            text('Fixed FSR 1 uses the exact center of the image. Hybrid and FSR 2 use the tile-aligned work-window placement. Their measured edges follow those separate placements. At a 2160-pixel target with a 40% region, the two origins differ by eight pixels on each axis.')
            text('The shift count includes large jumps. Resets, loss events and fixed-center fallback counts include warm-up. Overlap is the mean of the lesser per-eye overlap for each movement. A switch to fixed center after excessive resets rejects the moving trial, including its timing as evidence for sustained tracking.')
            table(('Trial','Shifts','Large','Resets','Loss events','Fixed pairs','Overlap %','Shift samples','Stable samples'),
                  ((n,*(value(q[n][0][k],0) for k in ('shifts','hard_shifts','resets','losses','fixed_fallback_pairs')),
                    value(q[n][0]['overlap_pct'],1),int(q[n][0]['shift_n0']),int(q[n][0]['stable_n'])) for n in tracked))
            text('Patch PSNR grouped by real frame age since the latest work-window movement. Age 0 is the first frame at the new origin. Stable pools ages ≥9. Return is the first age whose score and next score are within 0.5 dB of that pooled level with at least two observations per bin. This descriptive comparison mixes jumps, drifts and scene content. It cannot certify private history validity. Locked trials have no return estimate.')
            table(('Trial',*map(str,range(9)),'Stable','Return'),
                  ((n,*(value(q[n][0]['shift_'+str(i)]) for i in range(9)),
                    value(q[n][0]['stable_db']),recovery(q[n][0])) for n in tracked))
            text('The checker uses a stationary image with scripted movement. Review the reset and overlap results together. A lower time on a centered fallback cannot qualify a moving crop. The standard proxy latches gaze by wall time, so script-relative local scores are omitted for tracked controls.')
    accel=included(q,'acceleration')+included(q,'tensorrt')
    if accel:
        text('## Stereo and motion inputs')
        text('A stereo search starts at one quarter of input width and height. Disparity mean absolute error and flow endpoint error use valid pixels in original input pixels, with individual errors capped at 32. Bad counts the fraction of valid disparities more than two pixels off. Coverage matters because a stricter confidence test can lower error by rejecting pixels. The two NVIDIA flow variants use separate hardware sessions for each eye.')
        def stereo_row(n):
            r=q[n][0]
            vals=[100-r['valid_pct'],r['disparity_mae'],r['foreground_disparity_mae'],
                  r['bad2_pct'],r['motion_pct'],r['motion_epe'],r['lab_bytes']/2**20]
            return (n,r['depth_backend'],r['motion'],*(value(v,3) for v in vals))
        table(('Trial','Depth','Flow','Invalid %','Error px','Object px','Bad %','Flow coverage %','Flow px','MiB'),
              (stereo_row(n) for n in accel))
        if all(n in q for n in ('fsr2-shader','fsr2-nvof-quarter','fsr2-nvof-half')):
            order=['fsr2-shader','fsr2-nvof-quarter','fsr2-nvof-half']
            errors=', '.join(value(mid(q[n],'motion_epe'),3) for n in order)
            text(f'Motion errors were {errors} input pixels for shader flow, quarter-size optical flow and half-size optical flow respectively. Each figure uses only accepted vectors.')
            if all(n in t for n in order):
                costs=', '.join(value(mid(t[n],'total_p95'),3) for n in order)
                text(f'The corresponding FSR 2 whole-frame P95 times were {costs} ms. The flow stage duration alone does not capture work on other GPU engines or scheduling effects.')
        if 'inputs-cuda' in q and 'inputs-shader' in q:
            text('### Direct CUDA compared with HLSL')
            text('Each difference subtracts the matching HLSL case from CUDA. Lower is better for error, invalid pixels and elapsed time. The stereo interval includes buffer packing, cross-API ownership transfers, matcher execution and unpacking. Times require repeated trials.')
            def compare_cuda():
                for base in ('inputs','fsr2'):
                    direct=base+'-cuda'
                    portable=base+'-shader'
                    if direct not in q or portable not in q: continue
                    a,b=q[direct][0],q[portable][0]
                    yield (base,f"{a['disparity_mae']-b['disparity_mae']:+.4f}",
                           f"{b['valid_pct']-a['valid_pct']:+.3f}",f"{a['motion_pct']-b['motion_pct']:+.3f}",
                           f"{a['motion_epe']-b['motion_epe']:+.4f}",f"{(a['lab_bytes']-b['lab_bytes'])/2**20:+.2f}",
                           *(f'{mid(t[direct],key)-mid(t[portable],key):+.4f}' if direct in t and portable in t else '—'
                             for key in ('stereo_ms','processing_p95','total_p95')))
            table(('Workload','MAE px','Invalid pp','Flow coverage pp','Flow error px','MiB','Stereo ms','Processing P95 ms','Total P95 ms'),compare_cuda())
            text('Both depth methods should preserve the subsequent motion estimate. The coverage columns use percentage points. An early CUDA test had valid disparity but no usable shader motion. The lab now restores the motion constants after the depth pass and rejects a moving trial with insufficient motion coverage.')
        if f:
            text('### Explicit missing-runtime checks')
            text('These negative tests requested TensorRT. Both eyes used the portable matcher. These rows are excluded from all engine and timing comparisons.')
            table(('Trial','Effective depth','Failures','Measured pairs'),
                  ((n,r[0]['depth_backend'],int(r[0]['depth_failures']),int(r[0]['measured'])) for n,r in f.items()))
    if t:
        text('## Repeated GPU timings')
        text(f'{sum(map(len,t.values()))} runs, {total(t,"measured"):,} of {total(t,"submitted"):,} pairs measured. Each trial runs three times for 60 seconds after 180 warm-up pairs. The harness targets 90 submissions per second. It samples quality every 29th pair after the timed draw. All time columns use milliseconds and report the median of the per-run statistic. Crossings sum measured intervals over 11.11 ms and 13.89 ms.')
        text('The scene workload differs from the [standard suite](../BENCHMARKS.md). Processing includes submission copies through both presentation draws. Input-only cases stop after input preparation. Whole-frame timestamps include the synthetic renderer. They exclude scoring, reference rendering and CPU pacing. These GPU intervals do not establish game FPS, compositor reprojection, motion-to-photon latency or headset deadlines.')
        text('Native saving uses the median total compared with native passthrough. Negative values indicate additional GPU cost. Input-only cases have no presentation and cannot be compared against that baseline.')
        def times():
            for n,rs in t.items():
                legal={state(r) for r in rs}
                label='mixed fallback' if len(legal)>1 else legal.pop()
                saving='—'
                if 'native' in t and ALL[n].backend!='inputs' and not ALL[n].aa and ALL[n].sampling=='withheld':
                    saving=f"{100*(1-mid(rs,'total_ms')/mid(t['native'],'total_ms')):+.1f}%"
                yield (n,label,*(value(mid(rs,k),3) for k in ('game_ms','processing_ms','processing_p95',
                       'total_ms','total_p95','total_p99')),saving,
                       f"{sum(int(r['over_90hz']) for r in rs)} / {sum(int(r['over_72hz']) for r in rs)}")
        table(('Trial','Placement','Scene','Processing','Proc P95','Total','P95','P99','Native saving','Over 90 / 72 Hz'),times())
        text('### GPU stages')
        text('Independent stage medians need not sum to the enclosing median. SDK time covers both eyes. For standard controls the paired eye draws include proxy processing and presentation. The shared-resource copy is separate. For CUDA, stereo includes interoperation and conversion. Fixed patches do not require the tracking cache.')
        keys=('copy_ms','pyramid_ms','stereo_ms','motion_ms','convert_ms','both_ms','compose_ms','cache_ms','present_ms')
        table(('Trial','Copy','Pyramid','Stereo','Flow','Convert','Both eyes','Compose','Cache','Draw'),
              ((n,*(value(mid(rs,k),4) for k in keys)) for n,rs in t.items()))
        text('### CPU submission')
        text('These CPU times measure wall time issuing commands through the final GPU timestamp. API and driver waits may be included. Explicit flush, state validation, scoring and rate limiting follow this interval. Synchronization cost is unavailable separately.')
        table(('Trial','Scene','Frame','Frame P95','Submitted/s'),
              ((n,*(value(mid(rs,k),4) for k in ('cpu_game_submit_ms','cpu_frame_submit_ms',
               'cpu_frame_submit_p95','submitted_hz'))) for n,rs in t.items()))
    if p:
        text('## Separate Hybrid instrumentation')
        text('This run enables developer pass timers. Each time is the median across runs of the mean sampled update cost in milliseconds. Output includes final sharpening and any compatibility composition. History includes pyramid history and, when tracking, the previous luminance cache. Instrumented timings are kept separate from normal performance trials.')
        stages=('luma_decide','pyramid','search','lk','global','refine','accumulate','output','history_copy')
        table(('Trial','Samples','Luma','Pyramid','Search','Local','Global','Refine','Accumulate','Output','History'),
              ((n,int(sum(r['sample_timed_updates'] for r in rs)),*(value(mid(rs,'sample_'+s+'_ms'),4)
               for s in stages)) for n,rs in p.items()))
    text('## Scope')
    text('These synthetic observations cannot validate compressed output, binocular comfort, changing real viewports, physical gaze tracking or live driver behavior. Keep the standard controller and optional SDK programs separate for [headset debugging](../HARDWARE.md).')
    return '\n'.join(lines)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ('quality','timings','passes','fallback'):
        parser.add_argument('--'+key,type=Path,action='append',default=[],required=key=='quality')
    parser.add_argument('--smoke',action='store_true',help='Allow partial functional records for parser tests')
    parser.add_argument('--report',type=Path)
    a=parser.parse_args()
    groups=[read_group(getattr(a,k),k,a.smoke) for k in ('quality','timings','passes','fallback')]
    result=report(*groups,a.smoke)
    if a.report:
        a.report.write_text(result,encoding='utf-8',newline='\n')
    else:
        sys.stdout.reconfigure(encoding='utf-8')
        print(result)
    print('PASS validated',sum(len(rs) for d in groups for rs in d.values()),'trial records',file=sys.stderr)

if __name__=='__main__':
    main()

