"""Verify the extracted Windows package. Add --gpu to run both packaged D3D11 suites."""
from pathlib import Path, PurePosixPath
import hashlib, json, os, re, struct, subprocess as sp, sys, tempfile, zipfile

root=Path(__file__).resolve().parents[1]
build=root/'build'
version=re.search(r'#define VU_VERSION_STR "(.*?)"',(root/'src/common.h').read_text()).group(1)
name=f'VRUpscaleNext-{version}-x64'
archive=build/(name+'.zip')
temp=Path(tempfile.mkdtemp(dir=build,prefix='package-'))
print(temp.name,flush=True)
with zipfile.ZipFile(archive) as z:
    assert z.testzip() is None
    names=set()
    for entry in z.namelist():
        path=PurePosixPath(entry)
        assert '\\' not in entry and ':' not in entry and path.parts[0]==name and '..' not in path.parts
        leaf=path.relative_to(name).as_posix()
        assert leaf.lower() not in names
        names.add(leaf.lower())
    assert {p for p in names if p.endswith(('.dll','.exe'))}=={
        'vrupscale.exe','stereocheck.exe','openvr_api.dll','payload/dxgi.dll','selftest/dxgi.dll','selftest/selftest.exe'}
    assert {'stereocheck.cmd','preflight.cmd','restore.cmd','selftest/selftest.cmd','readme.md','docs/recovery.md','docs/hardware.md'}<=names
    assert {'fsr1compare.cmd','fsr1check.cmd','fsr1proxycheck.cmd'}<=names
    assert len([p for p in names if p.startswith('licenses/')])>=5
    if '--gpu' in sys.argv:
        assert {'docs/benchmarks.md','docs/build.md','docs/experiments.md','docs/hardware.md'}<=names
        # The downloadable guides should be navigable entirely within the ZIP.
        for item in z.namelist():
            if not item.endswith('.md'): continue
            doc=z.read(item).decode('utf-8')
            for link in re.findall(r'\]\(([^)]+\.md)(?:#[^)]*)?\)',doc):
                if link.startswith(('https://','http://')): continue
                target=PurePosixPath(item).parent/link
                assert target.as_posix() in z.namelist(),(item,link)
    z.extractall(temp)
pkg=temp/name
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
for exe in ('vrupscale.exe','StereoCheck.exe','openvr_api.dll','payload/dxgi.dll','selftest/dxgi.dll','selftest/selftest.exe'):
    raw=(pkg/exe).read_bytes()
    pe=struct.unpack_from('<I',raw,60)[0]
    assert raw[0:2]==b'MZ' and raw[pe:pe+6]==b'PE\0\0\x64\x86'
    if exe!='openvr_api.dll':
        assert digest(pkg/exe)==digest(build/Path(exe).name)
        lowered=raw.lower()
        if exe=='selftest/selftest.exe':
            # DeviceSwitch checks absence with GetModuleHandleW. Recognize only
            # those exact wide literals. PE import names remain in the scan.
            for probe in ('nvngx_dlss.dll','nvofapi64.dll','nvinfer.dll','nvinfer_10.dll'):
                literal=(probe+'\0').encode('utf-16le')
                assert lowered.count(literal)==1,(exe,probe)
                lowered=lowered.replace(literal,b'',1)
        for lib in ('nvngx_dlss','nvofapi64','nvinfer','nvcuda.dll','_nvngx.dll','stereobm_trt.dll'):
            assert all(lib.encode(codec) not in lowered for codec in ('ascii','utf-16le')),(exe,lib)
print('PASS ZIP CRC, file set, licenses, x64, matching binaries and standard SDK isolation',flush=True)
env={k:v for k,v in os.environ.items() if not k.startswith(('VRUPSCALE_','STUB_'))}
steam=temp/'Mock SteamVR'
dest=steam/'bin/win64'
dest.mkdir(parents=True)
# A real x64 header for the read-only architecture test. Never executed.
mock=(pkg/'vrupscale.exe').read_bytes()
(dest/'vrcompositor.exe').write_bytes(mock)
settings=temp/'steamvr.vrsettings'
env.update(TEMP=str(temp),TMP=str(temp),LOCALAPPDATA=str(temp),VRUPSCALE_TEST_STEAMVR_FLAG=str(temp/'offline'),
           VRUPSCALE_TEST_VRSETTINGS=str(settings),VRUPSCALE_TEST_OPENVR=str(temp/'NoOpenVR.dll'))
for flag in (['--offline','--offline-gpu'] if '--gpu' in sys.argv else ['--offline']):
    sp.run([pkg/'StereoCheck.exe',flag],cwd=pkg,env=env,timeout=30,check=True)
probe=sp.run([pkg/'StereoCheck.exe'],cwd=pkg,env=env,capture_output=True,timeout=10)
assert probe.returncode==2 and b'start SteamVR first' in probe.stdout
print('PASS standalone checks refuse to start SteamVR',flush=True)
store=temp/'VRUpscaleNext'
def app(*args,code=0):
    got=sp.run([pkg/'vrupscale.exe',*map(str,args)],env=env,cwd=pkg,timeout=20).returncode
    assert got==code, (args,got,code)
def preflight(label,code=8,location=steam):
    path=temp/('preflight-'+label+'.txt')
    app('--preflight','--steamvr',location,'--report',path,code=code)
    data=path.read_text()
    assert ('[CHECK]' in data)==(code==8) and str(temp) not in data and str(location) not in data
    return data
