"""Apply reviewed, fingerprinted Dark Messiah fast paths after lifting.
Never transplant a function-specific optimization into a different guest body.
"""
import hashlib
import re
from pathlib import Path

PATTERN = r'void fn_202b15af\(.*?\n\}'
FINGERPRINT = '84f00ad295d29bf284689da06c6a1479bf45380206ed7e3c28ffced3ebed99b1'
PRELUDE = '\n    if (dm_tolower_ascii(cpu)) return;'

def apply(directory):
    for path in Path(directory).glob('chunk_*.c'):
        source = path.read_text()
        match = re.search(PATTERN, source, re.S)
        if not match:
            continue
        body = match.group().replace(PRELUDE, '')
        if hashlib.sha256(body.encode()).hexdigest() != FINGERPRINT:
            raise ValueError(f'{path}: tolower body changed; review fast path before rebuilding')
        patched = body.replace('\n', PRELUDE + '\n', 1)
        source = source[:match.start()] + patched + source[match.end():]
        if '#include "dm_hotpaths.h"' not in source:
            source = source.replace('#include "recomp_cpu.h"', '#include "recomp_cpu.h"\n#include "dm_hotpaths.h"', 1)
        path.write_text(source)
        print(f'[dm-hotpath] ASCII tolower fast path: {path.name}')
        return
    print('[dm-hotpath] engine tolower not present in this lift')

if __name__ == '__main__':
    import sys
    apply(sys.argv[1] if len(sys.argv)>1 else 'generated')
