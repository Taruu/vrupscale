"""Private mock OpenVR session. This program never runs the installed SteamVR runtime."""
from pathlib import Path
import json, os, re, shutil, subprocess as sp, sys, tempfile

root=Path(__file__).resolve().parents[1]
os.chdir(root)
build=root/'build'
temp=Path(tempfile.mkdtemp(dir=build,prefix='check-scene-'))
print(temp,flush=True)
version=re.search(r'#define VU_VERSION_STR "(.*?)"',Path('src/common.h').read_text()).group(1)
compiler=os.environ.get('CXX','g++')
flags=[compiler,'-std=c++17','-O2','-Wall','-static','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00']
sp.run([*flags,'-shared','test/stub/scene.cpp','-o',temp/'openvr_api.dll','-ld3d11','-ld3dcompiler_47','-luuid'],check=True)
sp.run([*flags,'-municode','-DVU_APP_VERSION="'+version+'"','test/check_scene.cpp','app/core.cpp','src/shaders.cpp','src/shader_pack.S','-o',temp/'check.exe',
        '-lversion','-lshell32','-lole32','-luuid','-ladvapi32','-ld3d11','-ldxgi','-ld3dcompiler_47'],check=True)
sp.run([*flags,'test/check_layout.cpp','-o',temp/'layout.exe'],check=True)
sp.run([temp/'layout.exe'],cwd=temp,check=True)
shutil.copyfile(build/'dxgi.dll',temp/'dxgi.dll')
(temp/'running').touch()
env={k:v for k,v in os.environ.items() if not k.startswith(('VRUPSCALE_','STUB_'))}
env.update(LOCALAPPDATA=str(temp),VRUPSCALE_TEST_STEAMVR_FLAG=str(temp/'running'),
           VRUPSCALE_FORCE='1',VRUPSCALE_TEST_SCENE='1',VRUPSCALE_CONTROL=r'Local\Next.Check.'+str(os.getpid()))
def run(name,code,*opts):
    folder=temp/name
    folder.mkdir()
    flags={k:'1' for k in opts}
    flags['LOCALAPPDATA']=str(folder)
    (folder/'VRUpscaleNext').mkdir()
    flags['VRUPSCALE_LOG']=str(folder/'VRUpscaleNext/proxy.log')
    with (folder/'stdout.txt').open('wb') as out:
        r=sp.run([temp/'check.exe'],env=env|flags,cwd=temp,stdout=out,stderr=sp.STDOUT,timeout=45)
    text=(folder/'stdout.txt').read_text()
    if r.returncode!=code or 'PASS proxy is in passthrough' not in text:
        print(text[-1300:])
        raise AssertionError((name,r.returncode,code))
    if code!=2:
        note,=(folder/'VRUpscaleNext').glob('stereo-*.txt')
        saved=note.read_text().splitlines()[0]
        assert re.fullmatch(r'Saved \d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z',saved)
        assert note.name=='stereo-'+saved[6:].replace('-','').replace('T','-').replace(':','').replace('.','-')+'.txt'
    print('PASS',name,'ended in passthrough',flush=True)
    return text
if sys.argv[1:]!=['--proxy']:
    s=run('comparison',0,'STUB_LINK','STUB_FSR','STUB_COMPARE')
    assert re.findall(r'L/R render=(\d+x\d+) submit=1501x1313',s)==[
        '1501x1313','751x657','751x657','375x328','375x328','1501x1313']
    assert re.findall(r'ms=\d+ [24]\.00x (nearest|FSR 1)',s)==['nearest','FSR 1']*2
    assert len(re.findall(r'paired GPU samples=[1-9]\d* mean_ms=[\d.]+',s))==2
    assert 'Comparison complete' in s and not list(temp.rglob('*.ini')) and not list(temp.rglob('*.pending'))
    if sys.argv[1:]==['--compare']: sys.exit(0)
for name,opts in [('proxy-link',('STUB_LINK',)),('proxy-direct',('STUB_DIRECT',)),('proxy-split',())]:
    s=run(name,0,'STUB_PROXY',*opts)
    sampled=list(map(int,re.search(r'Sampled reconstructed views L/R=(\d+)/(\d+) (\d+)/(\d+)',s).groups()))
    snapshots=re.findall(r'activity=(\d+) paired=(\d+)',s)
    assert len(snapshots)==2
    if name=='proxy-link':
        assert 'Stream fit enabled' in s
        assert 'stream fit: FSR working' in (temp/name/'VRUpscaleNext/proxy.log').read_text()
        pixels=re.findall(r'Stream pixels grid=(\d+)/(\d+) clean=(\d+)/(\d+)',s)
        assert len(pixels)==2 and min(int(v) for row in pixels for v in row)>2,pixels
    if name=='proxy-direct':
        assert not any(sampled) and snapshots==[('0','0')]*2
    else:
        assert min(sampled)>30 and all(int(active)>3 for active,_ in snapshots),(sampled,s[-600:])
    assert ('proxy stereo INCONCLUSIVE' in s)==(name!='proxy-split'),s[-600:]
    assert all((int(paired)>=3)==(name=='proxy-split') for _,paired in snapshots)
