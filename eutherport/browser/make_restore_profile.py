#!/usr/bin/env python3
"""Development-only: derive copy metadata from private verified reference DLLs.
Outputs offsets, lengths and hashes only, never bytes from game code.
Runtime restoration does not require the private reference or process captures.
"""
import argparse
import hashlib
import json
import struct
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
def sha(b): return hashlib.sha256(b).hexdigest()
def layout(b):
    pe=struct.unpack_from('<I',b,60)[0]
    count=struct.unpack_from('<H',b,pe+6)[0]
    table=pe+24+struct.unpack_from('<H',b,pe+20)[0]
    sections={}
    for i in range(count):
        at=table+40*i
        name=b[at:at+8].split(b'\0')[0].decode('ascii')
        size,off=struct.unpack_from('<II',b,at+16)
        sections[name]=(off,size)
    return pe,sections

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--game',type=Path,default=ROOT/'data/Dark Messiah Might and Magic Single Player')
    ap.add_argument('--reference',type=Path,default=ROOT/'data/dll_analysis/reconstructed')
    ap.add_argument('--output',type=Path,default=Path(__file__).with_name('restore-profile.json'))
    args=ap.parse_args()
    result={'version':1,'modules':[]}
    for name in ['engine','client','server']:
        rel=f'{"bin" if name=="engine" else "mm/bin"}/{name}.dll'
        original=(args.game/rel).read_bytes()
        reference=(args.reference/f'{name}_sll_reconstructed.dll').read_bytes()
        assert len(original)==len(reference)
        pe,sections=layout(original)
        sll,size=sections['.sll'];pool=original[sll:sll+size]
        # Original holes can contain adjacent exported functions. Keep the
        # whole zero-filled region, then split only at source block boundaries.
        table=pe+24+struct.unpack_from('<H',original,pe+20)[0]
        count=struct.unpack_from('<H',original,pe+6)[0]
        def offset(rva):
            for i in range(count):
                at=table+40*i
                va,raw_size,raw=struct.unpack_from('<III',original,at+12)
                if va<=rva<va+raw_size:return raw+rva-va
            raise ValueError('RVA outside file')
        export=offset(struct.unpack_from('<I',original,pe+24+96)[0])
        functions=struct.unpack_from('<I',original,export+20)[0]
        addresses=offset(struct.unpack_from('<I',original,export+28)[0])
        ranges=[]
        for i in range(functions):
            rva=struct.unpack_from('<I',original,addresses+4*i)[0]
            if not rva:continue
            begin=offset(rva)
            if any(original[begin:begin+12]):continue
            end=begin
            while end<len(original) and original[end]==0:end+=1
            ranges.append([begin,end])
        records=[]
        for begin,end in ranges:
            at=begin
            while at<end:
                prefix=reference[at:min(at+24,end)]
                pos=pool.find(prefix);best=(0,-1)
                while pos>=0:
                    length=len(prefix)
                    while at+length<end and pos+length<len(pool) and reference[at+length]==pool[pos+length]:length+=1
                    best=max(best,(length,pos));pos=pool.find(prefix,pos+1)
                length,pos=best
                if length<16:raise ValueError(f'{name}: no complete source block at {at:#x}')
                records.append([sll+pos,at,length]);at+=length
        output=bytearray(original)
        for src,dst,n in records:output[dst:dst+n]=original[src:src+n]
        struct.pack_into('<I',output,pe+88,0)
        assert bytes(output)==reference, f'{name}: reconstruction mismatch'
        result['modules'].append({'path':rel,'size':len(original),'sha256':sha(original),
            'restoredSha256':sha(reference),'checksumOffset':pe+88,'copies':records})
        print(f'{name}: {len(records)} copy ranges, {sum(r[2] for r in records)} bytes, whole DLL identical')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
if __name__=='__main__':main()
