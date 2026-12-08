/* Copy-only restoration: metadata contains no game bytes. */
(function(root){
'use strict';
const hash = typeof module!=='undefined' ? require('./hash.js').sha256Hex : sha256Hex;
function restore(bytes,profile) {
  const input=bytes instanceof Uint8Array?bytes:new Uint8Array(bytes);
  if(input.length!==profile.size || hash(input)!==profile.sha256)throw Error('unsupported_version');
  const output=new Uint8Array(input);
  for(const copy of profile.copies){
    const [src,dst,n]=copy;
    if(copy.length!==3||![src,dst,n].every(Number.isSafeInteger)||src<0||dst<0||n<=0||src+n>input.length||dst+n>output.length)throw Error('invalid_profile');
    output.set(input.subarray(src,src+n),dst);
  }
  const off=profile.checksumOffset;
  if(!Number.isSafeInteger(off)||off<0||off+4>output.length)throw Error('invalid_profile');
  new DataView(output.buffer).setUint32(off,0,true);
  if(hash(output)!==profile.restoredSha256)throw Error('restore_mismatch');
  return output;
}
if(typeof module!=='undefined')module.exports={restore};
else root.DmRestore={restore};
})(globalThis);
