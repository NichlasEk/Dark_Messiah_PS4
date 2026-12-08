"""Compare optimized intensity rows with the local lifted implementation."""
import re, subprocess, tempfile, os
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sources='\n'.join(p.read_text() for p in (root/'generated').glob('chunk_*.c'))
def body(name):
 return re.search(r'void fn_'+name+r'\(.*?\n\}',sources,re.S).group()
row=body('00ca4e00').replace('\n    dm_intensity_row_prefix(cpu);','')
fast=row.replace('fn_00ca4e00','fast_row').replace('L_00ca4e20:;','L_00ca4e20:;\n dm_intensity_row_prefix(cpu);')
code=r'''
#include "dm_image_hotpaths.h"
#include <assert.h>
#include <time.h>
static unsigned char memory[0xd00000];
uint8_t *g_recomp_mem=memory, *_mem=memory;
'''+body('00ce08b0')+'\n'+row+'\n'+fast+r'''
static RecompCpu setup(unsigned n,unsigned mode) {
 RecompCpu c={0};c.mem=memory;c.mem_size=sizeof memory;c.esp=0xf0000;
 c.eax=0x1234;c.ebx=0x5678;c.ecx=0xabcd;c.edx=0xfedc;c.esi=123;c.edi=456;c.ebp=789;
 c.eflags=0x202;c.fp_top=3;c.fp_cw=0x37f|(mode<<10);c.fp_sw=0x1234;
 for(int j=0;j<8;j++)c.st[j]=j+0.125;
 mem_w32(&c,c.esp,0xdeadbeef);mem_w32(&c,c.esp+4,0x10000);
 mem_w32(&c,c.esp+8,0x40000);mem_w32(&c,c.esp+12,n);
 mem_w32(&c,0xcfa9c0,0x3e991687);mem_w32(&c,0xcfa9c4,0x3f1645a2);mem_w32(&c,0xcfa9c8,0x3de978d5);
 return c;
}
static void check(unsigned n,unsigned mode){
 RecompCpu a=setup(n,mode),b=a;unsigned char result[4096];
 memset(memory+0x40000,0xa5,4096);fn_00ca4e00(&a,memory);memcpy(result,memory+0x40000,4096);
 b=setup(n,mode);memset(memory+0x40000,0xa5,4096);fast_row(&b,memory);
 if(memcmp(&a,&b,sizeof a)){fprintf(stderr,"CPU mismatch n=%u mode=%u\n",n,mode);for(unsigned j=0;j<sizeof a;j++)if(((unsigned char*)&a)[j]!=((unsigned char*)&b)[j])fprintf(stderr,"%u: %02x %02x\n",j,((unsigned char*)&a)[j],((unsigned char*)&b)[j]);abort();}
 assert(!memcmp(result,memory+0x40000,4096));
}
int main(void){
 /* All 2^24 RGB values, varying alpha; exact output + entire CPU/x87 state. */
 for(unsigned base=0;base<0x1000000;base+=4096){
  for(unsigned j=0;j<4096;j++){unsigned v=base+j;memory[0x10000+4*j]=v;memory[0x10001+4*j]=v>>8;memory[0x10002+4*j]=v>>16;memory[0x10003+4*j]=(v*37)>>3;}
  check(4096,0);
 }
 for(unsigned mode=0;mode<4;mode++)for(unsigned n=0;n<128;n++){
  for(unsigned j=0;j<512;j++)memory[0x10000+j]=(j*73+n*11)&255;
  check(n,mode);
 }
 for(unsigned mode=0;mode<4;mode++)for(unsigned val=0;val<256;val++){
  memset(memory+0x10000,val,512);check(128,mode);
 }
 RecompCpu c=setup(8,0);c.esi=0x10000;c.ebx=c.esi+32;c.edi=c.esi+4;
 RecompCpu before=c;dm_intensity_row_prefix(&c);assert(!memcmp(&c,&before,sizeof c));
 c.edi=0x40000;mem_w32(&c,0xcfa9c0,0);before=c;dm_intensity_row_prefix(&c);assert(!memcmp(&c,&before,sizeof c));
 puts("PASS: all 16777216 RGB values, full CPU/x87 state, rounding modes, short rows, overlap/weight fallback");
 for(int f=0;f<2;f++){
  clock_t t=clock();for(int i=0;i<10000;i++){c=setup(4096,0);if(f)fast_row(&c,memory);else fn_00ca4e00(&c,memory);}
  printf("%s %.3fs\n",f?"fast":"lifted",(double)(clock()-t)/CLOCKS_PER_SEC);
 }
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(code)
 for extra in [[],['-D__PS4__','-DSC2_PS4_NONVOLATILE_MEM','-DRECOMP_LIFTED_UNIT']]:
  subprocess.run([os.environ.get('CC','cc'),'-O2','-ffp-contract=off',*extra,'-I',str(root/'runtime'),str(p/'test.c'),'-lm','-o',str(p/'test')],check=True)
  subprocess.run([str(p/'test')],check=True)
