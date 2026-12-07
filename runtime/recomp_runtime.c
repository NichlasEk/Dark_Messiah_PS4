#include "recomp_import_handlers.h"
#include "recomp_cpu.h"
#include "dm_load_profile.h"

#include <ctype.h>
#include <pthread.h>
#include <sys/time.h>

/* --------------------------------------------------------------------------
 * Multi-DLL PE32 loader & runtime for Dark Messiah (Static Recompilation)
 * -------------------------------------------------------------------------- */
typedef struct RecompImportEntry {
    RecompFn handler;
    uint32_t iat_va;
    char     dll[64];
    char     name[256];
} RecompImportEntry;

#define MAX_RECOMP_IMPORTS 8192
static RecompImportEntry g_imports[MAX_RECOMP_IMPORTS];
static uint32_t g_import_count = 0;

typedef struct RecompLoadedModule {
    char     name[64];
    uint32_t base;
    uint32_t size;
    uint32_t entry;
    uint32_t exp_rva;
    uint32_t exp_size;
    uint32_t ord_base;
    uint32_t num_funcs;
    uint32_t num_names;
    uint32_t funcs_rva;
    uint32_t names_rva;
    uint32_t ords_rva;
    int      attached;
} RecompLoadedModule;

#define MAX_LOADED_MODULES 32
static RecompLoadedModule g_modules[MAX_LOADED_MODULES];
static uint32_t g_module_count = 0;
extern uint8_t *g_recomp_mem;

static uint16_t rd_u16(const uint8_t *p) {
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}
static uint32_t rd_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

int recomp_is_loaded_module_base(uint32_t base) {
    for (uint32_t i = 0; i < g_module_count; ++i) {
        if (g_modules[i].base == base) return 1;
    }
    return 0;
}

uint32_t recomp_find_export_by_base(uint32_t base, const char *name_or_ord) {
    if (!base || !name_or_ord || !g_recomp_mem) return 0;
    for (uint32_t i = 0; i < g_module_count; ++i) {
        if (g_modules[i].base == base) {
            return recomp_find_module_export(g_modules[i].name, name_or_ord);
        }
    }
    return 0;
}

uint32_t recomp_find_module_base(const char *dll) {
    if (!dll) return 0;
    const char *base_name = strrchr(dll, '\\');
    if (base_name) dll = base_name + 1;
    base_name = strrchr(dll, '/');
    if (base_name) dll = base_name + 1;
    for (uint32_t i = 0; i < g_module_count; ++i) {
        if (strcasecmp(g_modules[i].name, dll) == 0) return g_modules[i].base;
    }
    /* Match without .dll extension (Source passes "engine", "materialsystem", etc.) */
    char with_ext[80];
    snprintf(with_ext, sizeof(with_ext), "%s.dll", dll);
    for (uint32_t i = 0; i < g_module_count; ++i) {
        if (strcasecmp(g_modules[i].name, with_ext) == 0) return g_modules[i].base;
    }
    return 0;
}

uint32_t recomp_ensure_module_attached(RecompCpu *cpu, uint32_t base) {
    for (uint32_t i = 0; i < g_module_count; ++i) {
        if (g_modules[i].base == base) {
            if (!g_modules[i].attached && g_modules[i].entry && g_modules[i].entry != g_modules[i].base) {
                g_modules[i].attached = 1;
                fprintf(stderr, "[recomp] DllMain(%s, DLL_PROCESS_ATTACH) @ 0x%08x\n",
                        g_modules[i].name, g_modules[i].entry);
                uint32_t saved_eax = cpu->eax, saved_ecx = cpu->ecx, saved_edx = cpu->edx;
                push32(cpu, 1u); /* lpvReserved */
                push32(cpu, 1u); /* DLL_PROCESS_ATTACH */
                push32(cpu, g_modules[i].base);
                push32(cpu, RECOMP_RETURN_SENTINEL);
                recomp_call(cpu, g_modules[i].entry);
                fprintf(stderr, "[recomp] DllMain(%s) returned eax=0x%08x halted=%d\n",
                        g_modules[i].name, cpu->eax, cpu->halted);
                cpu->eax = saved_eax;
                cpu->ecx = saved_ecx;
                cpu->edx = saved_edx;
            }
            return g_modules[i].base;
        }
    }
    return 0;
}

