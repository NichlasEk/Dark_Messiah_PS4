/* Diagnostic counters: cumulative thread sums, NOT mutually exclusive wall time.
 * DLL spans contain file work; process CPU includes rendering/audio/driver work.
 * read wall minus thread CPU includes scheduling, not just storage latency. */
#include "dm_load_profile.h"
#include <pthread.h>
#include <errno.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>
#include <unistd.h>
#ifdef __PS4__
#include <orbis/libkernel.h>
#endif
/* PS4 stderr redirection does not reach dm_ps4.log reliably. Use the same
 * direct writer as the renderer and boot breadcrumbs. */
static void profile_log(const char *fmt, ...) {
    char line[512]; va_list ap;
    va_start(ap,fmt); vsnprintf(line,sizeof line,fmt,ap); va_end(ap);
#if defined(__PS4__) || defined(DM_LOAD_TEST_PS4_LOG)
    extern void ps4_trace(const char *);
    size_t n=strlen(line); if(n && line[n-1]=='\n')line[n-1]=0;
    ps4_trace(line);
#else
    fputs(line,stderr);
#endif
}

static int enabled, stopping, started, init_active;
static pthread_t reporter;
static uint64_t epoch, frames, after_map, after_video;
static struct { uint64_t calls, wall, cpu, bytes, cpu_missing, max_wall; } totals[DM_LOAD_KINDS];
static const char *names[]={"path","open","read-lock","read","seek","memory-copy","dll","steam-lock","vpk-read","loose-read","steam-open"};
static pthread_mutex_t output_lock=PTHREAD_MUTEX_INITIALIZER;
static uint64_t wall_us(void) {
#ifdef __PS4__
    return sceKernelGetProcessTime(); /* monotonic elapsed time, NOT CPU time */
#else
    struct timespec t; if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;
#endif
}
static uint64_t cpu_us(void) {
    struct timespec t;
#ifdef __PS4__
    static __thread clockid_t id;
    static __thread int ready;
    if(!ready)ready=scePthreadGetcpuclockid(scePthreadSelf(),&id)?-1:1;
    if(ready<0 || clock_gettime(id,&t))return 0;
#else
    if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t))return 0;
