"""Native Windows x64 or cross MinGW-w64 build. No system install required."""
from pathlib import Path
import concurrent.futures, os, re, subprocess as sp, sys, zipfile

root = Path(__file__).resolve().parents[1]
os.chdir(root)
build = Path('build')
build.mkdir(exist_ok=True)
local = root/'build/toolchain/mingw64/bin'
if local.exists():
    os.environ['PATH'] = str(local) + os.pathsep + os.environ['PATH']
prefix = '' if os.name == 'nt' else 'x86_64-w64-mingw32-'
cc, cxx, rc = [os.getenv(key, prefix + name) for key,name in
               [('CC','gcc'),('CXX','g++'),('WINDRES','windres')]]
version = re.search(r'#define VU_VERSION_STR "(.*?)"',Path('src/common.h').read_text()).group(1)
def run(*args):
    sp.run(list(map(str,args)),check=True)
def stale(out, deps):
    return not out.exists() or any(Path(d).stat().st_mtime_ns>out.stat().st_mtime_ns for d in [*deps, __file__])
def compile_one(task):
    src, out, args, deps = task
    out.parent.mkdir(exist_ok=True,parents=True)
    if stale(out,[src,*deps]):
        print(src,flush=True)
        run(cxx if str(src).endswith('.cpp') else cc,*args,'-c',src,'-o',out)
def make(name, sources, flags, link, deps, resource=None):
    objs, tasks = [], []
    for src in sources:
        o = build/'obj'/name/(Path(src).stem+'.o')
        objs.append(o)
        args = flags + (['-std=c++17'] if str(src).endswith('.cpp') else ['-w'])
        tasks.append((src,o,args,deps))
    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        list(pool.map(compile_one, tasks))
    if resource:
        o=build/'obj'/name/'resource.o'
        objs.append(o)
        if stale(o,[resource,'src/common.h','app/app.manifest','CHANGELOG.md']):
            run(rc,'-DVU_RC_VERSION='+version.replace('.',',')+',0','-DVU_RC_VERSION_STR=\\"'+version+'\\"',
                '-Iapp',resource,'-O','coff','-o',o)
    if stale(build/name,objs):
        run(cxx,*objs,'-static','-s','-Wl,--no-insert-timestamp','-o',build/name,*link)
    print('built',name, flush=True)

if '--shaders' in sys.argv:
    if os.name != 'nt': sys.exit('Use tools/shaders.sh under Wine')
    (build/'asm').mkdir(exist_ok=True)
    run(cxx,'-std=c++17','-Isrc','-O1','tools/compile_shaders.cpp','-static','-o','build/compile_shaders.exe')
    run('build/compile_shaders.exe','shaders','third_party/ffx','build/shaders.new','build/asm')
    os.replace('build/shaders.new','src/gen/shaders.bin')
flags=['-O2','-Wall','-Wno-unknown-pragmas','-D__USE_MINGW_ANSI_STDIO=1','-D_WIN32_WINNT=0x0A00']
win=flags+['-DUNICODE','-D_UNICODE']
hdr=list(Path('src').glob('*.h'))
if '--app' not in sys.argv:
    mh='third_party/minhook/src/'
    make('dxgi.dll', [mh+f+'.c' for f in ('buffer','hook','trampoline','hde/hde64')]+
        ['src/vtables.c','src/exports.S','src/shader_pack.S']+sorted(Path('src').glob('*.cpp')),
        win+['-DWIN32_LEAN_AND_MEAN','-Isrc','-Ithird_party/ffx','-Ithird_party/minhook/include',
             '-fno-exceptions','-Wno-unused-function'],
        ['-shared','src/exports.def','-luuid','-ldxguid','-mwindows'],
        hdr+['src/gen/shaders.bin','src/exports.def'],'src/version.rc')
    make('selftest.exe',['test/fake_compositor.cpp'],flags,['-ld3d11','-luuid','-ldxguid'],
        hdr+list(Path('test').glob('*.inc')))
    if '--warp' in sys.argv:
        make('selftest-warp.exe',['test/fake_compositor.cpp'],flags+['-DVU_TEST_WARP'],['-ld3d11','-luuid','-ldxguid'],
            hdr+list(Path('test').glob('*.inc')))
