"""Opt-in real-game Desktop build check; game inputs and resulting PKG stay local.

Example: python tests/test_desktop_pipeline.py --bundle BUILD_BUNDLE --game GAME
         --cache PRIVATE_CACHE --node NODE --reference PRIVATE_REFERENCE_PKG
Prepopulate a cache only when intentionally testing resume; report that scope.
"""
import argparse,sys,time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'eutherport/desktop'))
from core import Builder,digest
ap=argparse.ArgumentParser();ap.add_argument('--bundle',required=True,type=Path);ap.add_argument('--game',required=True,type=Path)
ap.add_argument('--cache',required=True,type=Path);ap.add_argument('--node',default='node');ap.add_argument('--reference',type=Path);ap.add_argument('--workers',type=int,default=1)
a=ap.parse_args();started=time.monotonic();phases=set();last=[0]
def report(phase,done,total,detail):
 phases.add(phase)
 if time.monotonic()-last[0]>2 or phase=='built':
  print(f'{phase}: {done}/{total} {detail}',flush=True);last[0]=time.monotonic()
r=Builder(a.bundle,a.cache,a.node,report,workers=a.workers).build(a.game)
if a.reference:assert r['package_sha256']==digest(a.reference),'Package differs from reference'
print(f'PASS: desktop build ({time.monotonic()-started:.1f}s); phases: {sorted(phases)}; sha256={r["package_sha256"]}')
