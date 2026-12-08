// Batch validation uses the exact WASM CLI binaries that are served to browsers.
const fs=require('node:fs'),path=require('node:path');
async function main(){
 const [phase,inputDir,outputDir]=process.argv.slice(2);
 const root=path.resolve(__dirname,'../..'),build=path.join(root,'build/eutherport');
 const names={glslang:'glslang-wasm/StandAlone/glslang',dedup:'spirv-tools-wasm/tools/spirv-opt',gcn:'psbc'};
 const tool=path.join(build,names[phase]);if(!names[phase])throw Error('Unknown phase');
 const factory=require(tool+'.js'),module=await WebAssembly.compile(fs.readFileSync(tool+'.wasm'));
 const metadata=JSON.parse(fs.readFileSync(path.join(inputDir,phase==='gcn'?'gcn.json':'metadata.json')));
 fs.mkdirSync(outputDir,{recursive:true});
 for(let i=0;i<metadata.length;i++){
  const item=metadata[i],ext=phase==='glslang'?'.glsl':'.spv',outExt=phase==='gcn'?'.gcn':'.spv';
  const bytes=fs.readFileSync(path.join(inputDir,item.name+ext));
  if(phase==='dedup'&&!item.dedup){fs.writeFileSync(path.join(outputDir,item.name+outExt),bytes);continue;}
  const logs=[];
  const m=await factory({noInitialRun:true,print:s=>logs.push(s),printErr:s=>logs.push(s),
    instantiateWasm(imports,receive){const instance=new WebAssembly.Instance(module,imports);receive(instance,module);return instance.exports;}});
  m.FS.writeFile('/input',bytes);
  const args=phase==='glslang'?['-V','-S',item.pixel?'frag':'vert','-o','/output','/input']:
    phase==='dedup'?['--skip-validation','--remove-duplicates','-o','/output','/input']:['/input','/output',item.pixel?'1':'0'];
  try{
   const code=m.callMain(args);if(code)throw Error('exit '+code);
   fs.writeFileSync(path.join(outputDir,item.name+outExt),m.FS.readFile('/output'));
  }catch(e){throw Error(item.name+': '+e+'\n'+logs.slice(-8).join('\n'));}
  if((i+1)%50===0||i+1===metadata.length)console.log(phase+' '+(i+1)+'/'+metadata.length);
 }
 fs.copyFileSync(path.join(inputDir,phase==='gcn'?'gcn.json':'metadata.json'),path.join(outputDir,phase==='gcn'?'gcn.json':'metadata.json'));
}
main().catch(e=>{console.error(e);process.exitCode=1;});
