"""Inspect a local VRUpscale Next export without extracting files or contacting SteamVR."""
import argparse
from collections import Counter, defaultdict
import csv
import io
import json
import math
from pathlib import Path
import re
import sys
import zipfile

MODES=('temporal','fsr','bilinear','hybrid','fsr2','dlss','passthrough')
STAGES=('luma and decision','pyramid','search','Lucas-Kanade','global fit','refine',
        'accumulate','output','history copy')
EYE=re.compile(r'(\d{1,5})x(\d{1,5})->(\d{1,5})x(\d{1,5}) visible (\d{1,5})x(\d{1,5}) work (\d{1,5})x(\d{1,5})')
HEAD='tick,profile,requested,active,left_w,left_h,right_w,right_h,spatial_jobs,temporal_jobs,samples,batch_median_ms,batch_p95_ms,batch_p99_ms,compositions,resets,drops'
MEMBERS={'README.txt','status.txt','controller.txt','frames.jsonl','performance.csv'}

PAUSES={
    'stale_compositor':'Compositor telemetry stopped.',
    'external_edit':'An independent resolution edit was preserved.',
    'invalid_target':'Check the SteamVR target and the supported 20–500% global range.',
    'controller_disconnected':'The controller connection was interrupted.',
    'mirror_open':'Close SteamVR VR View before measuring the headset stream.',
    'missing_pair':'Fresh input could not be established for both eyes.',
    'asymmetric_eyes':'The original eye dimensions differ.',
    'scene_changed':'The active scene changed before the request.',
    'request_failed':'SteamVR did not confirm the requested settings.',
    'settings_changed':'The requested settings no longer match.',
    'unverified_dimensions':'The game did not maintain the requested dimensions.',
    'recovery_pending':'Resolution restoration needs a retry.',
}

def number(x):
    if x is None or x=='N/A': return None
    if isinstance(x,str) and not re.fullmatch(r'-?\d{1,16}(?:\.\d{1,8})?',x): raise ValueError('invalid metric')
    if type(x) not in (str,int,float) or not math.isfinite(float(x)):
        raise ValueError('invalid metric')
    return float(x)

def structured(data):
    fields={}
    for line in data.splitlines():
        field,ok,value=line.partition('=')
        if field in ('texture','stream'): continue
        if not ok or field in fields: raise ValueError('invalid status field')
        fields[field]=value
    return fields

def percentile(values,p):
    return sorted(values)[math.ceil(len(values)*p/100)-1]

