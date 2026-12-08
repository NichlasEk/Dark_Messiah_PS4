#!/usr/bin/env python3
"""Firefox BiDi E2E using private fixtures; warm cache except one real browser compile."""
import argparse,asyncio,base64,hashlib,itertools,json,os,subprocess,sys,tempfile,time
from pathlib import Path
import websockets
ROOT=Path(__file__).resolve().parents[1];BUILD=ROOT/'build/eutherport'
ap=argparse.ArgumentParser();ap.add_argument('--assets',type=Path,default=BUILD/'installer-files');ap.add_argument('--warm-all',action='store_true');ap.add_argument('--siege',action='store_true');args=ap.parse_args();ASSETS=args.assets.resolve()
async def main():
 media=json.loads((ASSETS/'build/media.json').read_text());game=ROOT/'data/Dark Messiah Might and Magic Single Player'
 test=BUILD/('browser-siege-e2e' if args.siege else 'browser-e2e');test.mkdir(exist_ok=True);data=test/'data';data.mkdir(exist_ok=True)
 # Existing verified data exercises /has; the browser must still construct and hash all generated outputs.
 for name in media:
  if name.startswith('reconstructed/'):source=ROOT/'data/dll_analysis/reconstructed'/Path(name).name
  elif name=='dm-spirv-atlas1.pak':source=BUILD/'shaders-prepare-gcn/dm-spirv-ps4.pak'
  elif name=='dm-gcn-atlas1.pak':source=BUILD/'shaders-pack-gcn/dm-gcn.pak'
  else:source=game/name
  dest=data/name;dest.parent.mkdir(exist_ok=True,parents=True)
  if dest.exists():dest.unlink()
  os.link(source,dest)
 with (test/'server.log').open('w') as log:
  proc=subprocess.Popen([BUILD/'host/darkmessiah_installer',ASSETS,test/'work',data,test/'game.pkg','19249'],stdout=log,stderr=subprocess.STDOUT)
  try:
   await asyncio.sleep(1)
   async with websockets.connect('ws://127.0.0.1:19247/session',max_size=64<<20) as ws:
    ids=itertools.count(1)
    async def cmd(method,params):
     i=next(ids);await ws.send(json.dumps(dict(id=i,method=method,params=params)))
     while True:
      r=json.loads(await ws.recv())
      if r.get('id')==i:
       assert r['type']=='success',r
       return r['result']
    await cmd('session.new',{'capabilities':{}})
    ctx=(await cmd('browsingContext.create',{'type':'tab'}))['context']
    async def ev(js):
     r=await cmd('script.evaluate',dict(expression=js,target=dict(context=ctx),awaitPromise=True))
     assert r['type']=='success',r
     return r['result']
    await cmd('browsingContext.setViewport',dict(context=ctx,viewport=dict(width=1440,height=1000)))
    await cmd('browsingContext.navigate',dict(context=ctx,url='http://127.0.0.1:19249/',wait='complete'))
    assert (await ev("$('en').click();document.documentElement.lang"))['value']=='en'
    await ev("(async()=>{$('sv').click();window.testCache=await openCache();await new Promise((ok,fail)=>{const r=testCache.transaction('objects','readwrite').objectStore('objects').clear();r.onsuccess=ok;r.onerror=fail;});})()")
    await cmd('input.performActions',dict(context=ctx,actions=[dict(type='key',id='music-unlock',actions=[dict(type='keyDown',value='a'),dict(type='keyUp',value='a')])]))
    await asyncio.sleep(1)
    assert (await ev("!audio.paused && context.state==='running' && Array.from(frequencies).some(x=>x>0)"))['value']
    print('Browser music playing; live FFT verified',flush=True)
    await ev("window.jobCounts={};window.originalNewJob=newJob;newJob=()=>{const j=originalNewJob(),run=j.run;j.run=(payload,...rest)=>{jobCounts[payload.type]=(jobCounts[payload.type]||0)+1;return run.call(j,payload,...rest);};return j;};undefined")
    for i,p in enumerate(sorted((BUILD/'tools/objects').glob('*.o')),1):
     if p.name=='chunk_00.o' and '--warm-all' not in sys.argv:continue
     b=p.read_bytes();sha=hashlib.sha256(b).hexdigest();encoded=base64.b64encode(b).decode()
     await ev("(async()=>{await cached(window.testCache,"+json.dumps(sha)+",Uint8Array.from(atob("+json.dumps(encoded)+"),c=>c.charCodeAt(0)));})()")
     if i%10==0:print(f'Browser cache seeded: {i}/65',flush=True)
    await ev('window.testCache.close();window.savedFolderHandler=$("folder").onchange;$("folder").onchange=null;undefined')
    names=sorted({n for n,e in media.items() if not e.get('generated')}|{m['path'] for m in json.loads((ASSETS/'build/modules.json').read_text())})
    element=await ev('$("folder")')
    await cmd('input.setFiles',dict(context=ctx,element={'sharedId':element['sharedId']},files=[str(game/n) for n in names]))
    await ev("(()=>{const names="+json.dumps(names)+";Array.from($('folder').files).forEach((f,i)=>{if(f.name!==names[i].split('/').pop())throw Error('File order mismatch');Object.defineProperty(f,'webkitRelativePath',{value:'Game/'+names[i]});});$('folder').onchange=window.savedFolderHandler;$('folder').dispatchEvent(new Event('change'));})()")
    if args.siege:
     await ev("window.milestoneLog=[];window.realMilestone=siege.milestone.bind(siege);siege.milestone=phase=>{milestoneLog.push(phase);realMilestone(phase);};$('open-siege').click();siege.model.hp=1000000;siege.pause(false);undefined")
    started=time.monotonic();last=''
    while time.monotonic()-started<3600:
     await asyncio.sleep(10)
     status=(await ev("$('status').textContent"))['value']
     if status!=last:print(status,flush=True);last=status
     if 'avbröts' in status:raise RuntimeError(status)
     if status.startswith('Klart!'):break
    else:raise RuntimeError('Browser E2E timed out')
    counts=json.loads((await ev('JSON.stringify(jobCounts)'))['value'])
    assert counts.get('translate',0)==(0 if '--warm-all' in sys.argv else 1),counts
    assert counts.get('compile',0)==(0 if '--warm-all' in sys.argv else 1),counts
    assert counts['link']==1 and counts['shader-python']==4 and counts['shader-tool']==3,counts
    print('Observed worker jobs:',counts,flush=True)
    if args.siege:
     milestones=json.loads((await ev('JSON.stringify(milestoneLog)'))['value'])
     assert milestones==['prepared','translated','compiled','linked','shaders','sent'],milestones
     assert (await ev("siege.buildState==='sent' && siege.model.milestones.has('sent')"))['value']
     stats=json.loads((await ev('JSON.stringify(siege.metrics)'))['value']);print('Live game during real build:',stats,flush=True)
     # An unattended player may die before the lengthy shader build ends.
     # Completion after death is valid and must not fail the installer test.
     stopped=(await ev('siege.model.dead || siege.paused || document.hidden'))['value']
     assert stats['frames']>100 and (stopped or stats['frames']>500),stats
     await ev('siege.model.reset();siege.draw();undefined')
     shot=await cmd('browsingContext.captureScreenshot',dict(context=ctx));(test/'portal.png').write_bytes(base64.b64decode(shot['data']))
     await ev('siege.close();undefined')
    shot=await cmd('browsingContext.captureScreenshot',dict(context=ctx))
    (test/'complete.png').write_bytes(base64.b64decode(shot['data']))
    await cmd('session.end',{})
   proc.wait(timeout=20);assert proc.returncode==0
   def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
   assert sha(test/'game.pkg')==sha(BUILD/'DarkMessiah-EutherPort-reference.pkg')
   mode='65 cached objects; translation skipped' if '--warm-all' in sys.argv else '64 cached objects + one compiled'
   print('PASS: Firefox full pipeline, '+mode+', all shaders built, byte-identical assembled PKG',flush=True)
  finally:
   if proc.poll() is None:proc.terminate();proc.wait(timeout=10)
asyncio.run(main())
