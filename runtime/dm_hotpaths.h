#ifndef DM_HOTPATHS_H
#define DM_HOTPATHS_H
#include "recomp_cpu.h"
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
#endif