def review(path,require_stereo=False,require_trace=False,require_reduction=False,require_patch=False):
    lines=[]
    warnings=[]
    require_stereo |= require_reduction or require_patch
    require_trace |= require_patch
    with zipfile.ZipFile(path) as z:
        names=set(z.namelist())
        if len(names)!=len(z.infolist()) or names-MEMBERS or MEMBERS-{'controller.txt'}-names:
            raise ValueError('unexpected report files')
        for member in z.infolist():
            if member.file_size>(18*1024*1024 if member.filename in ('frames.jsonl','performance.csv') else 65536):
                raise ValueError('report exceeds the supported size')
        status=structured(z.read('status.txt').decode('utf-8'))
        control=structured(z.read('controller.txt').decode('ascii')) if 'controller.txt' in names else {}
        lines.append('VRUpscale Next diagnostic summary')
        if status.get('connected') not in ('0','1'): raise ValueError('missing connection state')
        connected=status.get('connected')=='1'
        if connected:
            active=status.get('active')
            requested=status.get('requested')
            if active not in MODES or requested not in MODES: raise ValueError('unexpected mode')
            lines.append(f'Snapshot requested {requested}, active {active}.')
            if active!=requested and requested in ('dlss','fsr2') and active=='fsr':
                lines.append('The standard build selected FSR 1 for an unavailable SDK.')
            if status.get('hooks')!='1': warnings.append('Compositor interception was inactive.')
            if status.get('mixedEyes')!='0': warnings.append('The proxy reported mixed eye histories.')
            for key,summary in [('logDrops','Dropped log records'),('lostDecisions','Dropped GPU records')]:
                n=number(status.get(key))
                if n: warnings.append(f'{summary} {int(n)}.')
            count=number(status.get('bothEyeSamples'))
            ms=[number(status.get(k)) for k in ('bothEyeMs','bothEyeP95Ms','bothEyeP99Ms')]
            if count and all(x is not None and x>=0 for x in ms):
                if count<0 or ms!=sorted(ms): warnings.append('Inconsistent paired timing statistics.')
                lines.append('Both eyes, median / P95 / P99   ' + ' / '.join(f'{x:.3f}' for x in ms)+f' ms ({int(count)} samples).')
            else: lines.append('Both-eye GPU timing unavailable.')
        else:
            lines.append('No live compositor at export.')
            if require_stereo: warnings.append('A connected snapshot is required.')
        if control.get('paused')=='1':
            reason=control.get('pauseReason','none')
            warnings.append(PAUSES.get(reason,'The controller paused this profile.'))
            for i,label in enumerate(('Left','Right')):
                last=control.get(f'observed{i}','')
                if re.fullmatch(r'[1-9]\d{0,4}x[1-9]\d{0,4}',last):
                    lines.append(f'{label} last input before pause {last}.')
        if control.get('bypass')=='1': lines.append('Bypass was selected at export.')
        live=control.get('liveRender')=='1'
        if live and control.get('profileEnabled')=='1':
            base=number(control.get('baseScale'))
            applied=number(control.get('appliedScale'))
            if base is not None and applied is not None and .2<=applied<=5 and applied<base<=10:
                lines.append(f'Live SteamVR request changed global scale from {base*100:.1f}% to {applied*100:.1f}%.')
                if 'matchingContent' not in control:
                    lines.append('No matching game input was reported.')
            else:
                lines.append('Live SteamVR request selected. No active scale change confirmed.')
            lines.append('This mode cannot verify reduction in both eyes.')
        for field,label in (('estimatedInput','Estimated input'),('matchingContent','Matching picture'),
                            ('originalSizeInput','Original-size input still visible'),('gameTexture','Game texture'),
                            ('workingImage','Working image'),('fsrBuffer','FSR buffer')):
            if field not in control: continue
            dims=re.fullmatch(r'([1-9]\d{0,4})x([1-9]\d{0,4})',control[field])
            if not dims or max(map(int,dims.groups()))>16384: raise ValueError('invalid render dimensions')
            lines.append(f'{label} {dims.group()}.')
        if not live and control.get('automatic')=='1' and control.get('profileEnabled')=='1':
            verified=control.get('verified')=='1'
            lines.append('Automatic reduction '+('verified by the controller.' if verified else 'unverified or native.'))
        else:
            verified=False
        if require_reduction and (not verified or control.get('bypass')=='1' or status.get('active')=='passthrough'):
            warnings.append('A current verified automatic reduction is required. Export from the active controller.')
        if require_patch and (status.get('patch')!='1' or status.get('active')=='passthrough'):
            warnings.append('The snapshot does not show active patch processing.')
        seen=[]
        for i in range(2):
            sizes=EYE.fullmatch(status.get(f'eye{i}',''))
            if not sizes: continue
            w,h,ow,oh,vw,vh,pw,ph=map(int,sizes.groups())
            if min(w,h,ow,oh)<=0: continue
            seen.append((w,h,ow,oh))
            line=f'{"Right" if i else "Left"} input {w}x{h}, output {ow}x{oh}'
            original=re.fullmatch(r'(\d{1,5})x(\d{1,5})',control.get(f'original{i}',''))
            if original:
                tw,th=map(int,original.groups())
                if tw*th:
                    pct=100*w*h/(tw*th)
                    line+=f', original {tw}x{th} ({pct:.2f}% input pixels)'
                    requested=number(control.get('requestedPixelPercent'))
                    # Old reports always reconstructed to the original dimensions.
                    scale=number(control.get('requestedUpscaleFactor')) if 'requestedUpscaleFactor' in control else None
                    if verified and 'requestedUpscaleFactor' in control and (not scale or not 1<=scale<=3):
                        warnings.append('Invalid requested upscale factor.')
                    output_ratio=scale*math.sqrt(requested/100) if scale and requested and requested>0 else 1
                    if verified and (not requested or requested<=0 or requested>=100 or
                                     abs(ow-round(tw*output_ratio))>16 or abs(oh-round(th*output_ratio))>16 or
                                     w>=tw or h>=th or abs(w*math.sqrt(100/requested)-tw)>16 or
                                     abs(h*math.sqrt(100/requested)-th)>16):
                        warnings.append(f'Eye {i} does not match the verified reduction.')
                elif verified:
                    warnings.append(f'Missing original size for eye {i}.')
            elif verified:
                warnings.append(f'Missing original size for eye {i}.')
            if require_patch and not (0<vw<ow and 0<vh<oh):
                warnings.append(f'Eye {i} has no bounded visible patch.')
            if vw and vh:
                line+=f', visible {vw}x{vh}, work {pw}x{ph}'
                if not (0<vw<=pw<=ow and 0<vh<=ph<=oh):
                    warnings.append(f'Eye {i} has inconsistent region dimensions.')
            lines.append(line+'.')
        if (require_stereo or verified) and len(seen)!=2:
            warnings.append('Missing submitted or output dimensions for one or both eyes.')
        if len(seen)==2 and seen[0]!=seen[1]: warnings.append('Eye dimensions differ. Inspect the active viewports.')
        series=csv.reader(io.StringIO(z.read('performance.csv').decode('ascii')))
        header=next(series,None)
        if header is not None and header!=HEAD.split(','): raise ValueError('unexpected performance header')
        points=0
        invalid_percentiles=0
        for row in series:
            if len(row)!=17 or any(number(v) is None for v in row): raise ValueError('invalid performance data')
            ms=list(map(float,row[11:14]))
            if float(row[10])>0 and (min(ms)<0 or ms!=sorted(ms)): invalid_percentiles+=1
            points+=1
        if invalid_percentiles: warnings.append(f'Inconsistent batch timings in {invalid_percentiles} performance rows.')
        counts=Counter()
        stages=defaultdict(list)
        batches=[]
        with z.open('frames.jsonl') as stream:
            for raw in stream:
                if len(raw)>2048: raise ValueError('oversize trace entry')
                row=json.loads(raw)
                if not isinstance(row,dict): raise ValueError('invalid trace record')
                kind=row.pop('type')
                if kind not in ('dispatch','draw','stage','source','gpu','layout') or any(number(x) is None for x in row.values()):
                    raise ValueError('unexpected trace entry')
                counts[kind]+=1
                if kind=='dispatch':
                    if row['updated']:
                        counts['temporal' if row['history'] else 'spatial']+=1
                    elif row['history']: counts['repeat']+=1
                    if row['reset']: counts['reset']+=1
                    if row['composition']:
                        counts['patch']+=1
                        if row['fxaa'] or row['outer']: counts['unexpected']+=1
                        if row['updated'] and 0<row.get('work',0)<row['composition']:
                            counts['local_patch']+=1
                    if not row['history'] and (row['cache'] or row['restore'] or row['search']):
                        counts['unexpected']+=1
                elif kind=='layout':
                    layouts=('unknown','horizontal','vertical','output slice','input slice','horizontal clip','vertical clip','conflict')
                    index=row['kind']
                    if type(index)!=int or not 0<=index<len(layouts) or row['eye'] not in (-1,0,1) or row['eligible'] not in (0,1):
                        raise ValueError('invalid draw geometry')
                    counts['layout_'+layouts[index]]+=1
                    if not row['eligible']: counts['filtered']+=1
                elif kind=='gpu':
                    batches.append(row['ms'])
                elif kind=='stage' and row['new']:
                    k=row['pass']
                    if type(k)!=int or not 0<=k<len(STAGES): raise ValueError('unexpected stage')
                    stages[k].append(row['ms'])
                elif kind=='source':
                    counts['fallback']+=int(bool(row['fallback']))
        lines.append(f'\nRetained data from {points} performance rows and {counts["draw"]} draw records.')
        lines.append('The retained trace may span several modes or sessions.')
        if counts['layout']:
            lines.append('Draw layouts   '+', '.join(f"{key[7:]} {v}" for key,v in counts.items() if key.startswith("layout_"))+'.')
            lines.append(f'{counts["filtered"]} outside the scene size. Layouts include repeated draws.')
        if counts['dispatch']:
            lines.append(f'GPU updates   {counts["temporal"]} temporal, {counts["spatial"]} spatial, '
                         f'{counts["repeat"]} temporal checks without an update.')
            lines.append(f'Patch compositions {counts["patch"]}, history resets {counts["reset"]}, '
                         f'mode fallback samples {counts["fallback"]}.')
        elif require_trace: warnings.append('No GPU dispatch records. Capture a brief trace during reconstruction.')
        if require_patch and not counts['local_patch']:
            warnings.append('No measured local reconstruction with a larger composition was found.')
        if counts['unexpected']: warnings.append('Unexpected overlapping work in one or more GPU dispatches.')
        if batches:
            lines.append('Batch median / P95 / P99   '+' / '.join(f'{percentile(batches,p):.3f}' for p in (50,95,99))+' ms.')
        if stages:
            lines.append('Sampled temporal pass medians per update in milliseconds')
            for k,values in sorted(stages.items()):
                lines.append(f'  {STAGES[k]:20s} {percentile(values,50):.4f}  ({len(values)} samples)')
        lines.append('Whole-frame GPU time, headset misses, reprojection and latency require external measurements.')
        lines.extend('CHECK  '+w for w in warnings)
    return '\n'.join(lines),warnings

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report',type=Path)
    parser.add_argument('--require-stereo',action='store_true')
    parser.add_argument('--require-trace',action='store_true')
    parser.add_argument('--require-reduction',action='store_true',help='Require a verified automatic reduction and both eyes')
    parser.add_argument('--require-patch',action='store_true',help='Require a patch snapshot and retained local dispatch evidence')
    a=parser.parse_args()
    try:
        text,warnings=review(a.report,a.require_stereo,a.require_trace,a.require_reduction,a.require_patch)
        print(text)
        return int(bool(warnings))
    except (OSError,ValueError,TypeError,KeyError,OverflowError,RuntimeError,zipfile.BadZipFile):
        print('Could not read the supported diagnostic ZIP format.',file=sys.stderr)
        return 2

if __name__=='__main__':
    sys.exit(main())
