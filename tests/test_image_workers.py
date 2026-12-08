"""Differential guest-row tests and concurrent worker-pool stress."""
import os,re,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sources='\n'.join(p.read_text() for p in (root/'generated').glob('chunk_*.c'))
def body(name):return re.search(r'void fn_'+name+r'\(.*?\n\}',sources,re.S).group()
row=body('00ca4e00').replace('\n    dm_intensity_row_prefix(cpu);','')
full=body('00cac140');loop=full[full.index('L_00cac421:;'):full.index('L_00cac442:;')].replace('\n    dm_bgr_image_prefix(cpu);','')
code=r'''
#include "dm_image_hotpaths.h"
#include <assert.h>
#include <pthread.h>
#include <time.h>
static unsigned char memory[0xe00000];
uint8_t *g_recomp_mem=memory, *_mem=memory;
'''+body('00ce08b0')+'\n'+row+'\n'+body('00ca5320')+r'''
void recomp_call(RecompCpu *c,uint32_t fn){
 if(fn==0xca5320)fn_00ca5320(c,c->mem);
 else if(fn==0xca4e00)fn_00ca4e00(c,c->mem);
 else abort();
}
void original_loop(RecompCpu *cpu,uint8_t *_mem){
'''+loop+'}\nvoid fast_loop(RecompCpu *cpu,uint8_t *_mem){\n'+loop.replace('L_00cac421:;','L_00cac421:;\n dm_bgr_image_prefix(cpu);')+r'''
}
static RecompCpu setup(unsigned w,unsigned h,unsigned pad){
 RecompCpu c={0};c.mem=memory;c.mem_size=sizeof memory;c.esp=0x18000;c.ebp=0x1f000;
 c.esi=0x100000;c.ebx=0x900000;c.edi=w;c.eax=123;c.ecx=456;c.edx=789;c.eflags=0x202;
 c.fp_top=3;c.fp_cw=0x37f;c.fp_sw=0x1234;for(int j=0;j<8;j++)c.st[j]=j+0.125;
 mem_w32(&c,c.ebp+0x50,h);mem_w32(&c,c.ebp+0x54,0xca5320);mem_w32(&c,c.ebp+0x4c,0xca4e00);
 mem_w32(&c,c.ebp+0x64,c.esp);mem_w32(&c,c.ebp+0x78,w*3+pad);mem_w32(&c,c.ebp+0x7c,w+pad);
 mem_w32(&c,0xcfa9c0,0x3e991687);mem_w32(&c,0xcfa9c4,0x3f1645a2);mem_w32(&c,0xcfa9c8,0x3de978d5);
 return c;
}
static void check(unsigned w,unsigned h,unsigned pad,unsigned mode){
 size_t n=(w+pad)*h;uint8_t *expected=malloc(n);
 for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w*3+pad;x++)memory[0x100000+y*(w*3+pad)+x]=(x*73+y*131)&255;
 memset(memory+0x900000,0xa5,n);RecompCpu a=setup(w,h,pad);a.fp_cw|=mode<<10;
 original_loop(&a,memory);memcpy(expected,memory+0x900000,n);
 memset(memory+0x900000,0xa5,n);RecompCpu b=setup(w,h,pad);b.fp_cw|=mode<<10;
 fast_loop(&b,memory);
 if(memcmp(&a,&b,sizeof a)){fprintf(stderr,"CPU mismatch %ux%u\n",w,h);abort();}
 assert(!memcmp(expected,memory+0x900000,n));free(expected);
}
static unsigned char reference(const unsigned char *s){
 double bg=(double)s[0]*(double)0.114f+(double)s[1]*(double)0.587f;
 return (unsigned)(bg+(double)s[2]*(double)0.299f);
}
static void *caller(void *arg){
 unsigned w=1024,h=257;size_t n=w*h;unsigned char *s=malloc(n*3),*d=malloc(n);
 for(size_t j=0;j<n*3;j++)s[j]=(j*37+(uintptr_t)arg*17)&255;
 for(int k=0;k<8;k++){
  memset(d,0,n);dm_image_bgr_intensity(s,d,w,h,w*3,w);
  for(size_t j=0;j<n;j++)assert(d[j]==reference(s+3*j));
 }
 free(s);free(d);return NULL;
}
int main(void){
 unsigned sizes[][3]={{1,1,0},{1,5,7},{7,11,3},{32,33,1},{1024,512,0},{2048,1024,0}};
 for(unsigned i=0;i<6;i++)for(unsigned mode=0;mode<4;mode++)check(sizes[i][0],sizes[i][1],sizes[i][2],mode);
 RecompCpu c=setup(32,8,0);mem_w32(&c,c.ebp+0x54,0);RecompCpu old=c;dm_bgr_image_prefix(&c);assert(!memcmp(&c,&old,sizeof c));
 c=setup(32,8,0);c.ebx=c.esi+4;old=c;dm_bgr_image_prefix(&c);assert(!memcmp(&c,&old,sizeof c));
 c=setup(32,8,0);mem_w32(&c,c.ebp+0x78,1);old=c;dm_bgr_image_prefix(&c);assert(!memcmp(&c,&old,sizeof c));
 pthread_t t[4];for(uintptr_t i=0;i<4;i++)assert(!pthread_create(&t[i],NULL,caller,(void*)i));
 for(int i=0;i<4;i++)pthread_join(t[i],NULL);
 clock_t begin=clock();struct timespec t0,t1;clock_gettime(CLOCK_MONOTONIC,&t0);
 for(int k=0;k<36;k++)dm_image_bgr_intensity(memory+0x100000,memory+0x900000,2048,1024,6144,2048);
 clock_gettime(CLOCK_MONOTONIC,&t1);
 printf("PASS workers=%s: guest output/CPU/x87, strides, fallback, 4 concurrent callers; 36 large jobs wall=%.4f CPU=%.4f\n",getenv("DM_IMAGE_WORKERS"),(t1.tv_sec-t0.tv_sec)+(t1.tv_nsec-t0.tv_nsec)/1e9,(double)(clock()-begin)/CLOCKS_PER_SEC);
 dm_image_workers_shutdown();caller((void*)7);dm_image_workers_shutdown();
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(code)
 for extra in [[],['-D__PS4__','-DSC2_PS4_NONVOLATILE_MEM','-DRECOMP_LIFTED_UNIT']]:
  # PS4 memory semantics in guest test unit; host runtime compiled separately.
  subprocess.run([os.environ.get('CC','clang'),'-O2','-ffp-contract=off',*extra,'-I',str(root/'runtime'),'-c',str(p/'test.c'),'-o',str(p/'test.o')],check=True)
  subprocess.run([os.environ.get('CC','clang'),'-O2','-I',str(root/'runtime'),str(p/'test.o'),str(root/'runtime/dm_image_workers.c'),str(root/'runtime/dm_load_profile.c'),'-pthread','-lm','-o',str(p/'test')],check=True)
  for workers in ['0','2']:
   subprocess.run([str(p/'test')],env=dict(os.environ,DM_IMAGE_WORKERS=workers,DM_LOAD_PROFILE='0'),check=True)
