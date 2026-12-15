"""Verify the original standard Windows ZIP against captured release evidence, offline."""
from pathlib import Path
import argparse
import csv
import hashlib
import re
import struct
import subprocess as sp
import sys
import tempfile
import zipfile
from review_report import review

root=Path(__file__).resolve().parents[1]
data=root/'docs/results'
version=re.search(r'#define VU_VERSION_STR "(.*?)"',(root/'src/common.h').read_text()).group(1)
prefix='VRUpscaleNext-'+version+'-x64'

def require(test,reason):
    if not test: raise ValueError(reason)

def sha(b):
    return hashlib.sha256(b).hexdigest()

def proof(name):
    value=(data/name).read_text(encoding='utf-8-sig')
    require(not re.search(r'(?i)[a-z]:[\\/]|\\users\\|/users/|/home/|steamid',value),f'Review {name} for local identifiers')
    return value

def suite(which,context):
    filename=f'{which}-{context}.txt'
    text=proof(filename)
    end=re.search(r'RESULT: (\d+) passed, 0 failed\s*\Z',text)
    require(end and int(end[1])==len(re.findall(r'^  ok   ',text,re.M)) and '  FAIL ' not in text,filename)
    require(('compositor draws recorded into a deferred context' in text)==(context=='deferred'),filename+' context')
    if which=='fork':
        for s in ('switching devices resets stereo history','standard suite did not load a DLSS',
                  'isolated reconstruction, composition','stale tracking returns both eyes'):
            require(s in text,filename+' missing '+s)
    return int(end[1])

def checks(name,*phrases):
    text=proof(name)
    rows=text.splitlines()
    require(rows and all(s.startswith('PASS ') for s in rows) and all(phrase in text for phrase in phrases),
            'Missing or failed check in '+name)
    return len(rows)

def controller(name,warp,deferred):
    n=checks(name,'bounded capture restores','missing SDK uses FSR 1','heartbeat fails closed',
             'last measured sizes retained','independent reduction and local patch evidence',
             'no optional NVIDIA SDK or CUDA modules in the standard DLSS-to-FSR-1 fallback')
    text=proof(name)
    require(('software integration ran on the WARP adapter' in text)==warp,name+' device')
    require(('integration server is executing deferred command lists' in text)==deferred,name+' context')
    return n

def archive_check(path):
    with zipfile.ZipFile(path) as z:
        require(z.testzip() is None and len(z.infolist())==len(set(z.namelist())),'Damaged Windows ZIP')
        def entry(name): return z.read(prefix+'/'+name)
        bundled_files={
            'openvr_api.dll':'third_party/openvr/openvr_api.dll',
            'LICENSES/vrupscale-MIT.txt':'LICENSE',
            'LICENSES/Rubik-OFL.txt':'third_party/rubik/OFL.txt',
            **{f'LICENSES/{s}.txt':f'third_party/{s}/LICENSE.txt' for s in ('ffx','openvr','minhook')}}
        docs=[root/'README.md',root/'CHANGELOG.md',*(root/'docs').glob('*.md')]
        scripts=('Preflight.cmd','Restore.cmd','StereoCheck.cmd','selftest/selftest.cmd')
        expected={'vrupscale.exe','StereoCheck.exe','payload/dxgi.dll','selftest/dxgi.dll','selftest/selftest.exe',*bundled_files,
                  *scripts,*(p.relative_to(root).as_posix() for p in docs)}
        require(set(z.namelist())=={prefix+'/'+name for name in expected},'Unexpected Windows ZIP file list')
        for name,src in bundled_files.items():
            require(entry(name)==(root/src).read_bytes(),'Unexpected '+name)
        binaries={'dxgi.dll':entry('payload/dxgi.dll'),'selftest.exe':entry('selftest/selftest.exe')}
        require(binaries['dxgi.dll']==entry('selftest/dxgi.dll'),'Packaged DLL copies differ')
        for record in ('fork-run.txt','sweep-run.txt'):
            raw=proof(record)
            for name,b in binaries.items():
                require(name+' '+sha(b) in raw,record+' binary mismatch '+name)
        source=(root/'src/gen/shaders.bin').read_bytes()
        require(source in binaries['dxgi.dll'] and source[:4]==b'VUSH','Embedded shaders differ from source')
        count=struct.unpack_from('<I',source,4)[0]
        require(count==70,'Unexpected permutation count')
        for n in range(count):
            offset,length=struct.unpack_from('<II',source,8+8*n)
            require(offset>=8+count*8 and length>4 and offset+length<=len(source) and
                    source[offset:offset+4]==b'DXBC',f'Invalid SM5 permutation {n}')
        for doc in docs:
            bundled=entry(doc.relative_to(root).as_posix()).decode().replace('\r\n','\n')
            require(bundled==doc.read_text(encoding='utf-8'),'Outdated guide '+doc.name)
        for file in scripts:
            src=root/'tools'/Path(file).name
            require(entry(file).decode().replace('\r\n','\n')==src.read_text(),file+' script mismatch')
        return sha(binaries['dxgi.dll']),sha(entry('vrupscale.exe')),count