print('PASS real proxy bindings at both scales, no invented Steam Link pairs or PICO draws',flush=True)
if sys.argv[1:]==['--proxy']:
    assert not list(temp.rglob('*.ini')) and not list(temp.rglob('*.pending'))
    sys.exit(0)
assert 'Another scene' in run('occupied',2,'STUB_OCCUPIED')
assert 'Close SteamVR VR View' in run('mirror',2,'STUB_MIRROR')
assert 'PASS quit acknowledged' in run('quit',3,'STUB_QUIT')
assert 'dashboard opened' in run('dashboard',3,'STUB_DASHBOARD')
s=run('normal',0,'STUB_STARTUP')
for hint in ('dashboard is open', 'select StereoCheck', 'compositor focus', 'Headset disconnected',
             'Tracking unavailable', 'Tracking valid'):
    assert hint in s,hint
assert s.index('Tracking valid')<s.index('Native diagnostic grid requested')
print('PASS dashboard, scene ownership, focus and tracking recovery precede the grid',flush=True)
assert 'Check complete' in s and 'Native diagnostic grid requested' in s and 'Passthrough requested' in s
assert 'Live stereo assignment unresolved' not in s and 'No proxy jobs' not in s and 'Could not save' not in s
assert int(re.search(r'Measured both inputs in (\d+)',s)[1])>25
rows=[json.loads(line) for line in (temp/'normal/VRUpscaleNext/frames.jsonl').read_text().splitlines()]
layouts=[r for r in rows if r['type']=='layout']
assert {(r['w'],r['eye'],r['eligible']) for r in layouts}=={(1488,0,0),(1584,1,0),(1728,0,1),(1728,1,1)}
assert all(r['layers']==1 and r['rtW']==384 and r['kind']==1 for r in layouts)
assert any(r['type']=='draw' and r['deduped'] for r in rows)
print('PASS unequal markers, repeated draws, independent equal inputs and 25-second scene cycle',flush=True)
s=run('ambiguous',0,'STUB_FULL')
assert 'Live stereo assignment unresolved' in s and 'Measured both inputs in 0' in s and 'No proxy jobs' not in s
assert 'INCONCLUSIVE' in s
assert 'VR View opened' in run('open',3,'STUB_LINK','STUB_OPEN')
assert 'route changed' in run('switch',3,'STUB_LINK','STUB_SWITCH')
for name,opts in [('link',()),('missing',('STUB_MISSING',)),('reuse',('STUB_REUSE',))]:
    s=run(name,0,'STUB_LINK',*opts)
    assert 'INCONCLUSIVE' in s and 'No proxy jobs' not in s and 'Measured both inputs in 0' in s
    assert 'Peak paired GPU samples=0' in s
    rows=[json.loads(line) for line in (temp/name/'VRUpscaleNext/frames.jsonl').read_text().splitlines()]
    layouts=[r for r in rows if r['type']=='layout']
    assert layouts and all(r['eye']==-1 and r['rtW']==1344 and r['kind']==0 for r in layouts)
    crops=[r for r in layouts if r['rtH']==2048]
    assert len({r['target'] for r in crops})==1 and all(r['vh']==r['h'] for r in crops)
    full=[r for r in layouts if r['rtH']==1344]
    assert len({r['target'] for r in full})==6 and {r['w'] for r in full}=={1488,1584,1728}
    assert len({r['input'] for r in full if r['w']==1728})==(3 if name=='missing' else 6)
    assert ('Separate output targets per eye=3' in s)==(name=='link'),s[-650:]
    assert any(r['type']=='draw' and r['deduped'] for r in rows)
print('PASS Steam Link crop, rotating full targets, reversed order, missing eye and alias reuse',flush=True)
s=run('direct',0,'STUB_DIRECT')
assert 'No proxy jobs detected' in s and 'PICO Connect may deliver' in s and 'INCONCLUSIVE' in s
assert 'Both inputs measured' not in s and 'Submitted stereo frames=0' not in s
print('PASS completed PICO-like scene with no sampled views reports inconclusive processing',flush=True)
for route in ('STUB_DIRECT','STUB_LINK'):
    s=run('fsr-'+route,0,route,'STUB_FSR')
    assert 'Scene-side FSR 1 complete' in s and 'Native diagnostic grid requested' not in s
    assert re.findall(r'L/R render=(\d+x\d+) submit=1501x1313',s)==[
        '1501x1313','1155x1010','1155x1010','1001x875','1001x875','1501x1313']
    assert len(re.findall(r'paired GPU samples=[1-9]\d* mean_ms=[\d.]+',s))==2
    assert 'Both inputs measured' not in s
print('PASS pre-submit FSR 1 keeps the original OpenVR extents and proxy passthrough on both routes',flush=True)
assert not list(temp.rglob('*.ini')) and not list(temp.rglob('*.pending'))
print('PASS unknown full views cannot create a pair or change a profile',flush=True)
