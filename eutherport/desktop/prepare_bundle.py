"""Stage only the clean installer build payload and original artwork for Desktop."""
import argparse, hashlib, json, shutil
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
def prepare(stage, dest):
    if dest.exists():
        raise ValueError(f'Choose a new output directory: {dest}')
    dest.mkdir(parents=True)
    shutil.copytree(stage/'build',dest/'build')
    shutil.copy2(stage/'game.recipe',dest/'game.recipe')
    for name in ['obsidian-gate.png','music.ogg','icon-master.png']:
        shutil.copy2(ROOT/'eutherport/assets'/name,dest/name)
    shutil.copytree(ROOT/'eutherport/notices',dest/'notices')
    manifest={str(p.relative_to(dest)).replace('\\','/'):{'size':p.stat().st_size,'sha256':hashlib.file_digest(p.open('rb'),'sha256').hexdigest()}
              for p in sorted(dest.rglob('*')) if p.is_file()}
    (dest/'bundle.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(f'Staged {len(manifest)} clean assets at {dest}')
if __name__=='__main__':
    ap=argparse.ArgumentParser();ap.add_argument('stage',type=Path);ap.add_argument('dest',type=Path)
    a=ap.parse_args();prepare(a.stage,a.dest)
