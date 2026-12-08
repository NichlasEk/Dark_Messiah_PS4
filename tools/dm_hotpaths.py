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
RULES = [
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
            if '#include "dm_hotpaths.h"' not in source:
                source=source.replace('#include "recomp_cpu.h"','#include "recomp_cpu.h"\n#include "dm_hotpaths.h"',1)
        if source!=original:updates.append((path,source))
    for path,source in updates:
        path.write_text(source)
        print(f'[dm-hotpath] updated {path.name}')

if __name__ == '__main__':
    import sys
    apply(sys.argv[1] if len(sys.argv)>1 else 'generated')
