#include "sc2_host.h"
#include <unistd.h>

uintptr_t g_hote_delta = 0;
static __thread RecompCpu *g_active_cpu = NULL;
static RecompCpu *g_fallback_cpu = NULL;

void sc2_set_active_cpu(RecompCpu *cpu) {
    g_active_cpu = cpu;
    if (!g_fallback_cpu) g_fallback_cpu = cpu;
    g_hote_delta = (uintptr_t)g_recomp_mem;
}

static RecompCpu *get_cpu(void) {
    return g_active_cpu ? g_active_cpu : g_fallback_cpu;
}

void sc2_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
#ifdef __PS4__
    extern void ps4_trace(const char *msg);
    char buf[512];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    ps4_trace(buf);
#else
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
#endif
    va_end(ap);
}

int sc2_trace_actif(void) {
    static int v = -1;
    if (v < 0) v = (getenv("SC2_TRACE") != NULL) ? 1 : 0;
    return v;
}

void sc2_stop(int code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
#ifdef __PS4__
    extern void ps4_trace(const char *msg);
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "[sc2-d3d9 STOP %d] ", code);
    if (n > 0 && n < (int)sizeof(buf)) vsnprintf(buf + n, sizeof(buf) - (size_t)n, fmt, ap);
    ps4_trace(buf);
#else
    fprintf(stderr, "[sc2-d3d9 STOP %d] ", code);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
#endif
    va_end(ap);
    extern void sc2_audio_bilan(void) __attribute__((weak));
    if (sc2_audio_bilan) sc2_audio_bilan();
    extern void recomp_dump_call_ring(void);
    recomp_dump_call_ring();
    _exit(code);
}

uint32_t sc2_alloc(uint32_t size) {
    return recomp_heap_alloc(get_cpu(), size ? size : 16u, 1);
}

uint32_t sc2_alloc_de(uint32_t size, unsigned origine) {
    (void)origine;
    return recomp_heap_alloc(get_cpu(), size ? size : 16u, 1);
}

uint32_t sc2_alloc_size(uint32_t va) {
    return recomp_heap_size(get_cpu(), va);
}

void sc2_free(uint32_t va) {
    if (va) recomp_heap_free(get_cpu(), va);
}

int sc2_mem_liberer(void) {
    return 1;
}

void sc2_dump_ss(const char *pourquoi) {
    fprintf(stderr, "[sc2-d3d9] %s\n", pourquoi ? pourquoi : "");
    extern void recomp_dump_call_ring(void);
    recomp_dump_call_ring();
}

uint32_t sc2_lifted_precedente(uint32_t va) {
    return va;
}

const char *sc2_banc_capture_prendre(void) {
    return NULL;
}

uint32_t sc2_call_guest(CPU *c, uint32_t va, int argc, const uint32_t *args, int cdecl_flag) {
    if (!c || !va) return 0u;
    uint32_t seax = c->eax, secx = c->ecx, sedx = c->edx, sebx = c->ebx;
    uint32_t sesi = c->esi, sedi = c->edi, sebp = c->ebp, sefl = c->eflags;
    uint32_t sesp = c->esp;
    for (int i = argc - 1; i >= 0; --i) {
        push32(c, args[i]);
    }
    push32(c, RECOMP_RETURN_SENTINEL);
    recomp_call(c, va);
    uint32_t ret = c->eax;
    if (cdecl_flag) c->esp = sesp;
    c->eax = seax; c->ecx = secx; c->edx = sedx; c->ebx = sebx;
    c->esi = sesi; c->edi = sedi; c->ebp = sebp; c->eflags = sefl;
    return ret;
}

uint8_t *sc2_audio_mpq_lire(const char *archive, const char *interne, uint32_t *n) {
    (void)archive; (void)interne;
    if (n) *n = 0;
    return NULL;
}
