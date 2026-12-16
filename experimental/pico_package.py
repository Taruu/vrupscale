"""Package only the experimental adapter and launchers. Never archive a staged driver tree."""
from pathlib import Path
import hashlib
import sys
import zipfile

src=Path(__file__).resolve().parent
repo=src.parent
folder=Path(sys.argv[1]).resolve()
if folder!=repo/'build/experimental/pico-session':
    raise ValueError('Expected the private build folder')
archive=folder.parent/'PicoDirect-0.7.5-lab-x64.zip'
items={
    'driver_pico.dll': (folder/'driver_pico.dll').read_bytes(),
    'pico_session.ps1': (src/'pico_session.ps1').read_bytes(),
    'PICO.md': (src/'PICO.md').read_bytes(),
    'LICENSE': (repo/'LICENSE').read_bytes(),
    'Valve-LICENSE.txt': (repo/'third_party/openvr/LICENSE.txt').read_bytes(),
    'FidelityFX-LICENSE.txt': (repo/'third_party/ffx/LICENSE.txt').read_bytes(),
}
# Keep the archive independent of the checkout's Git line-ending policy.
for name,data in items.items():
    if name!='driver_pico.dll':
        items[name]=data.replace(b'\r\n',b'\n')
for mode in ('Check','Standalone','Games'):
    items['Pico-'+mode+'.cmd']=(
        '@echo off\r\n'
        'powershell.exe -NoProfile -File "%~dp0pico_session.ps1" -Mode '+mode+'\r\n'
        'if errorlevel 1 (pause & exit /b 1)\r\n'
        + ('pause\r\n' if mode=='Check' else '')
    ).encode('ascii')
with zipfile.ZipFile(archive,'w') as package:
    for name,data in items.items():
        if name!='driver_pico.dll':
            (folder/name).write_bytes(data)
        package.writestr(zipfile.ZipInfo('PicoDirect-0.7.5-lab-x64/'+name),data,
                         compress_type=zipfile.ZIP_DEFLATED,compresslevel=9)
with zipfile.ZipFile(archive) as package:
    for name,data in items.items():
        if package.read('PicoDirect-0.7.5-lab-x64/'+name)!=data:
            raise ValueError('Wrong archive content for '+name)
    if package.testzip() is not None or len(package.namelist())!=len(items):
        raise ValueError('Unexpected PICO package contents')
print(archive.name,hashlib.sha256(archive.read_bytes()).hexdigest())