(temp/'openvr').mkdir()
(temp/'openvr/openvrpaths.vrpath').write_text(json.dumps({'runtime':[str(steam)]}))
r=sp.run(['cmd.exe','/d','/c','Preflight.cmd','--quiet'],cwd=pkg,env=env,check=True,timeout=20,capture_output=True)
assert b'Installation checks passed' in r.stdout
assert 'No existing compositor proxy' in preflight('clean',0)
assert 'SteamVR folder not found' in preflight('badroot',location=temp/'not-a-runtime')
assert not store.exists() and not (dest/'dxgi.dll').exists()
app('--preflight','--install','--steamvr',steam,code=2)
app('--install','--steamvr',steam,'--preflight',code=2)
app('--preflight','--report',dest/'vrcompositor.exe',code=6)
assert (dest/'vrcompositor.exe').read_bytes()==mock and not (dest/'dxgi.dll').exists()
other=bytearray(mock)
pe=struct.unpack_from('<I',other,60)[0]
struct.pack_into('<H',other,pe+4,0x14c)
(dest/'vrcompositor.exe').write_bytes(other)
assert 'not a readable x64' in preflight('wrong-arch')
app('--install','--steamvr',steam,code=5)
assert not (dest/'dxgi.dll').exists()
(dest/'vrcompositor.exe').write_bytes(mock)
(dest/'dxgi.dll').write_bytes(b'foreign')
assert 'Leave it untouched' in preflight('foreign') and (dest/'dxgi.dll').read_bytes()==b'foreign'
(dest/'dxgi.dll').unlink()
(temp/'offline').touch()
assert 'Close SteamVR' in preflight('running')
(temp/'offline').unlink()
stage=dest/'dxgi.dll.VRUpscaleNext.new'
stage.touch()
assert 'staged proxy' in preflight('staged') and stage.exists()
stage.unlink()
api=pkg/'openvr_api.dll'
backup=api.read_bytes()
api.write_bytes(b'')
assert 'Restore openvr_api.dll' in preflight('openvr')
api.write_bytes(mock)
assert 'Restore openvr_api.dll' in preflight('exe-as-dll')
api.write_bytes(backup)
payload=pkg/'payload/dxgi.dll'
data=payload.read_bytes()
tag=version.encode('utf-16le')
assert tag in data
payload.write_bytes(data.replace(tag,('9'+version[1:]).encode('utf-16le')))
assert 'complete matching ZIP' in preflight('version')
app('--install','--steamvr',steam,code=5)
assert not (dest/'dxgi.dll').exists()
payload.write_bytes(data)
# Product name alone cannot establish that this file is the fork's x64 proxy.
forged=bytearray(data)
key='InternalName'.encode('utf-16le')
field=forged.index('VRUpscaleNext'.encode('utf-16le'),forged.index(key)+len(key))
forged[field]=ord('X')
(dest/'dxgi.dll').write_bytes(forged)
assert 'Leave it untouched' in preflight('wrong-component')
app('--install','--steamvr',steam,code=5)
app('--uninstall','--steamvr',steam,code=5)
assert (dest/'dxgi.dll').read_bytes()==forged
(dest/'dxgi.dll').unlink()
print('PASS foreign component with a matching product name is preserved')
print('PASS read-only preflight, foreign/staged proxies, running state, missing client and version mismatch',flush=True)
app('--install','--steamvr',steam)
assert 'Matching VRUpscale Next proxy installed' in preflight('ours',0)
assert digest(dest/'dxgi.dll')==digest(pkg/'payload/dxgi.dll')
(dest/'vrcompositor.exe').write_bytes(b'incomplete')
app('--uninstall','--steamvr',steam)
assert not (dest/'dxgi.dll').exists()
(dest/'vrcompositor.exe').write_bytes(mock)
print('PASS wrong architecture refusal, mock installation and removal with a damaged compositor',flush=True)
custom=temp/'Custom library/SteamVR'
custombin=custom/'bin/win64'
custombin.mkdir(parents=True)
(custombin/'vrcompositor.exe').write_bytes(mock)
app('--install','--steamvr',custom)
(dest/'dxgi.dll').write_bytes(b'other tool')
sp.run(['cmd.exe','/d','/c','Restore.cmd','--uninstall','--quiet'],cwd=pkg,env=env,check=True,timeout=20)
assert not (custombin/'dxgi.dll').exists() and (dest/'dxgi.dll').read_bytes()==b'other tool'
print('PASS emergency removal uses the installed library and preserves other proxies',flush=True)
journal=store/'resolution.pending'
journal.write_text('VRN1 1.25 0 0.625 1\n')
assert 'Pending resolution change' in preflight('pending') and journal.exists()
settings.write_text('{"steamvr":{"supersampleScale":0.625,"supersampleManualOverride":true},"untouched":37}')
sp.run(['cmd.exe','/d','/c','Restore.cmd','--quiet'],cwd=pkg,env=env,check=True,timeout=20)
assert not journal.exists()
assert json.loads(settings.read_text())==dict(steamvr=dict(supersampleScale=1.25,supersampleManualOverride=False),untouched=37)
print('PASS emergency script in private settings tree',flush=True)
if '--gpu' in sys.argv:
    folder=pkg/'selftest'
    sp.run(['cmd.exe','/d','/c','selftest.cmd','--quiet'],cwd=folder,env=env,timeout=1800,check=True)
    for mode in ('immediate','deferred'):
        log=(folder/(mode+'.txt')).read_text(errors='replace')
        assert re.search(r'RESULT: \d+ passed, 0 failed',log) and 'switching devices resets stereo history' in log
    print('PASS extracted immediate and deferred suites',flush=True)
print(archive.name,digest(archive),flush=True)
