"""Windows integration checks. All writes, including the mock SteamVR installation, are private."""
from pathlib import Path
import ctypes, mmap, struct, configparser, os, sys, subprocess as sp, tempfile, time, zipfile, shutil, json
from ctypes import wintypes as wt

suite_flags={'--fast','--changes','--live','--export','--routes','--request'}
if set(sys.argv[1:])-suite_flags-{'--deferred','--warp'} or len(suite_flags.intersection(sys.argv[1:]))>1:
    raise SystemExit('Use [--warp] [--deferred] [--fast | --changes | --live | --export | --routes | --request]')
root = Path(__file__).resolve().parents[1]
build = root/'build'
os.chdir(build)
temp = Path(tempfile.mkdtemp(dir=build,prefix='integration-')).resolve()
env={k:v for k,v in os.environ.items() if not k.startswith(('VRUPSCALE_', 'STUB_'))}
folder=temp/'VRUpscaleNext'
scene=temp/'scene'
global_file=temp/'global'
journal=folder/'resolution.pending'
scene.write_text('steam.app.123')
global_file.write_text('1 0')
chan=r'Local\Next.Test.'+str(os.getpid())
env.update(LOCALAPPDATA=str(temp),VRUPSCALE_TEST_OPENVR=str(build/'openvr_stub.dll'),
           VRUPSCALE_TEST_DEFERRED=str(int('--deferred' in sys.argv)),
           VRUPSCALE_TEST_VRSETTINGS=str(temp/'steamvr.vrsettings'),VRUPSCALE_TEST_STEAMVR_FLAG=str(temp/'running'),
           STUB_GLOBAL=str(global_file),STUB_SCENE_FILE=str(scene),STUB_LOG=str(temp/'calls.txt'),STUB_VALUE='137')
def check(ok, text):
    if not ok: raise AssertionError(text)
    print('PASS',text,flush=True)
def app(*args, expected=0, **extra):
    r=sp.run([build/'vrupscale.exe',*map(str,args)],env=env|extra,timeout=40)
    if r.returncode!=expected: raise AssertionError((args,r.returncode,expected))
