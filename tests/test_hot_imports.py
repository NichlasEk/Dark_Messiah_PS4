"""Exercise the real hot import handlers, including per-thread state isolation."""
from pathlib import Path
import subprocess, tempfile, re, hashlib, sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import dm_hotpaths as hp

root = Path(__file__).resolve().parents[1]
harness = r'''
#include "dm_hotpaths.h"
#include <assert.h>
#include <pthread.h>
#include <string.h>
#include <stdio.h>
extern uint32_t recomp_sc_tls_set(uint32_t, uint32_t);
extern uint32_t recomp_dm_fls_set(uint32_t, uint32_t);
uint8_t *g_recomp_mem;
static pthread_barrier_t barrier;
static void check_material_getter(int fls);
RecompFn recomp_import_handler(uint32_t idx) {
    const char *names[]={"GetLastError","TlsGetValue","SetLastError","FlsGetValue"};
    return idx<4?recomp_win32_resolve_hot_import("kernel32.dll",names[idx]):NULL;
}
void recomp_call(RecompCpu *c,uint32_t addr) {
    assert(addr>=RECOMP_IAT_TRAMPOLINE_BASE && !(addr&3));
    RecompFn fn=recomp_import_handler((addr-RECOMP_IAT_TRAMPOLINE_BASE)/4);
    assert(fn);fn(c);
}
void fn_00cb6a10(RecompCpu*c,uint8_t*m){abort();}
void fn_00ce16d6(RecompCpu*c,uint8_t*m){abort();}
static void call_checked(const char *name, unsigned nargs, uint32_t a,
                         uint32_t b, uint32_t result) {
    unsigned char mem[1024]; uint8_t *_mem=mem; memset(mem, 0xA5, sizeof mem);
    RecompCpu c = {0}; c.mem=mem; c.mem_size=sizeof mem; c.esp=512;
    c.eax=0x1234; c.ebx=0x5678; c.ecx=0xABC; c.edx=0xDEF;
    c.esi=100; c.edi=200; c.ebp=300; c.eflags=0xAD7;
    mem_w32(&c,516,a); mem_w32(&c,520,b);
    unsigned char saved[1024]; memcpy(saved,mem,sizeof mem);
    RecompCpu expected=c; expected.eax=result; expected.esp+=4+4*nargs;
    RecompFn fn=recomp_win32_resolve_hot_import("KERNEL32.DLL",name); assert(fn);
    fn(&c);
    assert(!memcmp(&c,&expected,sizeof c));
    assert(!memcmp(mem,saved,sizeof mem));
}
static void *worker(void *arg) {
    uint32_t id=(uint32_t)(uintptr_t)arg;
    call_checked("GetLastError",0,0,0,0);
    call_checked("TlsGetValue",1,7,0,0);
    call_checked("FlsGetValue",1,7,0,0);
    for (unsigned round=0; round<100; round++) {
        uint32_t value=(id<<24)|round;
        call_checked("SetLastError",1,value,0,0);
        for (unsigned slot=0;slot<64;slot++)
            call_checked("TlsSetValue",2,slot,value+slot,1);
        for (unsigned slot=0;slot<128;slot++)
            call_checked("FlsSetValue",2,slot,value+slot+128,1);
        pthread_barrier_wait(&barrier);
        for (unsigned slot=0;slot<128;slot++)
            call_checked("FlsGetValue",1,slot,0,value+slot+128);
        call_checked("FlsGetValue",1,128,0,0);
        call_checked("FlsSetValue",2,128,42,0);
        call_checked("FlsGetValue",1,0xFFFFFFFF,0,0);
        call_checked("FlsSetValue",2,0xFFFFFFFF,42,0);
        for (unsigned slot=0;slot<64;slot++)
            call_checked("TlsGetValue",1,slot,0,value+slot);
        call_checked("TlsGetValue",1,64,0,0);
        call_checked("TlsGetValue",1,0xFFFFFFFF,0,0);
        call_checked("TlsSetValue",2,64,42,0);
        call_checked("TlsSetValue",2,0xFFFFFFFF,42,0);
        call_checked("GetLastError",0,0,0,value);
        /* Shared state with the original generic dispatcher's TLS helpers. */
        assert(recomp_sc_tls_set(7,value^0x80000000)==1);
        call_checked("TlsGetValue",1,7,0,value^0x80000000);
        pthread_barrier_wait(&barrier);
    }
    return NULL;
}
int main(void) {
    assert(!recomp_win32_resolve_hot_import(NULL,"TlsGetValue"));
    assert(!recomp_win32_resolve_hot_import("kernel32.dll",NULL));
    assert(!recomp_win32_resolve_hot_import("other.dll","TlsGetValue"));
    assert(!recomp_win32_resolve_hot_import("kernel32.dll","tlsgetvalue"));
    assert(!recomp_win32_resolve_hot_import("kernel32.dll","Sleep"));
    check_material_getter(0);
    check_material_getter(1);
    pthread_t threads[4]; pthread_barrier_init(&barrier,NULL,4);
    for(unsigned i=0;i<4;i++)assert(!pthread_create(&threads[i],NULL,worker,(void*)(uintptr_t)(i+1)));
    for(unsigned i=0;i<4;i++)assert(!pthread_join(threads[i],NULL));
    call_checked("GetLastError",0,0,0,0);
    call_checked("TlsGetValue",1,7,0,0);
    call_checked("FlsGetValue",1,7,0,0);
    pthread_barrier_destroy(&barrier);
    puts("PASS: actual hot handlers, full CPU and memory state, TLS/FLS boundaries, 4-thread isolation");
}
'''
body=None
for chunk in (root/'generated').glob('chunk_*.c'):
    match=re.search(hp.THREAD_PATTERN,chunk.read_text(),re.S)
    if match:
        body=match.group().replace(hp.THREAD_PRELUDE,'');break
