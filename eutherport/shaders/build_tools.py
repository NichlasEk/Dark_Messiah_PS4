#!/usr/bin/env python3
"""Rebuild browser shader tools from pinned local source checkouts and Emscripten 4.0.10."""
import argparse,io,os,shutil,subprocess,tarfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2];BUILD=ROOT/'build/eutherport'
def run(*args,**kw):subprocess.run([str(x) for x in args],check=True,**kw)
def pin(path,revision):
    actual=subprocess.check_output(['git','-C',str(path),'rev-parse','HEAD'],text=True).strip()
    if actual!=revision:raise ValueError(f'Unexpected revision of {path.name}: {actual}')
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--stack',type=Path,default=Path('/home/nichlas/ScummVM-PS4/.tools/opengnm-stack'))
    ap.add_argument('--emsdk',type=Path,default=BUILD/'emsdk');ap.add_argument('-j',type=int,default=3);args=ap.parse_args()
    em=args.emsdk/'upstream/emscripten';os.environ['EMSDK']=str(args.emsdk)
    version=subprocess.check_output([em/'emcc','--version'],text=True)
    if '4.0.10' not in version:raise ValueError('This profile requires Emscripten 4.0.10')
    pin(BUILD/'glslang','e1b562a8bed273a02f30b59b66a5d499793cede5')
    pin(BUILD/'spirv-tools','ef96ed763b43b59b33b31b362f09a02b729fa1c9')
    pin(BUILD/'spirv-tools/external/spirv-headers','496543121ce6419f23d6fa5d7194ba66c36212d2')
    pin(args.stack/'opengnm-psbc','a92a1228ea3a64e4be9f0e61c2a65a5aa7ffed92')
    common=['-sMODULARIZE=1','-sALLOW_MEMORY_GROWTH=1','-sSTACK_SIZE=8388608','-sFORCE_FILESYSTEM=1',
            '-sEXPORTED_RUNTIME_METHODS=FS,callMain','-sINVOKE_RUN=0','-sEXIT_RUNTIME=0']
    for source,factory,options,targets in [
        ('glslang','createGlslang',['-DENABLE_OPT=OFF','-DENABLE_HLSL=OFF','-DBUILD_TESTING=OFF'],['glslang-standalone']),
        ('spirv-tools','createSpirvTools',['-DSPIRV_SKIP_TESTS=ON','-DSPIRV_SKIP_EXECUTABLES=OFF'],['spirv-opt','spirv-val'])]:
        run(em/'emcmake','cmake','-S',BUILD/source,'-B',BUILD/(source+'-wasm'),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_EXE_LINKER_FLAGS='+' '.join([*common,'-sEXPORT_NAME='+factory]),*options)
        run('cmake','--build',BUILD/(source+'-wasm'),'--target',*targets,'-j',args.j)
    stack=BUILD/'shader-stack';dest=stack/'opengnm-psbc'
    if not dest.exists():
        dest.mkdir(parents=True)
        archive=subprocess.check_output(['git','-C',str(args.stack/'opengnm-psbc'),'archive','HEAD'])
        with tarfile.open(fileobj=io.BytesIO(archive)) as files:files.extractall(dest,filter='data')
        run('patch','--batch','--fuzz=0','-p1','-i',Path(__file__).with_name('libpsbc-base.patch'),cwd=dest)
        for name in ['opengnm','Vulkan-Headers','SPIRV-Headers']:(stack/name).symlink_to(args.stack/name,target_is_directory=True)
    changes=[('src/util/log.c','#include "u_process.h"\n',None),
             ('src/util/detect_os.h','#if defined(__ORBIS__) || defined(__PS4__)','#if defined(__EMSCRIPTEN__)\n#define DETECT_OS_POSIX 1\n#elif defined(__ORBIS__) || defined(__PS4__)'),
             ('src/util/os_misc.c','#elif defined(__ORBIS__)','#elif defined(__ORBIS__) || defined(__EMSCRIPTEN__)')]
    for name,old,new in changes:
        p=dest/name;s=p.read_text()
        if new is None:
            if old not in s:s=old+s
        elif new not in s:
            if old not in s:raise ValueError('Unsupported libpsbc source: '+name)
            s=s.replace(old,new,1)
        p.write_text(s)
    shutil.copyfile(Path(__file__).with_name('config.wasm.mak'),dest/'config.wasm.mak')
    run('make','CONFIG=config.wasm.mak','libpsbc','-j',args.j,cwd=dest)
    run(em/'emcc','-O2','-I'+str(dest/'libpsbc'),Path(__file__).with_name('psbc_main.c'),'-c','-o',BUILD/'psbc_main.o')
    run(em/'em++',BUILD/'psbc_main.o',dest/'libpsbc.a','-lm','-O2',*common,'-sEXPORT_NAME=createPsbc','-o',BUILD/'psbc.js')
if __name__=='__main__':main()
