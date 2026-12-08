/* Input inspection only. Reads the player's files locally; never uploads them. */
(function(root){
'use strict';
function inspectPE(buffer) {
  const b = new Uint8Array(buffer), d = new DataView(buffer);
  function need(o,n){if(!Number.isSafeInteger(o)||o<0||o+n>b.length)throw Error('invalid_pe');}
  function u16(o){need(o,2);return d.getUint16(o,true);}
  function u32(o){need(o,4);return d.getUint32(o,true);}
  need(0,64);
  if(u16(0)!==0x5a4d)throw Error('invalid_pe');
  const pe=u32(60);need(pe,24);
  if(u32(pe)!==0x4550||u16(pe+4)!==0x14c)throw Error('invalid_pe');
  const opt=pe+24, optSize=u16(pe+20), count=u16(pe+6);
  if(optSize<104||u16(opt)!==0x10b||count>96)throw Error('invalid_pe');
  need(opt,optSize+count*40);
  const sections=[];let sll=false;
  for(let i=0;i<count;i++){
    const o=opt+optSize+i*40;
    const name=String.fromCharCode(...b.subarray(o,o+8)).replace(/\0.*$/,'');
    sll ||= name==='.sll';
    const size=u32(o+16),raw=u32(o+20);need(raw,size);
    sections.push({va:u32(o+12),size,raw});
  }
  function offset(rva,n=1){
    for(const s of sections)if(rva>=s.va && rva-s.va+n<=s.size)return s.raw+rva-s.va;
    throw Error('invalid_pe');
  }
  const exportRva=u32(opt+96),exportSize=u32(opt+100);
  if(!exportRva)return {sll,exports:0,missing:0};
  const exp=offset(exportRva,40),n=u32(exp+20);
  if(n>100000)throw Error('invalid_pe');
  const table=offset(u32(exp+28),n*4);let missing=0,total=0;
  for(let i=0;i<n;i++){
    const rva=u32(table+i*4);
    if(!rva || (rva>=exportRva && rva-exportRva<exportSize))continue;
    const pos=offset(rva,12);total++;
    if(b.subarray(pos,pos+12).every(x=>x===0))missing++;
  }
  return {sll,exports:total,missing};
}
function indexFiles(files){
  const result=new Map();
  for(const file of files){
    let path=(file.webkitRelativePath||file.name).replaceAll('\\','/');
    const slash=path.indexOf('/');
    if(file.webkitRelativePath && slash>=0)path=path.slice(slash+1);
    path=path.toLowerCase();
    if(result.has(path))throw Error('duplicate_path');
    result.set(path,file);
  }
  return result;
}
const api={inspectPE,indexFiles};
if(typeof module!=='undefined')module.exports=api;
else root.DmPreflight=api;
})(globalThis);
