"""Produce a local source snapshot from the recorded upstream revision plus known fork files."""
from pathlib import Path, PurePosixPath
import argparse
import hashlib
import os
import re
import subprocess as sp
import sys
import tempfile
import zipfile

root=Path(__file__).resolve().parents[1]
os.chdir(root)
build=root/'build'
build.mkdir(exist_ok=True)
upstream='85d758aed199e8a4f799ce47dcdc18c0f6e0aca2'
version=re.search(r'#define VU_VERSION_STR "(.*?)"',Path('src/common.h').read_text()).group(1)
product='VRUpscaleNext-'+version
prefix=product+'-source'
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--verify-build',action='store_true',help='Rebuild the standard binaries in a fresh extracted tree')
parser.add_argument('--draft',action='store_true',help='Allow missing benchmark records while developing')
args=parser.parse_args()

def digest(data):
    return hashlib.sha256(data).hexdigest()

def validate(condition,reason):
    if not condition: raise ValueError(reason)

def select():
    # A Git checkout need not be clean. Never include arbitrary untracked files.
    if not (root/'.git').exists():
        manifest=Path('SOURCE-SHA256.txt')
        validate(manifest.is_file(),'Run from Git or an extracted source package')
        return {row.split('  ',1)[1] for row in manifest.read_text(encoding='ascii').splitlines()}
    paths=set(sp.check_output(['git','ls-tree','-r','--name-only',upstream],text=True).splitlines())
    paths.update('''
        app/controller.cpp app/controller.h app/report.cpp app/stereo_check.cpp app/check_layout.h app/check_renderer.h shaders/debug_grid.hlsl
        experimental/pico_session.ps1 experimental/PICO.md
        src/patch.h src/stereo.h src/rotate.h src/settings.h src/temporal_params.h src/spatial_params.h
        src/utc.h app/check_fsr.h tools/FSR1Compare.cmd tools/FSR1Check.cmd tools/FSR1ProxyCheck.cmd
        test/benchmark.inc test/stereo.inc test/stereo_check.py test/check_scene.cpp test/check_layout.cpp test/stub/scene.cpp test/integration.py test/log_queue.cpp test/native_ui.cpp
        test/package.py test/reports.py test/hardware_trials.py
        third_party/openvr/openvr_capi.h tools/StereoCheck.cmd tools/Preflight.cmd tools/Restore.cmd tools/build.py tools/measure.py tools/review_report.py
        tools/selftest.cmd tools/summary.py tools/source.py tools/verify_release.py tools/hardware_trials.py
    '''.split())
    for directory,extensions in [('experimental',{'.cpp','.hpp','.hlsl','.py'}),
                                 ('experimental/test_stub',{'.h'}),('docs',{'.md'}),
                                 ('docs/results',{'.txt','.csv','.md'})]:
        for f in Path(directory).iterdir():
            if f.is_file() and f.suffix in extensions and re.fullmatch(r'[A-Za-z0-9._-]+',f.name):
                paths.add(f.as_posix())
    paths.add('docs/results/example-report.zip')
    if Path('docs/results/example-rollback.zip').is_file(): paths.add('docs/results/example-rollback.zip')
    return paths

files=select()
if not args.draft:
    required={'docs/BENCHMARKS.md','docs/HARDWARE.md','docs/EXPERIMENTS.md','docs/RECOVERY.md',
              'docs/results/fork-timeline.csv','docs/results/upstream-timeline.csv','docs/results/hybrid-sweep.csv',
              'docs/results/fork-immediate.txt','docs/results/fork-deferred.txt','docs/results/integration.txt',
              'docs/results/integration-deferred.txt','docs/results/warp-immediate.txt','docs/results/warp-deferred.txt',
              'docs/results/example-report.zip','docs/results/example-rollback.zip',
              'docs/results/native-checks.txt','docs/results/package-checks.txt','docs/results/preflight.txt',
              'docs/results/review-checks.txt','docs/results/VERIFICATION.md','docs/results/fork-run.txt',
              'docs/results/upstream-run.txt','docs/results/sweep-run.txt'}
    validate(required<=files,f'Incomplete release data {sorted(required-files)}')