uint32_t recomp_find_module_export(const char *dll, const char *name_or_ord) {
    if (!dll || !name_or_ord || !g_recomp_mem) return 0;
    const char *base_name = strrchr(dll, '\\');
    if (base_name) dll = base_name + 1;
    base_name = strrchr(dll, '/');
    if (base_name) dll = base_name + 1;
    for (uint32_t i = 0; i < g_module_count; ++i) {
        RecompLoadedModule *m = &g_modules[i];
        if (strcasecmp(m->name, dll) != 0) continue;
        if (!m->exp_rva || !m->num_funcs) return 0;
        if (strncmp(name_or_ord, "ord#", 4) == 0) {
            uint32_t ord = (uint32_t)atoi(name_or_ord + 4);
            if (ord < m->ord_base) return 0;
            uint32_t idx = ord - m->ord_base;
            if (idx >= m->num_funcs) return 0;
            uint32_t frva = rd_u32(g_recomp_mem + m->base + m->funcs_rva + idx * 4u);
            return frva ? (m->base + frva) : 0;
        }
        for (uint32_t j = 0; j < m->num_names; ++j) {
            uint32_t nrva = rd_u32(g_recomp_mem + m->base + m->names_rva + j * 4u);
            const char *enm = (const char *)(g_recomp_mem + m->base + nrva);
            if (strcmp(enm, name_or_ord) == 0) {
                uint16_t idx = rd_u16(g_recomp_mem + m->base + m->ords_rva + j * 2u);
                if (idx < m->num_funcs) {
                    uint32_t frva = rd_u32(g_recomp_mem + m->base + m->funcs_rva + idx * 4u);
                    return frva ? (m->base + frva) : 0;
                }
            }
        }
    }
    return 0;
}

const char *recomp_import_dll(uint32_t idx) {
    return (idx < g_import_count) ? g_imports[idx].dll : "UNKNOWN";
}
const char *recomp_import_name(uint32_t idx) {
    return (idx < g_import_count) ? g_imports[idx].name : "UNKNOWN";
}
uint32_t recomp_import_count(void) {
    return g_import_count;
}
RecompFn recomp_import_handler(uint32_t idx) {
    return (idx < g_import_count) ? g_imports[idx].handler : NULL;
}

