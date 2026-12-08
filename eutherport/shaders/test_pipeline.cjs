// Private fixture test: run every Python phase through WASI and every compiler through WASM.
const fs=require('node:fs'),path=require('node:path'),vm=require('node:vm'),cp=require('node:child_process');
const root=path.resolve(__dirname,'../..'),build=path.join(root,'build/eutherport');
vm.runInThisContext(fs.readFileSync(path.join(build,'tools/translator.js'),'utf8'));
async function main(){
 const wasm=await WebAssembly.compile(fs.readFileSync(path.join(build,'tools/python.wasm')));
 const common={};
 const names={
  'translate.py':'eutherport/shaders/translate.py','pack.py':'eutherport/shaders/pack.py','vcs.py':'eutherport/browser/vcs.py',
  'd3d9-vers-spirv.py':'tools/d3d9-shaders/d3d9-vers-spirv.py','d3d9sm.py':'tools/d3d9-shaders/d3d9sm.py',
  'patch-spirv-ps4.py':'tools/patch-spirv-ps4.py','spirv_cube_atlas.py':'tools/spirv_cube_atlas.py'};
 for(const [name,file] of Object.entries(names))common[name]=new Uint8Array(fs.readFileSync(path.join(root,file)));
 const profile=require('../browser/shader-profile.json'),inputs={};
 function slice(file,offset,size){const fd=fs.openSync(path.join(root,'data/Dark Messiah Might and Magic Single Player',file),'r');try{const b=Buffer.alloc(size);if(fs.readSync(fd,b,0,size,offset)!==size)throw Error('Short read');return b;}finally{fs.closeSync(fd);}}
 profile.sources.forEach((s,i)=>inputs['vcs/'+i+'.bin']=new Uint8Array(Buffer.concat([slice(s.preloadFile,s.preloadOffset,s.preloadSize),slice(s.file,s.offset,s.size)])));
 async function phase(name,files,extra={}){
  const out=await GradiusTranslator.translateElf(new Uint8Array(),{...common,...files,'task.json':new TextEncoder().encode(JSON.stringify({phase:name,...extra}))},wasm,console.log);
  const dir=path.join(build,'shaders-'+name);fs.mkdirSync(dir,{recursive:true});
  for(const [file,bytes] of Object.entries(out))fs.writeFileSync(path.join(dir,file),bytes);
  return dir;
 }
 function read(dir){const out={};for(const file of fs.readdirSync(dir))out[file]=new Uint8Array(fs.readFileSync(path.join(dir,file)));return out;}
 function batch(name,input){const out=path.join(build,'shaders-'+name);cp.execFileSync(process.execPath,[path.join(__dirname,'batch.cjs'),name,input,out],{stdio:'inherit'});return out;}
 let dedup=path.join(build,'shaders-dedup');
 if(!process.argv.includes('--resume-gcn')){
  const glsl=await phase('extract',inputs,{sources:profile.sources});
  const raw=batch('glslang',glsl);
  const patched=await phase('patch',read(raw));
  dedup=batch('dedup',patched);
 }
 const prepared=await phase('prepare-gcn',read(dedup));
 const gcn=batch('gcn',prepared);
 await phase('pack-gcn',read(gcn));
 console.log('PASS: complete shader pipeline executed in WebAssembly');
}
main().catch(e=>{console.error(e);process.exitCode=1;});
