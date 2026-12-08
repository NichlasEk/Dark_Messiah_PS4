"""Read Source version-2 VCS combos from user-supplied files (no game data).
The optional common shader is followed by offset/size pairs. Compressed combos
contain literal runs and copies relative to the cursor in the common shader.
"""
import struct

def decode_delta(base, data):
    out=bytearray();at=cursor=0
    while at<len(data):
        token=data[at];at+=1
        if token in (0,128):
            fmt='<Hh' if token==0 else '<Bh'
            size=struct.calcsize(fmt)
            if at+size>len(data):raise ValueError('Truncated VCS copy')
            length,delta=struct.unpack_from(fmt,data,at);at+=size
            if token==128 and length==0:
                if at>=len(data):raise ValueError('Truncated long VCS literal length')
                length=(delta & 0xffff) | (data[at]<<16);at+=1
                if len(out)+length>1<<20:raise ValueError('VCS output too large')
                if at+length>len(data):raise ValueError('Truncated long VCS literal')
                out.extend(data[at:at+length]);at+=length
                continue
        elif token&128:
            if at>=len(data):raise ValueError('Truncated VCS delta')
            length=token&127;delta=struct.unpack_from('<b',data,at)[0];at+=1
        else:
            if len(out)+token>1<<20:raise ValueError('VCS output too large')
            if at+token>len(data):raise ValueError('Truncated VCS literal')
            out.extend(data[at:at+token]);at+=token
            continue
        start=cursor+delta
        if start<0 or start+length>len(base):raise ValueError('VCS copy outside common shader')
        out.extend(base[start:start+length]);cursor=start+length
        if len(out)>1<<20:raise ValueError('VCS output too large')
    return bytes(out)

def combos(data):
    if len(data)<24:raise ValueError('Truncated VCS header')
    version,count,dynamic,flags,centroid,common_size=struct.unpack_from('<6I',data)
    if version!=2 or count>1000000:raise ValueError('Unsupported VCS header')
    table=24+common_size
    if table+count*8>len(data):raise ValueError('Truncated VCS table')
    common=data[24:table]
    for i in range(count):
        offset,size=struct.unpack_from('<II',data,table+i*8)
        if offset==0xffffffff or size==0:continue
        if offset<table+count*8 or offset+size>len(data):raise ValueError('Invalid VCS entry')
        chunk=data[offset:offset+size]
        code=decode_delta(common,chunk) if common_size else chunk
        if len(code)%4 or code[-4:]!=b'\xff\xff\0\0':raise ValueError('Invalid shader extent')
        yield i,code
