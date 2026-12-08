#!/usr/bin/env python3
"""Compile private local reference sources using the same WASM compiler as the browser."""
import argparse,concurrent.futures,hashlib,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
TOOLS=ROOT/'build/eutherport/tools'
def main():
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--generated',type=Path,default=ROOT/'generated');ap.add_argument('-j',type=int,default=2);args=ap.parse_args()
 units=['dispatch.c']+[f'chunk_{i:02}.c' for i in range(64)]
 out=TOOLS/'objects';out.mkdir(exist_ok=True)
 def build(unit):
  dest=out/(Path(unit).stem+'.o')
  log=out/(unit+'.log')
  with log.open('w') as f:subprocess.run(['node',ROOT/'eutherport/browser/compile_unit.cjs',args.generated,unit,dest],cwd=TOOLS,stdout=f,stderr=subprocess.STDOUT,check=True)
  b=dest.read_bytes();return f'{dest.name}\t{len(b)}\t{hashlib.sha256(b).hexdigest()}\n'
 with concurrent.futures.ThreadPoolExecutor(max_workers=args.j) as pool:
  rows=[]
  for i,row in enumerate(pool.map(build,units),1):rows.append(row);print(f'{i}/{len(units)} {row.split()[0]}',flush=True)
 (TOOLS/'objects.tsv').write_text(''.join(rows))
if __name__=='__main__':main()
