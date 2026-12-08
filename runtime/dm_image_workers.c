#include "dm_image_workers.h"
#include "dm_load_profile.h"
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const uint8_t *src;
    uint8_t *dst;
    uint32_t width,rows,src_stride,dst_stride;
} ImageJob;
static pthread_once_t once=PTHREAD_ONCE_INIT;
static pthread_mutex_t submit=PTHREAD_MUTEX_INITIALIZER,lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready=PTHREAD_COND_INITIALIZER,done=PTHREAD_COND_INITIALIZER;
static pthread_t threads[2];
static unsigned count,completed,epoch,quitting,reports;
static ImageJob job;

static void run(const ImageJob *j,unsigned part,unsigned parts) {
    uint32_t first=(uint64_t)j->rows*part/parts,last=(uint64_t)j->rows*(part+1)/parts;
    const double cr=(double)0.299f,cg=(double)0.587f,cb=(double)0.114f;
    for(uint32_t y=first;y<last;y++) {
        const uint8_t *s=j->src+(size_t)y*j->src_stride;
        uint8_t *d=j->dst+(size_t)y*j->dst_stride;
        for(uint32_t x=0;x<j->width;x++) {
            volatile double bg=(double)s[3*x]*cb+(double)s[3*x+1]*cg;
            d[x]=(uint8_t)(unsigned)(bg+(double)s[3*x+2]*cr);
        }
    }
}
static void *worker(void *opaque) {
    unsigned id=(unsigned)(uintptr_t)opaque,seen=0;
    pthread_mutex_lock(&lock);
    for(;;) {
        while(!quitting && epoch==seen)pthread_cond_wait(&ready,&lock);
        if(quitting)break;
        seen=epoch;ImageJob local=job;unsigned parts=count+1;
        pthread_mutex_unlock(&lock);
        run(&local,id,parts);
        pthread_mutex_lock(&lock);
        if(++completed==count)pthread_cond_signal(&done);
    }
    pthread_mutex_unlock(&lock);return NULL;
}
static void init(void) {
    const char *e=getenv("DM_IMAGE_WORKERS");
    unsigned wanted=e && !strcmp(e,"0")?0:2;
    pthread_mutex_lock(&lock);
    for(unsigned i=0;i<wanted;i++) {
        if(pthread_create(&threads[count],NULL,worker,(void*)(uintptr_t)count))break;
        count++;
    }
    pthread_mutex_unlock(&lock);
}
void dm_image_bgr_intensity(const uint8_t *src,uint8_t *dst,uint32_t width,
                           uint32_t rows,uint32_t src_stride,uint32_t dst_stride) {
    ImageJob local={src,dst,width,rows,src_stride,dst_stride};
    if(rows<3 || (uint64_t)width*rows<262144u){run(&local,0,1);return;}
    pthread_once(&once,init);
    pthread_mutex_lock(&submit);
    DmLoadSpan span=dm_load_begin();
    pthread_mutex_lock(&lock);
    unsigned workers=count;
    if(workers) {
        job=local;completed=0;epoch++;
        pthread_cond_broadcast(&ready);
    }
    pthread_mutex_unlock(&lock);
    run(&local,workers,workers+1);
    if(workers) {
        pthread_mutex_lock(&lock);
        while(completed<workers)pthread_cond_wait(&done,&lock);
        pthread_mutex_unlock(&lock);
    }
    if(reports++<3) {
        char name[80];snprintf(name,sizeof name,"image-workers-%u-%ux%u",workers,width,rows);
        dm_load_stage(name,span,0);
    }
    pthread_mutex_unlock(&submit);
}
void dm_image_workers_shutdown(void) {
    pthread_once(&once,init);
    pthread_mutex_lock(&submit);
    pthread_mutex_lock(&lock);quitting=1;pthread_cond_broadcast(&ready);pthread_mutex_unlock(&lock);
    for(unsigned i=0;i<count;i++)pthread_join(threads[i],NULL);
    count=0;
    pthread_mutex_unlock(&submit);
}