#endif
    return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000+1;
}
DmLoadSpan dm_load_begin(void) {
    if(!enabled)return (DmLoadSpan){0,0};
    int saved=errno; DmLoadSpan s={wall_us(),cpu_us()}; errno=saved; return s;
}
void dm_load_end(int k,DmLoadSpan s,uint64_t bytes) {
    if(!s.wall || k<0 || k>=DM_LOAD_KINDS)return;
    int saved=errno;
    uint64_t wall=wall_us()-s.wall, cpu=cpu_us();
    __atomic_fetch_add(&totals[k].wall,wall,__ATOMIC_RELAXED);
    __atomic_fetch_add(&totals[k].bytes,bytes,__ATOMIC_RELAXED);
    __atomic_fetch_add(&totals[k].calls,1,__ATOMIC_RELAXED);
    if(s.cpu && cpu>=s.cpu)__atomic_fetch_add(&totals[k].cpu,cpu-s.cpu,__ATOMIC_RELAXED);
    else __atomic_fetch_add(&totals[k].cpu_missing,1,__ATOMIC_RELAXED);
    uint64_t old=__atomic_load_n(&totals[k].max_wall,__ATOMIC_RELAXED);
    while(wall>old && !__atomic_compare_exchange_n(&totals[k].max_wall,&old,wall,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED)){}
    errno=saved;
}
void dm_load_stage(const char *name,DmLoadSpan s,uint64_t minimum_us) {
    if(!s.wall)return;
    int saved=errno;
    uint64_t end=wall_us(), cpu=cpu_us(), elapsed=end-s.wall;
    if(elapsed>=minimum_us) {
        pthread_mutex_lock(&output_lock);
        profile_log("[load-stage] name=%s start_us=%llu end_us=%llu wall_us=%llu thread_cpu_us=%llu cpu_valid=%d frames=%llu\n",
            name,(unsigned long long)(s.wall-epoch),(unsigned long long)(end-epoch),
            (unsigned long long)elapsed,(unsigned long long)(s.cpu && cpu>=s.cpu?cpu-s.cpu:0),
            s.cpu && cpu>=s.cpu,(unsigned long long)__atomic_load_n(&frames,__ATOMIC_RELAXED));
        pthread_mutex_unlock(&output_lock);
    }
    errno=saved;
}
static void snapshot(const char *event) {
    pthread_mutex_lock(&output_lock);
    struct rusage u; int valid=getrusage(RUSAGE_SELF,&u)==0;
    uint64_t cpu=valid?((uint64_t)u.ru_utime.tv_sec+u.ru_stime.tv_sec)*1000000+
                      u.ru_utime.tv_usec+u.ru_stime.tv_usec:0;
    profile_log("[load-sample] event=%s wall_us=%llu process_cpu_us=%llu cpu_valid=%d frames=%llu\n",
        event,(unsigned long long)(wall_us()-epoch),(unsigned long long)cpu,valid,
        (unsigned long long)__atomic_load_n(&frames,__ATOMIC_RELAXED));
    for(int k=0;k<DM_LOAD_KINDS;k++) {
#define GET(f) (unsigned long long)__atomic_load_n(&totals[k].f,__ATOMIC_RELAXED)
        profile_log("[load-total] kind=%s calls=%llu wall_us=%llu cpu_us=%llu bytes=%llu cpu_missing=%llu max_us=%llu\n",
            names[k],GET(calls),GET(wall),GET(cpu),GET(bytes),GET(cpu_missing),GET(max_wall));
#undef GET
    }
    pthread_mutex_unlock(&output_lock);
}
int dm_load_init_active(void) {
    return enabled && __atomic_load_n(&init_active,__ATOMIC_RELAXED);
}
void dm_load_init_phase(const char *name,uint32_t available) {
    if(!enabled)return;
    int saved=errno;
    char event[128]="init:";
    unsigned n=0;
    while(n<available && n<sizeof(event)-6 && name[n]) {
        unsigned char ch=(unsigned char)name[n];
        event[5+n]=(ch>32 && ch<127)?ch:'_';
        ++n;
    }
    event[5+n]=0;
    if(!strcmp(event,"init:Sys_Init()"))__atomic_store_n(&init_active,1,__ATOMIC_RELAXED);
    snapshot(event);
    errno=saved;
}
void dm_load_mark(const char *event) {
    if(!enabled)return;
    if(!strncmp(event,"video-closed:",13))__atomic_store_n(&after_video,1,__ATOMIC_RELAXED);
    snapshot(event);
}
void dm_load_debug(const char *s) {
    if(!enabled || !s)return;
    if(!strncmp(s,"Spawn Server ",13)){__atomic_store_n(&after_map,1,__ATOMIC_RELAXED);snapshot("map-start");}
    else if(!strncmp(s,"Begin loading faces",19))snapshot("materials-begin");
    else if(!strncmp(s,"End loading faces",17))snapshot("materials-end");
    else if(!strncmp(s,"Game started",12))snapshot("engine-game-started");
    else if(!strncmp(s,"Initializing renderer",21))snapshot("renderer-init");
    else if(!strncmp(s,"Redownloading all lightmaps",26))snapshot("lightmaps");
}
void dm_load_present(void) {
    if(!enabled)return;
    __atomic_store_n(&init_active,0,__ATOMIC_RELAXED);
    uint64_t n=__atomic_add_fetch(&frames,1,__ATOMIC_RELAXED);
    if(n==1)snapshot("first-present");
    if(__atomic_exchange_n(&after_video,0,__ATOMIC_RELAXED))snapshot("first-present-after-video");
    if(__atomic_exchange_n(&after_map,0,__ATOMIC_RELAXED))snapshot("first-present-after-map-marker");
}
static void *report(void *unused) {
    (void)unused;
    while(!__atomic_load_n(&stopping,__ATOMIC_RELAXED)) {
        for(int i=0;i<20 && !__atomic_load_n(&stopping,__ATOMIC_RELAXED);i++)usleep(100000);
        if(!__atomic_load_n(&stopping,__ATOMIC_RELAXED))snapshot("tick");
    }
    return NULL;
}
void dm_load_init(void) {
    const char *e=getenv("DM_LOAD_PROFILE");
#ifdef DM_LOAD_PROFILE_DEFAULT
    enabled=!e || strcmp(e,"0");
#else
    enabled=e && strcmp(e,"0");
#endif
    if(!enabled)return;
    epoch=wall_us();snapshot("boot");
    started=pthread_create(&reporter,NULL,report,NULL)==0;
    if(!started)profile_log("[load-profile] reporter unavailable; event snapshots only\n");
}
void dm_load_stop(void) {
    if(!enabled)return;
    __atomic_store_n(&stopping,1,__ATOMIC_RELAXED);
    if(started)pthread_join(reporter,NULL);
    snapshot("exit");
}
