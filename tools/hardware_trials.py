"""Make a blank recording sheet or check one matched series of headset measurements offline."""
import argparse
import csv
from collections import defaultdict
import math
from pathlib import Path
import re
from statistics import median

root=Path(__file__).resolve().parents[1]
version=re.search(r'#define VU_VERSION_STR "(.*?)"',(root/'src/common.h').read_text()).group(1)
guide=(root/'docs/HARDWARE.md').read_text(encoding='utf-8')
header=next(r for r in guide.splitlines() if r.startswith('date,build,gpu,driver,')).split(',')
identity='build gpu driver headset route refresh_hz codec bitrate game scene source_aa original_l original_r game_settings'.split()
extra='game_settings case pixel_pct warmup_s duration_s'.split()
visual='stereo_ok detail_ok trails_ok restore_ok'.split()
fields=header+extra
numbers=header[header.index('game_cpu_ms'):header.index('stereo_ok')]
missing={'','n/a','na','—','unavailable'}

def label(name):
    return 'fsr' if name=='FSR 1' else name.lower()

def matrix(which):
    yield ('native','Bypass','Off',0,0,100)
    for suffix,pct in (('130',59.17),('150',44.44)):
        if which=='quick' and suffix=='150': continue
        if which=='patch': break
        modes=['Bypass','FSR 1','Hybrid'] if which=='quick' else ['Bypass','Bilinear','FSR 1','Temporal','Hybrid']
        for mode in modes:
            on=mode in ('FSR 1','Temporal','Hybrid')
            yield (label(mode)+suffix,mode,'Fixed' if on else 'Off',60 if on else 0,60 if on else 0,pct)
    if which=='standard':
        for name in ('Bilinear','FSR 1','Temporal','Hybrid'):
            width=0 if name=='Bilinear' else 60
            yield (label(name)+'100',name,'Fixed' if width else 'Off',width,width,100)
    if which=='patch':
        for pct in (50,70):
            for name in ('FSR 1','Hybrid'):
                for area,work in [('Full',100),('Fixed patch',40),('Tracked patch',40)]:
                    extents=(40,50,60) if area=='Tracked patch' and name=='Hybrid' else (work,)
                    for size in extents:
                        key=f"{label(name)}-pixels{pct}-{area.split()[0].lower()}{size}"
                        yield (key,name,area,100 if area=='Full' else 40,size,pct)

def template(path,which):
    plans=list(matrix(which))
    with path.open('x',encoding='utf-8-sig',newline='') as f:
        writer=csv.DictWriter(f,fields)
        writer.writeheader()
        for rep in range(1,4):
            offset=(rep-1)*len(plans)//3
            for name,mode,region,visible,work,pct in plans[offset:]+plans[:offset]:
                writer.writerow(dict(build=version,case=name,mode=mode,region=region,visible_pct=visible,
                                     work_pct=work,rep=rep,pixel_pct=pct))
    return len(plans)*3

def require(test,why):
    if not test: raise ValueError(why)

def valid(s):
    return s.strip().lower() not in missing

def pair(text):
    match=re.fullmatch(r'([1-9]\d{0,4})\s*[xX×]\s*([1-9]\d{0,4})',text.strip())
    require(match,'Use width x height for each eye')
    return tuple(map(int,match.groups()))

def number(s,positive=False):
    if not valid(s): return None
    n=float(s)
    require(math.isfinite(n) and n>=0 and (not positive or n>0),'Invalid numeric measurement')
    return n

