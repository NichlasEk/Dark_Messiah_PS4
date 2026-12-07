"""Differential execution against local lifted code; no guest code is committed."""
import hashlib,re,sys,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root/'tools'))
import dm_hotpaths as hp
chunks='\n'.join(p.read_text()for p in (root/'generated').glob('chunk_*.c'))
def extract(addr):return re.search(r'void fn_'+addr+r'\(.*?\n\}',chunks,re.S).group()
compare=extract('202ca80d').replace(hp.COMPARE_PRELUDE,'')
assert hashlib.sha256(compare.encode()).hexdigest()==hp.COMPARE_FINGERPRINT
lower=extract('202b15af').replace(hp.PRELUDE,'')
material=extract('00ce182e').replace(hp.PRELUDE,'')
assert hashlib.sha256(material.encode()).hexdigest()==hp.MATERIAL_FINGERPRINT
existing_lower=lower.replace('void fn_202b15af(', 'void fn_202b15af_existing(').replace('\n', hp.PRELUDE+'\n', 1)
existing_compare=compare.replace('void fn_202ca80d(', 'void compare_existing(').replace('fn_202b15af(cpu','fn_202b15af_existing(cpu')
fast=compare.replace('void fn_202ca80d(','void compare_fast(').replace(hp.COMPARE_ANCHOR,hp.COMPARE_ANCHOR+hp.COMPARE_PRELUDE,1)
stubs=r'''
#include <assert.h>
#include <time.h>
uint8_t *g_recomp_mem,*_mem;
void fn_202b28ab(RecompCpu*c,uint8_t*m){abort();}
void fn_202b79e7(RecompCpu*c,uint8_t*m){abort();}
void fn_00ce6d5f(RecompCpu*c,uint8_t*m){abort();}
void fn_00ce8b45(RecompCpu*c,uint8_t*m){abort();}
void fn_202b67f8(RecompCpu*c,uint8_t*m){c->eax=4096;c->esp+=4;}
void fn_202b4ee2(RecompCpu*c,uint8_t*m){c->eax=1024;c->esp+=4;}
'''
# Non-ASCII helpers are unused for the zero ctype table; declarations must still resolve.
for name in set(re.findall(r'\b(fn_\w+)\(cpu',material)):
 if name not in stubs:stubs+='void '+name+'(RecompCpu*c,uint8_t*m){abort();}\n'
harness=r'''
static RecompCpu setup(unsigned mode){
 RecompCpu c={0};c.mem=g_recomp_mem;c.mem_size=0x20400000;c.esp=60000;
 c.eax=0x1234;c.ebx=0x4321;c.ecx=0xABCD;c.edx=0xDCBA;
 c.ebp=123;c.esi=456;c.edi=789;c.eflags=0xFFFFFF;
 mem_w32(&c,c.esp,0xDEADBEEF);mem_w32(&c,c.esp+4,16384);mem_w32(&c,c.esp+8,32768);
 mem_w32(&c,4096+0x64,1024);mem_w32(&c,0x2039570c,mode==3?2048:1024);
 mem_w32(&c,1024+0x14,mode?1033:0);mem_w32(&c,1024+0x24,mode!=2);
 mem_w32(&c,1024+0x28,1);mem_w32(&c,1024+0x48,8192);return c;
}
static unsigned count;
static void check(unsigned mode){
 RecompCpu slow=setup(mode),fast=slow;
 fn_202ca80d(&slow,g_recomp_mem);compare_fast(&fast,g_recomp_mem);
 if(memcmp(&slow,&fast,sizeof slow)){fprintf(stderr,"mismatch mode=%u case=%u eax=%x/%x flags=%x/%x\n",mode,count,slow.eax,fast.eax,slow.eflags,fast.eflags);abort();}
 count++;
}
int main(void){
 g_recomp_mem=calloc(1,0x20400000);assert(g_recomp_mem);_mem=g_recomp_mem;
 unsigned char *a=g_recomp_mem+16384,*b=g_recomp_mem+32768;
 for(unsigned mode=0;mode<4;mode++) {
  for(unsigned x=0;x<256;x++)for(unsigned y=0;y<256;y++){
   a[0]=x;b[0]=y;a[1]=b[1]=0;check(mode);
  }
  for(unsigned n=0;n<512;n++){
   for(unsigned i=0;i<n;i++){a[i]='A'+i%26;b[i]='a'+i%26;}
   a[n]=b[n]=0;check(mode);
   if(n){b[n/2]='!';check(mode);b[n/2]=0xE5;check(mode);b[n/2]=0;check(mode);}
  }
 }
 /* Direct fallback must not touch CPU state, even after an ASCII prefix. */
 RecompCpu c=setup(1);c.esi=16384;c.edi=32768;c.ebx=1024;c.ebp=59900;
 strcpy((char*)a,"prefix");strcpy((char*)b,"PREFIX");a[6]=b[6]=0xE5;a[7]=b[7]=0;
 RecompCpu saved=c;assert(!dm_stricmp_ascii_run(&c));assert(!memcmp(&c,&saved,sizeof c));
 /* Material-system copy must have the same guarded lowercase behavior. */
 for(unsigned ch=0;ch<256;ch++){
  c=setup(1);mem_w32(&c,c.esp+4,1024);mem_w32(&c,c.esp+8,ch);saved=c;
  if(dm_tolower_ascii(&c)){fn_00ce182e(&saved,g_recomp_mem);assert(!memcmp(&c,&saved,sizeof c));}
 }
 printf("stricmp PASS: %u exact CPU comparisons, byte/locale/prefix coverage and material lowercase\n",count);
 strcpy((char*)a,"materials/maps/l00/SomeTypicalMaterialName");strcpy((char*)b,"MATERIALS/MAPS/L00/sometypicalmaterialname");
 for(unsigned fast=0;fast<2;fast++){
  c=setup(1);clock_t t=clock();volatile unsigned sum=0;
  for(unsigned i=0;i<1000000;i++){c.esp=60000;if(fast)compare_fast(&c,g_recomp_mem);else compare_existing(&c,g_recomp_mem);sum+=c.eax;}
  printf("%s: %.3fs checksum=%u\n",fast?"fast":"existing",(double)(clock()-t)/CLOCKS_PER_SEC,sum);
 }
 free(g_recomp_mem);
}
'''
with tempfile.TemporaryDirectory()as d:
 p=Path(d);c=p/'test.c';c.write_text('#include "dm_hotpaths.h"\n'+stubs+lower+'\n'+material+'\n'+extract('202cb120')+'\n'+compare+'\n'+fast+'\n'+existing_lower+'\n'+existing_compare+'\n'+harness)
 for flags in ([],['-D__PS4__','-DSC2_PS4_NONVOLATILE_MEM','-DRECOMP_LIFTED_UNIT']):
  subprocess.run(['cc','-O2',*flags,'-I',str(root/'runtime'),str(c),'-lm','-o',str(p/'test')],check=True)
  subprocess.run([str(p/'test')],check=True)
