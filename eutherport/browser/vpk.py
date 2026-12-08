"""Bounded Valve VPK directory reader. Only reads the player's local archive."""
import struct
from pathlib import Path

def entries(index):
    data=Path(index).read_bytes()
    if len(data)<12:raise ValueError('Truncated VPK')
    magic,version,tree_size=struct.unpack_from('<III',data)
    if magic!=0x55aa1234 or version not in (1,2):raise ValueError('Unsupported VPK')
    header=12 if version==1 else 28
    end=header+tree_size
    if end>len(data):raise ValueError('Truncated VPK directory')
    pos=header
    def string():
        nonlocal pos
        stop=data.find(b'\0',pos,end)
        if stop<0:raise ValueError('Unterminated VPK name')
        s=data[pos:stop].decode('utf-8');pos=stop+1;return s
    while ext:=string():
        while folder:=string():
            while name:=string():
                if pos+18>end:raise ValueError('Truncated VPK entry')
                crc,pre,archive,offset,size,terminator=struct.unpack_from('<IHHIIH',data,pos);pos+=18
                if terminator!=0xffff or pos+pre>end:raise ValueError('Invalid VPK preload')
                path=((folder+'/' if folder!=' ' else '')+name+'.'+ext)
                if archive==0x7fff:file=Path(index);offset+=end
                else:file=Path(index).with_name(Path(index).name.replace('_dir.vpk',f'_{archive:03}.vpk'))
                yield path,file,offset,size,data[pos:pos+pre],pos
                pos+=pre
