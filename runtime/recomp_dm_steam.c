#include "dm_load_profile.h"
#include "recomp_cpu.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* ============================================================================
 * Zero-Copyright Offline VPK-backed ISteamInterface (Steam004) Shim
 *
 * Implements the 25 ISteamInterface vtable methods used by Dark Messiah's
 * filesystem_steam.dll against local loose files + vpks/depot_*_dir.vpk
 * (Valve VPK v1/v2 format). Works identically on Linux Wayland and PS4.
 * ============================================================================ */

extern int recomp_resolve_game_path(const char *win_path, char *out, size_t out_sz, int for_write);
extern const char *recomp_get_game_root(void);
extern pthread_t g_recomp_main_thread;
extern uint32_t hal_get_time_ms(void);
extern void hal_poll_input(void *out);

static void steam_pump_wayland_keepalive(void) {
    if (!pthread_equal(pthread_self(), g_recomp_main_thread)) return;
    static uint32_t s_last_pump = 0;
    uint32_t now = hal_get_time_ms();
    if (now - s_last_pump >= 150u) {
        s_last_pump = now;
        hal_poll_input(NULL);
    }
}

#define DM_STEAM_VTABLE_BASE_IDX  0x4000u
#define DM_STEAM_VTABLE_SLOTS     256u

static pthread_mutex_t g_steam_mtx = PTHREAD_MUTEX_INITIALIZER;
static void profile_steam_lock(void) {
    DmLoadSpan t=dm_load_begin(); pthread_mutex_lock(&g_steam_mtx);
    dm_load_end(DM_LOAD_STEAM_LOCK,t,0);
}
static FILE *load_fopen(const char *path,const char *mode) {
    DmLoadSpan t=dm_load_begin(); FILE *f=fopen(path,mode);dm_load_end(DM_LOAD_OPEN,t,0);return f;
}
static int load_fseek(FILE *f,long offset,int whence) {
    DmLoadSpan t=dm_load_begin();int r=fseek(f,offset,whence);dm_load_end(DM_LOAD_SEEK,t,0);return r;
}
static size_t load_fread(void *p,size_t size,size_t n,FILE *f,int kind) {
    DmLoadSpan t=dm_load_begin();size_t r=fread(p,size,n,f);dm_load_end(kind,t,r*size);return r;
}

static uint32_t g_steam_obj_va = 0;
static uint32_t g_steam_vtable_va = 0;

/* ---------------- VPK v1/v2 index ---------------- */
#define VPK_MAX_SUBARCHIVES 32
typedef struct VpkArchive {
    char dir_path[512];   /* e.g. .../vpks/depot_2101_dir.vpk */
    char base_prefix[512];/* e.g. .../vpks/depot_2101 */
    uint32_t data_offset; /* for archive_index == 0x7FFF */
    FILE *dir_fp;
    uint64_t dir_pos;
    FILE *sub_fp[VPK_MAX_SUBARCHIVES];
    uint64_t sub_pos[VPK_MAX_SUBARCHIVES];
} VpkArchive;

typedef struct VpkEntry {
    char     *path;       /* normalized lowercase relpath, e.g. "mm/materials/..." */
    uint32_t  hash;
    uint16_t  vpk_idx;    /* index into g_vpk_archives */
    uint16_t  arch_idx;   /* 0..N or 0x7FFF (inline in _dir.vpk) */
    uint32_t  offset;
    uint32_t  length;
    uint16_t  preload_len;
    uint8_t  *preload;
    int32_t   next;       /* hash bucket chain */
} VpkEntry;

#define VPK_HASH_BUCKETS 65536u
static VpkArchive *g_vpk_archives = NULL;
static uint32_t    g_vpk_archive_count = 0;
static VpkEntry   *g_vpk_entries = NULL;
static uint32_t    g_vpk_entry_count = 0;
static uint32_t    g_vpk_entry_cap = 0;
static int32_t     g_vpk_buckets[VPK_HASH_BUCKETS];
static int         g_vpk_loaded = 0;

