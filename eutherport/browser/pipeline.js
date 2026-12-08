'use strict';
async function installFromFolder(selection,report,onMilestone=()=>{}) {
 // Gameplay is an observer. A rendering failure must never stop installation.
 const milestone=phase=>{try{onMilestone(phase);}catch(e){console.warn("Minigame observer:",e);}};
 const indexed=DmPreflight.indexFiles(selection),workers=[];
 let step=0,lastTV=0,tvBusy=false;
 const originalReport=report;
 report=(sv,en,fraction)=>{
  originalReport(sv,en,fraction);
  if(!tvBusy&&performance.now()-lastTV>3000){
   lastTV=performance.now();tvBusy=true;
   const total=Number.isFinite(fraction)?1000:0,done=total?Math.max(0,Math.min(1000,Math.round(fraction*1000))):0;
   fetch('/progress?step='+step+'&done='+done+'&total='+total,{method:'POST'}).catch(()=>{}).finally(()=>{tvBusy=false;});
  }
 };
 const json=async name=>(await request('/build/'+name)).json();
 const job=()=>{const j=newJob();workers.push(j.worker);return j;};
 const run=async(payload,progress)=>{const j=job();try{return await j.run(payload,progress);}finally{j.worker.terminate();}};
 let db;
 const progress=([kind,done,total,module])=>{
  const labels={module:['Läser spelmoduler','Reading game modules'],scan:['Följer spelkoden','Tracing game code'],coverage:['Kartlägger instruktioner','Mapping instructions'],references:['Söker funktionsreferenser','Finding function references'],alignment:['Kontrollerar funktionsgränser','Checking function boundaries'],functions:['Översätter funktioner','Translating functions'],write:['Skriver koddelar','Writing code chunks'],
   'shader-extract':['Läser shaders','Reading shaders'],'shader-glslang':['Kompilerar grafik','Compiling graphics'],'shader-patch':['Anpassar grafik för PS4','Preparing graphics for PS4'],'shader-dedup':['Optimerar grafik','Optimising graphics'],'shader-gcn':['Bygger PS4-shaders','Building PS4 shaders']};
  const label=labels[kind]||['Förbereder spelet','Preparing the game'],suffix=' · '+done+(total?' / '+total:'')+(module?' · '+module:'');
  report(label[0]+suffix,label[1]+suffix,total?done/total:null);
 };
 try {
  report('Kontrollerar spelmappen …','Checking the game folder …',null);
  const [profile,moduleList,media]=await Promise.all([json('restore-profile.json'),json('modules.json'),json('media.json')]);
  for(const [path,entry] of Object.entries(media)){
   if(entry.generated)continue;
   const file=indexed.get(path.toLowerCase());
   if(!file||file.size!==entry.size)throw Error('Missing or unsupported file: '+path);
  }
  const modules={},generated={};
  for(const entry of moduleList){
   const file=indexed.get(entry.path.toLowerCase());if(!file||file.size!==entry.size)throw Error('Missing or unsupported module: '+entry.path);
   let bytes=new Uint8Array(await file.arrayBuffer());if(sha256Hex(bytes)!==entry.sha256)throw Error('Unsupported module version: '+entry.path);
   const fix=profile.modules.find(m=>m.path===entry.path);
   if(fix){bytes=DmRestore.restore(bytes,fix);generated['reconstructed/'+entry.path.split('/').pop().replace('.dll','_sll_reconstructed.dll')]=bytes;}
   modules['game/'+entry.path]=bytes;
  }
  milestone('prepared');
  const rows=(await(await request('/build/objects.tsv')).text()).trim().split('\n').map(l=>l.trim().split(/\s+/));
  db=await openCache();const objects={};let checked=0;
  for(const [obj,size,sha] of rows){
   const bytes=await cached(db,sha);
   if(bytes&&bytes.length===+size&&sha256Hex(bytes)===sha)objects[obj]=bytes;
   checked++;report('Kontrollerar sparade kodobjekt · '+checked+' / '+rows.length,'Checking cached code objects · '+checked+' / '+rows.length,checked/rows.length);
  }
  let out={};
  if(Object.keys(objects).length!==rows.length){
   step=1;report('Översätter spelkoden …','Translating game code …',null);
   ({out}=await run({type:'translate',modules},progress));
  }
  milestone('translated'); // Cached objects also satisfy this completed phase.
  step=2;let at=0,done=0,reused=0;
  async function compile(){const compiler=job();try{while(at<rows.length){
   const [obj,size,sha]=rows[at++],unit=obj.replace(/\.o$/,'.c');let bytes=objects[obj];
   if(!bytes){
    const r=await compiler.run({type:'compile',unit,objName:obj,extraFiles:{'gen/funcs.h':out['funcs.h'],['gen/'+unit]:out[unit]}});
    if(r.sha!==sha||r.bytes.length!==+size)throw Error('Compiler output mismatch: '+obj);bytes=r.bytes;await cached(db,sha,bytes);
   }else reused++;
   objects[obj]=bytes;delete out[unit];done++;
   report('Kompilerat · '+done+' / '+rows.length+' · '+reused+' från cache','Compiled · '+done+' / '+rows.length+' · '+reused+' cached',done/rows.length);
  }}finally{compiler.worker.terminate();}}
  await Promise.all(Array.from({length:Math.min(3,navigator.hardwareConcurrency||1)},compile));
  milestone('compiled');
  db?.close();db=null;
  step=3;report('Länkar körfilen för PS4 …','Linking the PS4 executable …',null);
  const linked=await run({type:'link',objects});
  const [size,sha]=(await(await request('/build/executable.tsv')).text()).trim().split(/\s+/);
  if(linked.sha!==sha||linked.eboot.length!==+size)throw Error('Executable checksum mismatch');
  milestone('linked');
  step=4;const shaderProfile=await json('shader-profile.json'),vcs={};
  for(let i=0;i<shaderProfile.sources.length;i++){
   const s=shaderProfile.sources[i],file=indexed.get(s.file.toLowerCase()),pre=indexed.get(s.preloadFile.toLowerCase());
   if(!file||!pre)throw Error('Missing shader archive: '+s.file);
   const data=new Uint8Array(s.preloadSize+s.size);
   data.set(new Uint8Array(await pre.slice(s.preloadOffset,s.preloadOffset+s.preloadSize).arrayBuffer()));
   data.set(new Uint8Array(await file.slice(s.offset,s.offset+s.size).arrayBuffer()),s.preloadSize);
   if(sha256Hex(data)!==s.sha256)throw Error('Unsupported shader archive: '+s.path);vcs['vcs/'+i+'.bin']=data;
  }
  const py=async(phase,files,extra={})=>(await run({type:'shader-python',files,task:{phase,...extra}},progress)).out;
  const tool=async(phase,files,metadata)=>(await run({type:'shader-tool',phase,files,metadata},progress)).out;
  const parse=bytes=>JSON.parse(new TextDecoder().decode(bytes));
  let shaders=await py('extract',vcs,{sources:shaderProfile.sources});
  let meta=shaders['metadata.json'];
  shaders=await tool('glslang',shaders,parse(meta));shaders['metadata.json']=meta;
  shaders=await py('patch',shaders);meta=shaders['metadata.json'];
  shaders=await tool('dedup',shaders,parse(meta));shaders['metadata.json']=meta;
  report('Packar grafiken och förbereder PS4-shaders …','Packing graphics and preparing PS4 shaders …',null);
  shaders=await py('prepare-gcn',shaders);
  generated['dm-spirv-atlas1.pak']=shaders['dm-spirv-ps4.pak'];
  meta=shaders['gcn.json'];shaders=await tool('gcn',shaders,parse(meta));shaders['gcn.json']=meta;
  report('Packar färdiga PS4-shaders …','Packing completed PS4 shaders …',null);
  shaders=await py('pack-gcn',shaders);generated['dm-gcn-atlas1.pak']=shaders['dm-gcn.pak'];
  for(const [path,bytes] of Object.entries(generated)){
   const expected=media[path];if(!expected||bytes.length!==expected.size||sha256Hex(bytes)!==expected.sha)throw Error('Generated file checksum mismatch: '+path);
  }
  milestone('shaders');
  step=5;let count=0;
  for(const [path,entry] of Object.entries(media)){
   const prefix=(count+1)+' / '+Object.keys(media).length+' · '+path;
   report('Kontrollerar PS4 · '+prefix,'Checking PS4 · '+prefix,null);
   const query='?path='+encodeURIComponent(path);
   if(!(await(await request('/has'+query)).json()).has){
    const body=entry.generated?generated[path]:indexed.get(path.toLowerCase());
    if(!body)throw Error('Missing transfer file: '+path);
    await uploadFile('/upload/file'+query,body,sent=>{
     const suffix=prefix+' · '+(sent/1048576).toFixed(1)+' / '+(entry.size/1048576).toFixed(1)+' MiB';
     report('Överför · '+suffix,'Transferring · '+suffix,sent/Math.max(1,entry.size));
    });
   }
   count++;
  }
  report('Monterar och verifierar spelpaketet …','Assembling and verifying the game package …',null);
  await request('/upload/eboot.bin',{method:'POST',body:linked.eboot});
  milestone('sent');
  report('Klart! Installera DarkMessiah-EutherPort-0.01.pkg via Package Installer på din PS4.','Ready! Install DarkMessiah-EutherPort-0.01.pkg using Package Installer on your PS4.',1);
 }finally{db?.close();workers.forEach(w=>w.terminate());}
}
function newJob() {
    const worker=new Worker('/build/worker.js');
    return {worker,run(payload,onProgress){return new Promise((resolve,reject)=>{
        worker.onmessage=e=>{
            if (e.data.type === 'progress') { onProgress?.(e.data.detail); return; }
            if (e.data.ok) resolve(e.data); else reject(Error(e.data.error));
        };
        worker.onerror=e=>reject(Error(e.message));
        worker.postMessage({...payload,baseUrl:location.origin});
    });}};
}
async function request(path,opts) {
    const r=await fetch(path,opts);if(!r.ok)throw Error('HTTP '+r.status+' '+path.split('?')[0]);return r;
}
function uploadFile(path, body, onProgress) {
    return new Promise((resolve,reject) => {
        const xhr = new XMLHttpRequest();
        xhr.open('POST', path);
        xhr.upload.onprogress = e => onProgress(e.loaded);
        xhr.onload = () => xhr.status >= 200 && xhr.status < 300 ? resolve() : reject(Error('HTTP '+xhr.status));
        xhr.onerror = xhr.onabort = () => reject(Error('Connection to PS4 interrupted'));
        xhr.send(body);
    });
}
async function openCache(){
    return new Promise(resolve=>{try{
        const r=indexedDB.open('darkmessiah-wasm',1);r.onupgradeneeded=()=>r.result.createObjectStore('objects');
        r.onsuccess=()=>resolve(r.result);r.onerror=()=>resolve(null);
    }catch{resolve(null);}});
}
function cached(db,key,value){
    if (!db) return;
    return new Promise(resolve=>{try{
        const store=db.transaction('objects',value?'readwrite':'readonly').objectStore('objects');
        const r=value?store.put(value,key):store.get(key);
        r.onsuccess=()=>resolve(r.result);r.onerror=()=>resolve();
    }catch{resolve();}});
}
