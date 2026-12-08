#!/usr/bin/env python3
"""Derive shader locations/checksums only; private game inputs never enter Git."""
import hashlib,json
from pathlib import Path
from vcs import combos
from vpk import entries
ROOT=Path(__file__).resolve().parents[2]
def sha(b):return hashlib.sha256(b).hexdigest()
def fnv(b):
    h=0xcbf29ce484222325
    for x in b:h=((h^x)*0x100000001b3)&0xffffffffffffffff
    return f'{h:016x}'
def main():
    game=ROOT/'data/Dark Messiah Might and Magic Single Player'
    wanted={sha(p.read_bytes()):p.name for p in (ROOT/'data/shaders_dump').glob('*.bin')}
    # Old SM1 extent bug captured trailing process memory. Replace both invalid
    # cache keys with the actual white shader from the player's VCS file.
    for key,name in list(wanted.items()):
        if name in ['ps_35e9680183a42dde.bin','ps_ecfb437d910f4839.bin']:del wanted[key]
    result={'version':1,'sources':[]};found=set()
    out=ROOT/'build/eutherport/shader-input';out.mkdir(exist_ok=True,parents=True)
    for index in sorted((game/'vpks').glob('*_dir.vpk')):
        for path,file,offset,size,pre,pre_offset in entries(index):
            if not path.endswith('.vcs'):continue
            with file.open('rb') as f:f.seek(offset);data=pre+f.read(size)
            if len(data)!=len(pre)+size:raise ValueError('Short VPK read')
            selected=[]
            for i,code in combos(data):
                digest=sha(code)
                if digest in found:continue
                if digest not in wanted and path!='mm/shaders/psh/white.vcs':continue
                found.add(digest);key=fnv(code);name=('ps' if code[2:4]==b'\xff\xff' else 'vs')+'_'+key+'.bin'
                (out/name).write_bytes(code)
                selected.append({'combo':i,'name':name,'sha256':digest,'size':len(code)})
            if selected:result['sources'].append({'path':path,'file':str(file.relative_to(game)),
                'offset':offset,'size':size,'preloadFile':str(index.relative_to(game)),
                'preloadOffset':pre_offset,'preloadSize':len(pre),'sha256':sha(data),'shaders':selected})
    assert wanted.keys()<=found, f'{len(wanted.keys()-found)} missing shaders'
    count=sum(len(x['shaders']) for x in result['sources']);assert count==1773,count
    Path(__file__).with_name('shader-profile.json').write_text(json.dumps(result,indent=2)+'\n')
    print(f'{count} shaders reproduced from {len(result["sources"])} player-owned VCS files; profile contains metadata only')
if __name__=='__main__':main()