assert body and hashlib.sha256(body.encode()).hexdigest()==hp.THREAD_FINGERPRINT
harness += body + r'''
static void check_material_getter(int fls) {
    uint8_t *mem=calloc(1,0xD30000);assert(mem);uint8_t *_mem=mem;g_recomp_mem=mem;
    RecompCpu c={0};c.mem=mem;c.mem_size=0xD30000;c.esp=60000;
    c.eax=0x123;c.ebx=0x456;c.ecx=0x789;c.edx=0xABC;
    c.edi=7;c.esi=8;c.ebp=9;
    uint32_t (*set_value)(uint32_t,uint32_t)=fls?recomp_dm_fls_set:recomp_sc_tls_set;
    unsigned slots=fls?128:64;
    uint32_t base=RECOMP_IAT_TRAMPOLINE_BASE;
    mem_w32(&c,0xcf60b4,base);mem_w32(&c,0xd27790,base+(fls?12:4));mem_w32(&c,0xcf60b0,base+8);
    call_checked("SetLastError",1,0xA5AFF00D,0,0);
    unsigned checks=0;
    for(unsigned slot=0;slot<slots;slot++)for(unsigned flags=0;flags<256;flags++) {
        c.eflags=flags*0x01010101u;mem_w32(&c,0xd05b28,slot);
        assert(set_value(slot,4096+slot*16)==1);
        RecompCpu slow=c,fast=c;
        fn_00ce793c(&slow,mem);assert(dm_material_existing_thread_data(&fast));
        assert(!memcmp(&slow,&fast,sizeof slow));checks++;
    }
    /* Missing TLS and changed IAT targets must leave all CPU state untouched. */
    uint32_t bad[]={0,base+1,base+8,RECOMP_COM_TRAMPOLINE_BASE,base+400};
    for(unsigned slot=0;slot<slots+2;slot++) {
        set_value(slot,0);mem_w32(&c,0xd05b28,slot);
        RecompCpu saved=c;assert(!dm_material_existing_thread_data(&c));
        assert(!memcmp(&saved,&c,sizeof c));
    }
    set_value(7,4096);mem_w32(&c,0xd05b28,7);
    uint32_t addresses[]={0xcf60b4,0xd27790,0xcf60b0};
    for(unsigned i=0;i<3;i++) {
        uint32_t good=mem_r32(&c,addresses[i]);
        for(unsigned j=0;j<sizeof bad/sizeof bad[0];j++) {
            if(bad[j]==good)continue;
            mem_w32(&c,addresses[i],bad[j]);RecompCpu saved=c;
            assert(!dm_material_existing_thread_data(&c));
            assert(!memcmp(&saved,&c,sizeof c));
        }
        mem_w32(&c,addresses[i],good);
    }
    call_checked("GetLastError",0,0,0,0xA5AFF00D);
    call_checked("SetLastError",1,0,0,0);
    c.mem_size=0;RecompCpu saved=c;
    assert(!dm_material_existing_thread_data(&c));assert(!memcmp(&c,&saved,sizeof c));
    set_value(7,0);free(mem);
    printf("PASS: %u exact material CRT CPU comparisons plus missing TLS/FLS or replaced IAT fallbacks\n",checks);
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d); (p/'test.c').write_text(harness)
    common=['cc','-O2','-ffunction-sections','-fdata-sections',
        '-I'+str(root/'runtime'),'-I'+str(root/'hal'),'-I'+str(root/'generated')]
    objects=[]
    for unit in ('recomp_win32','recomp_win32_sc','recomp_dm_shims'):
        obj=p/(unit+'.o');objects.append(str(obj))
        subprocess.run(common+['-c',str(root/'runtime'/(unit+'.c')),'-o',str(obj)],check=True)
    for flags in ([],['-D__PS4__','-DSC2_PS4_NONVOLATILE_MEM','-DRECOMP_LIFTED_UNIT']):
        subprocess.run(common+flags+[str(p/'test.c'),*objects,'-Wl,--gc-sections',
            '-pthread','-lm','-o',str(p/'test')],check=True)
        subprocess.run([str(p/'test')],check=True)
