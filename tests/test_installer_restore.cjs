// Real owned-game fixture stays ignored. No game code is included in this test.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const crypto=require('node:crypto');
const {restore}=require('../eutherport/browser/restore.js');
const {sha256Hex}=require('../eutherport/browser/hash.js');
const {inspectPE}=require('../eutherport/browser/preflight.js');
const profile=require('../eutherport/browser/restore-profile.json');
for(const n of [0,1,55,56,63,64,65,4096]){
  const b=Buffer.alloc(n,0xa7);
  assert.equal(sha256Hex(b),crypto.createHash('sha256').update(b).digest('hex'));
}
const root=process.argv[2]||'data/Dark Messiah Might and Magic Single Player';
for(const p of profile.modules){
  const original=fs.readFileSync(`${root}/${p.path}`),saved=Buffer.from(original);
  const actual=restore(original,p);
  const name=p.path.split('/').pop().replace('.dll','');
  const ref=fs.readFileSync(`data/dll_analysis/reconstructed/${name}_sll_reconstructed.dll`);
  assert.ok(Buffer.from(actual).equals(ref), 'restored bytes must match reference');
  assert.ok(original.equals(saved),'input must remain unchanged');
  assert.equal(inspectPE(actual.buffer).missing,0);
  assert.throws(()=>restore(original.subarray(0,100),p),/unsupported_version/);
  const wrong=Buffer.from(original);wrong[100]^=1;
  assert.throws(()=>restore(wrong,p),/unsupported_version/);
  assert.throws(()=>restore(original,{...p,copies:[[original.length,0,20]]}),/invalid_profile/);
  assert.throws(()=>restore(original,{...p,restoredSha256:'0'.repeat(64)}),/restore_mismatch/);
  console.log(`${name}: byte-identical restoration; wrong version, truncation and bad profile rejected`);
}
for(const n of [0,1,63,64,128])assert.throws(()=>inspectPE(new ArrayBuffer(n)),/invalid_pe/);
