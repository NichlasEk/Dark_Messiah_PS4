"""Differentially test the fast path against the locally lifted guest function.
Guest code is extracted into a temporary file, never checked into this test.
"""
import sys, re, subprocess, tempfile
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import dm_hotpaths as hp
root=Path(__file__).resolve().parents[1]
body=None
for p in (root/'generated').glob('chunk_*.c'):
    m=re.search(hp.PATTERN,p.read_text(),re.S)
    if m: body=m.group().replace(hp.PRELUDE,'');break
assert body
import hashlib
assert hashlib.sha256(body.encode()).hexdigest()==hp.FINGERPRINT
stubs='\n'.join('void '+n+'(RecompCpu *c,uint8_t *m){abort();}' for n in ('fn_202b28ab','fn_202b79e7'))
harness=r'''
#include <assert.h>
#include <time.h>
static unsigned char memory[65536];
uint8_t *g_recomp_mem=memory, *_mem=memory;
static RecompCpu setup(unsigned ch,unsigned locale,unsigned ascii) {
 RecompCpu c={0}; c.mem=memory;c.mem_size=sizeof memory;c.esp=60000;
 c.eax=0x1234;c.ebx=0x4321;c.ecx=0xABCD;c.edx=0xDCBA;
 c.ebp=123;c.esi=456;c.edi=789;c.eflags=0xFFFFFF;
 mem_w32(&c,c.esp,0xDEADBEEF);mem_w32(&c,c.esp+4,1024);mem_w32(&c,c.esp+8,ch);
 mem_w32(&c,1024+0x14,locale);mem_w32(&c,1024+0x24,ascii);
 return c;
}
int main(void) {
 unsigned checks=0;
 for(unsigned mode=0;mode<3;mode++)for(unsigned ch=0;ch<256;ch++) {
  unsigned lc=mode?1033:0,ascii=mode==1;
  RecompCpu fast=setup(ch,lc,ascii),slow=fast;
  int handled=dm_tolower_ascii(&fast);
  if(lc && (!ascii || ch>127)) {assert(!handled);assert(!memcmp(&fast,&slow,sizeof fast));continue;}
  assert(handled);fn_202b15af(&slow,memory);assert(!memcmp(&fast,&slow,sizeof fast));checks++;
 }
 unsigned special[]={0xFFFFFFFF,0x80000000,0x7FFFFFFF,0x100,0x12345678};
 for(unsigned i=0;i<5;i++){RecompCpu fast=setup(special[i],0,0),slow=fast;assert(dm_tolower_ascii(&fast));fn_202b15af(&slow,memory);assert(!memcmp(&fast,&slow,sizeof fast));checks++;}
 printf("hotpath PASS: %u exact register/flags comparisons; locale fallback unchanged\n",checks);
 for(int fast=0;fast<2;fast++) {
  RecompCpu c=setup('A',1033,1);clock_t begin=clock();volatile unsigned sum=0;
  for(unsigned i=0;i<10000000;i++){c.esp=60000;mem_w32(&c,c.esp+8,i&127);if(fast)dm_tolower_ascii(&c);else fn_202b15af(&c,memory);sum+=c.eax;}
  printf("%s: %.3f s checksum=%u\n",fast?"fast":"lifted",(double)(clock()-begin)/CLOCKS_PER_SEC,sum);
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    c=Path(d)/'test.c';c.write_text('#include "dm_hotpaths.h"\n'+stubs+'\n'+body+'\n'+harness)
    exe=Path(d)/'test'
    for flags in ([], ['-D__PS4__','-DSC2_PS4_NONVOLATILE_MEM','-DRECOMP_LIFTED_UNIT']):
        subprocess.run(['cc','-O2',*flags,'-I',str(root/'runtime'),str(c),'-lm','-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
