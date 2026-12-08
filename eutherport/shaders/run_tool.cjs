// Run the actual browser shader tools against a local test fixture.
const fs=require('node:fs');const path=require('node:path');
async function main(){
 const [tool,input,output,...args]=process.argv.slice(2);
 const create=require(path.resolve(tool));
 const m=await create({noInitialRun:true,print:()=>{},printErr:s=>process.stderr.write(s+'\n')});
 m.FS.writeFile('/input',fs.readFileSync(input));
 m.callMain(args.map(x=>x==='INPUT'?'/input':x==='OUTPUT'?'/output':x));
 fs.writeFileSync(output,m.FS.readFile('/output'));
}
main().catch(e=>{console.error(e);process.exitCode=1;});
