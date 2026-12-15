"""Reproduce the lab tables and check archived trial checksums offline. No SDK or GPU needed."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re
from measure import cases, row_digest, sequence
from summary import PASS_CASES, PRIMARY, TIMED, read_group, report, require

directory=Path(__file__).resolve().parent
root=directory.parent

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def validate_log(recipe_file,table_file,rows_file,seen,proxy=None):
    """Check trial order and each recorded row without executing any saved command."""
    lines=recipe_file.read_text(encoding='utf-8-sig').splitlines()
    require(len(lines)>3 and lines[0].startswith('python experimental/measure.py ') and
            lines[1].startswith('recipe '),'Incomplete trial description')
    recipe=json.loads(lines[1][7:])
    options=[c for suite in recipe['suites'] for c in cases(suite) if c.name in recipe['cases']]
    require(recipe['cases']==[c.name for c in options] and len(recipe['cases'])==len(set(recipe['cases'])),
            'Unknown, repeated or reordered case')
    expected={'runner':sha(directory/'measure.py'),'shaders.bin':sha(root/'src/gen/shaders.bin')}
    expected.update({p.name:sha(p) for p in directory.glob('*.hlsl')})
    required=set(expected)|{c.exe.name for c in options}
    if any(c.control for c in options):
        required.add('dxgi.dll')
        if proxy: expected['dxgi.dll']=proxy
    if any(c.backend=='fsr2' for c in options): required.add('FSR2-shaders')
    current={}
    for line in lines[2:]:
        key,_,digest=line.partition(' ')
        require(key and key not in current and re.fullmatch('[a-f0-9]{64}',digest),'Invalid fingerprint')
        require(key not in seen or seen[key]==digest,'Trials used different '+key)
        current[key]=digest
    require(required<=current.keys(),'Missing fingerprints '+str(required-current.keys()))
    for key,digest in expected.items():
        require(current[key]==digest,'Source or recorded proxy differs for '+key)
    seen.update(current)
    recorded=rows_file.read_text(encoding='ascii').splitlines()
    with table_file.open(encoding='utf-8-sig',newline='') as fp:
        rows=list(csv.DictReader(fp))
    require(len(recorded)==len(rows)==len(options)*recipe['repeats']>0,'Incomplete set of row checksums')
    for i,((case,rep),row,checksum) in enumerate(zip(sequence(options,recipe['repeats']),rows,recorded),1):
        require(row['case']==case.name and int(row['rep'])==rep and row_digest(row)==checksum,
                f'Incorrect trial number or digest at row {i}')
        for k in ('warmup','start_frame','score_every'):
            require(int(row[k])==recipe[k],f'Unexpected {k} at row {i}')
        require(int(row['target_w'])==recipe['size'] and
                (recipe['seconds'] or int(row['submitted'])==recipe['frames']),f'Unexpected dimensions or count at row {i}')
    return recipe,len(rows)

def verify_fixtures(data):
    reference=None
    for name in ('warp','cuda'):
        raw=(data/f'lab-depth-{name}.txt').read_text(encoding='utf-8-sig')
        matcher='hlsl' if name=='warp' else 'cuda'
        pattern=rf"^PASS {matcher} input (\d+), half (\d+), quarter (\d+), (\d+) cells, (\d+) analytic, (\d+) outside tolerance$"
        rows=[tuple(map(int,m)) for m in re.findall(pattern,raw,re.M)]
        require([r[0] for r in rows]==[1440,1527,1662,1807,2160] and 'PASS 65 cases' in raw,
                'Missing depth fixture measurements')
        for side,half,quarter,count,analytic,errors in rows:
            require(half==(side+1)//2 and quarter==(half+1)//2 and count==26*quarter**2 and
                    analytic==24*(quarter-24)**2 and errors==0,'Unexpected depth comparison')
        if reference is not None: require(reference==rows,'Accelerated fixture differs from reference')
        reference=rows
    print('PASS 65 two-eye depth fixtures on WARP and CUDA')
    results=[]
    for name,depth in (('nvof','hlsl'),('cuda','cuda')):
        raw=(data/f'lab-{name}-recovery.txt').read_text(encoding='utf-8-sig')
        require('Simulated right-eye NVOFA failure' in raw and 'PASS simulated right-eye motion error' in raw and
                '16 stereo matches, 16 flow estimates, 32 SDK evaluations, 2 resets' in raw,'Missing recovery sequence')
        row=next(csv.DictReader(raw.splitlines()[-2:]))
        require(row['depth_backend']==depth and row['motion']=='shader' and row['motion_failures']=='1' and
                row['depth_failures']=='0' and row['resets']=='2' and row['measured']==row['submitted']=='16' and
                float(row['motion_pct'])>15 and 0<=float(row['motion_epe'])<4,'Incomplete motion recovery')
        results.append(row)
    for k in ('motion_pct','motion_epe','disparity_mae'):
        require(abs(float(results[0][k])-float(results[1][k]))<=.01,'Changed paired recovery '+k)
    print('PASS right-eye fault resets both eyes and recovers with both depth backends')
    checks=(data/'lab-fault-checks.txt').read_text(encoding='utf-8-sig').splitlines()
    for prefix in ('budget ORIGINAL PAIR. three consecutive measured budget violations',
                   'reference-crop','hardware-motion-crop','hardware-depth-crop',
                   'right-eye-hlsl','right-eye-cuda','restored shader flow'):
        require(sum(line.startswith('PASS '+prefix) for line in checks)==1,'Missing recovery test '+prefix)
    print('PASS GPU budget lockout and unsupported crop rejection')

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data',type=Path,default=root/'docs/results')
    parser.add_argument('--require-timings',action='store_true',help='Require all uninstrumented and instrumented trials')
    args=parser.parse_args()
    data=args.data
    proxy=re.search(r'^dxgi\.dll ([a-f0-9]{64})$',(data/'fork-run.txt').read_text(encoding='utf-8-sig'),re.M)
    require(proxy,'Missing standard proxy digest')
    verify_fixtures(data)
    groups=[]
    seen={}
    for name in ('quality','timings','passes','fallback'):
        log,table,rows=[data/f'lab-{name}{suffix}' for suffix in ('-run.txt','.csv','-rows.txt')]
        if not any(p.exists() for p in (log,table,rows)):
            require(name!='quality' and not (args.require_timings and name in ('timings','passes')),
                    'Missing '+name+' records')
            groups.append({})
            continue
        options,count=validate_log(log,table,rows,seen,proxy[1])
        timed=name in ('timings','passes')
        suites={'quality':PRIMARY,'timings':TIMED,'passes':('comparison','regional'),'fallback':('tensorrt',)}
        require(tuple(options['suites'])==suites[name] and not options['warp'] and
                options['seconds']==(60 if timed else 0) and options['allow_fallback']==(name=='fallback') and
                options['passes']==(name=='passes') and options['repeats']==(3 if timed else 1),
                'Unexpected trial recipe in '+name)
        if name=='passes': require(set(options['cases'])==set(PASS_CASES),'Wrong pass selection')
        groups.append(read_group([table],name))
        print('PASS',name,count,'trial records and checksums')
    require(report(*groups,False)==(data/'LAB.md').read_text(encoding='utf-8'),'Lab report differs')
    print('PASS matching lab tables, runner, shader and proxy fingerprints')

if __name__=='__main__':
    main()
