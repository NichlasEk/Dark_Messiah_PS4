// Execute the actual browser Python module against private local fixtures.
const fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const root=path.resolve(__dirname,'../..'),tools=path.join(root,'build/eutherport/tools');
vm.runInThisContext(fs.readFileSync(path.join(tools,'translator.js'),'utf8'));
const {restore}=require('./restore.js');
async function main(){
 const inputs={};
 for(const name of ['lift_x86.py','x86_decode.py','lift_darkmessiah.py','dm_hotpaths.py'])inputs[name]=new Uint8Array(fs.readFileSync(path.join(root,'tools',name)));
 inputs['translate.py']=new Uint8Array(fs.readFileSync(path.join(__dirname,'translate.py')));
 const profile=require('./restore-profile.json');
 for(const entry of require('./modules.json')){
  const bytes=new Uint8Array(fs.readFileSync(path.join(root,'data/Dark Messiah Might and Magic Single Player',entry.path)));
  const fix=profile.modules.find(m=>m.path===entry.path);
  inputs['game/'+entry.path]=fix?restore(bytes,fix):bytes;
 }
 const wasm=await WebAssembly.compile(fs.readFileSync(path.join(tools,'python.wasm')));
 const output=await GradiusTranslator.translateElf(new Uint8Array(),inputs,wasm,s=>console.log(s));
 const expectedNames=['funcs.h','dispatch.c',...Array.from({length:64},(_,i)=>'chunk_'+String(i).padStart(2,'0')+'.c')];
 if(JSON.stringify(Object.keys(output).sort())!==JSON.stringify(expectedNames.sort()))throw Error('Missing or unexpected generated source files');
 const out=path.join(root,'build/eutherport/lifted');fs.mkdirSync(out,{recursive:true});
 const different=[];
 for(const [name,bytes] of Object.entries(output)){
  fs.writeFileSync(path.join(out,name),bytes);
  const expected=path.join(root,'generated',name);
  if(fs.existsSync(expected)&&!Buffer.from(bytes).equals(fs.readFileSync(expected)))different.push(name);
 }
 if(different.length)throw Error('Generated sources differ: '+different.join(', '));
 console.log('PASS: browser lifting matches all reference sources');
}
main().catch(e=>{console.error(e);process.exitCode=1;});
