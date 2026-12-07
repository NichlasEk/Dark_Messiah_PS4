"""Check real clock accounting, worker aggregation, phase markers and opt-out."""
import os,re,subprocess,tempfile,importlib.util
from pathlib import Path
root=Path(__file__).resolve().parents[1]
code=r'''
#include "dm_load_profile.h"
#include <pthread.h>
#include <unistd.h>
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
static unsigned trace_calls;
void ps4_trace(const char *s){__atomic_fetch_add(&trace_calls,1,__ATOMIC_RELAXED);fprintf(stderr,"%s\n",s);}
static void *worker(void *p){
 DmLoadSpan t=dm_load_begin(); usleep(100000);dm_load_end(DM_LOAD_READ,t,4096);return 0;
}
int main(void){
 dm_load_init();pthread_t a,b;pthread_create(&a,0,worker,0);pthread_create(&b,0,worker,0);
 pthread_join(a,0);pthread_join(b,0);
 DmLoadSpan t=dm_load_begin();volatile unsigned x=0;for(unsigned i=0;i<20000000;i++)x+=i;
 dm_load_end(DM_LOAD_PATH,t,0);dm_load_debug("Spawn Server l00");dm_load_present();dm_load_present();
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
  assert 'cpu_valid=1 frames=2' in rows
print('load profile PASS: blocking vs CPU, concurrent totals, markers, opt-out')
