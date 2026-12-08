"""Apply reviewed, fingerprinted Dark Messiah fast paths after lifting.
Never transplant a function-specific optimization into a different guest body.
"""
import hashlib
import re
from pathlib import Path

PATTERN = r'void fn_202b15af\(.*?\n\}'
FINGERPRINT = '84f00ad295d29bf284689da06c6a1479bf45380206ed7e3c28ffced3ebed99b1'
PRELUDE = '\n    if (dm_tolower_ascii(cpu)) return;'

COMPARE_PATTERN = r'void fn_202ca80d\(.*?\n\}'
COMPARE_FINGERPRINT = '97f69faa08f20964240a3af1fd37c60c79c1b75cbbe88f35adb38240c3751a3e'
COMPARE_ANCHOR = 'L_202ca846:;'
COMPARE_PRELUDE = '\n    if (dm_stricmp_ascii_run(cpu)) goto L_202ca86f;'
MATERIAL_PATTERN = r'void fn_00ce182e\(.*?\n\}'
MATERIAL_FINGERPRINT = 'cf85bea25756d48c3017a9a6cc62be473b54e041a6d402599fc4cbeac1719481'
THREAD_PATTERN = r'void fn_00ce793c\(.*?\n\}'
THREAD_FINGERPRINT = '81a96223920bdaf6fe4eaee3d775698358d88246980bc45520661b4c4388566c'
THREAD_PRELUDE = '\n    if (dm_material_existing_thread_data(cpu)) return;'
INIT_PATTERN = r'void fn_201904b0\(.*?\n\}'
INIT_FINGERPRINT = '2a6bbb33848a07e6e9feeefb6fb09eafed674e69ca78d4e083a4b9e2f01e3dbd'
INIT_PRELUDE = '\n    dm_profile_init_phase(cpu);'
RULES = [
    ('image BGR rows',r'void fn_00cac140\(.*?\n\}', 'ef4cec303b03fd4d413b578d4b86e7150aa4a48d62e43ef51076e4063f3b6a0b','L_00cac421:;','\n    dm_bgr_image_prefix(cpu);'),
    ('image intensity row',r'void fn_00ca4e00\(.*?\n\}', 'ec6eaf840a24e109cc97e4acaa36089d5a3cb36f39713ceca3b44d9de4149331','L_00ca4e20:;','\n    dm_intensity_row_prefix(cpu);'),
    ('texture profile 00c8a700',r'void fn_00c8a700\(.*?\n\}', 'f424e58f604975b4a125e2cac94518d5d85841fa8f1d1c0cfd05da9d4a888261',None,'\n    DM_PROFILE_TEXTURE(cpu);'),
    ('texture profile 00c8b2a0',r'void fn_00c8b2a0\(.*?\n\}', '8f9ff8b8395308e3f8e70f8ec015eb873571707f0e2f3cf298c45ec5788d5fe0',None,'\n    DM_PROFILE_TEXTURE_PARENT();'),
    ('engine init phase',INIT_PATTERN,INIT_FINGERPRINT,None,INIT_PRELUDE),
    ('material thread data',THREAD_PATTERN,THREAD_FINGERPRINT,None,THREAD_PRELUDE),
    ('engine lowercase',PATTERN,FINGERPRINT,None,PRELUDE),
    ('material lowercase',MATERIAL_PATTERN,MATERIAL_FINGERPRINT,None,PRELUDE),
    ('engine stricmp',COMPARE_PATTERN,COMPARE_FINGERPRINT,COMPARE_ANCHOR,COMPARE_PRELUDE),
]

def apply(directory):
    # Validate all present bodies before writing any file.
    updates=[]
    for path in Path(directory).glob('chunk_*.c'):
        source=path.read_text();original=source
        for name,pattern,fingerprint,anchor,prelude in RULES:
            match=re.search(pattern,source,re.S)
            if not match:continue
            body=match.group().replace(prelude,'')
            if hashlib.sha256(body.encode()).hexdigest()!=fingerprint:
                raise ValueError(f'{path}: {name} body changed; review fast path before rebuilding')
            patched=body.replace(anchor,anchor+prelude,1) if anchor else body.replace('\n',prelude+'\n',1)
            source=source[:match.start()]+patched+source[match.end():]
            header=('dm_image_hotpaths.h' if name.startswith('image ') else
                    'dm_texture_profile.h' if name.startswith('texture profile ') else 'dm_hotpaths.h')
            include=f'#include "{header}"'
            if include not in source:
                source=source.replace('#include "recomp_cpu.h"','#include "recomp_cpu.h"\n'+include,1)
        # A fresh lift and an incrementally patched developer tree must emit
        # the same header order, independent of when each fast path was added.
        headers=['dm_image_hotpaths.h','dm_texture_profile.h','dm_hotpaths.h']
        present=[h for h in headers if f'#include "{h}"\n' in source]
        for h in present:source=source.replace(f'#include "{h}"\n','')
        if present:
            source=source.replace('#include "recomp_cpu.h"\n','#include "recomp_cpu.h"\n'+''.join(f'#include "{h}"\n' for h in present),1)
        if source!=original:updates.append((path,source))
    for path,source in updates:
        path.write_text(source)
        print(f'[dm-hotpath] updated {path.name}')

if __name__ == '__main__':
    import sys
    apply(sys.argv[1] if len(sys.argv)>1 else 'generated')
