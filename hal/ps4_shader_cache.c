#include "psbc_compile.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <orbis/libkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef SC2_PS130_PROBE
#include "ps130_binary.h"
#endif

extern PsbcResult __real_psbc_compile_shader(const uint32_t *, size_t,
                                             const PsbcCompileOptions *, PsbcShaderOutput *);
extern void ps4_trace(const char *);

typedef struct CachedStage {
    struct CachedStage *next;
    PsbcCompileOptions options;
    size_t spirv_size;
    size_t binary_size;
    /* SPIR-V, compiled binary, then the entry point string. */
    unsigned char bytes[];
} CachedStage;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static CachedStage *stages;
static size_t used;
static const size_t budget = 32u * 1024u * 1024u;
static unsigned hits, compiles;
/* Attribute synchronous compiler time to the presenting thread's frame. */
static __thread uint64_t frame_compile_us;

uint64_t sc2_take_frame_compile_us(void)
{
    uint64_t elapsed = frame_compile_us;
    frame_compile_us = 0;
    return elapsed;
}

#ifdef SC2_OFFLINE_STAGES
typedef struct {
    uint32_t size, stage, uniforms, textures, offset, binary_size;
} OfflineStage;
#include "sc2_offline_stages.h"
static unsigned offline_hits;
static const OfflineStage *find_offline(const void *spirv, size_t size,
                                        const PsbcCompileOptions *o, const char *entry) {
    if (o->target != PSBC_TARGET_PS4_BASE || !o->optimise ||
        !o->validate_resource_layout || strcmp(entry, "main")) return NULL;
    size_t count = sizeof(offline_stages) / sizeof(*offline_stages);
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (offline_stages[mid].size < size) lo = mid + 1;
        else hi = mid;
    }
    for (; lo < count && offline_stages[lo].size == size; ++lo) {
        const OfflineStage *s = &offline_stages[lo];
        if (s->stage == (unsigned)o->stage && s->uniforms == o->uniform_binding_mask &&
            s->textures == o->texture_binding_mask && !memcmp(sc2_offline_blob + s->offset, spirv, size))
            return s;
    }
    return NULL;
}
#endif

typedef struct {
    uint64_t spirv_hash;
    uint32_t spirv_size;
    uint32_t stage;
    uint32_t uniforms;
    uint32_t textures;
    uint32_t gcn_offset;
    uint32_t gcn_size;
} GcnPackEntry;

static int gcn_pack_init_done;
static int gcn_pack_fd = -1;
static GcnPackEntry *gcn_pack_entries;
static uint32_t gcn_pack_count;
static uint64_t gcn_pack_file_size;
static unsigned gcn_pack_hits;

static uint64_t fnv1a64_bytes(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 0x100000001B3ULL;
    }
    return h;
}

static int pread_all(int fd, void *buf, size_t len, off_t off) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        ssize_t n = pread(fd, p + got, len - got, off + (off_t)got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    return 0;
}

static void gcn_pack_open_locked(void) {
    if (gcn_pack_init_done) return;
    gcn_pack_init_done = 1;
    const char *path = "/app0/data/dm-gcn-atlas1.pak";
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        path = "/data/darkmessiah/dm-gcn-atlas1.pak";
        fd = open(path, O_RDONLY);
    }
    if (fd < 0) return;
    off_t end = lseek(fd, 0, SEEK_END);
    if (end < 32) { close(fd); return; }
    uint8_t hdr[32];
    if (pread_all(fd, hdr, sizeof hdr, 0) != 0) { close(fd); return; }
    uint32_t ver = 0, cnt = 0;
    uint64_t tot = 0;
    memcpy(&ver, hdr + 8, 4);
    memcpy(&cnt, hdr + 12, 4);
    memcpy(&tot, hdr + 16, 8);
    if (memcmp(hdr, "SC2GCN01", 8) != 0 || ver != 1 || tot != (uint64_t)end ||
        32ULL + (uint64_t)cnt * sizeof(GcnPackEntry) > tot) {
        close(fd);
        return;
    }
    size_t idx_bytes = (size_t)cnt * sizeof(GcnPackEntry);
    GcnPackEntry *entries = (GcnPackEntry *)malloc(idx_bytes ? idx_bytes : 1);
    if (!entries || (idx_bytes && pread_all(fd, entries, idx_bytes, 32) != 0)) {
        free(entries);
        close(fd);
        return;
    }
    gcn_pack_fd = fd;
    gcn_pack_entries = entries;
    gcn_pack_count = cnt;
    gcn_pack_file_size = tot;
    char msg[144];
    snprintf(msg, sizeof(msg), "[gcn-pack] opened %s entries=%u index_bytes=%zu file_bytes=%llu",
             path, cnt, idx_bytes, (unsigned long long)tot);
    ps4_trace(msg);
}

