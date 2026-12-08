// Run the existing browser build worker locally. No HTTP listener or browser needed.
'use strict';
const fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const [bundle,requestFile,output]=process.argv.slice(2);
const request=JSON.parse(fs.readFileSync(requestFile,'utf8'));
const emit=x=>process.stdout.write(JSON.stringify(x)+'\n');
const root=path.resolve(bundle);
function asset(url){
 const pathname=new URL(url,'http://desktop.local').pathname;
 const resolved=path.resolve(root,'.'+decodeURIComponent(pathname));
 if(!resolved.startsWith(root+path.sep))throw Error('Invalid asset path');
 return resolved;
}
const sandbox={console:{log:(...s)=>emit({log:s.join(' ')}),error:(...s)=>emit({log:s.join(' ')})},
 TextEncoder,TextDecoder,WebAssembly,URL,Response,DecompressionStream,performance,
 setTimeout,clearTimeout,crypto:require('node:crypto').webcrypto,
 fetch:async url=>new Response(fs.readFileSync(asset(url)))};
sandbox.self=sandbox;sandbox.location={href:'http://desktop.local/build/worker.js'};
const ctx=vm.createContext(sandbox);
sandbox.importScripts=(...urls)=>{for(const u of urls)vm.runInContext(fs.readFileSync(asset(u),'utf8'),ctx,{filename:u});};
function bytes(p){return new Uint8Array(fs.readFileSync(p));}
function readMap(mapping){return Object.fromEntries(Object.entries(mapping).map(([k,p])=>[k,bytes(p)]));}
fs.mkdirSync(output,{recursive:true});
function write(name,data){
 const p=path.resolve(output,name);
 if(!p.startsWith(path.resolve(output)+path.sep))throw Error('Invalid output path');
 fs.mkdirSync(path.dirname(p),{recursive:true});fs.writeFileSync(p,data);
}
sandbox.postMessage=result=>{
 if(result.type==='progress'){emit(result);return;}
 if(!result.ok){emit(result);process.exitCode=1;return;}
 if(result.out)for(const [name,data] of Object.entries(result.out))write(name,data);
 if(result.bytes)write(request.objName,result.bytes);
 if(result.eboot)write('eboot.bin',result.eboot);
 emit({ok:true});
};
(async()=>{
 if(request.type==='prepare'){
  sandbox.importScripts('/build/hash.js','/build/restore.js');
  const profiles=JSON.parse(fs.readFileSync(asset('/build/restore-profile.json'))).modules;
  const mods=JSON.parse(fs.readFileSync(asset('/build/modules.json')));
  for(const entry of mods){
   let b=bytes(path.join(request.game,...entry.path.split('/')));
   sandbox.input=b;sandbox.entry=entry;
   if(!vm.runInContext('input.length===entry.size && sha256Hex(input)===entry.sha256',ctx))throw Error('Unsupported module: '+entry.path);
   const fix=profiles.find(p=>p.path===entry.path);
   if(fix){sandbox.fix=fix;b=vm.runInContext('DmRestore.restore(input,fix)',ctx);write('generated/reconstructed/'+path.basename(entry.path,'.dll')+'_sll_reconstructed.dll',b);}
   write('modules/game/'+entry.path,b);
  }
  emit({ok:true});return;
 }
 for(const field of ['modules','files','objects','extraFiles'])if(request[field])request[field]=readMap(request[field]);
 sandbox.importScripts('/build/worker.js');
 await sandbox.onmessage({data:{...request,baseUrl:'http://desktop.local'}});
})().catch(e=>{emit({ok:false,error:String(e.stack||e)});process.exitCode=1;});
