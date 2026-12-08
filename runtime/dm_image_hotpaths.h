#ifndef DM_IMAGE_HOTPATHS_H
#define DM_IMAGE_HOTPATHS_H
#include "recomp_cpu.h"
#include "dm_image_workers.h"
/* Fingerprinted RGBA -> intensity row loop. Consume a disjoint prefix using
 * the original double-precision weights/order; the final lifted pixel retains
 * the original register, flags and emulated x87 exit state. */
static inline void dm_intensity_row_prefix(RecompCpu *cpu) {
    uint8_t *_mem=cpu->mem;
    if(cpu->mem_size<0xcfa9ccu || cpu->ebx<=cpu->esi)return;
    uint32_t bytes=cpu->ebx-cpu->esi;
    if((bytes&3u) || bytes<8u)return;
    uint32_t n=bytes/4u,src=cpu->esi,dst=cpu->edi;
    if(cpu->ebx>cpu->mem_size || dst>cpu->mem_size || n>cpu->mem_size-dst)return;
    if((uint64_t)src<(uint64_t)dst+n && (uint64_t)dst<cpu->ebx)return;
    if(cpu->esp<64u || cpu->esp>cpu->mem_size-32u)return;
    uint32_t lo=cpu->esp-64u,hi=cpu->esp+32u;
    if((src<hi && cpu->ebx>lo) || (dst<hi && (uint64_t)dst+n>lo))return;
    if(dst<0xcfa9ccu && (uint64_t)dst+n>0xcfa9c0u)return;
    if(mem_r32(cpu,0xcfa9c0u)!=0x3e991687u ||
       mem_r32(cpu,0xcfa9c4u)!=0x3f1645a2u ||
       mem_r32(cpu,0xcfa9c8u)!=0x3de978d5u)return;
    const double cr=(double)mem_rf32(cpu,0xcfa9c0u);
    const double cg=(double)mem_rf32(cpu,0xcfa9c4u);
    const double cb=(double)mem_rf32(cpu,0xcfa9c8u);
    for(uint32_t i=0;i<n-1u;i++) {
        /* Volatile intermediate prevents FMA/reassociation across hosts. */
        volatile double bg=(double)_mem[src+2u]*cb+(double)_mem[src+1u]*cg;
        double value=bg+(double)_mem[src]*cr;
        _mem[dst]=(uint8_t)(unsigned)value;
        src+=4u;dst++;
    }
    cpu->esi=src;cpu->edi=dst;
}
/* Original row callbacks and weights must match. Skip complete rows only;
 * the original final row supplies scratch contents and all guest exit state. */
static inline void dm_bgr_image_prefix(RecompCpu *cpu) {
    uint8_t *_mem=cpu->mem;
    if(cpu->mem_size<0xcfa9ccu || cpu->ebp>cpu->mem_size-128u || cpu->esp<128u)return;
    uint32_t w=cpu->edi,h=mem_r32(cpu,cpu->ebp+0x50u);
    uint32_t ss=mem_r32(cpu,cpu->ebp+0x78u),ds=mem_r32(cpu,cpu->ebp+0x7cu);
    if(!w || w>1048576u || h<2u || ss<(uint64_t)w*3u || ds<w)return;
    if(mem_r32(cpu,cpu->ebp+0x54u)!=0xca5320u || mem_r32(cpu,cpu->ebp+0x4cu)!=0xca4e00u)return;
    uint64_t src=cpu->esi,dst=cpu->ebx;
    uint64_t se=src+(uint64_t)(h-1)*ss+3u*w,de=dst+(uint64_t)(h-1)*ds+w;
    if(se>cpu->mem_size || de>cpu->mem_size || (src<de && dst<se))return;
    uint64_t lo=cpu->esp-128u,hi=(uint64_t)cpu->ebp+128u;
    if(lo>hi || (src<hi && se>lo) || (dst<hi && de>lo))return;
    if(dst<0xcfa9ccu && de>0xcfa9c0u)return;
    if(mem_r32(cpu,0xcfa9c0u)!=0x3e991687u || mem_r32(cpu,0xcfa9c4u)!=0x3f1645a2u ||
       mem_r32(cpu,0xcfa9c8u)!=0x3de978d5u)return;
    dm_image_bgr_intensity(_mem+src,_mem+dst,w,h-1,ss,ds);
    cpu->esi+=(h-1)*ss;cpu->ebx+=(h-1)*ds;
    mem_w32(cpu,cpu->ebp+0x50u,1);
}
#endif