static int gcn_pack_cmp(const GcnPackEntry *e, uint64_t h, uint32_t sz,
                        uint32_t stage, uint32_t u, uint32_t t) {
    if (e->spirv_hash != h) return e->spirv_hash < h ? -1 : 1;
    if (e->spirv_size != sz) return e->spirv_size < sz ? -1 : 1;
    if (e->stage != stage) return e->stage < stage ? -1 : 1;
    if (e->uniforms != u) return e->uniforms < u ? -1 : 1;
    if (e->textures != t) return e->textures < t ? -1 : 1;
    return 0;
}

static int gcn_pack_lookup_locked(const void *spirv, size_t size,
                                  const PsbcCompileOptions *o, const char *entry,
                                  PsbcShaderOutput *out) {
    if (o->target != PSBC_TARGET_PS4_BASE || !o->optimise ||
        !o->validate_resource_layout || strcmp(entry, "main") != 0)
        return 0;
    gcn_pack_open_locked();
    if (gcn_pack_fd < 0 || !gcn_pack_count) return 0;
    uint64_t h = fnv1a64_bytes(spirv, size);
    uint32_t sz = (uint32_t)size, st = (uint32_t)o->stage;
    uint32_t u = o->uniform_binding_mask, t = o->texture_binding_mask;
    uint32_t lo = 0, hi = gcn_pack_count;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        int c = gcn_pack_cmp(&gcn_pack_entries[mid], h, sz, st, u, t);
        if (c < 0) lo = mid + 1;
        else if (c > 0) hi = mid;
        else {
            const GcnPackEntry *e = &gcn_pack_entries[mid];
            if (!e->gcn_size || (uint64_t)e->gcn_offset + e->gcn_size > gcn_pack_file_size)
                return 0;
            void *buf = malloc(e->gcn_size);
            if (!buf) return 0;
            if (pread_all(gcn_pack_fd, buf, e->gcn_size, (off_t)e->gcn_offset) != 0) {
                free(buf);
                return 0;
            }
            out->data = buf;
            out->size = e->gcn_size;
            ++gcn_pack_hits;
            if (gcn_pack_hits <= 4 || gcn_pack_hits % 32 == 0) {
                char msg[100];
                snprintf(msg, sizeof(msg), "[gcn-pack] hits=%u runtime_compiles=%u",
                         gcn_pack_hits, compiles);
                ps4_trace(msg);
            }
            return 1;
        }
    }
    return 0;
}

static bool matches(const CachedStage *stage, const PsbcCompileOptions *o,
                    const void *spirv, size_t size, const char *entrypoint) {
    const PsbcCompileOptions *k = &stage->options;
    return stage->spirv_size == size && k->stage == o->stage && k->target == o->target &&
           k->optimise == o->optimise && k->validate_resource_layout == o->validate_resource_layout &&
           k->uniform_binding_mask == o->uniform_binding_mask && k->texture_binding_mask == o->texture_binding_mask &&
           strcmp(k->entrypoint, entrypoint) == 0 && memcmp(stage->bytes, spirv, size) == 0;
}

static void record(const char *event, PsbcStage stage) {
    char msg[144];
    snprintf(msg, sizeof(msg), "[stage-cache] %s stage=%u hits=%u compiles=%u bytes=%zu",
             event, (unsigned)stage, hits, compiles, used);
    ps4_trace(msg);
}

