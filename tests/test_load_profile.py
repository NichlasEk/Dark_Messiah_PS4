"""Check real clock accounting, worker aggregation, phase markers and opt-out."""
import os,re,subprocess,tempfile,importlib.util
from pathlib import Path
root=Path(__file__).resolve().parents[1]
code=r'''
#include "dm_hotpaths.h"
#include "dm_texture_profile.h"
#include <pthread.h>
#include <unistd.h>
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
#include <errno.h>
static unsigned trace_calls;
uint8_t *g_recomp_mem;
void ps4_trace(const char *s){__atomic_fetch_add(&trace_calls,1,__ATOMIC_RELAXED);fprintf(stderr,"%s\n",s);}
static void texture_scope(RecompCpu *cpu,int early){DM_PROFILE_TEXTURE(cpu);usleep(3000);if(early)return;}
static void *worker(void *p){
 DmLoadSpan t=dm_load_begin(); usleep(100000);dm_load_end(DM_LOAD_READ,t,4096);return 0;
}
int main(void){
 dm_load_init();pthread_t a,b;pthread_create(&a,0,worker,0);pthread_create(&b,0,worker,0);
 pthread_join(a,0);pthread_join(b,0);
 DmLoadSpan t=dm_load_begin();volatile unsigned x=0;for(unsigned i=0;i<20000000;i++)x+=i;
 dm_load_end(DM_LOAD_PATH,t,0);dm_load_debug("Spawn Server l00");dm_load_present();dm_load_present();
 DmLoadSpan stage=dm_load_begin();usleep(20000);errno=EDOM;
 dm_load_stage("test-wait",stage,1000);assert(errno==EDOM);
 dm_load_stage("filtered",stage,10000000);
 dm_load_mark("video-closed:Intro.bik");dm_load_present();dm_load_present();
 errno=ERANGE;dm_load_init_phase("ClientDLL Init()",16);assert(errno==ERANGE);
 dm_load_init_phase("ab\nc",4);
 dm_load_init_phase("truncated",3);
 unsigned char memory[128]={0},before[128];
 RecompCpu guest={0};guest.mem=memory;guest.mem_size=sizeof memory;guest.esp=16;guest.eax=123;guest.eflags=0x202;
 mem_w32(&guest,20,64);strcpy((char*)memory+64,"Guest Init()");
 RecompCpu original=guest;memcpy(before,memory,sizeof memory);
 dm_profile_init_phase(&guest);assert(!memcmp(&guest,&original,sizeof guest));assert(!memcmp(before,memory,sizeof memory));
 guest.esp=125;dm_profile_init_phase(&guest);
 dm_load_init_phase("Sys_Init()",11);
 assert(dm_load_init_active()==(getenv("DM_LOAD_PROFILE")[0]!='0'));
 guest.esp=16;mem_w32(&guest,24,12);mem_w32(&guest,32,16);mem_w32(&guest,36,32);mem_w32(&guest,40,64);
 original=guest;memcpy(before,memory,sizeof memory);texture_scope(&guest,0);texture_scope(&guest,1);
 assert(!memcmp(&guest,&original,sizeof guest));assert(!memcmp(before,memory,sizeof memory));
 dm_load_present();assert(!dm_load_init_active());
 dm_load_stop();
 assert((trace_calls>0)==(getenv("DM_LOAD_PROFILE")[0]!='0'));return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(code)
 subprocess.run(['cc','-O2','-I',str(root/'runtime'),str(p/'test.c'),str(root/'runtime/dm_load_profile.c'),'-DDM_LOAD_TEST_PS4_LOG','-lpthread','-o',str(p/'test')],check=True)
 for enabled in ['0','1']:
  r=subprocess.run([str(p/'test')],env=dict(os.environ,DM_LOAD_PROFILE=enabled),capture_output=True,text=True,check=True)
  if enabled=='0':assert not r.stderr;continue
  spec=importlib.util.spec_from_file_location('analyzer',root/'tools/analyze-load-profile.py')
  analyzer=importlib.util.module_from_spec(spec);spec.loader.exec_module(analyzer)
  parsed=analyzer.records(r.stderr)
  assert parsed[-1]['event']=='exit' and parsed[-1]['totals']['read']['bytes']==8192
  rows=r.stderr.split('event=exit')[-1]
  def stat(kind):
   line=next(l for l in rows.splitlines() if 'kind='+kind+' ' in l)
   return {k:int(v)for k,v in re.findall(r'(\w+)=(\d+)',line)}
  read=stat('read');cpu=stat('path')
  assert read['calls']==2 and read['bytes']==8192
  assert read['wall_us']>=190000 and read['cpu_us']<read['wall_us']/2
  assert cpu['calls']==1 and cpu['cpu_us']>0 and cpu['cpu_missing']==0
  assert r.stderr.count('event=first-present-after-map-marker ')==1
  assert 'cpu_valid=1 frames=5' in rows
  assert r.stderr.count('event=first-present-after-video ')==1
  assert 'event=init:ClientDLL_Init() ' in r.stderr
  assert 'event=init:Guest_Init() ' in r.stderr
  assert 'event=init:ab_c ' in r.stderr and 'event=init:tru ' in r.stderr
  assert 'name=filtered' not in r.stderr
  assert r.stderr.count('name=texture-convert-fmt12-to-16-32x64 ')==2
  stage=next(l for l in r.stderr.splitlines() if '[load-stage]' in l)
  values={k:int(v)for k,v in re.findall(r'(\w+)=(\d+)',stage)}
  assert values['end_us']-values['start_us']==values['wall_us']
  assert values['wall_us']>=19000 and values['thread_cpu_us']<values['wall_us']/2
print('load profile PASS: blocking vs CPU, concurrent totals, markers, opt-out')
