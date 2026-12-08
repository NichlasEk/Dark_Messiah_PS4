#!/usr/bin/env python3
"""Check production shader extent parsing with synthetic bytecode and a strict reader."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[1]
s=(root/'runtime/d3d9/sc2_d3d9.c').read_text();start=s.index('static uint32_t shader_longueur(');end=s.index('static uint64_t fnv1a64',start)
code=r'''
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
static const uint32_t *words;
static size_t limit;
static uint32_t rd32(uint32_t address) { assert(address%4==0 && address/4<limit); return words[address/4]; }
'''+s[start:end]+r'''
#define CHECK(n, ...) do { static const uint32_t data[]={__VA_ARGS__}; words=data; limit=sizeof(data)/4; assert(shader_longueur(0)==n); } while(0)
int main(void) {
 CHECK(44,0xffff0101,81,0xa00f0000,0x3f800000,0xbf800000,0,0x7fc00000,1,0x800f0000,0xa0e40000,0xffff);
 CHECK(36,0xfffe0101,31,0,0x900f0000,1,0xc00f0000,0x90e40000,0,0xffff);
 CHECK(28,0xffff0104,64,0xb00f0000,0xfffd,66,0xb00f0000,0xffff);
 CHECK(24,0xfffe0200,0x02000001,0xc00f0000,0x90e40000,0,0xffff);
 CHECK(28,0xffff0300,0x0003fffe,0xffff,0x3f800000,0,0,0xffff);
 CHECK(0,0xffff0400);
 CHECK(0,0x12340200);
 CHECK(0,0xffff0101,0x80000001);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'test.c';p.write_text(code)
 for cc in ['cc','clang']:
  exe=Path(d)/cc
  subprocess.run([cc,'-std=c99','-Wall','-Wextra','-Werror','-O2',p,'-o',exe],check=True)
  subprocess.run([exe],check=True)
print('SM1 DEF/registers/phase, SM2/3 comments, invalid versions: PASS (GCC + Clang)')