static uint32_t fnv1a_lower(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; ++s) {
        uint8_t c = (uint8_t)tolower((unsigned char)*s);
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

static uint32_t rd_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void vpk_add_entry(const char *rel_path, uint16_t vpk_idx, uint16_t arch_idx,
                          uint32_t offset, uint32_t length, uint16_t preload_len,
                          const uint8_t *preload_src) {
    if (g_vpk_entry_count >= g_vpk_entry_cap) {
        uint32_t ncap = g_vpk_entry_cap ? g_vpk_entry_cap * 2u : 32768u;
        VpkEntry *ne = (VpkEntry *)realloc(g_vpk_entries, ncap * sizeof(VpkEntry));
        if (!ne) return;
        g_vpk_entries = ne;
        g_vpk_entry_cap = ncap;
    }
    size_t plen = strlen(rel_path);
    char *copy = (char *)malloc(plen + 1u);
    if (!copy) return;
    for (size_t i = 0; i <= plen; ++i) {
        char c = rel_path[i];
        copy[i] = (c == '\\') ? '/' : (char)tolower((unsigned char)c);
    }
    uint32_t h = fnv1a_lower(copy);
    uint32_t b = h & (VPK_HASH_BUCKETS - 1u);

    VpkEntry *e = &g_vpk_entries[g_vpk_entry_count];
    e->path = copy;
    e->hash = h;
    e->vpk_idx = vpk_idx;
    e->arch_idx = arch_idx;
    e->offset = offset;
    e->length = length;
    e->preload_len = preload_len;
    e->preload = NULL;
    if (preload_len > 0 && preload_src) {
        e->preload = (uint8_t *)malloc(preload_len);
        if (e->preload) memcpy(e->preload, preload_src, preload_len);
    }
    e->next = g_vpk_buckets[b];
    g_vpk_buckets[b] = (int32_t)g_vpk_entry_count;
    g_vpk_entry_count++;
}

static const VpkEntry *vpk_find(const char *norm_rel) {
    uint32_t h = fnv1a_lower(norm_rel);
    int32_t idx = g_vpk_buckets[h & (VPK_HASH_BUCKETS - 1u)];
    while (idx >= 0) {
        const VpkEntry *e = &g_vpk_entries[idx];
        if (e->hash == h && strcmp(e->path, norm_rel) == 0) return e;
        idx = e->next;
    }
    return NULL;
}

static void vpk_load_one(const char *dir_vpk_path) {
    FILE *f = load_fopen(dir_vpk_path, "rb");
    if (!f) return;
    load_fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    load_fseek(f, 0, SEEK_SET);
    if (fsz < 12 || fsz > 32 * 1024 * 1024) { fclose(f); return; }
    uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
    if (!buf || load_fread(buf, 1, (size_t)fsz, f, DM_LOAD_VPK_READ) != (size_t)fsz) { free(buf); fclose(f); return; }
    fclose(f);

    uint32_t sig = rd_u32_le(buf + 0);
    uint32_t ver = rd_u32_le(buf + 4);
    uint32_t tree_sz = rd_u32_le(buf + 8);
    if (sig != 0x55AA1234u || (ver != 1u && ver != 2u)) { free(buf); return; }
    uint32_t hdr_sz = (ver == 1u) ? 12u : 28u;
    if (hdr_sz + tree_sz > (uint32_t)fsz) { free(buf); return; }

    VpkArchive *na = (VpkArchive *)realloc(g_vpk_archives, (g_vpk_archive_count + 1u) * sizeof(VpkArchive));
    if (!na) { free(buf); return; }
    g_vpk_archives = na;
    uint16_t vpk_idx = (uint16_t)g_vpk_archive_count++;
    VpkArchive *arch = &g_vpk_archives[vpk_idx];
    memset(arch, 0, sizeof(*arch));
    snprintf(arch->dir_path, sizeof(arch->dir_path), "%s", dir_vpk_path);
    snprintf(arch->base_prefix, sizeof(arch->base_prefix), "%s", dir_vpk_path);
    char *suf = strstr(arch->base_prefix, "_dir.vpk");
    if (suf) *suf = '\0';
    arch->data_offset = hdr_sz + tree_sz;

    uint32_t pos = hdr_sz;
    uint32_t end = hdr_sz + tree_sz;
    while (pos < end) {
        const char *ext = (const char *)(buf + pos);
        size_t elen = strnlen(ext, end - pos);
        pos += (uint32_t)elen + 1u;
        if (elen == 0) break;

        while (pos < end) {
            const char *dir = (const char *)(buf + pos);
            size_t dlen = strnlen(dir, end - pos);
            pos += (uint32_t)dlen + 1u;
            if (dlen == 0) break;

            while (pos < end) {
                const char *fn = (const char *)(buf + pos);
                size_t flen = strnlen(fn, end - pos);
                pos += (uint32_t)flen + 1u;
                if (flen == 0) break;

                if (pos + 18u > end) { pos = end; break; }
                uint16_t preload_len = rd_u16_le(buf + pos + 4u);
                uint16_t arch_idx    = rd_u16_le(buf + pos + 6u);
                uint32_t offset      = rd_u32_le(buf + pos + 8u);
                uint32_t length      = rd_u32_le(buf + pos + 12u);
                pos += 18u;
                const uint8_t *preload_ptr = NULL;
                if (preload_len > 0 && pos + preload_len <= end) {
                    preload_ptr = buf + pos;
                    pos += preload_len;
                }

                char full[512];
                int has_dir = !(dlen == 1 && dir[0] == ' ');
                int has_ext = !(elen == 1 && ext[0] == ' ');
                if (has_dir && has_ext) snprintf(full, sizeof(full), "%s/%s.%s", dir, fn, ext);
                else if (has_dir)       snprintf(full, sizeof(full), "%s/%s", dir, fn);
                else if (has_ext)       snprintf(full, sizeof(full), "%s.%s", fn, ext);
                else                    snprintf(full, sizeof(full), "%s", fn);

                vpk_add_entry(full, vpk_idx, arch_idx, offset, length, preload_len, preload_ptr);
            }
        }
    }
    free(buf);
}

static void vpk_ensure_loaded(void) {
    if (g_vpk_loaded) return;
    g_vpk_loaded = 1;
    for (uint32_t i = 0; i < VPK_HASH_BUCKETS; ++i) g_vpk_buckets[i] = -1;

    const char *root = recomp_get_game_root();
    char vpks_dir[512];
    snprintf(vpks_dir, sizeof(vpks_dir), "%s/vpks", root ? root : ".");
    DIR *d = opendir(vpks_dir);
    if (!d) {
        fprintf(stderr, "[steam-vpk] Warning: cannot open %s\n", vpks_dir);
        return;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        size_t n = strlen(de->d_name);
        if (n > 8 && strcasecmp(de->d_name + n - 8, "_dir.vpk") == 0) {
            char full[768];
            snprintf(full, sizeof(full), "%s/%s", vpks_dir, de->d_name);
            vpk_load_one(full);
        }
    }
    closedir(d);
    fprintf(stderr, "[steam-vpk] Indexed %u VPK archives (%u files)\n",
            g_vpk_archive_count, g_vpk_entry_count);
}

/* Normalize a Windows/Source path to lowercase game-relative path */
static void steam_norm_rel(const char *in, char *out, size_t out_sz) {
    char tmp[512];
    size_t o = 0;
    for (size_t i = 0; in && in[i] && o + 1 < sizeof(tmp); ++i) {
        char c = (in[i] == '\\') ? '/' : (char)tolower((unsigned char)in[i]);
        if (c == '/' && o > 0 && tmp[o - 1] == '/') continue;
        tmp[o++] = c;
    }
    tmp[o] = '\0';

    const char *p = tmp;
    if (strncmp(p, "c:/darkmessiah/", 15) == 0) p += 15;
    else if (strncmp(p, "c:/darkmessiah", 14) == 0 && p[14] == '\0') p += 14;
    while (*p == '/') ++p;
    if (strncmp(p, "./", 2) == 0) p += 2;

    /* Collapse "/./" and "foo/../" */
    char segs[32][128];
    int nseg = 0;
    const char *cur = p;
    while (*cur) {
        const char *sl = strchr(cur, '/');
        size_t slen = sl ? (size_t)(sl - cur) : strlen(cur);
        if (slen == 0 || (slen == 1 && cur[0] == '.')) {
            /* skip */
        } else if (slen == 2 && cur[0] == '.' && cur[1] == '.') {
            if (nseg > 0) nseg--;
        } else if (nseg < 32) {
            size_t cp = slen < 127 ? slen : 127;
            memcpy(segs[nseg], cur, cp);
            segs[nseg][cp] = '\0';
            nseg++;
        }
        if (!sl) break;
        cur = sl + 1;
    }
    size_t pos = 0;
    for (int i = 0; i < nseg; ++i) {
        if (i > 0 && pos + 1 < out_sz) out[pos++] = '/';
        size_t slen = strlen(segs[i]);
        if (pos + slen >= out_sz) slen = out_sz - pos - 1;
        memcpy(out + pos, segs[i], slen);
        pos += slen;
    }
    out[pos] = '\0';
}

/* ---------------- Open File Handles ---------------- */
#define MAX_STEAM_FILES 65536
typedef struct SteamFileSlot {
    int             active;
    int             is_vpk;
    FILE           *fp;       /* for loose files */
    const VpkEntry *vpk;      /* for VPK entries */
    uint32_t        pos;
    uint32_t        size;
} SteamFileSlot;

static SteamFileSlot g_sfiles[MAX_STEAM_FILES];

/* ---------------- Find Handles ---------------- */
#define MAX_STEAM_FINDS 64
typedef struct SteamFindEntry {
    char     name[256];
    int      is_dir;
    uint32_t size;
    int      is_local;
} SteamFindEntry;

typedef struct SteamFindSlot {
    int             active;
    SteamFindEntry *items;
    uint32_t        count;
    uint32_t        cursor;
} SteamFindSlot;

static SteamFindSlot g_sfinds[MAX_STEAM_FINDS];

static int glob_match(const char *pat, const char *str) {
    while (*pat) {
        if (*pat == '*') {
            while (*pat == '*') ++pat;
            if (!*pat) return 1;
            while (*str) {
                if (glob_match(pat, str)) return 1;
                ++str;
            }
            return 0;
        } else if (*pat == '?') {
            if (!*str) return 0;
            ++pat; ++str;
        } else {
            if (tolower((unsigned char)*pat) != tolower((unsigned char)*str)) return 0;
            ++pat; ++str;
        }
    }
    return *str == '\0';
}

static void find_add_unique(SteamFindSlot *sf, const char *name, int is_dir, uint32_t size, int is_local) {
    for (uint32_t i = 0; i < sf->count; ++i) {
        if (strcasecmp(sf->items[i].name, name) == 0) return;
    }
    SteamFindEntry *ni = (SteamFindEntry *)realloc(sf->items, (sf->count + 1u) * sizeof(SteamFindEntry));
    if (!ni) return;
    sf->items = ni;
    SteamFindEntry *it = &sf->items[sf->count++];
    snprintf(it->name, sizeof(it->name), "%s", name);
    it->is_dir = is_dir;
    it->size = size;
    it->is_local = is_local;
}

static void write_steam_error(RecompCpu *cpu, uint32_t p_err, int code) {
    if (!p_err) return;
    mem_w32(cpu, p_err + 0u, (uint32_t)code);
    mem_w32(cpu, p_err + 4u, 0u);
    mem_w32(cpu, p_err + 8u, 0u);
    mem_w8(cpu, p_err + 12u, 0u);
}

static void write_elem_info(RecompCpu *cpu, uint32_t p_info, const SteamFindEntry *e) {
    if (!p_info) return;
    memset(cpu->mem + p_info, 0, 280);
    mem_w32(cpu, p_info + 0u, (uint32_t)e->is_dir);
    mem_w32(cpu, p_info + 4u, e->size);
    mem_w32(cpu, p_info + 8u, (uint32_t)e->is_local);
    size_t n = strlen(e->name);
    if (n > 254) n = 254;
    memcpy(cpu->mem + p_info + 12u, e->name, n);
    cpu->mem[p_info + 12u + n] = '\0';
    mem_w32(cpu, p_info + 268u, 1160000000u);
    mem_w32(cpu, p_info + 272u, 1160000000u);
    mem_w32(cpu, p_info + 276u, 1160000000u);
}

static inline uint32_t s_arg32(const RecompCpu *cpu, int idx) {
    return mem_r32(cpu, cpu->esp + 4u + (uint32_t)idx * 4u);
}

static inline void s_thiscall_ret(RecompCpu *cpu, int nargs, uint32_t ret) {
    cpu->eax = ret;
    cpu->esp += 4u + (uint32_t)nargs * 4u;
}

/* Open a file (loose first, then VPK) */
static uint32_t steam_open_inner(RecompCpu *,uint32_t,uint32_t,uint32_t,uint32_t);
static uint32_t steam_open_impl(RecompCpu *cpu, uint32_t p_name, uint32_t p_mode, uint32_t p_size, uint32_t p_err) {
    DmLoadSpan t=dm_load_begin();uint32_t r=steam_open_inner(cpu,p_name,p_mode,p_size,p_err);
    dm_load_end(DM_LOAD_STEAM_OPEN,t,0);return r;
}
static uint32_t steam_open_inner(RecompCpu *cpu, uint32_t p_name, uint32_t p_mode, uint32_t p_size, uint32_t p_err) {
    steam_pump_wayland_keepalive();
    const char *raw_name = p_name ? (const char *)(cpu->mem + p_name) : "";
    const char *mode = p_mode ? (const char *)(cpu->mem + p_mode) : "rb";
    int for_write = (strchr(mode, 'w') != NULL || strchr(mode, 'a') != NULL || strchr(mode, '+') != NULL);

    char norm[512];
    steam_norm_rel(raw_name, norm, sizeof(norm));

    /* Find free slot */
    int slot_idx = -1;
    for (int i = 1; i < MAX_STEAM_FILES; ++i) {
        if (!g_sfiles[i].active) { slot_idx = i; break; }
    }
    if (slot_idx < 0) {
        fprintf(stderr, "[steam-vpk] ERROR: MAX_STEAM_FILES (%d) exhausted!\n", MAX_STEAM_FILES);
        write_steam_error(cpu, p_err, 1);
        return 0u;
    }

    /* Fast-path: for read-only VPK assets (outside mutable cfg/save dirs), check O(1) VPK hash table FIRST
     * to avoid tens of thousands of loose-disk opendir()/stat() syscalls during level loading. */
    int prefer_disk = for_write ||
        strncmp(norm, "mm/cfg/", 7) == 0 || strncmp(norm, "mm/save/", 8) == 0 ||
        strncmp(norm, "cfg/", 4) == 0 || strncmp(norm, "save/", 5) == 0;
    if (!prefer_disk) {
        vpk_ensure_loaded();
        const VpkEntry *ve = vpk_find(norm);
        if (ve) {
            SteamFileSlot *sf = &g_sfiles[slot_idx];
            memset(sf, 0, sizeof(*sf));
            sf->active = 1;
            sf->is_vpk = 1;
            sf->vpk = ve;
            sf->size = (uint32_t)ve->preload_len + ve->length;
            if (p_size) mem_w32(cpu, p_size, sf->size);
            write_steam_error(cpu, p_err, 0);
            return (uint32_t)slot_idx;
        }
    }

    /* Try loose file on disk */
    char host_path[1024];
    if (recomp_resolve_game_path(raw_name, host_path, sizeof(host_path), for_write) == 0) {
        const char *cmode = for_write ? (strchr(mode, 'a') ? "ab" : "wb") : "rb";
        FILE *fp = load_fopen(host_path, cmode);
        if (fp) {
            load_fseek(fp, 0, SEEK_END);
            long sz = ftell(fp);
            load_fseek(fp, 0, SEEK_SET);
            SteamFileSlot *sf = &g_sfiles[slot_idx];
            memset(sf, 0, sizeof(*sf));
            sf->active = 1;
            sf->is_vpk = 0;
            sf->fp = fp;
            sf->size = (sz > 0) ? (uint32_t)sz : 0u;
            if (p_size) mem_w32(cpu, p_size, sf->size);
            write_steam_error(cpu, p_err, 0);
            return (uint32_t)slot_idx;
        }
    }

    /* Fallback to VPK if prefer_disk didn't find a loose file */
    if (!for_write && prefer_disk) {
        vpk_ensure_loaded();
        const VpkEntry *ve = vpk_find(norm);
        if (ve) {
            SteamFileSlot *sf = &g_sfiles[slot_idx];
            memset(sf, 0, sizeof(*sf));
            sf->active = 1;
            sf->is_vpk = 1;
            sf->vpk = ve;
            sf->size = (uint32_t)ve->preload_len + ve->length;
            if (p_size) mem_w32(cpu, p_size, sf->size);
            write_steam_error(cpu, p_err, 0);
            return (uint32_t)slot_idx;
        }
    }

    write_steam_error(cpu, p_err, 1);
    return 0u;
}

static uint32_t steam_read_vpk(SteamFileSlot *sf, uint8_t *dst, uint32_t want) {
    const VpkEntry *ve = sf->vpk;
    if (!ve || sf->pos >= sf->size) return 0u;
    uint32_t avail = sf->size - sf->pos;
    if (want > avail) want = avail;
    uint32_t total = 0u;

    /* Preload portion */
    if (sf->pos < ve->preload_len) {
        uint32_t take = (uint32_t)ve->preload_len - sf->pos;
        if (take > want) take = want;
        if (ve->preload) memcpy(dst, ve->preload + sf->pos, take);
        sf->pos += take;
        dst += take;
        want -= take;
        total += take;
    }

    /* Archive body portion (using cached FILE* + 64KB stdio buffer + tracked file_pos
     * to avoid flushing stdio buffer on sequential reads -> huge PS4 HDD speedup!) */
    if (want > 0 && ve->length > 0) {
        VpkArchive *arch = &g_vpk_archives[ve->vpk_idx];
        uint64_t file_off = (uint64_t)ve->offset + (uint64_t)(sf->pos - ve->preload_len);
        FILE *f = NULL;
        uint64_t *cur_pos = NULL;
        int close_after = 0;
        if (ve->arch_idx == 0x7FFFu) {
            if (!arch->dir_fp) {
                arch->dir_fp = load_fopen(arch->dir_path, "rb");
                if (arch->dir_fp) setvbuf(arch->dir_fp, NULL, _IOFBF, 65536);
                arch->dir_pos = ~0ull;
            }
            f = arch->dir_fp;
            cur_pos = &arch->dir_pos;
            file_off += arch->data_offset;
        } else if (ve->arch_idx < VPK_MAX_SUBARCHIVES) {
            if (!arch->sub_fp[ve->arch_idx]) {
                char apath[640];
                snprintf(apath, sizeof(apath), "%s_%03u.vpk", arch->base_prefix, (unsigned)ve->arch_idx);
                arch->sub_fp[ve->arch_idx] = load_fopen(apath, "rb");
                if (arch->sub_fp[ve->arch_idx]) setvbuf(arch->sub_fp[ve->arch_idx], NULL, _IOFBF, 65536);
                arch->sub_pos[ve->arch_idx] = ~0ull;
            }
            f = arch->sub_fp[ve->arch_idx];
            cur_pos = &arch->sub_pos[ve->arch_idx];
        } else {
            char apath[640];
            snprintf(apath, sizeof(apath), "%s_%03u.vpk", arch->base_prefix, (unsigned)ve->arch_idx);
            f = load_fopen(apath, "rb");
            close_after = 1;
        }
        if (f) {
            int seek_ok = 1;
            if (!cur_pos || *cur_pos != file_off) {
                seek_ok = (load_fseek(f, (long)file_off, SEEK_SET) == 0);
                if (cur_pos) *cur_pos = seek_ok ? file_off : ~0ull;
            }
            if (seek_ok) {
                size_t got = load_fread(dst, 1, want, f, DM_LOAD_VPK_READ);
                if (cur_pos) *cur_pos = file_off + (uint64_t)got;
                sf->pos += (uint32_t)got;
                total += (uint32_t)got;
            }
            if (close_after) fclose(f);
        }
    }
    return total;
}

uint32_t recomp_dm_get_steam_interface(RecompCpu *cpu) {
    profile_steam_lock();
    vpk_ensure_loaded();
    if (!g_steam_obj_va) {
        g_steam_vtable_va = recomp_heap_alloc(cpu, DM_STEAM_VTABLE_SLOTS * 4u, 1);
        for (uint32_t i = 0; i < DM_STEAM_VTABLE_SLOTS; ++i) {
            mem_w32(cpu, g_steam_vtable_va + i * 4u,
                    RECOMP_COM_TRAMPOLINE_BASE + (DM_STEAM_VTABLE_BASE_IDX + i) * 4u);
        }
        g_steam_obj_va = recomp_heap_alloc(cpu, 16u, 1);
        mem_w32(cpu, g_steam_obj_va, g_steam_vtable_va);
    }
    uint32_t obj = g_steam_obj_va;
    pthread_mutex_unlock(&g_steam_mtx);
    return obj;
}

static uint32_t steam_stat_impl(RecompCpu *cpu, uint32_t p_name, uint32_t p_info, uint32_t p_err) {
    const char *raw = p_name ? (const char *)(cpu->mem + p_name) : "";
    char norm[512];
    steam_norm_rel(raw, norm, sizeof(norm));

    SteamFindEntry ent;
    memset(&ent, 0, sizeof(ent));
    const char *bn = strrchr(norm, '/');
    snprintf(ent.name, sizeof(ent.name), "%s", bn ? bn + 1 : norm);

    /* Check O(1) VPK hash table first for non-mutable paths to avoid loose-disk opendir() overhead */
    int prefer_disk =
        strncmp(norm, "mm/cfg/", 7) == 0 || strncmp(norm, "mm/save/", 8) == 0 ||
        strncmp(norm, "cfg/", 4) == 0 || strncmp(norm, "save/", 5) == 0;
    if (!prefer_disk) {
        vpk_ensure_loaded();
        const VpkEntry *ve = vpk_find(norm);
        if (ve) {
            ent.is_dir = 0;
            ent.size = (uint32_t)ve->preload_len + ve->length;
            ent.is_local = 1;
            write_elem_info(cpu, p_info, &ent);
            write_steam_error(cpu, p_err, 0);
            return 0u;
        }
    }
    char host_path[1024];
    struct stat st;
    if (recomp_resolve_game_path(raw, host_path, sizeof(host_path), 0) == 0 && stat(host_path, &st) == 0) {
        ent.is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        ent.size = (uint32_t)st.st_size;
        ent.is_local = 1;
        write_elem_info(cpu, p_info, &ent);
        write_steam_error(cpu, p_err, 0);
        return 0u;
    }
    if (prefer_disk) {
        vpk_ensure_loaded();
        const VpkEntry *ve = vpk_find(norm);
        if (ve) {
            ent.is_dir = 0;
            ent.size = (uint32_t)ve->preload_len + ve->length;
            ent.is_local = 1;
            write_elem_info(cpu, p_info, &ent);
            write_steam_error(cpu, p_err, 0);
            return 0u;
        }
    }
    write_steam_error(cpu, p_err, 1); /* eSteamErrorUnknown / not found (not 5=EOF/busy) */
    return 0xFFFFFFFFu;
}

void recomp_dm_vtable_dispatch(RecompCpu *cpu, uint32_t slot) {
    profile_steam_lock();

    switch (slot) {
    case 8: /* MountAppFilesystem(TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 0), 0);
        s_thiscall_ret(cpu, 1, 1u);
        break;
    case 9: /* UnmountAppFilesystem(TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 0), 0);
        s_thiscall_ret(cpu, 1, 1u);
        break;
    case 10: /* MountFilesystem(uAppId, szMountPath, TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 2), 0);
        s_thiscall_ret(cpu, 3, 1u);
        break;
    case 12: /* Stat(cszFileName, pInfo, TSteamError*) — 3 args */ {
        uint32_t rc = steam_stat_impl(cpu, s_arg32(cpu, 0), s_arg32(cpu, 1), s_arg32(cpu, 2));
        s_thiscall_ret(cpu, 3, rc);
        break;
    }
    case 16: /* OpenFileEx(cszFileName, cszMode, puSize, TSteamError*) — 4 args */ {
        uint32_t h = steam_open_impl(cpu, s_arg32(cpu, 0), s_arg32(cpu, 1), s_arg32(cpu, 2), s_arg32(cpu, 3));
        s_thiscall_ret(cpu, 4, h);
        break;
    }
    case 14: /* CloseFile(hFile, TSteamError*) */ {
        uint32_t h = s_arg32(cpu, 0), p_err = s_arg32(cpu, 1);
        if (h > 0 && h < MAX_STEAM_FILES && g_sfiles[h].active) {
            if (!g_sfiles[h].is_vpk && g_sfiles[h].fp) fclose(g_sfiles[h].fp);
            g_sfiles[h].active = 0;
        }
        write_steam_error(cpu, p_err, 0);
        s_thiscall_ret(cpu, 2, 0u);
        break;
    }
    case 22: /* ProcessCall(hCall, pProgress, TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 2), 0);
        s_thiscall_ret(cpu, 3, 1u);
        break;
    case 23: /* AbortCall(hCall, TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 1), 0);
        s_thiscall_ret(cpu, 2, 1u);
        break;
    case 26: /* FlushFile(hFile, TSteamError*) */ {
        uint32_t h = s_arg32(cpu, 0), p_err = s_arg32(cpu, 1);
        if (h > 0 && h < MAX_STEAM_FILES && g_sfiles[h].active && !g_sfiles[h].is_vpk && g_sfiles[h].fp) {
            fflush(g_sfiles[h].fp);
        }
        write_steam_error(cpu, p_err, 0);
        s_thiscall_ret(cpu, 2, 0u);
        break;
    }
    case 27: /* ReadFile(pBuf, uSize, uCount, hFile, TSteamError*) */ {
        uint32_t p_buf = s_arg32(cpu, 0), usize = s_arg32(cpu, 1), ucnt = s_arg32(cpu, 2);
        uint32_t h = s_arg32(cpu, 3), p_err = s_arg32(cpu, 4);
        uint32_t got_items = 0u;
        if (h > 0 && h < MAX_STEAM_FILES && g_sfiles[h].active && p_buf && usize > 0 && ucnt > 0) {
            SteamFileSlot *sf = &g_sfiles[h];
            uint32_t want = usize * ucnt;
            uint32_t got_bytes = 0u;
            if (sf->is_vpk) {
                got_bytes = steam_read_vpk(sf, cpu->mem + p_buf, want);
            } else if (sf->fp) {
                got_bytes = (uint32_t)load_fread(cpu->mem + p_buf, 1, want, sf->fp, DM_LOAD_STEAM_READ);
                sf->pos += got_bytes;
            }
            got_items = got_bytes / usize;
            write_steam_error(cpu, p_err, (got_bytes < want) ? 200 : 0); /* 200 = eSteamErrorEOF */
        } else {
            write_steam_error(cpu, p_err, 200);
        }
        s_thiscall_ret(cpu, 5, got_items);
        break;
    }
    case 28: /* WriteFile(pBuf, uSize, uCount, hFile, TSteamError*) */ {
        uint32_t p_buf = s_arg32(cpu, 0), usize = s_arg32(cpu, 1), ucnt = s_arg32(cpu, 2);
        uint32_t h = s_arg32(cpu, 3), p_err = s_arg32(cpu, 4);
        uint32_t wrote = 0u;
        if (h > 0 && h < MAX_STEAM_FILES && g_sfiles[h].active && !g_sfiles[h].is_vpk && g_sfiles[h].fp && p_buf) {
            wrote = (uint32_t)fwrite(cpu->mem + p_buf, usize, ucnt, g_sfiles[h].fp);
            g_sfiles[h].pos += wrote * usize;
            write_steam_error(cpu, p_err, 0);
        } else {
            write_steam_error(cpu, p_err, 1);
        }
        s_thiscall_ret(cpu, 5, wrote);
        break;
    }
    case 31: /* SeekFile(hFile, lOffset, eMethod, TSteamError*) */ {
        uint32_t h = s_arg32(cpu, 0), method = s_arg32(cpu, 2), p_err = s_arg32(cpu, 3);
        int32_t off = (int32_t)s_arg32(cpu, 1);
        uint32_t rc = 0xFFFFFFFFu;
        if (h > 0 && h < MAX_STEAM_FILES && g_sfiles[h].active) {
            SteamFileSlot *sf = &g_sfiles[h];
            int64_t np = 0;
            if (method == 0) np = (int64_t)off;
            else if (method == 1) np = (int64_t)sf->pos + (int64_t)off;
            else if (method == 2) np = (int64_t)sf->size + (int64_t)off;
            if (np < 0) np = 0;
            if ((uint64_t)np > sf->size) np = sf->size;
            sf->pos = (uint32_t)np;
            if (!sf->is_vpk && sf->fp) load_fseek(sf->fp, (long)sf->pos, SEEK_SET);
            rc = 0u;
            write_steam_error(cpu, p_err, 0);
        } else {
            write_steam_error(cpu, p_err, 1);
        }
        s_thiscall_ret(cpu, 4, rc);
        break;
    }
    case 32: /* TellFile(hFile, TSteamError*) */ {
        uint32_t h = s_arg32(cpu, 0), p_err = s_arg32(cpu, 1);
        uint32_t pos = (h > 0 && h < MAX_STEAM_FILES && g_sfiles[h].active) ? g_sfiles[h].pos : 0u;
        write_steam_error(cpu, p_err, 0);
        s_thiscall_ret(cpu, 2, pos);
        break;
    }
    case 34: /* FindFirst(cszPattern, eFilter, pFindInfo, TSteamError*) */ {
        uint32_t p_pat = s_arg32(cpu, 0), p_info = s_arg32(cpu, 2), p_err = s_arg32(cpu, 3);
        const char *raw_pat = p_pat ? (const char *)(cpu->mem + p_pat) : "";
        char norm[512];
        steam_norm_rel(raw_pat, norm, sizeof(norm));

        int slot_idx = -1;
        for (int i = 1; i < MAX_STEAM_FINDS; ++i) {
            if (!g_sfinds[i].active) { slot_idx = i; break; }
        }
        if (slot_idx < 0) {
            write_steam_error(cpu, p_err, 200);
            s_thiscall_ret(cpu, 4, 0u);
            break;
        }
        SteamFindSlot *sf = &g_sfinds[slot_idx];
        memset(sf, 0, sizeof(*sf));

        /* Split norm into dir_prefix + file_pat */
        char dir_prefix[512] = "";
        const char *file_pat = norm;
        const char *sl = strrchr(norm, '/');
        if (sl) {
            size_t dl = (size_t)(sl - norm);
            if (dl >= sizeof(dir_prefix)) dl = sizeof(dir_prefix) - 1;
            memcpy(dir_prefix, norm, dl);
            dir_prefix[dl] = '\0';
            file_pat = sl + 1;
        }
        size_t dplen = strlen(dir_prefix);

        /* 1. Scan loose directory on disk (case-insensitive on Linux via recomp_resolve_game_path) */
        char host_dir[1024];
        extern int recomp_resolve_game_path(const char *win_path, char *out, size_t out_sz, int for_write);
        if (dplen > 0) {
            recomp_resolve_game_path(dir_prefix, host_dir, sizeof(host_dir), 0);
        } else {
            const char *root = recomp_get_game_root();
            snprintf(host_dir, sizeof(host_dir), "%s", root ? root : ".");
        }
        DIR *d = opendir(host_dir);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
                if (!glob_match(file_pat, de->d_name)) continue;
                char fp[1280];
                snprintf(fp, sizeof(fp), "%s/%s", host_dir, de->d_name);
                struct stat st;
                if (stat(fp, &st) == 0) {
                    find_add_unique(sf, de->d_name, S_ISDIR(st.st_mode) ? 1 : 0, (uint32_t)st.st_size, 1);
                }
            }
            closedir(d);
        }

        /* 2. Scan VPK index */
        vpk_ensure_loaded();
        for (uint32_t i = 0; i < g_vpk_entry_count; ++i) {
            const char *ep = g_vpk_entries[i].path;
            const char *rest = ep;
            if (dplen > 0) {
                if (strncmp(ep, dir_prefix, dplen) != 0 || ep[dplen] != '/') continue;
                rest = ep + dplen + 1;
            }
            const char *next_sl = strchr(rest, '/');
            if (next_sl) {
                /* Subdirectory entry */
                char sub[256];
                size_t subl = (size_t)(next_sl - rest);
                if (subl > 255) subl = 255;
                memcpy(sub, rest, subl);
                sub[subl] = '\0';
                if (glob_match(file_pat, sub)) {
                    find_add_unique(sf, sub, 1, 0u, 1);
                }
            } else {
                if (glob_match(file_pat, rest)) {
                    find_add_unique(sf, rest, 0,
                                    (uint32_t)g_vpk_entries[i].preload_len + g_vpk_entries[i].length, 1);
                }
            }
        }

        if (sf->count > 0) {
            sf->active = 1;
            sf->cursor = 1;
            write_elem_info(cpu, p_info, &sf->items[0]);
            write_steam_error(cpu, p_err, 0);
            s_thiscall_ret(cpu, 4, (uint32_t)slot_idx);
        } else {
            free(sf->items);
            sf->items = NULL;
            write_steam_error(cpu, p_err, 200);
            s_thiscall_ret(cpu, 4, 0u);
        }
        break;
    }
    case 35: /* FindNext(hFind, pFindInfo, TSteamError*) */ {
        uint32_t h = s_arg32(cpu, 0), p_info = s_arg32(cpu, 1), p_err = s_arg32(cpu, 2);
        if (h > 0 && h < MAX_STEAM_FINDS && g_sfinds[h].active && g_sfinds[h].cursor < g_sfinds[h].count) {
            write_elem_info(cpu, p_info, &g_sfinds[h].items[g_sfinds[h].cursor++]);
            write_steam_error(cpu, p_err, 0);
            s_thiscall_ret(cpu, 3, 0u);
        } else {
            write_steam_error(cpu, p_err, 200);
            s_thiscall_ret(cpu, 3, 0xFFFFFFFFu);
        }
        break;
    }
    case 36: /* FindClose(hFind, TSteamError*) */ {
        uint32_t h = s_arg32(cpu, 0), p_err = s_arg32(cpu, 1);
        if (h > 0 && h < MAX_STEAM_FINDS && g_sfinds[h].active) {
            free(g_sfinds[h].items);
            memset(&g_sfinds[h], 0, sizeof(g_sfinds[h]));
        }
        write_steam_error(cpu, p_err, 0);
        s_thiscall_ret(cpu, 2, 0u);
        break;
    }
    case 37: /* GetLocalFileCopy(cszName, TSteamError*) */
    case 38: /* IsFileImmediatelyAvailable(cszName, TSteamError*) */ {
        write_steam_error(cpu, s_arg32(cpu, 1), 0);
        s_thiscall_ret(cpu, 2, 1u);
        break;
    }
    case 39: /* Stat / OpenFile(cszName, pInfo, TSteamError*) */ {
        uint32_t rc = steam_stat_impl(cpu, s_arg32(cpu, 0), s_arg32(cpu, 1), s_arg32(cpu, 2));
        s_thiscall_ret(cpu, 3, rc);
        break;
    }
    case 43: /* HintResourceNeed(cszMasterList, TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 1), 0);
        s_thiscall_ret(cpu, 2, 1u);
        break;
    case 46: /* Startup(uUsingMask, TSteamError*) */
        vpk_ensure_loaded();
        write_steam_error(cpu, s_arg32(cpu, 1), 0);
        s_thiscall_ret(cpu, 2, 1u);
        break;
    case 47: /* Cleanup(TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 0), 0);
        s_thiscall_ret(cpu, 1, 1u);
        break;
    case 51: /* IsLoggedIn(pbIsLoggedIn, TSteamError*) */ {
        uint32_t p_logged = s_arg32(cpu, 0), p_err = s_arg32(cpu, 1);
        if (p_logged) mem_w32(cpu, p_logged, 1u); /* logged in -> proceed to MountAppFilesystem */
        write_steam_error(cpu, p_err, 0);
        s_thiscall_ret(cpu, 2, 1u);
        break;
    }
    case 74: /* IsAppSubscribed(uAppId, pbIsSubscribed, pbIsPending, TSteamError*) */ {
        uint32_t p_sub = s_arg32(cpu, 1), p_pend = s_arg32(cpu, 2), p_err = s_arg32(cpu, 3);
        if (p_sub) mem_w32(cpu, p_sub, 1u);
        if (p_pend) mem_w32(cpu, p_pend, 0u);
        write_steam_error(cpu, p_err, 0);
        s_thiscall_ret(cpu, 4, 1u);
        break;
    }
    case 79: /* FindApp(uAppId, pApp, TSteamError*) -> actually 2 args (uAppId, pApp) at line 60814/60817 */ {
        /* Zero out pApp so uNumDependencies == 0 */
        uint32_t p_app = s_arg32(cpu, 1);
        if (p_app) memset(cpu->mem + p_app, 0, 64);
        s_thiscall_ret(cpu, 2, 1u);
        break;
    }
    case 86: /* EnumerateAppDependency(uAppId, uIndex, pDep, TSteamError*) */
        write_steam_error(cpu, s_arg32(cpu, 3), 0);
        s_thiscall_ret(cpu, 4, 0u);
        break;
    case 122: /* SetMiniDumpComment / Log(const char *cszComment) */
        s_thiscall_ret(cpu, 1, 1u);
        break;
    default:
        fprintf(stderr, "[steam-vpk] UNHANDLED ISteamInterface slot %u (+0x%03x)\n", slot, slot * 4u);
        s_thiscall_ret(cpu, 0, 0u);
        break;
    }

    pthread_mutex_unlock(&g_steam_mtx);
}

