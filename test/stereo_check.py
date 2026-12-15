"""Private mock OpenVR session. This program never runs the installed SteamVR runtime."""
from pathlib import Path
import json, os, re, shutil, subprocess as sp, tempfile

root=Path(__file__).resolve().parents[1]
os.chdir(root)
build=root/'build'
temp=Path(tempfile.mkdtemp(dir=build,prefix='check-scene-'))
print(temp,flush=True)
version=re.search(r'#define VU_VERSION_STR "(.*?)"',Path('src/common.h').read_text()).group(1)
compiler=os.environ.get('CXX','g++')
flags=[compiler,'-std=c++17','-O2','-Wall','-static','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00']
sp.run([*flags,'-shared','test/stub/scene.cpp','-o',temp/'openvr_api.dll','-ld3d11','-luuid'],check=True)
sp.run([*flags,'-municode','-DVU_APP_VERSION="'+version+'"','test/check_scene.cpp','app/core.cpp','-o',temp/'check.exe',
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
    flags['VRUPSCALE_LOG']=str(folder/'proxy.log')
    with (folder/'stdout.txt').open('wb') as out:
        r=sp.run([temp/'check.exe'],env=env|flags,cwd=temp,stdout=out,stderr=sp.STDOUT,timeout=45)
    text=(folder/'stdout.txt').read_text()
    if r.returncode!=code or 'PASS proxy is in passthrough' not in text:
        print(text[-1300:])
        raise AssertionError((name,r.returncode,code))
    print('PASS',name,'ended in passthrough',flush=True)
    return text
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
rows=[json.loads(line) for line in (temp/'normal/frames.jsonl').read_text().splitlines()]
layouts=[r for r in rows if r['type']=='layout']
assert {(r['w'],r['eye'],r['eligible']) for r in layouts}=={(1488,0,0),(1584,1,0),(1728,0,1),(1728,1,1)}
assert all(r['layers']==1 and r['rtW']==384 and r['kind']==1 for r in layouts)
assert any(r['type']=='draw' and r['deduped'] for r in rows)
print('PASS unequal markers, repeated draws, independent equal inputs and 25-second scene cycle',flush=True)
s=run('ambiguous',0,'STUB_FULL')
assert 'Live stereo assignment unresolved' in s and 'Measured both inputs in 0' in s and 'No proxy jobs' not in s
assert 'INCONCLUSIVE' in s
s=run('direct',0,'STUB_DIRECT')
assert 'No proxy jobs detected' in s and 'PICO Connect may deliver' in s and 'INCONCLUSIVE' in s
assert 'Both inputs measured' not in s and 'Submitted stereo frames=0' not in s
print('PASS completed PICO-like scene with no sampled views reports inconclusive processing',flush=True)
assert not list(temp.rglob('*.ini')) and not list(temp.rglob('*.pending'))
print('PASS unknown full views cannot create a pair or change a profile',flush=True)