def timings():
    with tempfile.TemporaryDirectory() as work:
        generated=Path(work)/'BENCHMARKS.md'
        sp.run([sys.executable,root/'tools/summary.py',data/'upstream-timeline.csv',data/'fork-timeline.csv',
                data/'hybrid-sweep.csv','--report',generated],stdout=sp.PIPE,check=True)
        require(generated.read_text(encoding='utf-8')==(root/'docs/BENCHMARKS.md').read_text(encoding='utf-8'),
                'Published benchmark report does not match the recorded CSVs')
    rows=list(csv.DictReader(proof('fork-timeline.csv').splitlines()))
    return len(rows),sum(int(r['valid']) for r in rows),sum(int(r['frames']) for r in rows)

def examples():
    good=data/'example-report.zip'
    ignored=data/'example-rollback.zip'
    for p in (good,ignored):
        with zipfile.ZipFile(p) as z:
            require(z.testzip() is None,'Corrupt example')
            raw=b'\n'.join(z.read(k) for k in z.namelist())
            require(not re.search(rb'(?i)[a-z]:[\\/]|\\users\\|steam\.app\.|steamid|gazeoffset|offset[xy]',raw),
                    'Review example for private fields')
    _,warnings=review(good,require_reduction=True,require_patch=True)
    require(not warnings,'Verified capture failed '+str(warnings))
    text,warnings=review(ignored)
    require(any('did not maintain' in w for w in warnings) and text.count('last input before pause')==2,
            'Failed reduction does not report both measurements')

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive',nargs='?',type=Path,default=root/'build'/(prefix+'.zip'))
    parser.add_argument('--report',type=Path)
    opt=parser.parse_args()
    digest,app,count=archive_check(opt.archive)
    n,valid,submitted=timings()
    examples()
    base=[suite('upstream',s) for s in ('immediate','deferred')]
    fork=[suite('fork',s) for s in ('immediate','deferred')]
    warp=[controller(f'warp-{s}.txt',True,s=='deferred') for s in ('immediate','deferred')]
    gpu=[controller('integration.txt',False,False),controller('integration-deferred.txt',False,True)]
    controls=checks('native-checks.txt','three tabs','bounded asynchronous queue','five generations','diagnostic export')
    package=checks('package-checks.txt','ZIP CRC','emergency script','extracted immediate and deferred')
    preflight=proof('preflight.txt')
    require(preflight.count('[OK]')==7 and '[CHECK]' not in preflight and 'Installation checks passed.' in preflight,
            'Incomplete local preflight')
    offline=checks('review-checks.txt','bounded patch','invalid dispatch','last observation')
    report=f"""# Standard preview verification

Windows x64 · {version} · Synthetic tests only

| Checks passed | Immediate | Deferred | Total |
|---|---:|---:|---:|
| Unchanged upstream package | {base[0]} | {base[1]} | {sum(base)} |
| Extracted preview package on RTX 3080 | {fork[0]} | {fork[1]} | {sum(fork)} |
| Controller and test compositor on RTX 3080 | {gpu[0]} | {gpu[1]} | {sum(gpu)} |
| Controller and test compositor on Microsoft WARP | {warp[0]} | {warp[1]} | {sum(warp)} |

The controller suites repeat a common group of settings, installer and recovery checks. Their totals count successful checks in each invocation. WARP is a CPU renderer and supplies no hardware performance evidence. The preview DLL in the installer is identical to the one exercised by the packaged suites, the 84-cell Hybrid sweep and the {n} timing trials. The raw timeline contains {valid:,} valid measurements from {submitted:,} submitted stereo frames. The embedded pack contains {count} SM5 permutations.

The hidden native window, log queue and sample export passed {controls} checks. The ZIP passed {package} groups of archive, recovery and execution checks. The read-only local preflight passed seven checks with SteamVR closed. The installer and emergency script were exercised only in isolated test directories.

The diagnostic reader passed {offline} checks. `example-report.zip` contains a verified synthetic reduction and local patch work. `example-rollback.zip` records a simulated game that ignored the request. The latter is expected to produce a warning. Both use a test OpenVR implementation.

Game compatibility, headset output, actual gaze calibration, physical motion response and all streaming routes remain unverified. See [hardware checklist](../HARDWARE.md) and [standard results](../BENCHMARKS.md).

## SHA-256

| Artifact | Digest |
|---|---|
| {prefix}.zip | `{sha(opt.archive.read_bytes())}` |
| vrupscale.exe | `{app}` |
| dxgi.dll | `{digest}` |
"""
    if opt.report: opt.report.write_text(report,encoding='utf-8',newline='\n')
    print(report)

if __name__=='__main__':
    main()

