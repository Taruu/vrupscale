"""Offline diagnostic reader checks. No report contents are extracted or printed."""
from pathlib import Path
import tempfile
import zipfile
import sys
import subprocess as sp

root=Path(__file__).resolve().parents[1]
folder=Path(tempfile.mkdtemp(dir=root/'build',prefix='review-'))
reader=root/'tools/review_report.py'

def check(name,inputs,status,*extra):
    path=folder/(name+'.zip')
    with zipfile.ZipFile(path,'w') as archive:
        for member,data in inputs.items():
            archive.writestr(member,data)
    result=sp.run([sys.executable,reader,path,*extra],capture_output=True,timeout=10)
    assert result.returncode==status and b'private-string' not in result.stdout+result.stderr,(name,result)
    print('PASS',name)
    return result.stdout

empty={'status.txt':'connected=0\n','performance.csv':'','frames.jsonl':'','README.txt':'private-string'}
check('offline',empty,0)
live='profileEnabled=1\nliveRender=1\nautomatic=0\nbaseScale=1.5\nappliedScale=0.375\nestimatedInput=1440x1440\n'
request=empty|{'controller.txt':live+'matchingContent=1440x1440\ngameTexture=2900x2900\nworkingImage=2880x2880\nfsrBuffer=2976x2976\n'}
result=check('live SteamVR scale and distinct sizes',request,0)
assert b'from 150.0% to 37.5%' in result and b'Game texture 2900x2900' in result and b'FSR buffer 2976x2976' in result
assert b'No matching game input' in check('unobserved live request',empty|{'controller.txt':live},0)
check('live request never verifies automatic reduction',request,1,'--require-reduction')
check('invalid buffer dimensions stay private',empty|{'controller.txt':live+'fsrBuffer=private-string\n'},2)
check('stereo evidence required',empty,1,'--require-stereo')
check('trace evidence required',empty,1,'--require-trace')
check('unexpected archive member',empty|{'../secret':'private-string'},2)
check('malformed trace',empty|{'frames.jsonl':'{"type":"gpu","ms":NaN}\n'},2)
check('unknown status mode',empty|{'status.txt':'connected=1\nactive=private-string\n'},2)
check('no arbitrary fields',empty|{'frames.jsonl':'{"type":"gpu","ms":"private-string"}\n'},2)
layout='{"type":"layout","kind":2,"eye":1,"eligible":1}\n'
assert b'vertical 1' in check('vertical layout',empty|{'frames.jsonl':layout},0)
check('invalid layout kind',empty|{'frames.jsonl':layout.replace('"kind":2','"kind":8')},2)
check('invalid layout eye',empty|{'frames.jsonl':layout.replace('"eye":1','"eye":3')},2)
check('invalid layout eligibility',empty|{'frames.jsonl':layout.replace('"eligible":1','"eligible":3')},2)
check('invalid dispatch',empty|{'frames.jsonl':'{"type":"dispatch","updated":1,"history":1,"reset":0,"composition":100,"fxaa":32,"outer":0}\n'},1)
session='verified=1\nprofileEnabled=1\nautomatic=1\noriginal0=2160x2160\noriginal1=2160x2160\nrequestedPixelPercent=59.172\n'
info='connected=1\nrequested=hybrid\nactive=hybrid\nhooks=1\nmixedEyes=0\n'
eyes=''.join(f'eye{i}=1662x1662->2160x2160 visible 864x864 work 1088x1088\n' for i in range(2))
pair=empty|{'controller.txt':session,'status.txt':info+eyes}
summary=check('verified stereo',pair,0,'--require-stereo')
independent=pair|{'controller.txt':session.replace('59.172','25')+'requestedUpscaleFactor=1.500\n',
                  'status.txt':info+eyes.replace('1662','1080').replace('2160','1620')}
check('independent input and output',independent,0,'--require-reduction')
check('incorrect output factor',independent|{'status.txt':independent['status.txt'].replace('1620','2160')},1)
assert summary.count(b'59.20% input pixels')==2
check('inconsistent sizes',pair|{'status.txt':info+eyes.replace('1662','1920',1)},1)
check('missing eye',pair|{'status.txt':info+eyes.splitlines()[0]},1)
check('impossible patch',pair|{'status.txt':info+eyes.replace('1088','400')},1)
check('dropped telemetry',pair|{'status.txt':info+eyes+'logDrops=7\n'},1)
check('fallback conflict',pair|{'controller.txt':session+'paused=1\n'},1)

assert b'verified by the controller' in check('require reduction',pair,0,'--require-reduction')
check('reduction snapshot required',pair|{'controller.txt':''},1,'--require-reduction')
check('bypass at export',pair|{'controller.txt':session+'bypass=1\n'},1,'--require-reduction')
check('impossible original',pair|{'controller.txt':session.replace('2160x2160','0x0')},1)
check('negative request',pair|{'controller.txt':session.replace('59.172','-1')},1)
check('inverted percentiles',pair|{'status.txt':info+eyes+
      'bothEyeSamples=4\nbothEyeMs=2\nbothEyeP95Ms=1\nbothEyeP99Ms=3\n'},1)
paused=empty|{'controller.txt':'paused=1\npauseReason=unverified_dimensions\nobserved0=1200x1300\nobserved1=private-string\n'}
desc=check('last observation',paused,1)
assert b'1200x1300' in desc and b'did not maintain' in desc
check('unrecognized cause',empty|{'controller.txt':'paused=1\npauseReason=private-string\n'},1)
patch=pair|{'status.txt':info+eyes+'patch=1\n',
 'frames.jsonl':'{"type":"dispatch","updated":1,"history":1,"reset":0,"work":25,"composition":100,"fxaa":0,"outer":0}\n'}
check('bounded patch',patch,0,'--require-patch','--require-reduction')
check('patch trace missing',patch|{'frames.jsonl':''},1,'--require-patch')
check('no patch in snapshot',patch|{'status.txt':info+eyes},1,'--require-patch')
check('no local pass',patch|{'frames.jsonl':patch['frames.jsonl'].replace('25','100')},1,'--require-patch')