archive=build/(prefix+('-draft' if args.draft else '')+'.zip')
def put(z,path,data):
    name=prefix+'/'+path
    i=zipfile.ZipInfo(name)
    i.create_system=3
    i.external_attr=(0o100755 if path.endswith('.sh') else 0o100644)<<16
    z.writestr(i,data,compress_type=zipfile.ZIP_DEFLATED,compresslevel=9)

hashes=[]
with zipfile.ZipFile(archive,'w') as z:
    for name in sorted(files):
        p=Path(name)
        parts=PurePosixPath(name).parts
        validate(p.is_file() and not p.is_symlink() and p.resolve().is_relative_to(root) and
                 '..' not in parts and parts[0] not in ('build','.git') and ':' not in name and '\\' not in name,
                 'Unexpected source path '+name)
        validate(p.suffix.lower() not in ('.dll','.exe','.zip','.lib','.pdb','.obj','.o','.pyc') or
                 name in ('third_party/openvr/openvr_api.dll','docs/results/example-report.zip','docs/results/example-rollback.zip'),'Unexpected binary '+name)
        data=p.read_bytes()
        if p.suffix=='.cmd': data=data.replace(b'\r\n',b'\n').replace(b'\n',b'\r\n')
        if name.startswith('docs/results/') and p.suffix!='.zip':
            validate(not re.search(rb'(?i)[a-z]:[\\/]|\\users\\|/users/|/home/|steamid',data),'Review private data in '+name)
        hashes.append(digest(data)+'  '+name+'\n')
        put(z,name,data)
    put(z,'SOURCE-SHA256.txt',''.join(hashes).encode('ascii'))
with zipfile.ZipFile(archive) as z:
    validate(z.testzip() is None and len(z.infolist())==len(files)+1,'Invalid source archive')
    for line in z.read(prefix+'/SOURCE-SHA256.txt').decode('ascii').splitlines():
        expected,name=line.split('  ',1)
        validate(digest(z.read(prefix+'/'+name))==expected,'Source hash mismatch '+name)
    if args.verify_build:
        folder=Path(tempfile.mkdtemp(dir=build,prefix='verify-source-'))
        z.extractall(folder)
        env=os.environ.copy()
        local=build/'toolchain/mingw64/bin'
        if local.exists(): env['PATH']=str(local)+os.pathsep+env['PATH']
        sp.run([sys.executable,'tools/build.py','--package','--tests'],cwd=folder/prefix,env=env,check=True)
        for f in ('dxgi.dll','selftest.exe','vrupscale.exe','StereoCheck.exe',product+'-x64.zip'):
            expected=(build/f).read_bytes()
            actual=(folder/prefix/'build'/f).read_bytes()
            validate(actual==expected,'Rebuilt file differs from the original '+f)
            print('PASS identical rebuild',f,digest(actual))
        if not args.draft:
            report=folder/'verified.md'
            sp.run([sys.executable,'tools/verify_release.py',build/(product+'-x64.zip'),'--report',report],
                   cwd=folder/prefix,env=env,stdout=sp.PIPE,check=True)
            saved=folder/prefix/'docs/results/VERIFICATION.md'
            validate(report.read_text(encoding='utf-8')==saved.read_text(encoding='utf-8'),
                     'Packaged results do not reproduce the verification report')
            print('PASS standard evidence verified from the extracted source tree')
            if (folder/prefix/'docs/results/LAB.md').is_file():
                sp.run([sys.executable,'experimental/verify.py'],cwd=folder/prefix,env=env,check=True)
                print('PASS experimental evidence verified from the extracted source tree')
print(archive.name,len(files),'source files',digest(archive.read_bytes()))