def review(path):
    trials=defaultdict(list)
    definitions={}
    fixed=None
    problems=[]
    warnings=[]
    unused=0
    with path.open(encoding='utf-8-sig',newline='') as f:
        reader=csv.DictReader(f)
        require(reader.fieldnames and set(fields)==set(reader.fieldnames) and len(reader.fieldnames)==len(fields),
                'Expected a recording sheet generated with --template')
        for line,row in enumerate(reader,2):
            def check(ok,text):
                require(ok,f'Row {line} — {text}')
            check(None not in row and None not in row.values(),'Missing or extra columns')
            row={k:s.strip() for k,s in row.items()}
            if not any(row[k] for k in ('date','game','headset','duration_s','input_l',*numbers,*visual)):
                unused+=1
                continue
            check(all(valid(row[k]) for k in identity if k not in ('codec','bitrate')),
                  'Incomplete session settings or original dimensions')
            key=tuple(row[k].casefold() for k in identity)
            if fixed is None: fixed=key
            check(fixed==key,'Session conditions changed. Use a separate sheet')
            name=row['case']
            check(re.fullmatch(r'[A-Za-z0-9_-]{1,48}',name),'Invalid case name')
            check(valid(row['date']) and number(row['refresh_hz'],True) is not None,'Missing date or refresh rate')
            check(row['rep'] in ('1','2','3'),'Repetition must be 1, 2 or 3')
            check(row['rep'] not in {r['rep'] for r in trials[name]},'Repeated case and repetition')
            check(number(row['warmup_s'],True) is not None and number(row['duration_s'],True)==60,
                  'Record a positive warm-up time and a 60-second measurement')
            definition=tuple(row[k] for k in ('mode','region','visible_pct','work_pct','pixel_pct','warmup_s'))
            check(definitions.setdefault(name,definition)==definition,'Configuration changed between repetitions')
            check(valid(row['mode']) and valid(row['region']),'Missing mode or region')
            visible,work,pct=[number(row[k]) for k in ('visible_pct','work_pct','pixel_pct')]
            check(None not in (visible,work,pct) and 0<=visible<=work<=100 and 0<pct<=100,
                  'Invalid patch or pixel percentage')
            if name=='native': check(row['mode']=='Bypass' and pct==100 and work==0,'Native control must be passthrough at 100%')
            for eye in ('l','r'):
                orig=pair(row['original_'+eye])
                source=pair(row['input_'+eye])
                out=pair(row['output_'+eye])
                if any(abs(a*math.sqrt(pct/100)-b)>16 for a,b in zip(orig,source)):
                    problems.append(f'Row {line} — input eye {eye} differs from the intended scale')
                if row['mode']!='Bypass' or name=='native':
                    if any(abs(a-b)>16 for a,b in zip(orig,out)):
                        problems.append(f'Row {line} — output eye {eye} differs from the original')
            for k in numbers:
                row[k]=number(row[k])
            times=[row[k] for k in ('total_median_ms','total_p95_ms','total_p99_ms')]
            check(None not in times and 0<times[0]<=times[1]<=times[2],'Missing or inconsistent total times')
            for k in ('reprojected','missed'):
                check(row[k] is None or row[k].is_integer(),'Use frame counts or N/A')
            for k in visual:
                value=row[k].lower()
                check(value in ('yes','no') or not valid(value),'Use yes, no or N/A for headset checks')
                if value=='no': problems.append(f'Row {line} — failed {k}')
                if not valid(value): warnings.append(f'Row {line} — missing {k}')
            if row['missed'] is None: warnings.append(f'Row {line} — runtime misses unavailable')
            trials[name].append(row)
    if not trials: return ['Blank recording sheet. No hardware evidence.'],1
    lines=[f'Headset comparisons from {sum(map(len,trials.values()))} recorded trials. {unused} unused rows.',
           'Times in milliseconds. Each statistic is the median of three runs. Misses are summed.',
           'Case                          Median       P95       P99   Saving    Misses']
    def middle(rows,k): return median(r[k] for r in rows)
    def missed(rows):
        if any(r['missed'] is None for r in rows): return None
        return int(sum(r['missed'] for r in rows))
    baseline=trials.get('native',[])
    matched=len(baseline)==3
    if not matched: problems.append('Three native passthrough controls are needed for savings')
    for name,rows in trials.items():
        if len(rows)!=3:
            problems.append(f'{name} has {len(rows)} of 3 repetitions')
            continue
        m,p95,p99=[middle(rows,k) for k in ('total_median_ms','total_p95_ms','total_p99_ms')]
        delta=f"{100*(1-m/middle(baseline,'total_median_ms')):+.1f}%" if matched else 'N/A'
        n=missed(rows)
        if matched and n is not None and missed(baseline) is not None and n>missed(baseline):
            warnings.append(name+' has more runtime misses than native')
        lines.append(f"{name:<26} {m:9.3f} {p95:9.3f} {p99:9.3f} {delta:>8} {str(n) if n is not None else 'N/A':>9}")
    lines.extend('CHECK  '+s for s in problems+warnings)
    lines.append('Manual measurements only. Verify each headset route and the recorded settings before drawing conclusions.')
    return lines,int(bool(problems or warnings))

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    choices=parser.add_mutually_exclusive_group(required=True)
    choices.add_argument('--template',type=Path)
    choices.add_argument('--read',type=Path)
    parser.add_argument('--matrix',choices=('quick','standard','patch'),default='quick')
    args=parser.parse_args()
    try:
        if args.template:
            n=template(args.template,args.matrix)
            print(f'Created {n} blank trial rows. No headset measurements have been taken.')
            return 0
        lines,result=review(args.read)
        print('\n'.join(lines))
        return result
    except (OSError,ValueError,csv.Error) as e:
        print(f'Cannot use sheet — {e}')
        return 2

if __name__=='__main__':
    raise SystemExit(main())