/* Flat C exports from Steam.dll (cdecl: caller cleans stack, identical args to ISteamInterface methods) */
int recomp_dm_steam_c_export(RecompCpu *cpu, const char *name) {
    uint32_t slot = 0xFFFFFFFFu;
    if      (strcmp(name, "SteamMountAppFilesystem") == 0)       slot = 8;
    else if (strcmp(name, "SteamUnmountAppFilesystem") == 0)     slot = 9;
    else if (strcmp(name, "SteamMountFilesystem") == 0)          slot = 10;
    else if (strcmp(name, "SteamStat") == 0)                     slot = 12;
    else if (strcmp(name, "SteamCloseFile") == 0)                slot = 14;
    else if (strcmp(name, "SteamOpenFileEx") == 0)               slot = 16;
    else if (strcmp(name, "SteamProcessCall") == 0)              slot = 22;
    else if (strcmp(name, "SteamAbortCall") == 0)                slot = 23;
    else if (strcmp(name, "SteamFlushFile") == 0)                slot = 26;
    else if (strcmp(name, "SteamReadFile") == 0)                 slot = 27;
    else if (strcmp(name, "SteamWriteFile") == 0)                slot = 28;
    else if (strcmp(name, "SteamSeekFile") == 0)                 slot = 31;
    else if (strcmp(name, "SteamTellFile") == 0)                 slot = 32;
    else if (strcmp(name, "SteamFindFirst") == 0)                slot = 34;
    else if (strcmp(name, "SteamFindNext") == 0)                 slot = 35;
    else if (strcmp(name, "SteamFindClose") == 0)                slot = 36;
    else if (strcmp(name, "SteamGetLocalFileCopy") == 0)         slot = 37;
    else if (strcmp(name, "SteamIsFileImmediatelyAvailable") == 0) slot = 38;
    else if (strcmp(name, "SteamOpenFile") == 0) {
        /* cdecl SteamOpenFile(name, mode, pErr) -> 3 args */
        profile_steam_lock();
        uint32_t h = steam_open_impl(cpu, s_arg32(cpu, 0), s_arg32(cpu, 1), 0u, s_arg32(cpu, 2));
        pthread_mutex_unlock(&g_steam_mtx);
        cpu->eax = h;
        cpu->esp += 4u;
        return 1;
    }
    if (slot == 0xFFFFFFFFu) return 0;

    /* Save esp because vtable_dispatch pops stdcall/thiscall args, while flat Steam* exports are cdecl! */
    uint32_t saved_esp = cpu->esp;
    recomp_dm_vtable_dispatch(cpu, slot);
    cpu->esp = saved_esp + 4u;
    return 1;
}