int recomp_find_import(const char *dll, const char *name) {
    for (uint32_t i = 0; i < g_import_count; ++i) {
        if (strcasecmp(g_imports[i].dll, dll) == 0 && strcmp(g_imports[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

int recomp_register_dynamic_import(const char *dll, const char *name) {
    int existing = recomp_find_import(dll, name);
    if (existing >= 0) return existing;
    if (g_import_count >= MAX_RECOMP_IMPORTS) return -1;
    uint32_t idx = g_import_count++;
    g_imports[idx].handler = recomp_resolve_import_handler(dll, name);
    g_imports[idx].iat_va = 0;
    snprintf(g_imports[idx].dll, sizeof(g_imports[idx].dll), "%s", dll);
    snprintf(g_imports[idx].name, sizeof(g_imports[idx].name), "%s", name);
    return (int)idx;
}

/* Re-resolve any trampoline IAT slots that now match a loaded lifted DLL */
void recomp_rebind_all_imports(RecompCpu *cpu) {
    uint32_t rebound = 0;
    for (uint32_t i = 0; i < g_import_count; ++i) {
        if (!g_imports[i].iat_va) continue;
        uint32_t lifted_va = recomp_find_module_export(g_imports[i].dll, g_imports[i].name);
        if (lifted_va != 0) {
            mem_w32(cpu, g_imports[i].iat_va, lifted_va);
            rebound++;
        }
    }
    if (rebound) {
        fprintf(stderr, "[recomp] Cross-DLL rebind resolved %u IAT slots directly\n", rebound);
    }
}

int recomp_load_pe(RecompCpu *cpu, const char *exe_path, uint32_t *out_entry) {
    return recomp_load_pe_ex(cpu, exe_path, 0, out_entry);
}

int recomp_load_pe_ex(RecompCpu *cpu, const char *exe_path, uint32_t override_base, uint32_t *out_entry) {
    return recomp_load_pe_named(cpu, exe_path, NULL, override_base, out_entry);
}

static int load_pe_inner(RecompCpu *,const char *,const char *,uint32_t,uint32_t *);
int recomp_load_pe_named(RecompCpu *cpu, const char *exe_path, const char *mod_name, uint32_t override_base, uint32_t *out_entry) {
    DmLoadSpan t=dm_load_begin();
    int r=load_pe_inner(cpu,exe_path,mod_name,override_base,out_entry);
    dm_load_end(DM_LOAD_DLL,t,0); return r;
}
static int load_pe_inner(RecompCpu *cpu, const char *exe_path, const char *mod_name, uint32_t override_base, uint32_t *out_entry) {
    FILE *f = fopen(exe_path, "rb");
    if (!f) {
        fprintf(stderr, "[recomp] Failed to open %s\n", exe_path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsize <= 0 || fsize > 64 * 1024 * 1024) {
        fclose(f);
        fprintf(stderr, "[recomp] Invalid file size: %ld\n", fsize);
        return -1;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)fsize);
    if (!buf || fread(buf, 1, (size_t)fsize, f) != (size_t)fsize) {
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);

    if (buf[0] != 'M' || buf[1] != 'Z') {
        free(buf);
        fprintf(stderr, "[recomp] Not a PE file: %s\n", exe_path);
        return -1;
    }
    uint32_t pe_off = rd_u32(buf + 0x3C);
    if (pe_off + 24 > (uint32_t)fsize || memcmp(buf + pe_off, "PE\0\0", 4) != 0) {
        free(buf);
        fprintf(stderr, "[recomp] Invalid PE header: %s\n", exe_path);
        return -1;
    }
    uint16_t num_sections = rd_u16(buf + pe_off + 6);
    uint16_t opt_hdr_size = rd_u16(buf + pe_off + 20);
    uint32_t opt_off = pe_off + 24;

    uint32_t entry_rva = rd_u32(buf + opt_off + 16);
    uint32_t orig_base = rd_u32(buf + opt_off + 28);
    uint32_t image_base = override_base ? override_base : orig_base;
    uint32_t size_of_image = rd_u32(buf + opt_off + 56);
    uint32_t size_of_headers = rd_u32(buf + opt_off + 60);
    uint32_t export_rva = rd_u32(buf + opt_off + 96);
    uint32_t export_size = rd_u32(buf + opt_off + 100);
    uint32_t import_rva = rd_u32(buf + opt_off + 104);
    uint32_t reloc_rva = rd_u32(buf + opt_off + 136);
    uint32_t reloc_size = rd_u32(buf + opt_off + 140);

    if (image_base + size_of_image > cpu->mem_size) {
        free(buf);
        fprintf(stderr, "[recomp] PE image exceeds arena: 0x%08x + 0x%08x\n", image_base, size_of_image);
        return -1;
    }

    memcpy(cpu->mem + image_base, buf, size_of_headers);

    uint32_t sec_off = opt_off + opt_hdr_size;
    for (uint16_t i = 0; i < num_sections; ++i) {
        const uint8_t *s = buf + sec_off + i * 40;
        uint32_t vsize = rd_u32(s + 8);
        uint32_t vaddr = rd_u32(s + 12);
        uint32_t rsize = rd_u32(s + 16);
        uint32_t rptr = rd_u32(s + 20);
        if (rsize > 0 && rptr + rsize <= (uint32_t)fsize) {
            memcpy(cpu->mem + image_base + vaddr, buf + rptr, rsize);
        }
        if (vsize > rsize) {
            memset(cpu->mem + image_base + vaddr + rsize, 0, vsize - rsize);
        }
        /* Dark Messiah .sll wrapper stores original _DllMainCRTStartup RVA at +4 */
        if (memcmp(s, ".sll\0\0\0\0", 8) == 0 && rsize >= 8 && rptr + 8 <= (uint32_t)fsize) {
            uint32_t sll_magic = rd_u32(buf + rptr);
            uint32_t orig_ep   = rd_u32(buf + rptr + 4);
            if (sll_magic == 0x05101801u && orig_ep) {
                entry_rva = orig_ep;
            }
        }
    }

    if (image_base != orig_base && reloc_rva && reloc_size) {
        uint32_t delta = image_base - orig_base;
        uint32_t pos = reloc_rva;
        uint32_t end = reloc_rva + reloc_size;
        while (pos + 8 <= end && pos + 8 <= size_of_image) {
            uint32_t page_rva = mem_r32(cpu, image_base + pos);
            uint32_t blk_sz   = mem_r32(cpu, image_base + pos + 4u);
            if (blk_sz < 8u) break;
            uint32_t n_ent = (blk_sz - 8u) / 2u;
            for (uint32_t j = 0; j < n_ent; ++j) {
                uint16_t ent = mem_r16(cpu, image_base + pos + 8u + j * 2u);
                if ((ent >> 12) == 3u) {
                    uint32_t va = image_base + page_rva + (ent & 0x0FFFu);
                    mem_w32(cpu, va, mem_r32(cpu, va) + delta);
                }
            }
            pos += blk_sz;
        }
    }

    if (g_module_count < MAX_LOADED_MODULES) {
        RecompLoadedModule *m = &g_modules[g_module_count++];
        memset(m, 0, sizeof(*m));
        const char *bn = mod_name;
        if (!bn || !bn[0]) {
            bn = strrchr(exe_path, '/');
            bn = bn ? bn + 1 : exe_path;
        }
        snprintf(m->name, sizeof(m->name), "%s", bn);
        m->base = image_base;
        m->size = size_of_image;
        m->entry = image_base + entry_rva;
        if (export_rva && export_rva + 40u <= size_of_image) {
            m->exp_rva   = export_rva;
            m->exp_size  = export_size;
            m->ord_base  = mem_r32(cpu, image_base + export_rva + 16u);
            m->num_funcs = mem_r32(cpu, image_base + export_rva + 20u);
            m->num_names = mem_r32(cpu, image_base + export_rva + 24u);
            m->funcs_rva = mem_r32(cpu, image_base + export_rva + 28u);
            m->names_rva = mem_r32(cpu, image_base + export_rva + 32u);
            m->ords_rva  = mem_r32(cpu, image_base + export_rva + 36u);
        }
    }

    uint32_t direct_bound = 0, tramp_bound = 0;
    if (import_rva != 0) {
        uint32_t desc_va = image_base + import_rva;
        for (;;) {
            uint32_t ilt_rva = mem_r32(cpu, desc_va + 0);
            uint32_t name_rva = mem_r32(cpu, desc_va + 12);
            uint32_t iat_rva = mem_r32(cpu, desc_va + 16);
            if (name_rva == 0 && iat_rva == 0) break;

            const char *dll_name = (const char *)(cpu->mem + image_base + name_rva);
            uint32_t thunk_va = image_base + (ilt_rva ? ilt_rva : iat_rva);
            uint32_t iat_slot_va = image_base + iat_rva;

            for (;;) {
                uint32_t thunk = mem_r32(cpu, thunk_va);
                if (thunk == 0) break;
                char sym_name[256];
                if (thunk & 0x80000000u) {
                    snprintf(sym_name, sizeof(sym_name), "ord#%u", thunk & 0xFFFFu);
                } else {
                    const char *fn_name = (const char *)(cpu->mem + image_base + thunk + 2);
                    snprintf(sym_name, sizeof(sym_name), "%s", fn_name);
                }
                uint32_t lifted_va = recomp_find_module_export(dll_name, sym_name);
                if (lifted_va != 0) {
                    mem_w32(cpu, iat_slot_va, lifted_va);
                    direct_bound++;
                } else {
                    if (g_import_count >= MAX_RECOMP_IMPORTS) {
                        fprintf(stderr, "[recomp] Too many imports!\n");
                        free(buf);
                        return -1;
                    }
                    uint32_t idx = g_import_count++;
                    g_imports[idx].handler = recomp_resolve_import_handler(dll_name, sym_name);
                    g_imports[idx].iat_va = iat_slot_va;
                    snprintf(g_imports[idx].dll, sizeof(g_imports[idx].dll), "%s", dll_name);
                    snprintf(g_imports[idx].name, sizeof(g_imports[idx].name), "%s", sym_name);
                    mem_w32(cpu, iat_slot_va, RECOMP_IAT_TRAMPOLINE_BASE + idx * 4u);
                    tramp_bound++;
                }
                thunk_va += 4u;
                iat_slot_va += 4u;
            }
            desc_va += 20u;
        }
    }

    free(buf);
    if (out_entry) *out_entry = image_base + entry_rva;
    fprintf(stderr, "[recomp] Loaded %s: base=0x%08x entry=0x%08x direct=%u tramp=%u\n",
            exe_path, image_base, image_base + entry_rva, direct_bound, tramp_bound);
    return 0;
}

/* --------------------------------------------------------------------------
 * Segregated free-list allocator inside the 32-bit guest arena
 * -------------------------------------------------------------------------- */
#define HEAP_MAGIC_USED 0xA110C47Eu
#define HEAP_MAGIC_FREE 0xF4EEB10Cu
#define HEAP_HDR_SIZE   16u
#define HEAP_NUM_BINS   32

static uint32_t g_heap_bins[HEAP_NUM_BINS];
static pthread_mutex_t g_heap_mtx = PTHREAD_MUTEX_INITIALIZER;

static int heap_bin_for(uint32_t cap) {
    int b = 0;
    uint32_t s = 16u;
    while (b < HEAP_NUM_BINS - 1 && s < cap) {
        s <<= 1;
        b++;
    }
    return b;
}

static uint32_t g_heap_top_cursor = 0;

uint32_t recomp_heap_alloc(RecompCpu *cpu, uint32_t size, int zero_init) {
    pthread_mutex_lock(&g_heap_mtx);
    if (size < 16u) size = 16u;
    uint32_t aligned = (size + 15u) & ~15u;
    int bin = heap_bin_for(aligned);
    for (int b = bin; b < HEAP_NUM_BINS; ++b) {
        uint32_t prev = 0;
        uint32_t cur = g_heap_bins[b];
        int steps = 0;
        while (cur && steps < 64) {
            uint32_t cap = mem_r32(cpu, cur - HEAP_HDR_SIZE + 4u);
            uint32_t nxt = mem_r32(cpu, cur - HEAP_HDR_SIZE + 8u);
            if (cap >= aligned) {
                if (prev) mem_w32(cpu, prev - HEAP_HDR_SIZE + 8u, nxt);
                else g_heap_bins[b] = nxt;
                mem_w32(cpu, cur - HEAP_HDR_SIZE + 0u, HEAP_MAGIC_USED);
                mem_w32(cpu, cur - HEAP_HDR_SIZE + 8u, aligned);
                if (zero_init) memset(cpu->mem + cur, 0, aligned);
                pthread_mutex_unlock(&g_heap_mtx);
                return cur;
            }
            prev = cur;
            cur = nxt;
            steps++;
        }
    }

    uint32_t base_cur = g_heap_top_cursor ? g_heap_top_cursor : cpu->heap_cursor;
    uint32_t hdr = (base_cur + 15u) & ~15u;
    uint32_t ptr = hdr + HEAP_HDR_SIZE;
    if (ptr + aligned + 64u > cpu->mem_size) {
        fprintf(stderr, "[recomp] Guest heap OOM! cursor=0x%08x req=0x%08x arena=0x%08x\n",
                hdr, aligned, cpu->mem_size);
        pthread_mutex_unlock(&g_heap_mtx);
        return 0;
    }
    mem_w32(cpu, hdr + 0u, HEAP_MAGIC_USED);
    mem_w32(cpu, hdr + 4u, aligned);
    mem_w32(cpu, hdr + 8u, aligned);
    mem_w32(cpu, hdr + 12u, 0u);
    g_heap_top_cursor = ptr + aligned;
    cpu->heap_cursor = g_heap_top_cursor;
    if (zero_init) memset(cpu->mem + ptr, 0, aligned);
    pthread_mutex_unlock(&g_heap_mtx);
    return ptr;
}

void recomp_heap_free(RecompCpu *cpu, uint32_t addr) {
    if (!addr || addr < HEAP_HDR_SIZE || addr >= cpu->mem_size) return;
    pthread_mutex_lock(&g_heap_mtx);
    uint32_t hdr = addr - HEAP_HDR_SIZE;
    uint32_t magic = mem_r32(cpu, hdr + 0u);
    if (magic != HEAP_MAGIC_USED) {
        pthread_mutex_unlock(&g_heap_mtx);
        return;
    }
    uint32_t cap = mem_r32(cpu, hdr + 4u);
    int b = heap_bin_for(cap);
    mem_w32(cpu, hdr + 0u, HEAP_MAGIC_FREE);
    mem_w32(cpu, hdr + 8u, g_heap_bins[b]);
    g_heap_bins[b] = addr;
    pthread_mutex_unlock(&g_heap_mtx);
}

uint32_t recomp_heap_size(const RecompCpu *cpu, uint32_t addr) {
    if (!addr || addr < HEAP_HDR_SIZE || addr >= cpu->mem_size) return 0;
    uint32_t hdr = addr - HEAP_HDR_SIZE;
    if (mem_r32(cpu, hdr) != HEAP_MAGIC_USED) return 0;
    return mem_r32(cpu, hdr + 8u);
}

/* --------------------------------------------------------------------------
 * Fast dispatch cache + call ring
 * -------------------------------------------------------------------------- */
#ifdef __PS4__
/* PS4 Jaguar has a 2 MB L2 cache; keep dispatch cache at 512 KB (32K * 16B) so it stays L2-resident. */
#define DISPATCH_CACHE_BITS 15
#else
#define DISPATCH_CACHE_BITS 19
#endif
#define DISPATCH_CACHE_SIZE (1u << DISPATCH_CACHE_BITS)
#define DISPATCH_CACHE_MASK (DISPATCH_CACHE_SIZE - 1u)

typedef struct DispatchCacheSlot {
    uint32_t       addr;
    RecompLiftedFn fn;
} DispatchCacheSlot;

static DispatchCacheSlot g_dispatch_cache[DISPATCH_CACHE_SIZE];

static inline RecompLiftedFn lookup_lifted_fn(uint32_t addr) {
    uint32_t slot = (addr * 0x9E3779B1u) >> (32u - DISPATCH_CACHE_BITS);
    if (__builtin_expect(g_dispatch_cache[slot].addr == addr, 1)) {
        return g_dispatch_cache[slot].fn;
    }
    size_t lo = 0, hi = g_recomp_dispatch_count;
    while (lo < hi) {
        size_t mid = lo + ((hi - lo) >> 1);
        uint32_t maddr = g_recomp_dispatch_table[mid].addr;
        if (maddr == addr) {
            RecompLiftedFn fn = g_recomp_dispatch_table[mid].fn;
            g_dispatch_cache[slot].addr = addr;
            g_dispatch_cache[slot].fn = fn;
            return fn;
        }
        if (maddr < addr) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

#define CALL_RING_SIZE 32
static __thread uint32_t g_call_ring[CALL_RING_SIZE];
static __thread uint32_t g_call_ring_pos = 0;

void recomp_dump_call_ring(void) {
    fprintf(stderr, "[recomp] Recent calls:");
    for (uint32_t i = 0; i < CALL_RING_SIZE; ++i) {
        uint32_t idx = (g_call_ring_pos + i) & (CALL_RING_SIZE - 1u);
        if (g_call_ring[idx]) fprintf(stderr, " 0x%08x", g_call_ring[idx]);
    }
    fprintf(stderr, "\n");
}

static void recomp_wayland_keepalive(void) {
    static pthread_t s_main_tid;
    static int s_tid_init = 0;
    static uint64_t s_last_us = 0;
    if (!s_tid_init) { s_main_tid = pthread_self(); s_tid_init = 1; }
    if (!pthread_equal(pthread_self(), s_main_tid)) return;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    uint64_t now_us = (uint64_t)tv.tv_sec * 1000000ULL + (uint64_t)tv.tv_usec;
    if (now_us - s_last_us < 100000ULL) return; /* 100 ms */
    s_last_us = now_us;
    extern int hal_poll_input(void *state);
    hal_poll_input(NULL);
}

void recomp_call(RecompCpu *cpu, uint32_t addr) {
    if (__builtin_expect(cpu->halted, 0)) return;
#ifndef __PS4__
    cpu->call_count++;
    if (__builtin_expect((cpu->call_count & 0xFFFFFu) == 0u, 0)) recomp_wayland_keepalive();
#endif

    if (__builtin_expect(addr < 0xF0000000u, 1)) {
#ifndef __PS4__
        g_call_ring[g_call_ring_pos++ & (CALL_RING_SIZE - 1u)] = addr;
#endif
        RecompLiftedFn fn = lookup_lifted_fn(addr);
        if (__builtin_expect(fn != NULL, 1)) {
            fn(cpu, cpu->mem);
            return;
        }
        goto unresolved;
    }

    if (__builtin_expect(addr == RECOMP_RETURN_SENTINEL, 0)) return;

    if (addr >= RECOMP_IAT_TRAMPOLINE_BASE && addr < RECOMP_COM_TRAMPOLINE_BASE) {
        uint32_t idx = (addr - RECOMP_IAT_TRAMPOLINE_BASE) >> 2;
        RecompFn h = recomp_import_handler(idx);
        if (h) h(cpu);
        else recomp_win32_dispatch(cpu, idx);
        return;
    }

    if (addr >= 0xF2000000u && addr < 0xF2100000u) {
        extern int  sc2_com_call(RecompCpu *c, uint32_t va);
        extern void sc2_set_active_cpu(RecompCpu *cpu);
        sc2_set_active_cpu(cpu);
        sc2_com_call(cpu, addr);
        return;
    }

    if (addr >= RECOMP_COM_TRAMPOLINE_BASE && addr < RECOMP_RETURN_SENTINEL) {
        uint32_t idx = (addr - RECOMP_COM_TRAMPOLINE_BASE) >> 2;
        if (idx >= 0x4000u) {
            extern void recomp_dm_vtable_dispatch(RecompCpu *cpu, uint32_t slot);
            recomp_dm_vtable_dispatch(cpu, idx - 0x4000u);
        } else {
            recomp_com_dispatch(cpu, idx);
        }
        return;
    }

unresolved:
#ifdef __PS4__
    {
        extern void ps4_trace(const char *msg);
        char um[256];
        snprintf(um, sizeof(um), "[recomp] UNRESOLVED CALL TARGET 0x%08x (esp=0x%08x, ret=0x%08x, eax=0x%08x, ecx=0x%08x, edx=0x%08x)",
                 addr, cpu->esp, mem_r32(cpu, cpu->esp), cpu->eax, cpu->ecx, cpu->edx);
        ps4_trace(um);
    }
#endif
    fprintf(stderr, "[recomp] UNRESOLVED CALL TARGET 0x%08x (esp=0x%08x, ret=0x%08x, eax=0x%08x, ecx=0x%08x, edx=0x%08x, calls=%llu)\n",
            addr, cpu->esp, mem_r32(cpu, cpu->esp), cpu->eax, cpu->ecx, cpu->edx, (unsigned long long)cpu->call_count);
    fprintf(stderr, "[recomp] Stack: +4=0x%08x +8=0x%08x +12=0x%08x +16=0x%08x +20=0x%08x +24=0x%08x\n",
            mem_r32(cpu, cpu->esp + 4u), mem_r32(cpu, cpu->esp + 8u), mem_r32(cpu, cpu->esp + 12u),
            mem_r32(cpu, cpu->esp + 16u), mem_r32(cpu, cpu->esp + 20u), mem_r32(cpu, cpu->esp + 24u));
    if (cpu->eax >= 0x1000u && cpu->eax < 0x7FFF0000u) {
        fprintf(stderr, "[recomp] [eax]: +0=0x%08x +4=0x%08x +8=0x%08x +12=0x%08x\n",
                mem_r32(cpu, cpu->eax), mem_r32(cpu, cpu->eax + 4u),
                mem_r32(cpu, cpu->eax + 8u), mem_r32(cpu, cpu->eax + 12u));
    }
    recomp_dump_call_ring();
    cpu->halted = 1;
    cpu->exit_code = 2;
}

void recomp_unimplemented(RecompCpu *cpu, uint32_t pc, const char *detail) {
    if (pc == 0x2021a273u && detail && strcmp(detail, "int3") == 0) {
        /* Expected C++ throw in engine.dll Steam CArgs::GetArg (fn_2021a160), caught by fn_2021a280's
         * catch(...) returning empty std::string: initialize sret to "" and unwind cleanly. */
        uint32_t sret = mem_r32(cpu, cpu->esp + 0x0000006cu);
        mem_w32(cpu, sret + 0x18u, 0xfu);
        mem_w32(cpu, sret + 0x14u, 0u);
        mem_w8(cpu,  sret + 0x04u, 0u);
        uint32_t saved_fs0 = mem_r32(cpu, cpu->esp + 0x0000005cu);
        cpu->ebp = pop32(cpu);
        cpu->edi = pop32(cpu);
        cpu->eax = sret;
        cpu->esi = pop32(cpu);
        cpu->ebx = pop32(cpu);
        cpu->fs0 = saved_fs0;
        cpu->esp += 0x58u + 12u;
        return;
    }
    if (pc == 0x201f498au && detail && strcmp(detail, "int3") == 0) {
        /* Expected C++ throw in offline Steam GeneralDirectoryServers (fn_201f4860):
         * unwind cleanly matching L_201f48ec, returning empty server list 0x20731118. */
        cpu->fs0 = mem_r32(cpu, cpu->esp + 0x000000a4u);
        cpu->eax = 0x20731118u;
        cpu->esp += 0xb0u + 4u;
        return;
    }
#ifdef __PS4__
    {
        extern void ps4_trace(const char *msg);
        char um[256];
        snprintf(um, sizeof(um), "[recomp] UNIMPLEMENTED INSTRUCTION @ 0x%08x: %s", pc, detail ? detail : "?");
        ps4_trace(um);
    }
#endif
    fprintf(stderr, "[recomp] UNIMPLEMENTED INSTRUCTION @ 0x%08x: %s\n", pc, detail);
    recomp_dump_call_ring();
    cpu->halted = 1;
    cpu->exit_code = 4;
}
