#ifndef RECOMP_SC2_HOST_H
#define RECOMP_SC2_HOST_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "recomp_cpu.h"

typedef RecompCpu CPU;

extern uint8_t *g_recomp_mem;
extern uint32_t g_recomp_mem_size;
extern uintptr_t g_hote_delta;

#ifndef SC2_GPTR_DEFINED
#define SC2_GPTR_DEFINED
#define GPTR(va)  ((void *)(g_recomp_mem + (uint32_t)(va)))
#endif
#define GVA_OF(p) ((uint32_t)((uintptr_t)(p) - (uintptr_t)g_recomp_mem))

static inline uint8_t  rd8(uint32_t va)  { return g_recomp_mem[va]; }
static inline uint16_t rd16(uint32_t va) { uint16_t v; memcpy(&v, g_recomp_mem + va, 2); return v; }
static inline uint32_t rd32(uint32_t va) { uint32_t v; memcpy(&v, g_recomp_mem + va, 4); return v; }
static inline uint64_t rd64(uint32_t va) { uint64_t v; memcpy(&v, g_recomp_mem + va, 8); return v; }
static inline void wr8(uint32_t va, uint8_t v)   { g_recomp_mem[va] = v; }
static inline void wr16(uint32_t va, uint16_t v) { memcpy(g_recomp_mem + va, &v, 2); }
static inline void wr32(uint32_t va, uint32_t v) { memcpy(g_recomp_mem + va, &v, 4); }
static inline void wr64(uint32_t va, uint64_t v) { memcpy(g_recomp_mem + va, &v, 8); }

#define SC2_IAT_STUB_BASE  RECOMP_IAT_TRAMPOLINE_BASE
#define SC2_RET_SENTINEL   RECOMP_RETURN_SENTINEL

enum {
    SC2_MO_AUTRE, SC2_MO_MALLOC, SC2_MO_TAS, SC2_MO_VIRT, SC2_MO_SECTION,
    SC2_MO_D3D_OBJ, SC2_MO_D3D_TEX, SC2_MO_D3D_CUBE, SC2_MO_D3D_VOL,
    SC2_MO_D3D_SURF, SC2_MO_D3D_VB, SC2_MO_D3D_IB, SC2_MO_D3D_SHADER, SC2_MO_N
};

void sc2_set_active_cpu(RecompCpu *cpu);
void sc2_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int  sc2_trace_actif(void);
#define sc2_trace(...) do { if (sc2_trace_actif()) sc2_log(__VA_ARGS__); } while (0)
void sc2_stop(int code, const char *fmt, ...) __attribute__((noreturn, format(printf, 2, 3)));

uint32_t sc2_alloc(uint32_t size);
uint32_t sc2_alloc_de(uint32_t size, unsigned origine);
uint32_t sc2_alloc_size(uint32_t va);
void     sc2_free(uint32_t va);
int      sc2_mem_liberer(void);
void     sc2_dump_ss(const char *pourquoi);
uint32_t sc2_lifted_precedente(uint32_t va);
uint32_t sc2_call_guest(CPU *c, uint32_t va, int argc, const uint32_t *args, int cdecl_flag);
uint8_t *sc2_audio_mpq_lire(const char *archive, const char *interne, uint32_t *n);

#endif /* RECOMP_SC2_HOST_H */