def no_sdk(server,mode):
    # Inspect only the running test fixture we started. Never inspect a game or
    # the actual SteamVR compositor. Record neither paths nor module inventories.
    if server.poll() is not None: raise RuntimeError('Test server exited during module check')
    process=ctypes.WinDLL('kernel32',use_last_error=True)
    process.K32EnumProcessModules.restype=wt.BOOL
    process.K32EnumProcessModules.argtypes=[wt.HANDLE,ctypes.POINTER(wt.HMODULE),wt.DWORD,ctypes.POINTER(wt.DWORD)]
    process.K32GetModuleBaseNameW.restype=wt.DWORD
    process.K32GetModuleBaseNameW.argtypes=[wt.HANDLE,wt.HMODULE,wt.LPWSTR,wt.DWORD]
    process.OpenProcess.argtypes=[wt.DWORD,wt.BOOL,wt.DWORD]
    process.OpenProcess.restype=wt.HANDLE
    process.CloseHandle.argtypes=[wt.HANDLE]
    handle=process.OpenProcess(0x410,False,server.pid)
    if not handle: raise ctypes.WinError(ctypes.get_last_error())
    try:
        modules=(wt.HMODULE*1024)()
        amount=wt.DWORD()
        if not process.K32EnumProcessModules(handle,modules,ctypes.sizeof(modules),ctypes.byref(amount)):
            raise ctypes.WinError(ctypes.get_last_error())
        if amount.value>ctypes.sizeof(modules): raise RuntimeError('Incomplete test module snapshot')
        names=set()
        buf=ctypes.create_unicode_buffer(512)
        for h in modules[:amount.value//ctypes.sizeof(wt.HMODULE)]:
            if not process.K32GetModuleBaseNameW(handle,h,buf,len(buf)):
                raise ctypes.WinError(ctypes.get_last_error())
            names.add(buf.value.casefold())
        unwanted=('nvngx_dlss','nvofapi','nvinfer','nvcuda.dll','_nvngx.dll','stereobm_trt.dll','cudart')
        check({'dxgi.dll','d3d11.dll'}<=names and not any(lib.startswith(unwanted) for lib in names),
              'no optional NVIDIA SDK or CUDA modules in the standard '+mode+' test process')
    finally:
        process.CloseHandle(handle)

def status():
    app('--channel',chan,'--status-file',temp/'live.txt','--wait-ms',2000)
    return dict(row.split('=',1) for row in (temp/'live.txt').read_text().splitlines() if '=' in row)
def global_state():
    s=global_file.read_text().split()
    return float(s[0]),int(s[1])
def until(cond,timeout=6):
    end=time.monotonic()+timeout
    while time.monotonic()<end:
        if cond(): return True
        time.sleep(.15)
    return False
def controller(secs=7,export=None,**extra):
    files=['--export-report',str(temp/export)] if export else []
    return sp.Popen([build/'vrupscale.exe','--channel',chan,'--run-seconds',str(secs),'--report',str(temp/'msg.txt'),*files],
                    env=env|extra)
def start_server(secs=30,honor=True,**flags):
    sub=temp/'server'
    sub.mkdir(exist_ok=True)
    test='selftest-warp.exe' if '--warp' in sys.argv else 'selftest.exe'
    shutil.copyfile(build/test,sub/'selftest.exe')
    shutil.copyfile(build/'dxgi.dll',sub/'dxgi.dll')
    return sp.Popen([sub/'selftest.exe'],env=env|dict(VRUPSCALE_FORCE='1',VRUPSCALE_TEST_SCENE='1',
        VRUPSCALE_CONTROL=chan,VRUPSCALE_LOG=str(folder/'compositor.log'),VRUPSCALE_TEST_SERVE=str(secs),
        VRUPSCALE_TEST_SCALE_FILE=str(global_file) if honor else '',**flags),
        stdout=(temp/'server.txt').open('w'),stderr=sp.STDOUT)

def settings():
    app('--test-game-resolution','--test-steamvr-link','--report',temp/'self.txt')
    check('FAIL' not in (temp/'self.txt').read_text(),'upstream JSON and OpenVR manifest tests')
    p=temp/'defaults.ini'
    app('--settings',p,'--set','tint=0')
    ini=configparser.ConfigParser(); ini.read(p)
    u=ini['upscale']
    check((u['mode'],u['enabled'],u['sharpness'],u['upscaleFactor'],u['fxaa'])==('fsr','0','0.30','1.30','off'),'safe FSR 1 defaults')
    check(ini['general']['logLevel']=='1','Info logging by default')
    app('--settings',p,'--set','logLevel=debug')
    ini.read(p)
    check(ini['general']['logLevel']=='2','Debug logging selectable')
    app('--settings',p,'--set','logLevel=trace',expected=2)
    app('--settings',p,'--set','mode=3','--set','sharpness=0.25','--set','gazeArea=0.60','--set','processingArea=0.30')
    ini.read(p)
    check(ini['temporal']['localTrust']=='0.00' and ini['temporal']['residualTol']=='0.75' and u['sharpness']=='0.25' and ini['eyes']['processingArea']=='0.60','Hybrid, explicit override and patch invariant')
    app('--settings',p,'--set','processingArea=0.40','--set','gazeArea=0.40')
    ini.read(p)
    check(ini['eyes']['processingArea']=='0.40' and ini['temporal']['gazeArea']=='0.40',
          'validate the final area pair when reducing work before visible size')
    app('--settings',p,'--set','mode=0')
    ini.read(p)
    check(u['mode']=='temporal' and u['sharpness']=='1.00','upstream Temporal preset and mode ID')
    app('--settings',p,'--set','mode=2'); ini.read(p)
    check(u['mode']=='bilinear','Bilinear numeric compatibility')
    p.write_text('[upscale]\nmode=foo\nsharpness=nan\nupscaleFactor=bad\n')
    app('--settings',p,'--set','enabled=1'); ini.read(p)
    check(u['mode']=='fsr' and u['sharpness']=='0.30' and u['upscaleFactor']=='1.30','invalid file values fall back safely')
    app('--profile','../other','--set','enabled=1',expected=2)
    app('--settings',p,'--set','mode=bad',expected=2)
    app('--settings',p,'--set','sharpness=nan',expected=2)
    check(True,'invalid CLI input and path traversal rejected')
    for key in ('enabled=1garbage','automatic=UK','fxaa=anything','debugView=4','pixelPercent=11','renderPercent=11','renderPercent=101','renderPercent=25.5'):
        app('--settings',p,'--set',key,expected=2)
    p.write_text('[upscale]\nenabled=tomato\n')
    app('--settings',p,'--set','sharpness=0.25','--set','mode=hybrid')
    ini.read(p)
    check(u['enabled']=='0' and u['sharpness']=='0.25','invalid opt-in rejected, explicit values independent of CLI argument order')
    bad=chan+'.old'
    with mmap.mmap(-1,65536,tagname=bad) as shared:
        shared[:12]=struct.pack('<III',0x31505556,0,64)
        app('--channel',bad,'--status-file',temp/'incompatible','--wait-ms',0,expected=1)
        check('connected=0' in (temp/'incompatible').read_text() and shared[12:]==bytes(65536-12),'incompatible channel fails closed with no writes')
    mock=temp/'mock'; d=mock/'bin/win64'; d.mkdir(parents=True)
    shutil.copyfile(build/'vrupscale.exe',d/'vrcompositor.exe')
    dest=d/'dxgi.dll'; dest.write_bytes(b'unrelated')
    app('--install','--steamvr',mock,expected=5)
    app('--uninstall','--steamvr',mock,expected=5)
    check(dest.read_bytes()==b'unrelated','foreign proxy refused by install and uninstall')
    dest.unlink()
    app('--install','--steamvr',mock,'--set','mode=bad',expected=2)
    check(not dest.exists(),'invalid bundled profile update prevents installation')
    app('--install','--steamvr',mock)
    check(dest.read_bytes()==(build/'dxgi.dll').read_bytes(),'installed verified fork in mock tree')
    app('--uninstall','--steamvr',mock)
    check(not dest.exists(),'uninstalled only the fork')
    # Custom defaults must apply to the CLI and may never opt in another key.
    defaults=folder/'vrupscale.ini'
    original=defaults.read_bytes()
    app('--set','sharpness=0.45','--set','mode=hybrid')
    app('--set','enabled=1',expected=2)
    app('--settings',defaults,'--set','enabled=1','--set','liveRender=1')
    app('--profile','steam.app.554','--set','tint=1')
    game=next((folder/'profiles').glob('*-steam.app.554.ini'))
    prefs=configparser.ConfigParser(); prefs.read(game)
    saved=prefs['upscale']
    check(saved['liveRender']=='0','live render opt-in is never inherited from defaults')
    app('--profile','steam.app.554','--set','liveRender=maybe',expected=2)
    check(saved['mode']=='hybrid' and saved['enabled']=='0' and saved['sharpness']=='0.45' and saved['debugTint']=='1',
          'CLI inherits custom defaults for a new key and discards global opt-in')
    defaults.write_bytes(original)
    app('--profile','steam.app.554','--set','enabled=1')
    prefs.read(game)
    check(saved['mode']=='hybrid' and saved['enabled']=='1' and saved['sharpness']=='0.45',
          'saved settings survive a change of defaults')
    path=temp/'steamvr.vrsettings'
    path.write_text('{"steamvr":{"supersampleScale":0.591716,"supersampleManualOverride":true},"untouched":[1,2]}')
    journal.write_text('VRN1 1 0 0.591716 1\n')
    app('--restore-resolution')
    check(json.loads(path.read_text())=={'steamvr':{'supersampleScale':1,'supersampleManualOverride':False},'untouched':[1,2]} and not journal.exists(),'offline restore preserves unrelated values and Auto')
    journal.write_text('corrupt')
    app('--restore-resolution',expected=4)
    check(journal.exists(),'invalid journal retained, no blind overwrite')
    journal.unlink()
    (temp/'running').touch()
    for current,commit in [('0.591716 0',0),('0.591716 1',1)]:
        global_file.write_text(current)
        journal.write_text('VRN1 1 0 0.591716 %d\n'%commit)
        app('--restore-resolution')
        check(global_state()==(1,0) and not journal.exists(),'recover interrupted transaction phase '+str(commit))
    global_file.write_text('0.591716 0')
    journal.write_text('VRN1 1 0 0.591716 0\n')
    app('--restore-resolution',STUB_FAIL_BOOL='1')
    check(global_state()==(1,0) and not journal.exists(),'partial apply restored despite unavailable manual flag')
    global_file.write_text('0.591716 0')
    journal.write_text('VRN1 1 1 0.591716 0\n')
    app('--restore-resolution',expected=4)
    check(abs(global_state()[0]-.591716)<1e-5 and global_state()[1]==0 and not journal.exists(),
          'unexpected Auto override during interrupted Custom request preserved')
    global_file.write_text('0.591716 1')
    journal.write_text('VRN1 1 0 0.591716 1\n')
    app('--restore-resolution',STUB_FAIL_BOOL='1',expected=4)
    check(journal.exists() and global_state()[1]==1,'failed recovery stays pending')
    app('--restore-resolution')
    check(global_state()==(1,0) and not journal.exists(),'recovery retry restores both values')
    global_file.write_text('1.25 1')
    journal.write_text('VRN1 1 0 0.591716 1\n')
    app('--restore-resolution',expected=4)
    check(global_state()==(1.25,1) and not journal.exists(),'independent user override preserved')
    global_file.write_text('1 0')
    metrics=folder/'performance.csv'
    frames=folder/'frames.jsonl'
    frames.write_text('{"type":"gpu","pair":1,"batch":2,"ms":0.25}\n'+
                      '{"type":"gpu","pair":1,"batch":2,"ms":1.1.1}\n'+
                      '{"type":"gpu","pair":1,"batch":2,"ms":"account-name"}\n'+
                      '{"type":"gpu","pair":1,"batch":2,"ms":0.1,"offsetX":42}\n')
    metrics.write_text('tick,profile,private_header\n'+'7,'*16+'7\n')
    app('--channel',chan,'--export-report',temp/'filtered.zip','--wait-ms',0)
    with zipfile.ZipFile(temp/'filtered.zip') as archive:
        check(archive.read('performance.csv')==b'' and
              json.loads(archive.read('frames.jsonl'))==dict(type='gpu',pair=1,batch=2,ms=.25),
              'offline report removes unknown fields, malformed values and arbitrary headers')
    frames.unlink()
    metrics.unlink()
    for flag,reason in [('STUB_DASHBOARD','Dashboard visible'), ('STUB_PROP_ERR','verify the OpenVR application type'),
                        ('STUB_MISSING_OVERLAY','Required OpenVR interface missing'), ('STUB_INIT_ERR','OpenVR connection unavailable')]:
        package=temp/(flag+'.zip')
        app('--channel',chan,'--run-seconds',1,'--export-report',package,**{flag:'1'})
        with zipfile.ZipFile(package) as z:
            snapshot=z.read('controller.txt').decode()
            check(reason in snapshot and 'steam.app.' not in snapshot and 'profileEnabled=0' in snapshot and
                  'verified=0' in snapshot and 'requestedMode=1' in snapshot and 'original0=N/A' in snapshot,
                  'sanitized disconnected diagnostics '+flag)

def live():
    server=start_server(65)
    proc=None
    try:
        time.sleep(1.5)
        check(status()['enabled']=='0','no controller starts in passthrough')
        no_sdk(server,'passthrough')
        app('--profile','steam.app.123','--set','enabled=1','--set','mode=hybrid')
        app('--profile','steam.app.222','--set','enabled=1','--set','automatic=0','--set','mode=dlss')
        for flags in ({'STUB_OVERLAY':'1'},{'STUB_DASHBOARD':'1'},{'STUB_OWNER':'12'},{'STUB_INTERNAL':'1'},{'STUB_PROP_ERR':'2'},{'STUB_PID':'0'}):
            proc=controller(1,**flags)
            check(proc.wait(5)==0 and status()['enabled']=='0' and not journal.exists(),'excluded '+str(flags))
        proc=controller(4,export='partial.zip',STUB_FAIL_BOOL='1')
        check(proc.wait(8)==0 and global_state()==(1,0) and not journal.exists() and status()['enabled']=='0' and
              'did not confirm' in (temp/'msg.txt').read_text(),'partial setting write rolls back on the live controller')
        with zipfile.ZipFile(temp/'partial.zip') as archive:
            summary=archive.read('controller.txt')
            check(b'pauseReason=request_failed' in summary and b'steam.app.' not in summary,
                  'sanitized report distinguishes failed writes from rejected dimensions')
        proc=controller(25)
        check(until(journal.exists,7),'journal created before automatic change')
        check(until(lambda:status()['eye0'].startswith('923x1000->1200x1300') and status()['eye1'].startswith('923x1000->1200x1300')),'both eyes measured at the restored target')
        check(abs(global_state()[0]-1/1.3**2)<1e-5 and global_state()[1]==1,'scale divided by factor squared')
        app('--channel',chan,'--trace-seconds','3')
        time.sleep(1.2)
        check(status()['mode']=='hybrid' and int(status()['temporalJobs'])>0,'Hybrid uses Temporal')
        no_sdk(server,'Hybrid')
        check(status()['runtime']=='2.15.0' and int(status()['bothEyeSamples'])>0,'numeric runtime and paired GPU timings')
        scene.write_text('steam.app.999')
        check(until(lambda:not journal.exists() and status()['enabled']=='0') and global_state()==(1,0),'unknown game restores and passes through')
        scene.write_text('steam.app.222')
        check(until(lambda:status()['requested']=='dlss' and status()['active']=='fsr'),'missing SDK uses FSR 1')
        no_sdk(server,'DLSS-to-FSR-1 fallback')
        check('mode=dlss' in next((folder/'profiles').glob('*222.ini')).read_text(),'saved choice intact')
        check(until(lambda:status()['traceSecondsLeft']=='0'),'trace expires')
        check(until(lambda:int(status()['bothEyeSamples'])>0),'both-eye GPU timing counts a single spatial array dispatch')
        app('--channel',chan,'--reset-history')
        app('--channel',chan,'--export-report',temp/'report.zip')
        with zipfile.ZipFile(temp/'report.zip') as z:
            records=z.read('frames.jsonl').splitlines()
            check(records and all(json.loads(x) for x in records) and z.testzip() is None,'readable JSONL and valid ZIP CRCs')
            layouts=[json.loads(r) for r in records if json.loads(r)['type']=='layout']
            check(layouts and {x['eye'] for x in layouts}=={0,1} and
                  all(x['rtW'] and x['rtH'] and x['kind']==1 and x['eligible'] for x in layouts),
                  'sanitized draw geometry distinguishes horizontal halves including repeated draws')
            decisions=[json.loads(r) for r in records if json.loads(r)['type']=='dispatch']
            check(any(d['updated'] and d['work'] and d['search'] and d['history'] and d['bytes'] for d in decisions),'GPU-confirmed history update, memory and dispatch counts')
            check(any(d['work'] and not d['history'] and not d['search'] for d in decisions),'spatial dispatch without temporal work')
            report=b''.join(z.read(f) for f in z.namelist())
            check(not any(x in report for x in [b'Users\\',b'steam.app.',b'gazeOffset',b'VRCFT',b'offsetX']), 'sanitized report')
        # A non-blocking timestamp can still be in flight, so require a dispatch, not every stage.
        sp.run([sys.executable,root/'tools/review_report.py',temp/'report.zip','--require-stereo','--require-trace'],
               env=env,stdout=sp.DEVNULL,timeout=10,check=True)
        check(True,'offline report review reads both eyes, processing and retained trace')
        scene.write_text('steam.app.123')
        check(until(journal.exists),'second scene activates')
        proc.kill(); proc.wait()
        check(until(lambda:status()['enabled']=='0',5),'lost heartbeat fails closed')
        scene.write_text('steam.app.999')
        proc=controller(2)
        check(proc.wait(6)==0 and global_state()==(1,0) and not journal.exists(),'next controller recovers after crash')
        check('SetInt32' not in (temp/'calls.txt').read_text(),'per-game multiplier never written')
    finally:
        if proc and proc.poll() is None: proc.terminate(); proc.wait()
        if server.poll() is None: server.terminate()
        server.wait()
    server=start_server(18,False)
    try:
        scene.write_text('steam.app.123')
        proc=controller(12,export='ignored.zip')
        check(until(journal.exists,6) and until(lambda:not journal.exists(),9),'ignored resolution request rolled back')
        # Restoration is acknowledged by OpenVR, passthrough by the independent compositor tick.
        check(global_state()==(1,0) and until(lambda:(s:=status())['enabled']=='0' and s['eyes']=='0' and
              s['bothEyeSamples']=='0',1.5),'unsupported game stays in passthrough and clears its measurements')
        check(proc.wait(6)==0 and 'Unverified' in (temp/'msg.txt').read_text(),'measured failure reported')
        with zipfile.ZipFile(temp/'ignored.zip') as archive:
            summary=archive.read('controller.txt')
            check(b'pauseReason=unverified_dimensions' in summary and b'observed0=1200x1300' in summary and
                  b'observed1=1200x1300' in summary and b'steam.app.' not in summary,
                  'last measured sizes retained in the report after automatic rollback')
    finally:
        if server.poll() is None: server.terminate()
        server.wait()
def verified_export():
    # Keep only this session in the example. All files belong to this temporary
    # fixture. A successful export contains a live snapshot from before shutdown.
    for name in ('frames.jsonl','performance.csv'):
        path=folder/name
        if path.exists(): path.rename(temp/('previous-'+name))
    scene.write_text('steam.app.445')
    global_file.write_text('1 0')
    app('--profile','steam.app.445','--set','mode=hybrid','--set','upscaleFactor=1.30',
        '--set','enabled=1','--set','patch=1','--set','temporalArea=0.40')
    server=start_server(16)
    try:
        time.sleep(1.2)
        out=temp/'verified.zip'
        app('--channel',chan,'--run-seconds',8,'--trace-seconds',5,'--reset-history','--export-report',out)
        no_sdk(server,'bounded capture')
        check(global_state()==(1,0) and not journal.exists(),'bounded capture restores the original scale on exit')
        with zipfile.ZipFile(out) as z:
            c=z.read('controller.txt')
            if '--deferred' in sys.argv:
                server_log=(temp/'server.txt').read_text(errors='replace')
                check('ok   compositor draws recorded into a deferred context' in server_log,
                      'the integration server is executing deferred command lists')
            if '--warp' in sys.argv:
                check(b'vendor=5140' in z.read('status.txt'),'software integration ran on the WARP adapter')
            check(b'verified=1' in c and b'original0=1200x1300' in c and b'original1=1200x1300' in c and
                  b'pauseReason=none' in c and b'active=hybrid' in z.read('status.txt') and
                  b'traceSecondsLeft=0' in z.read('status.txt') and z.testzip() is None,
                  'verified stereo and bounded trace after combined history reset')
            body=b''.join(z.read(f) for f in z.namelist())
            check(not any(x in body for x in (b'Users\\',b'steam.app.',b'gazeOffset',b'VRCFT',b'offsetX',
                  b'offsetY',b'Test.',str(temp).encode())),'verified report contains no local path, identity or coordinates')
        reviewed=sp.run([sys.executable,root/'tools/review_report.py',out,'--require-reduction','--require-patch'],
                        env=env,capture_output=True,timeout=10)
        if reviewed.returncode: print(reviewed.stdout.decode(errors='replace'))
        check(reviewed.returncode==0,'independent reduction and local patch evidence in the exported ZIP')
    finally:
        if server.poll() is None: server.terminate()
        server.wait()

def routes():
    scene.write_text('steam.app.774')
    global_file.write_text('1 0')
    app('--profile','steam.app.774','--set','mode=fsr','--set','enabled=1','--set','upscaleFactor=1.30')
    server=start_server(38)
    proc=None
    try:
        time.sleep(1.3)
        proc=controller(2,export='mirror.zip',STUB_DRIVER='pico',STUB_VALUE='100',STUB_MIRROR='1')
        check(proc.wait(6)==0 and global_state()==(1,0) and not journal.exists(),'PICO mirror open leaves global Auto intact')
        with zipfile.ZipFile(temp/'mirror.zip') as z:
            snapshot=z.read('controller.txt')
            check(b'pauseReason=mirror_open' in snapshot and b'route=pico' in snapshot,'mirror cause is actionable in the report')
        proc=controller(3,export='unknown-mirror.zip',STUB_DRIVER='vrlink',STUB_VALUE='100',STUB_MIRROR_ERROR='5')
        check(proc.wait(7)==0 and global_state()==(1,0) and not journal.exists(),'unknown Steam Link mirror state leaves Auto intact')
        with zipfile.ZipFile(temp/'unknown-mirror.zip') as z:
            check(b'pauseReason=mirror_open' in z.read('controller.txt'),'unknown mirror state pauses automatic measurement')
        proc=controller(9,export='wrongsize.zip',STUB_DRIVER='vrlink',STUB_VALUE='137')
        check(until(lambda:status()['referenceW']=='1405' and status()['eyes']=='0',5),
              'expected size uses square root of the app percentage and excludes a smaller stream')
        check(proc.wait(14)==0 and global_state()==(1,0) and not journal.exists(),'wrong-size pair never triggers scaling')
        with zipfile.ZipFile(temp/'wrongsize.zip') as z:
            check(b'pauseReason=missing_pair' in z.read('controller.txt'),'excluded sizes time out safely')
        proc=controller(7,export='matching.zip',STUB_DRIVER='vrlink',STUB_VALUE='100')
        check(until(lambda:journal.exists() and status()['referenceW']=='923' and status()['eyes']=='2',6),
              'Steam Link matching inputs allow verification against the lower target')
        check(proc.wait(10)==0 and global_state()==(1,0) and not journal.exists(),'streaming test restores global Auto')
        with zipfile.ZipFile(temp/'matching.zip') as z:
            check(b'verified=1' in z.read('controller.txt') and b'route=vrlink' in z.read('controller.txt'),
                  'matching Steam Link mock verifies both eyes')
    finally:
        if proc and proc.poll() is None: proc.terminate(); proc.wait()
        if server.poll() is None: server.terminate()
        server.wait()

def requests():
    key='steam.app.9123'
    scene.write_text(key)
    global_file.write_text('1 0')
    def update(*values):
        app('--profile',key,*[a for v in values for a in ('--set',v)])
    def report(name):
        with zipfile.ZipFile(temp/name) as z:
            return dict(row.split('=',1) for row in z.read('controller.txt').decode().splitlines() if '=' in row)
    def stop():
        if proc and proc.poll() is None: proc.terminate(); proc.wait()
        if server.poll() is None: server.terminate()
        server.wait()
    def active():
        return journal.exists() and global_state()==(.25,1)
    stream=dict(STUB_DRIVER='vrlink',STUB_VALUE='100')
    update('mode=fsr','enabled=1','automatic=1','renderPercent=25','upscaleFactor=1.5')
    server=start_server(70,VRUPSCALE_TEST_FULL_TARGETS='1')
    proc=None
    try:
        time.sleep(1.3)
        proc=controller(9,export='unlabeled.zip',**stream)
        check(proc.wait(14)==0 and global_state()==(1,0) and not journal.exists() and
              report('unlabeled.zip')['pauseReason']=='missing_pair',
              'unlabeled Steam Link inputs cannot trigger automatic reduction')
        update('liveRender=1')
        proc=controller(8,export='request.zip',**stream)
        check(until(lambda:active() and status()['referenceW']=='600' and status()['eyes']=='0'),
              'live SteamVR request lowers game input without labeling the two full targets')
        before=journal.read_bytes()
        update('upscaleFactor=2')
        check(until(lambda:status()['upscaleFactor'].startswith('2')) and active() and journal.read_bytes()==before,
              'independent 2x working scale keeps one 25% request and the same journal')
        check(proc.wait(12)==0 and not journal.exists() and global_state()==(1,0),
              'controller close restores previous global Auto and scale')
        snap=report('request.zip')
        check(snap['automatic']=='0' and snap['liveRender']=='1' and snap['verified']=='0' and
              snap.get('estimatedInput')==snap.get('matchingContent')=='600x650' and
              snap.get('workingImage')==snap.get('fsrBuffer')=='1200x1300' and snap.get('gameTexture')=='600x650',
              'report separates matching active image, working size, game surface and unverified stereo')
        proc=controller(14,**stream)
        check(until(active),'repeat request')
        scene.write_text('steam.app.777')
        check(until(lambda:global_state()==(1,0) and not journal.exists() and status()['enabled']=='0'),
              'switch to another game restores scale and never inherits opt-in')
        scene.write_text(key)
        check(until(active),'per-game choice resumes only on return to selected game')
        global_file.write_text('1.24 1')
        check(until(lambda:not journal.exists() and status()['enabled']=='0') and global_state()==(1.24,1),
              'independent SteamVR user change cancels the live request and wins')
        check(proc.wait(18)==0 and global_state()==(1.24,1),'external edit is not re-applied on close')
        global_file.write_text('0.2 1')
        proc=controller(3,export='floor.zip',**stream)
        check(proc.wait(7)==0 and not journal.exists() and global_state()==(.2,1) and
              report('floor.zip')['pauseReason']=='invalid_target' and '20' in (temp/'msg.txt').read_text(encoding='utf-8'),
              '20% global baseline cannot silently request a 5% global scale')
        global_file.write_text('1 0')
        for blocked in ({'STUB_MIRROR':'1'},{'STUB_MIRROR_ERROR':'5'},{'STUB_DASHBOARD':'1'},{'STUB_OWNER':'11'}):
            log=temp/'calls.txt'
            n=log.stat().st_size
            proc=controller(2,**stream,**blocked)
            check(proc.wait(6)==0 and global_state()==(1,0) and not journal.exists() and
                  b'SetFloat' not in log.read_bytes()[n:],'no live writes for '+str(blocked))
    finally:
        stop()
    server=start_server(22,honor=False,VRUPSCALE_TEST_FULL_TARGETS='1')
    try:
        time.sleep(1.3)
        proc=controller(5,export='ignored.zip',**stream)
        check(proc.wait(9)==0 and not journal.exists() and global_state()==(1,0),'unresponsive game request restores')
        snap=report('ignored.zip')
        check(snap['estimatedInput']=='600x650' and snap.get('originalSizeInput')=='1200x1300' and
              'matchingContent' not in snap and snap['verified']=='0',
              'a game retaining the original dimensions is distinguished from a bypass')
        update('renderPercent=20')
        proc=controller(5,**stream)
        # The stub persists an OpenVR float with nine significant digits.
        def at_floor():
            value,manual=global_state()
            return journal.exists() and manual==1 and ctypes.c_float(value).value==ctypes.c_float(.2).value
        check(until(at_floor),'exact 20% request is inside the supported range')
        check(proc.wait(8)==0 and not journal.exists() and global_state()==(1,0),'exact boundary request restores')
        update('renderPercent=25')
    finally:
        stop()
    server=start_server(30,honor=False,VRUPSCALE_TEST_NO_SCENE_DRAW='1')
    try:
        time.sleep(1.3)
        proc=controller(9,export='bypass.zip',STUB_DRIVER='pico',STUB_VALUE='90')
        check(until(active),'PICO request is independent of sampled compositor draws')
        check(proc.wait(13)==0 and not journal.exists() and global_state()==(1,0),'PICO request restored')
        snap=report('bypass.zip')
        check(snap['route']=='pico' and snap['appPercent']=='90' and snap['estimatedInput']=='569x617' and
              'matchingContent' not in snap and snap['verified']=='0' and 'bypass' in (temp/'msg.txt').read_text(encoding='utf-8'),
              'a bypassed PICO route cannot report observed input or FSR success')
        proc=controller(5,export='other.zip',STUB_DRIVER='other',STUB_VALUE='100')
        check(until(active),'another eligible OpenVR driver can also request resolution')
        update('enabled=0')
        check(until(lambda:global_state()==(1,0) and not journal.exists()),'profile disable restores SteamVR')
        check(proc.wait(9)==0 and report('other.zip')['route']=='unknown','unrecognized driver stays unlabeled')
    finally:
        stop()

def changes():
    scene.write_text('steam.app.333')
    global_file.write_text('1 0')
    resize=temp/'resize'
    one=temp/'mono'
    server=start_server(95,VRUPSCALE_TEST_ONE_EYE=str(one),VRUPSCALE_TEST_RESIZE=str(resize))
    key='steam.app.333'
    def update(*values):
        args=[a for v in values for a in ('--set',v)]
        app('--profile',key,*args)
    proc=None
    try:
        update('enabled=1','mode=fsr','upscaleFactor=1')
        proc=controller(76)
        check(until(lambda:status()['active']=='fsr' and '1200x1300->1200x1300' in status()['eye0']) and
              not journal.exists(),'native profile leaves SteamVR alone')
        update('renderPercent=25','upscaleFactor=1.5')
        def independent():
            s=status()
            return all(s['eye'+str(i)].startswith('600x650->900x975') for i in range(2))
        check(until(independent,10) and abs(global_state()[0]-.25)<1e-5,
              '25% render and independent 1.50x output in both eyes')
        time.sleep(.9)
        update('upscaleFactor=2')
        check(until(lambda:status()['eye0'].startswith('600x650->1200x1300'),10) and abs(global_state()[0]-.25)<1e-5,
              'changing upscale keeps explicit 25% render')
        update('renderPercent=0')
        for opt,ratio,size in [('upscaleFactor=1.5',1/(1.5**2),'800x867'),
                               ('pixelPercent=50',.50,'849x919'),('pixelPercent=70',.70,'1004x1088')]:
            update(opt)
            def match():
                s=status()
                return all(s['eye'+str(i)].startswith(size+'->1200x1300') for i in range(2))
            check(until(match,10) and abs(global_state()[0]-ratio)<1e-5,
                  'no compounding, both rounded dimensions restored at '+opt)
            time.sleep(.8)
        update('mode=hybrid','followGaze=1','patch=1','processingArea=0.5','fxaa=after')
        check(until(lambda:status()['mode']=='hybrid' and status()['patch']=='1' and status()['fxaa']=='0'),
              'same-scale patch switch skips FXAA')
        app('--channel',chan,'--trace-seconds',2)
        time.sleep(1.3)
        trace=[json.loads(line) for line in (folder/'frames.jsonl').read_text().splitlines() if line.endswith('}')]
        patch=[d for d in trace if d['type']=='dispatch' and d['history'] and d['composition'] and d['updated']]
        check(patch and all(0<d['work']<d['composition'] and d['cache'] and not d['outer'] and not d['fxaa'] for d in patch),
              'temporal patch dispatches stay local, cache and composition run, no OUTER or FXAA')
        update('mode=fsr','patch=1','followGaze=1')
        app('--channel',chan,'--trace-seconds',2)
        time.sleep(1.6)
        trace=[json.loads(line) for line in (folder/'frames.jsonl').read_text().splitlines() if line.endswith('}')]
        patch=[d for d in trace if d['type']=='dispatch' and not d['history'] and d['composition'] and d['updated']]
        check(patch and all(0<d['work']<d['composition'] and not d['cache'] and not d['search'] and not d['outer'] and not d['fxaa'] for d in patch),
              'spatial patch has no history, flow, input cache, OUTER or FXAA')
        update('enabled=0')
        check(until(lambda:status()['enabled']=='0' and not journal.exists()) and global_state()==(1,0),'disable restores Auto')
        one.touch()
        update('enabled=1')
        time.sleep(7.9)
        check(not journal.exists() and status()['enabled']=='0' and global_state()==(1,0),'one missing eye prevents automatic reduction')
        one.unlink()
        update('enabled=0')
        time.sleep(.7)
        update('enabled=1')
        check(until(lambda:journal.exists() and status()['eye1'].startswith('1004x1088->1200x1300'),9),'both eyes resume after fresh opt-in')
        time.sleep(.9)
        resize.touch()
        check(until(lambda:not journal.exists() and status()['enabled']=='0',10) and global_state()==(1,0),'dynamic size drift invalidates verification and rolls back')
        resize.unlink()
        update('enabled=0')
        time.sleep(.7)
        update('enabled=1')
        check(until(lambda:journal.exists() and status()['enabled']=='1',9),'fresh automatic session')
        time.sleep(.8)
        global_file.write_text('1.24 1')
        check(until(lambda:not journal.exists() and status()['enabled']=='0') and global_state()==(1.24,1),'live independent user override wins')
        update('automatic=0')
        check(until(lambda:status()['enabled']=='1') and global_state()==(1.24,1) and not journal.exists(),'manual mode remains usable after conflict')
    finally:
        if proc and proc.poll() is None: proc.terminate(); proc.wait()
        if server.poll() is None: server.terminate()
        server.wait()

if __name__=='__main__':
    print(temp,flush=True)
    settings()
    if not {'--fast','--routes','--request'}.intersection(sys.argv):
        if '--changes' not in sys.argv and '--export' not in sys.argv: live()
        if '--live' not in sys.argv and '--export' not in sys.argv: changes()
        if '--changes' not in sys.argv and '--live' not in sys.argv: verified_export()

    if '--routes' in sys.argv or not suite_flags.intersection(sys.argv): routes()
    if '--request' in sys.argv or not suite_flags.intersection(sys.argv): requests()
