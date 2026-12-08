// Exercise actual pipeline sequencing with deterministic worker fixtures.
const assert=require('node:assert/strict'),vm=require('node:vm'),fs=require('node:fs');
async function scenario(failLink=false,throwObserver=false){
 const bytes=new Uint8Array([7]),meta=new TextEncoder().encode('[]'),events=[],uploads=[];
 const c=vm.createContext({console:{warn(){}},performance:{now:()=>0},Uint8Array,TextDecoder,Map,Promise,navigator:{hardwareConcurrency:1},DmPreflight:{indexFiles:()=>new Map()},sha256Hex:()=> 'ok'});
 vm.runInContext(fs.readFileSync('eutherport/browser/pipeline.js','utf8'),c);
 c.openCache=async()=>({close(){}});c.cached=async()=>bytes;
 c.newJob=()=>({worker:{terminate(){}},run:async msg=>{
  if(msg.type==='link'){if(failLink)throw Error('link failed');return {sha:'ok',eboot:bytes};}
  if(msg.type==='shader-tool')return {out:{}};
  if(msg.type==='shader-python')return {out:msg.task.phase==='prepare-gcn'?{'dm-spirv-ps4.pak':bytes,'gcn.json':meta}:msg.task.phase==='pack-gcn'?{'dm-gcn.pak':bytes}:{'metadata.json':meta}};
  throw Error('Unexpected worker '+msg.type);
 }});
 c.request=async path=>{
  if(path==='/upload/eboot.bin'){uploads.push('assembled');return {};}
  if(path.startsWith('/has'))return {json:async()=>({has:true})};
  const name=path.split('/').pop();return {json:async()=>({
   'restore-profile.json':{modules:[]},'modules.json':[],
   'media.json':{'dm-spirv-atlas1.pak':{generated:true,size:1,sha:'ok'},'dm-gcn-atlas1.pak':{generated:true,size:1,sha:'ok'}},
   'shader-profile.json':{sources:[]}}[name]),text:async()=>name==='objects.tsv'?'dispatch.o 1 ok':'1 ok'};
 };
 try{await c.installFromFolder([],()=>{},phase=>{if(phase==='sent')assert.deepEqual(uploads,['assembled']);events.push(phase);if(throwObserver)throw Error('broken minigame');});}
 catch(e){if(!failLink)throw e;assert.equal(e.message,'link failed');}
 return {events,uploads};
}
(async()=>{
 const expected=['prepared','translated','compiled','linked','shaders','sent'];
 assert.deepEqual((await scenario()).events,expected);
 assert.deepEqual((await scenario(false,true)).events,expected);
 const failed=await scenario(true);assert.deepEqual(failed.events,['prepared','translated','compiled']);assert.equal(failed.uploads.length,0);
 console.log('PASS pipeline: verified-phase ordering, automatic transfer, late completion, observer isolation, failed link');
})().catch(e=>{console.error(e);process.exitCode=1;});