PsbcResult __wrap_psbc_compile_shader(const uint32_t *spirv, size_t size,
                                      const PsbcCompileOptions *options, PsbcShaderOutput *out) {
    if (!spirv || !options || !out)
        return __real_psbc_compile_shader(spirv, size, options, out);

    const char *entry = options->entrypoint ? options->entrypoint : "main";
    pthread_mutex_lock(&lock);
#ifdef SC2_OFFLINE_STAGES
    const OfflineStage *offline = find_offline(spirv, size, options, entry);
    if (offline) {
        out->data = malloc(offline->binary_size);
        out->size = out->data ? offline->binary_size : 0;
        if (out->data) {
            memcpy(out->data, sc2_offline_blob + offline->offset + size, out->size);
            ++offline_hits;
            if (offline_hits <= 4 || offline_hits % 32 == 0) {
                char msg[100];
                snprintf(msg, sizeof(msg), "[offline-gcn] hits=%u runtime_compiles=%u", offline_hits, compiles);
                ps4_trace(msg);
            }
        }
        pthread_mutex_unlock(&lock);
        return out->data ? PSBC_RESULT_OK : PSBC_RESULT_OUT_OF_MEMORY;
    }
#endif
    if (gcn_pack_lookup_locked(spirv, size, options, entry, out)) {
        pthread_mutex_unlock(&lock);
        return PSBC_RESULT_OK;
    }
#ifdef SC2_PS130_PROBE
    /* The compiled binary and its complete input are embedded together in
     * the versioned executable. Never select by module ID or length alone. */
    if (size == sizeof(ps130_spirv) && options->stage == PSBC_STAGE_FRAGMENT &&
        options->target == PSBC_TARGET_PS4_BASE && options->optimise &&
        options->validate_resource_layout && options->uniform_binding_mask == 0x8002 &&
        options->texture_binding_mask == 0x7ffc && strcmp(entry, "main") == 0 &&
        memcmp(spirv, ps130_spirv, size) == 0) {
        out->data = malloc(sizeof(ps130_gcn));
        if (out->data) {
            out->size = sizeof(ps130_gcn);
            memcpy(out->data, ps130_gcn, out->size);
            ++hits;
            ps4_trace("[PS130] prebuilt GCN hit sha256=" PS130_GCN_SHA256);
            pthread_mutex_unlock(&lock);
            return PSBC_RESULT_OK;
        }
        out->size = 0;
        pthread_mutex_unlock(&lock);
        return PSBC_RESULT_OUT_OF_MEMORY;
    }
#endif
    for (CachedStage *s = stages; s; s = s->next) {
        if (!matches(s, options, spirv, size, entry)) continue;
        /* The Vulkan driver parses metadata relative to the binary and frees
         * each result with psbc_free_output. Give each caller its own copy. */
        out->data = malloc(s->binary_size);
        out->size = out->data ? s->binary_size : 0;
        if (out->data) {
            memcpy(out->data, s->bytes + size, s->binary_size);
            ++hits;
            record("hit", options->stage);
        }
        pthread_mutex_unlock(&lock);
        return out->data ? PSBC_RESULT_OK : PSBC_RESULT_OUT_OF_MEMORY;
    }

    ++compiles;
    record("compile", options->stage);
    uint64_t start = sceKernelGetProcessTime();
    PsbcResult result = __real_psbc_compile_shader(spirv, size, options, out);
    frame_compile_us += sceKernelGetProcessTime() - start;
    if (result == PSBC_RESULT_OK && out->size && out->data) {
        size_t entry_size = strlen(entry) + 1;
        size_t available = budget - used;
        if (available >= sizeof(CachedStage) && size <= available - sizeof(CachedStage) &&
            out->size <= available - sizeof(CachedStage) - size &&
            entry_size <= available - sizeof(CachedStage) - size - out->size) {
            size_t total = sizeof(CachedStage) + size + out->size + entry_size;
            CachedStage *s = malloc(total);
            if (s) {
                s->spirv_size = size;
                s->binary_size = out->size;
                s->options = *options;
                memcpy(s->bytes, spirv, size);
                memcpy(s->bytes + size, out->data, out->size);
                char *name = (char *)s->bytes + size + out->size;
                memcpy(name, entry, entry_size);
                s->options.entrypoint = name;
                s->next = stages;
                stages = s;
                used += total;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}
