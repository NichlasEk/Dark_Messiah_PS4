"""Firefox interaction/performance test for the optional Siege Canvas game."""
import asyncio,base64,itertools,json,subprocess
from pathlib import Path
import websockets
ROOT=Path(__file__).resolve().parents[1];BUILD=ROOT/'build/eutherport';ASSETS=BUILD/'installer-files-0.03'
async def main():
 test=BUILD/'siege-browser';test.mkdir(exist_ok=True)
 with (test/'server.log').open('w') as log:
  server=subprocess.Popen([BUILD/'host/darkmessiah_installer',ASSETS,test/'work',test/'data',test/'game.pkg','19250'],stdout=log,stderr=subprocess.STDOUT)
  try:
   await asyncio.sleep(.8)
   async with websockets.connect('ws://127.0.0.1:19247/session',max_size=32<<20) as ws:
    ids=itertools.count(1)
    async def cmd(method,params):
     i=next(ids);await ws.send(json.dumps(dict(id=i,method=method,params=params)))
     while True:
      r=json.loads(await ws.recv())
      if r.get('id')==i:assert r['type']=='success',r;return r['result']
    await cmd('session.new',{'capabilities':{}})
    tab=(await cmd('browsingContext.create',{'type':'tab'}))['context']
    async def ev(js):
     r=await cmd('script.evaluate',dict(expression=js,target=dict(context=tab),awaitPromise=True));assert r['type']=='success',r;return r['result']
    async def value(js):return (await ev(js)).get('value')
    await cmd('browsingContext.setViewport',dict(context=tab,viewport=dict(width=1380,height=1000)))
    await cmd('browsingContext.navigate',dict(context=tab,url='http://127.0.0.1:19250/',wait='complete'))
    assert await value('!!siege')
    await ev("$('en').click();$('open-siege').click();siege.pause(false);undefined")
    await asyncio.sleep(2)
    assert await value('siege.metrics.frames>10 && ambienceFrame===0')
    # Put one deterministic enemy under the reticle, then use real browser mouse input.
    coords=json.loads(await value("JSON.stringify((()=>{siege.model.reset();siege.model.spawnIn=100;const e={lane:0,z:2,kind:'orc',hp:4,speed:0,freeze:0,burn:0,attack:0,hit:0,phase:0};siege.model.enemies=[e];const p=Siege.project(0,2),r=siege.canvas.getBoundingClientRect();return {x:Math.round(r.left+p.x*r.width/960),y:Math.round(r.top+(p.y-p.h*.85)*r.height/540)};})())"))
    await cmd('input.performActions',dict(context=tab,actions=[dict(type='pointer',id='bow',parameters=dict(pointerType='mouse'),actions=[dict(type='pointerMove',x=coords['x'],y=coords['y']),dict(type='pointerDown',button=0),dict(type='pause',duration=1250),dict(type='pointerUp',button=0)])]))
    assert await value('siege.model.kills===1 && siege.model.score===160')
    # Pause cancels a held arrow; closing halts all minigame frames.
    await ev('siege.model.charging=true;siege.pause(true);undefined')
    assert await value('!siege.model.charging')
    n=await value('siege.metrics.frames');await asyncio.sleep(.4);assert await value('siege.metrics.frames')==n
    await ev('siege.close();undefined');assert await value('!siege.opened && !siege.raf')
    # Actual completed-phase hooks grant magic independently of gameplay/death.
    await ev("siege.beginBuild();['prepared','translated','compiled','linked'].forEach(p=>siege.milestone(p));siege.open();siege.pause(false);undefined")
    assert await value("siege.model.unlocked(3) && !siege.model.milestones.has('sent')")
    await ev("siege.model.enemies=[{lane:-1.6,z:2.6,kind:'orc',hp:4,speed:0,freeze:0,burn:0,attack:0,hit:0,phase:0},{lane:.7,z:3.2,kind:'undead',hp:3,speed:0,freeze:2,burn:0,attack:0,hit:0,phase:1},{lane:-.4,z:5,kind:'undead',hp:2,speed:0,freeze:0,burn:2,attack:0,hit:0,phase:2}];siege.model.spawnIn=100;siege.model.select(2);undefined")
    await asyncio.sleep(1)
    shot=await cmd('browsingContext.captureScreenshot',dict(context=tab));(test/'siege.png').write_bytes(base64.b64decode(shot['data']))
    # Build completion remains visible even if the player is paused or has died.
    await ev("siege.pause(true);siege.model.dead=true;siege.milestone('shaders');siege.milestone('sent');undefined")
    assert await value("document.querySelector('.siege-build').textContent.startsWith('Sent to PS4.')")
    await ev("siege.model.reset();siege.pause(false);undefined");await asyncio.sleep(.3)
    shot=await cmd('browsingContext.captureScreenshot',dict(context=tab));(test/'portal.png').write_bytes(base64.b64decode(shot['data']))
    # Stress the bounded scene and collect actual Canvas costs on this machine.
    await ev("siege.model.reset();siege.model.hp=10000;siege.model.spawned=100;siege.model.enemies=[];for(let i=0;i<14;i++)siege.model.spawn();siege.model.burst(480,240,'#ffc488',500);undefined")
    await asyncio.sleep(3)
    metrics=json.loads(await value('JSON.stringify({frames:siege.metrics.frames,ema:siege.metrics.ema,max:siege.metrics.max,fps:siege.fps,particles:siege.model.particles.length,enemies:siege.model.enemies.length})'))
    assert metrics['particles']<=96 and metrics['enemies']<=14,metrics
    assert metrics['ema']<20,metrics
    (test/'metrics.json').write_text(json.dumps(metrics,indent=2));print('Canvas metrics:',metrics,flush=True)
    await ev("siege.close();$('sv').click();$('open-siege').click();undefined")
    assert await value("document.querySelector('.siege-instructions').textContent.startsWith('Håll inne')")
    await cmd('browsingContext.setViewport',dict(context=tab,viewport=dict(width=390,height=844)))
    assert await value('document.getElementById("siege-dialog").scrollWidth<=document.getElementById("siege-dialog").clientWidth+2')
    await ev('siege.close();undefined')
    print('PASS: real charged shot, pause/close, stage unlocks, completed portal, SV/EN, mobile layout, bounded rendering',flush=True)
    await cmd('browsingContext.close',dict(context=tab));await cmd('session.end',{})
  finally:
   server.terminate();server.wait(timeout=10)
asyncio.run(main())