if '--dll' not in sys.argv:
    # Recent MinGW toolchains inject a second manifest unless the default endfile spec is replaced.
    spec = sp.check_output([cxx,'-dumpspecs'],text=True).split('*endfile:\n')[1].split('\n\n')[0]
    extra=[]
    if 'default-manifest.o' in spec:
        Path('build/no-manifest.specs').write_text('*endfile:\n'+spec.replace('%:if-exists(default-manifest.o%s)','')+'\n\n')
        extra=['-specs=build/no-manifest.specs']
    make('vrupscale.exe',['app/'+x+'.cpp' for x in ('core','main','gameres','vrlink','controller','report')],
        win+['-municode','-DVU_APP_VERSION="'+version+'"'],
        ['-municode','-mwindows','-lcomctl32','-lversion','-lshell32','-lole32','-luuid','-ladvapi32','-lcomdlg32',*extra],
        hdr+list(Path('app').glob('*.h')),'app/app.rc')
    make('StereoCheck.exe',['app/stereo_check.cpp','app/core.cpp','src/shaders.cpp','src/shader_pack.S'],
        win+['-municode','-DVU_APP_VERSION="'+version+'"'],
        ['-municode','-lversion','-lshell32','-lole32','-luuid','-ladvapi32','-ld3d11','-ldxgi','-ld3dcompiler_47'],
        hdr+['src/gen/shaders.bin','app/check_fsr.h','app/core.h','app/json.h','app/check_layout.h','app/check_renderer.h','third_party/openvr/openvr_capi.h'])
    if '--tests' in sys.argv:
        run(cc,'-O2','-Wall','-shared','test/stub/openvr_stub.c','-o','build/openvr_stub.dll')
        run(cxx,*win,'-std=c++17','test/log_queue.cpp','-static','-o',build/'log_queue.exe')
        appobjs=[build/'obj/vrupscale.exe'/(s+'.o') for s in ('core','gameres','vrlink','controller','report','resource')]
        run(cxx,*win,'-std=c++17','-DVU_APP_VERSION="'+version+'"','test/native_ui.cpp',*appobjs,
            '-static','-o',build/'native_ui.exe','-lcomctl32','-lversion','-lshell32','-lole32',
            '-luuid','-ladvapi32','-lcomdlg32','-lgdiplus','-lgdi32',*extra)
if '--package' in sys.argv:
    name='VRUpscaleNext-'+version+'-x64'
    files={'StereoCheck.exe':'build/StereoCheck.exe','StereoCheck.cmd':'tools/StereoCheck.cmd',
           'FSR1Compare.cmd':'tools/FSR1Compare.cmd',
           'FSR1Check.cmd':'tools/FSR1Check.cmd','FSR1ProxyCheck.cmd':'tools/FSR1ProxyCheck.cmd',
           'vrupscale.exe':'build/vrupscale.exe','openvr_api.dll':'third_party/openvr/openvr_api.dll',
           'payload/dxgi.dll':'build/dxgi.dll','selftest/dxgi.dll':'build/dxgi.dll','selftest/selftest.exe':'build/selftest.exe',
           'selftest/selftest.cmd':'tools/selftest.cmd','Restore.cmd':'tools/Restore.cmd','Preflight.cmd':'tools/Preflight.cmd',
           'README.md':'README.md',
           'CHANGELOG.md':'CHANGELOG.md','LICENSES/vrupscale-MIT.txt':'LICENSE','LICENSES/Rubik-OFL.txt':'third_party/rubik/OFL.txt'}
    for lib in ('ffx','openvr','minhook'):
        files['LICENSES/'+lib+'.txt']='third_party/'+lib+'/LICENSE.txt'
    for p in sorted(Path('docs').glob('*.md')): files[p.as_posix()]=p
    with zipfile.ZipFile(build/(name+'.zip'),'w',zipfile.ZIP_DEFLATED) as z:
        for dst,src in sorted(files.items()):
            dest=build/'pkg'/name/dst
            dest.parent.mkdir(exist_ok=True,parents=True)
            content=Path(src).read_bytes()
            if dest.suffix=='.cmd':
                content=content.replace(b'\r\n',b'\n').replace(b'\n',b'\r\n')
            dest.write_bytes(content)
            entry=zipfile.ZipInfo(name+'/'+dst)
            entry.create_system=0
            entry.external_attr=0x20
            z.writestr(entry,content,compress_type=zipfile.ZIP_DEFLATED,compresslevel=9)
    print('Packaged',name)

