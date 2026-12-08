"""Check real registry persistence through the local lifted reader, plus cursor policy.
Guest code is extracted locally and never included in the repository.
"""
from pathlib import Path
import re, subprocess, tempfile
root=Path(__file__).resolve().parents[1]
source=(root/'runtime/recomp_win32.c').read_text()
a=source.index('    /* Persistent lightweight Win32 Registry')
b=source.index('    if (strcmp(name, "lstrcpyA")',a)
registry=source[a:b]
reader=None
for p in (root/'generated').glob('chunk_*.c'):
    m=re.search(r'void fn_20183150\(.*?\n\}',p.read_text(),re.S)
    if m:reader=m.group();break
assert reader
harness=r'''
#include "recomp_cpu.h"
#include "dm_ui_state.h"
#include <assert.h>
#include <strings.h>
static const char *path;
static unsigned sets;
int recomp_resolve_game_path(const char*a,char*b,size_t n,int w){snprintf(b,n,"%s",path);return 1;}
static uint32_t arg32(const RecompCpu*c,int n){return mem_r32(c,c->esp+4+4*n);}
static void stdcall_ret(RecompCpu*c,int n,uint32_t v){c->eax=v;c->esp+=4+4*n;}
static void registry_dispatch(RecompCpu *cpu,const char *name) {
REGISTRY
abort();
}
void recomp_call(RecompCpu*c,uint32_t target){
 const char *names[]={"", "RegCreateKeyExA","RegSetValueExA","RegQueryValueExA","RegCloseKey"};
 assert(target>=1 && target<=4);uint32_t sp=c->esp;
 if(target==2)sets++;
 registry_dispatch(c,names[target]);c->esp=sp+4; /* engine's cdecl platform wrapper */
}
void fn_2022efa0(RecompCpu*c,uint8_t*m){
 snprintf((char*)m+arg32(c,0),arg32(c,2),"%s",m+arg32(c,1));c->esp+=4;
}
READER
static void query(RecompCpu*c,const char*name,const char*def,const char*expected){
 strcpy((char*)c->mem+8192,name);strcpy((char*)c->mem+8448,def);
 c->esp=60000;uint32_t args[]={0x80000001,9000,8192,8704,128,8448};
 for(unsigned i=0;i<6;i++)mem_w32(c,c->esp+4+4*i,args[i]);
 fn_20183150(c,c->mem);assert(!strcmp((char*)c->mem+8704,expected));
}
static void save(RecompCpu*c,const char*name,const char*value){
 strcpy((char*)c->mem+8192,name);strcpy((char*)c->mem+8448,value);c->esp=60000;
 uint32_t args[]={0x50000001,8192,0,1,8448,(uint32_t)strlen(value)+1};
 for(unsigned i=0;i<6;i++)mem_w32(c,c->esp+4+4*i,args[i]);
 registry_dispatch(c,"RegSetValueExA");assert(c->eax==0);
}
int main(int argc,char**argv){
 assert(argc==3);path=argv[1];RecompCpu c={0};c.mem_size=0x20400000;c.mem=calloc(1,c.mem_size);assert(c.mem);
 mem_w32(&c,0x202f55d4,4096);mem_w32(&c,4096,4352);
 mem_w32(&c,4352+0x4c,1);mem_w32(&c,4352+0x44,2);mem_w32(&c,4352+0x48,3);mem_w32(&c,4352+0x50,4);
 if(!strcmp(argv[2],"fresh")){
  query(&c,"mm_gamma_already_set","0","0");assert(sets==1);
  save(&c,"ScreenMonitorGamma","1.85");save(&c,"mm_gamma_already_set","1");
 }else{
  query(&c,"mm_gamma_already_set","0","1");
  query(&c,"ScreenMonitorGamma","2.2","1.85");assert(sets==0);
  /* Options can still change and save gamma after onboarding. */
  save(&c,"ScreenMonitorGamma","2.05");query(&c,"ScreenMonitorGamma","2.2","2.05");assert(sets==0);
 }
 assert(dm_ui_cursor_visible(0));assert(!dm_ui_cursor_visible(1));
 assert(dm_ui_show_cursor(0)==-1);assert(dm_ui_show_cursor(0)==-2);
 assert(dm_ui_show_cursor(1)==-1);assert(!dm_ui_cursor_visible(0));
 assert(dm_ui_show_cursor(1)==0);assert(dm_ui_cursor_visible(0));
 uint32_t old=dm_ui_set_cursor(0);assert(old);assert(!dm_ui_cursor_visible(0));
 dm_ui_video_open();dm_ui_video_open();dm_ui_set_cursor(old);
 assert(!dm_ui_cursor_visible(0));dm_ui_video_close();assert(!dm_ui_cursor_visible(0));
 dm_ui_video_close();assert(dm_ui_cursor_visible(0));
 dm_ui_set_cursor(0);dm_ui_video_open();dm_ui_video_close();assert(!dm_ui_cursor_visible(0));
 dm_ui_set_cursor(old);assert(dm_ui_cursor_visible(0));free(c.mem);
 puts("PASS: original engine reader, saved gamma/first-run state, nested cursor/video state");
}
'''.replace('REGISTRY',registry).replace('READER',reader)
with tempfile.TemporaryDirectory() as d:
    p=Path(d);(p/'test.c').write_text(harness)
    subprocess.run(['cc','-O2','-I'+str(root/'runtime'),str(p/'test.c'),str(root/'runtime/dm_ui_state.c'),'-lm','-o',str(p/'test')],check=True)
    for phase in ['fresh','restart']:
        subprocess.run([str(p/'test'),str(p/'registry.ini'),phase],check=True)
