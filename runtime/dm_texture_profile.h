#ifndef DM_TEXTURE_PROFILE_H
#define DM_TEXTURE_PROFILE_H
#include "recomp_cpu.h"
#include "dm_load_profile.h"
typedef struct { DmLoadSpan start; char name[96]; } DmTextureProfile;
static inline DmTextureProfile dm_texture_profile_begin(RecompCpu *cpu) {
    DmTextureProfile p={0};
    if(!dm_load_init_active())return p;
    uint8_t *_mem=cpu->mem; (void)_mem;
    if(cpu->mem_size<36u || cpu->esp>cpu->mem_size-36u)return p;
    snprintf(p.name,sizeof p.name,"texture-convert-fmt%u-to-%u-%ux%u",
        mem_r32(cpu,cpu->esp+8u),mem_r32(cpu,cpu->esp+16u),
        mem_r32(cpu,cpu->esp+20u),mem_r32(cpu,cpu->esp+24u));
    p.start=dm_load_begin();return p;
}
static inline DmTextureProfile dm_texture_parent_begin(void) {
    DmTextureProfile p={0};
    if(dm_load_init_active()) {
        strcpy(p.name,"guest-00c8b2a0");p.start=dm_load_begin();
    }
    return p;
}
static inline void dm_texture_profile_finish(DmTextureProfile *p) {
    dm_load_stage(p->name,p->start,1000);
}
/* Cleanup runs on every lifted return without changing guest registers. */
#define DM_PROFILE_TEXTURE(cpu) DmTextureProfile dm_texture_span __attribute__((cleanup(dm_texture_profile_finish)))=dm_texture_profile_begin(cpu)
#define DM_PROFILE_TEXTURE_PARENT() DmTextureProfile dm_texture_span __attribute__((cleanup(dm_texture_profile_finish)))=dm_texture_parent_begin()
#endif
