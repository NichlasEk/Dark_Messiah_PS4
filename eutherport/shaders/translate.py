"""Browser Python shader phases. All inputs are supplied by the player's browser."""
import sys,json,hashlib,struct,importlib.util
from pathlib import Path
work=Path(sys.argv[1]);sys.path.insert(0,str(work));out=work/'out';out.mkdir(exist_ok=True)
def load(name,file):
    spec=importlib.util.spec_from_file_location(name,work/file)
    mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod);return mod
def progress(kind,done,total):
    print('@darkmessiah '+json.dumps([kind,done,total]),flush=True)
task=json.loads((work/'task.json').read_text())
phase=task['phase']
if phase=='extract':
    from vcs import combos
    translator=load('d3d9_vers_spirv','d3d9-vers-spirv.py')
    metadata=[]
    for i,source in enumerate(task['sources']):
        data=(work/f'vcs/{i}.bin').read_bytes()
        if hashlib.sha256(data).hexdigest()!=source['sha256']:raise ValueError('VCS checksum mismatch: '+source['path'])
        wanted={x['combo']:x for x in source['shaders']}
        for index,code in combos(data):
            if index not in wanted:continue
            entry=wanted.pop(index)
            if len(code)!=entry['size'] or hashlib.sha256(code).hexdigest()!=entry['sha256']:raise ValueError('Shader checksum mismatch')
            t=translator.Traducteur(code);name=entry['name'][:-4]
            (out/(name+'.glsl')).write_text(t.glsl())
            metadata.append({'name':name,'key':f'{translator.fnv1a64(code):016x}','pixel':bool(t.ps),
                             'inputs':list(t.entrees[:16]),'samplers':[t.samplers.get(k,0) for k in range(16)]})
        if wanted:raise ValueError('Shader combo missing')
        progress('shader-extract',i+1,len(task['sources']))
    (out/'metadata.json').write_text(json.dumps(sorted(metadata,key=lambda x:x['name'])))
elif phase=='patch':
    patch=load('patch_spirv','patch-spirv-ps4.py').patch_spv
    metadata=json.loads((work/'metadata.json').read_text())
    for i,item in enumerate(metadata):
        data=(work/(item['name']+'.spv')).read_bytes()
        words=struct.unpack(f'<{len(data)//4}I',data);at=5;dim3d=False
        while at<len(words):
            size,op=words[at]>>16,words[at]&65535
            if not size:raise ValueError('Invalid SPIR-V instruction')
            if op==54:break
            if op==25 and size>=4 and words[at+3]==2:dim3d=True
            at+=size
        patched,_,_,dedup=patch(data,deduplicate=False)
        item['dedup']=dedup;item['dim3d']=item['pixel'] and dim3d
        (out/(item['name']+'.spv')).write_bytes(patched)
        if i%50==0:progress('shader-patch',i+1,len(metadata))
    (out/'metadata.json').write_text(json.dumps(metadata))
elif phase=='prepare-gcn':
    from pack import write_pack,fnv1a64
    metadata=json.loads((work/'metadata.json').read_text());entries=[];unique={}
    for item in metadata:
        data=(work/(item['name']+'.spv')).read_bytes()
        entries.append((int(item['key'],16),int(item['pixel']),item['inputs'],item['samplers'],data))
        key=(fnv1a64(data),len(data),5 if item['pixel'] else 1,0x8002 if item['pixel'] else 0x8001,0x7ffc if item['pixel'] else 0)
        name=f'{key[0]:016x}_{key[1]}_{key[2]}'
        if key not in unique:
            unique[key]={'name':name,'key':[f'{key[0]:016x}',*key[1:]],'pixel':item['pixel']}
            # Match the hardware-accepted atlas cache exactly. The generic cache
            # builder's optional neutral LUT rewrite was not used for this game.
            (out/(name+'.spv')).write_bytes(data)
    write_pack(entries,str(out/'dm-spirv-ps4.pak'))
    (out/'gcn.json').write_text(json.dumps([unique[k] for k in sorted(unique)]))
elif phase=='pack-gcn':
    items=json.loads((work/'gcn.json').read_text());cursor=32+32*len(items);cursor=(cursor+15)&~15
    entries=[];blobs=[]
    for item in items:
        data=(work/(item['name']+'.gcn')).read_bytes()
        if not data:raise ValueError('Empty GCN shader')
        h,size,stage,uniforms,textures=item['key']
        entries.append(struct.pack('<QIIIIII',int(h,16),size,stage,uniforms,textures,cursor,len(data)))
        blob=data+b'\0'*((-len(data))%16);blobs.append(blob);cursor+=len(blob)
    header=b'SC2GCN01'+struct.pack('<IIQQ',1,len(items),cursor,0)
    (out/'dm-gcn.pak').write_bytes(header+b''.join(entries)+b'\0'*((-(32+32*len(items)))%16)+b''.join(blobs))
else:raise ValueError('Unknown shader phase')
