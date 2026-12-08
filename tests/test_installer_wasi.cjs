// Regression for signed wasm i32 pointers crossing the 2 GiB boundary.
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict'),path=require('node:path');
const root=path.resolve(__dirname,'..');
const source=fs.readFileSync(path.join(root,'build/eutherport/tools/translator.js'),'utf8');
const marker='async function translateElf(';
vm.runInThisContext(source.replace(marker,'globalThis.TestWASI = WASI;\n  '+marker));
const wasi=new TestWASI([],['X=Y'],[]);
const memory=new WebAssembly.Memory({initial:32770,maximum:32770});
wasi.inst={exports:{memory}};
const expression=source.match(/wasi_snapshot_preview1: (Object\.fromEntries\([^\n]+)\n/)[1];
const imports=new Function('wasi','return '+expression)(wasi);
const ptr=0x80000000,data=ptr+128;
assert.equal(imports.environ_get(ptr|0,data|0),0);
const view=new DataView(memory.buffer);
assert.equal(view.getUint32(ptr,true),data);
assert.deepEqual(Array.from(new Uint8Array(memory.buffer,data,4)),[88,61,89,0]);
assert.equal(imports.environ_sizes_get((ptr+16)|0,(ptr+20)|0),0);
assert.equal(view.getUint32(ptr+16,true),1);assert.equal(view.getUint32(ptr+20,true),4);
console.log('PASS: actual WASI adapter handles signed i32 environment pointers above 2 GiB');
