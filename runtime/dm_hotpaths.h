#ifndef DM_HOTPATHS_H
#define DM_HOTPATHS_H
#include "recomp_cpu.h"
#include "recomp_import_handlers.h"
#include "dm_load_profile.h"
/* Observe the engine init tracker without changing guest registers or memory. */
static inline void dm_profile_init_phase(RecompCpu *cpu) {
    uint8_t *_mem=cpu->mem; (void)_mem;
    if(cpu->mem_size<8u || cpu->esp>cpu->mem_size-8u)return;
    uint32_t name=mem_r32(cpu,cpu->esp+4u);
    if(name>=cpu->mem_size)return;
    dm_load_init_phase((const char *)cpu->mem+name,cpu->mem_size-name);
}

/* Fingerprinted materialsystem CRT thread-data getter, initialized TLS only.
 * The nonzero original path preserves every register except EAX and ESP. */
static inline int dm_material_existing_thread_data(RecompCpu *cpu) {
    uint8_t *_mem=cpu->mem; (void)_mem;
    if (cpu->mem_size < 0x00d27798u) return 0;
    uint32_t value = recomp_win32_existing_thread_data(
        mem_r32(cpu,0x00cf60b4u), mem_r32(cpu,0x00d27790u),
        mem_r32(cpu,0x00cf60b0u), mem_r32(cpu,0x00d05b28u));
    if (!value) return 0;
    cpu->eax=value;
    cpu->esp+=4u;
    return 1;
}
/* engine.dll's locale-aware tolower has an exact ASCII branch. Avoid its
 * emulated prologue/epilogue only when the guest locale selects that branch.
 * Other locales and extended characters retain the lifted implementation. */
static inline int dm_tolower_ascii(RecompCpu *cpu) {
    uint8_t *_mem = cpu->mem; (void)_mem;
    if (cpu->esp > cpu->mem_size - 12u) return 0;
    uint32_t locale = mem_r32(cpu, cpu->esp + 4u);
    uint32_t ch = mem_r32(cpu, cpu->esp + 8u);
    if (locale > cpu->mem_size - 0x28u) return 0;
    if (mem_r32(cpu, locale + 0x14u) != 0 &&
        !(mem_r32(cpu, locale + 0x24u) != 0 && ch <= 127u)) return 0;
    (void)op_sub32(cpu, ch, 0x41u, 0u);
    cpu->eax = ch;
    if (!cc_l(cpu)) {
        (void)op_sub32(cpu, ch, 0x5au, 0u);
        if (cc_le(cpu)) cpu->eax = ch + 0x20u;
    }
    cpu->esp += 4u;
    return 1;
}
/* Called inside the fingerprinted stricmp loop, AFTER its original TLS/locale
 * setup. No state changes on fallback. Only ASCII and the guest's ASCII-safe
 * locale flag qualify; the existing tail supplies subtraction flags/epilogue. */
static inline int dm_stricmp_ascii_run(RecompCpu *cpu) {
    uint8_t *_mem=cpu->mem;
    if(cpu->ebx>cpu->mem_size-0x28u || !mem_r32(cpu,cpu->ebx+0x24u))return 0;
    uint32_t a=cpu->esi,b=cpu->edi;
    while(a<cpu->mem_size && b<cpu->mem_size) {
        uint32_t x=_mem[a++],y=_mem[b++];
        if((x|y)>=128u)return 0;
        if(x>='A' && x<='Z')x+=32;
        if(y>='A' && y<='Z')y+=32;
        if(!x || x!=y) {
            cpu->eax=x;cpu->ecx=y;cpu->esi=a;cpu->edi=b;
            mem_w32(cpu,cpu->ebp-4u,x);
            return 1;
        }
    }
    return 0;
}
#endif
