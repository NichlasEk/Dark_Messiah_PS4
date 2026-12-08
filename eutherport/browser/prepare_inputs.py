#!/usr/bin/env python3
"""Stage clean browser compiler inputs from the accepted PS4 build.
Game-derived objects, DLLs and shaders are never staged here.
"""
import json,os,shlex,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
BUILD=ROOT/'build-ps4'
OUT=ROOT/'build/eutherport/tools'
SDK=Path(os.environ.get('OO_PS4_TOOLCHAIN','/opt/openorbis/OpenOrbis/PS4Toolchain'))
WASM=Path(os.environ.get('EUTHERPORT_WASM','/run/media/nichlas/Kingston1TB/PS2_2_PS4/build/browser-compiler'))

def patch_adapter(script):
 script=script.replace('async function translateElf(elfBytes, filesMap, pythonWasmModule)', 'async function translateElf(elfBytes, filesMap, pythonWasmModule, onLine = () => {})')
 script=script.replace('(s) => logs.push(s)', '(s) => { logs.push(s); onLine(s); }')
 script=script.replace('debug.enable(options.debug);','debug.enable(options.debug === true);')
 # WebAssembly presents i32 values as signed JS numbers; WASI Preview 1
 # pointers, sizes, fds and enums are uint32. Preserve i64 BigInt offsets.
 script=script.replace('wasi_snapshot_preview1: wasi.wasiImport',
  'wasi_snapshot_preview1: Object.fromEntries(Object.entries(wasi.wasiImport).map(([name, fn]) => [name, (...args) => fn(...args.map(value => typeof value === "number" ? value >>> 0 : value))]))')
 return script

def main():
 OUT.mkdir(parents=True,exist_ok=True)
 for name in ['clang','lld','memfs','python.wasm','create-fself.wasm','translator.js','fself.js','shared.js']:
  shutil.copyfile(WASM/name,OUT/name)
  if name=='translator.js':
   (OUT/name).write_text(patch_adapter((OUT/name).read_text()))
 command=subprocess.check_output(['ninja','-C',str(BUILD),'-t','commands','dark_messiah_recomp'],text=True).splitlines()[-1]
 parts=shlex.split(command);parts=parts[parts.index('&&')+1:parts.index('&&',parts.index('&&')+1)]
 result=subprocess.run([parts[0],'-###',*parts[1:]],cwd=BUILD,text=True,capture_output=True,check=True)
 linker=next(shlex.split(line) for line in result.stderr.splitlines() if '"ld.lld"' in line or '/ld.lld"' in line)
 link=OUT/'link-inputs'
 if link.exists():shutil.rmtree(link)
 link.mkdir()
 args=[];libs=[];private=['dispatch.o']+[f'chunk_{i:02}.o' for i in range(64)]
 dirs=[Path(x[2:]) for x in linker if x.startswith('-L')]
 i=1
 while i<len(linker):
  arg=linker[i];i+=1
  if arg=='-o':i+=1;continue
  if arg.startswith(('-L','--sysroot=')):continue
  if arg.startswith('--script='):
   src=Path(arg.split('=',1)[1]);shutil.copyfile(src,link/src.name);args.append('--script='+src.name);continue
  if Path(arg).name=='libdm_lifted.a':args.extend(private);continue
  if arg.startswith('-l'):
   name='lib'+arg[2:];src=next(d/(name+ext) for d in dirs for ext in ['.so','.a'] if (d/(name+ext)).is_file())
  elif arg.endswith(('.o','.a','.so','.x')):src=(BUILD/arg).resolve()
  else:args.append(arg);continue
  if any(s in src.name for s in ['chunk_','dispatch','dm_lifted']):raise ValueError('Private game object in runtime inputs')
  name=src.name
  if (link/name).exists() and (link/name).read_bytes()!=src.read_bytes():raise ValueError(f'Collision: {name}')
  shutil.copyfile(src,link/name);args.append(name)
  if src.suffix=='.so':libs.append(name)
 (OUT/'link-args.json').write_text(json.dumps({'args':args,'private_objs':private,'sdk_libs':libs},indent=2)+'\n')
 # Compiler dependency output identifies only the required clean public headers.
 dep=subprocess.check_output(['clang','--target=x86_64-pc-freebsd12-elf','-nostdinc','-D__PS4__','-D__ORBIS__',
   '-I'+str(SDK/'include'),'-I'+str(ROOT/'runtime'),'-I'+str(ROOT/'generated'),'-M',str(ROOT/'generated/chunk_00.c')],text=True)
 headers={}
 for name in dep.replace('\\\n',' ').split(': ',1)[1].split():
  p=Path(name)
  if p.is_relative_to(ROOT/'runtime'):headers['inc0/'+str(p.relative_to(ROOT/'runtime'))]=str(p)
  elif p.is_relative_to(SDK/'include'):headers['inc1/'+str(p.relative_to(SDK/'include'))]=str(p)
 for p in (ROOT/'runtime').glob('*.h'):headers['inc0/'+p.name]=str(p)
 (OUT/'headers.json').write_text(json.dumps(headers,indent=2)+'\n')
 print(f'Staged {len(args)} link arguments, {len(headers)} headers; {len(private)} private objects excluded')
if __name__=='__main__':main()
