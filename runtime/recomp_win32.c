#include "dm_ui_state.h"
#include "recomp_import_handlers.h"
#include "recomp_cpu.h"
#include "dm_load_profile.h"
#include "recomp_hal.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern const char *recomp_import_dll(uint32_t idx);
extern const char *recomp_import_name(uint32_t idx);
extern int recomp_register_dynamic_import(const char *dll, const char *name);

/* External COM entry points (implemented in recomp_com.c) */
extern uint32_t recomp_ddraw_enumerate_a(RecompCpu *cpu, uint32_t cb, uint32_t ctx);
extern uint32_t recomp_ddraw_enumerate_ex_a(RecompCpu *cpu, uint32_t cb, uint32_t ctx, uint32_t flags);
extern uint32_t recomp_ddraw_create_ex(RecompCpu *cpu, uint32_t guid, uint32_t ppdd, uint32_t iid, uint32_t unk);
extern uint32_t recomp_dinput_create_ex(RecompCpu *cpu, uint32_t hinst, uint32_t ver, uint32_t riid, uint32_t ppdi, uint32_t unk);
extern uint32_t recomp_co_create_instance(RecompCpu *cpu, uint32_t clsid, uint32_t unk, uint32_t ctx, uint32_t riid, uint32_t ppv);
extern uint32_t recomp_dsound_create(RecompCpu *cpu, uint32_t lpcGuid, uint32_t ppDS, uint32_t pUnkOuter);
extern uint32_t recomp_audiere_open_device(RecompCpu *cpu, uint32_t name, uint32_t params);
extern uint32_t recomp_audiere_open_sample_source(RecompCpu *cpu, uint32_t filename, uint32_t fmt);
extern uint32_t recomp_audiere_open_sound(RecompCpu *cpu, uint32_t dev, uint32_t src, uint32_t streaming);

static int profiled_seek(FILE *f, off_t off, int whence) {
    DmLoadSpan t=dm_load_begin(); int r=fseeko(f,off,whence);
    dm_load_end(DM_LOAD_SEEK,t,0); return r;
}

static inline uint32_t arg32(const RecompCpu *cpu, int idx) {
    return mem_r32(cpu, cpu->esp + 4u + (uint32_t)idx * 4u);
}
static inline void stdcall_ret(RecompCpu *cpu, int nargs, uint32_t ret_val) {
    cpu->eax = ret_val;
    cpu->esp += 4u + (uint32_t)nargs * 4u;
}

static __thread uint32_t g_last_error = 0;
static uint32_t g_cmdline_va = 0;
static uint32_t g_env_a_va = 0;
static uint32_t g_env_w_va = 0;
static char     g_game_root[512] = "extracted/game";
static char     g_cur_dir[512] = "C:\\DarkMessiah";

void recomp_set_game_root(const char *root) {
    if (root && root[0]) {
        snprintf(g_game_root, sizeof(g_game_root), "%s", root);
    }
}

const char *recomp_get_game_root(void) {
    return g_game_root;
}

/* --------------------------------------------------------------------------
 * Case-insensitive path resolution inside g_game_root
 * -------------------------------------------------------------------------- */
static int resolve_game_path_inner(const char *win_path, char *out, size_t out_sz, int for_write);
int recomp_resolve_game_path(const char *win_path, char *out, size_t out_sz, int for_write) {
    DmLoadSpan t=dm_load_begin();
    int r=resolve_game_path_inner(win_path,out,out_sz,for_write);
    dm_load_end(DM_LOAD_PATH,t,0); return r;
}
static int resolve_game_path_inner(const char *win_path, char *out, size_t out_sz, int for_write) {
    char rel[512];
    const char *p = win_path;
    /* Strip drive prefix like C:\StarCraft II\ or .\ */
    if (p[0] && p[1] == ':') {
        p += 2;
        if (*p == '\\' || *p == '/') p++;
        if (strncasecmp(p, "DarkMessiah\\", 12) == 0 || strncasecmp(p, "DarkMessiah/", 12) == 0) {
            p += 12;
        } else if (strcasecmp(p, "DarkMessiah") == 0) {
            p += 11;
        } else if (strncasecmp(p, "StarCraft\\", 10) == 0 || strncasecmp(p, "StarCraft/", 10) == 0) {
            p += 10;
        } else if (strcasecmp(p, "StarCraft") == 0) {
            p += 9;
        }
    }
    while (*p == '.' && (p[1] == '\\' || p[1] == '/')) p += 2;
    while (*p == '\\' || *p == '/') p++;

    size_t ri = 0;
    for (; *p && ri + 1 < sizeof(rel); ++p) {
        rel[ri++] = (*p == '\\') ? '/' : *p;
    }
    rel[ri] = '\0';

    /* Walk each component case-insensitively under root */
    const char *root = g_game_root;
#ifdef __PS4__
    if (strncmp(g_game_root, "/app0", 5) == 0) {
        if (for_write) {
            mkdir("/data/darkmessiah", 0777);
            mkdir("/data/darkmessiah/save", 0777);
            mkdir("/data/starcraft/maps", 0777);
            root = "/data/starcraft";
        } else {
            char probe_rw[1024];
            struct stat st;
            snprintf(probe_rw, sizeof(probe_rw), "/data/starcraft/%s", rel);
            if (stat(probe_rw, &st) == 0 && !S_ISDIR(st.st_mode)) {
                snprintf(out, out_sz, "%s", probe_rw);
                return 0;
            }
        }
    }
#endif
    /* Negative cache for read-only missing loose files (outside mutable save/cfg dirs)
     * to avoid thousands of redundant stat()/opendir() HDD syscalls during PS4 map loading. */
    static uint64_t g_neg_hash[4096];
    static int      g_neg_len[4096];
    int neg_eligible = (!for_write && rel[0] &&
                        strncasecmp(rel, "mm/save", 7) != 0 && strncasecmp(rel, "save", 4) != 0 &&
                        strncasecmp(rel, "mm/cfg", 6) != 0 && strncasecmp(rel, "cfg", 3) != 0 &&
                        strstr(rel, "SAVE") == NULL && strstr(rel, "save") == NULL);
    uint64_t neg_h = 0;
    uint32_t neg_slot = 0;
    if (neg_eligible) {
        neg_h = 14695981039346656037ull;
        for (size_t i = 0; i < ri; ++i) {
            uint8_t c = (uint8_t)tolower((unsigned char)rel[i]);
            neg_h ^= c;
            neg_h *= 1099511628211ull;
        }
        if (neg_h == 0) neg_h = 1;
        neg_slot = (uint32_t)(neg_h & 4095u);
        if (g_neg_hash[neg_slot] == neg_h && g_neg_len[neg_slot] == (int)ri) {
            snprintf(out, out_sz, "%s/%s", root, rel);
            return -1;
        }
    }
    /* Fast-path: check exact case direct path via stat() before walking directories with opendir() */
    if (rel[0]) {
        struct stat st_fast;
        snprintf(out, out_sz, "%s/%s", root, rel);
        if (stat(out, &st_fast) == 0) {
            return 0;
        }
    }
    snprintf(out, out_sz, "%s", root);
    char *tok_save = NULL;
    char rel_copy[512];
    snprintf(rel_copy, sizeof(rel_copy), "%s", rel);
    char *comp = strtok_r(rel_copy, "/", &tok_save);
    while (comp) {
        if (strcmp(comp, ".") == 0) {
            comp = strtok_r(NULL, "/", &tok_save);
            continue;
        }
        size_t cur = strlen(out);
        if (cur + 1 + strlen(comp) < out_sz) {
            struct stat st_comp;
            out[cur] = '/';
            strcpy(out + cur + 1, comp);
            if (stat(out, &st_comp) == 0) {
                comp = strtok_r(NULL, "/", &tok_save);
                continue;
            }
            out[cur] = '\0';
        }
        DIR *d = opendir(out);
        int found = 0;
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (strcasecmp(ent->d_name, comp) == 0) {
                    snprintf(out + cur, out_sz - cur, "/%s", ent->d_name);
                    found = 1;
                    break;
                }
            }
            closedir(d);
        }
        if (!found) {
            snprintf(out + cur, out_sz - cur, "/%s", comp);
            if (!for_write) {
                /* Parent component does not exist on disk — no child can exist; append rest and exit */
                const char *rest = strtok_r(NULL, "", &tok_save);
                if (rest && *rest) {
                    size_t c2 = strlen(out);
                    snprintf(out + c2, out_sz - c2, "/%s", rest);
                }
                if (neg_eligible) {
                    g_neg_hash[neg_slot] = neg_h;
                    g_neg_len[neg_slot] = (int)ri;
                }
                return -1;
            }
        }
        comp = strtok_r(NULL, "/", &tok_save);
    }
    return 0;
}

/* File handle table: handles 0x30000001.. */
#define MAX_OPEN_FILES 128
#define FILE_HANDLE_BASE 0x30000001u
typedef struct OpenFile {
    FILE    *fp;
    uint8_t *mem;
    size_t   size;
    size_t   pos;
} OpenFile;
static OpenFile g_files[MAX_OPEN_FILES];
static pthread_mutex_t g_files_mtx = PTHREAD_MUTEX_INITIALIZER;
void recomp_files_lock(void) { pthread_mutex_lock(&g_files_mtx); }
void recomp_files_unlock(void) { pthread_mutex_unlock(&g_files_mtx); }

static uint32_t alloc_file_handle(FILE *fp) {
    pthread_mutex_lock(&g_files_mtx);
    for (uint32_t i = 0; i < MAX_OPEN_FILES; ++i) {
        if (!g_files[i].fp && !g_files[i].mem) {
            g_files[i].fp = fp;
            g_files[i].mem = NULL;
            g_files[i].size = 0;
            g_files[i].pos = 0;
            pthread_mutex_unlock(&g_files_mtx);
            return FILE_HANDLE_BASE + i;
        }
    }
    pthread_mutex_unlock(&g_files_mtx);
    return 0xFFFFFFFFu;
}
static uint32_t alloc_mem_file_handle(uint8_t *buf, size_t size) {
    pthread_mutex_lock(&g_files_mtx);
    for (uint32_t i = 0; i < MAX_OPEN_FILES; ++i) {
        if (!g_files[i].fp && !g_files[i].mem) {
            g_files[i].fp = NULL;
            g_files[i].mem = buf;
            g_files[i].size = size;
            g_files[i].pos = 0;
            pthread_mutex_unlock(&g_files_mtx);
            return FILE_HANDLE_BASE + i;
        }
    }
    pthread_mutex_unlock(&g_files_mtx);
    return 0xFFFFFFFFu;
}
static OpenFile *get_open_file(uint32_t h) {
    if (h >= FILE_HANDLE_BASE && h < FILE_HANDLE_BASE + MAX_OPEN_FILES) {
        OpenFile *of = &g_files[h - FILE_HANDLE_BASE];
        if (of->fp || of->mem) return of;
    }
    return NULL;
}
FILE *recomp_get_file_by_handle(uint32_t h) {
    OpenFile *of = get_open_file(h);
    return of ? of->fp : NULL;
}
extern int recomp_win32_sc_dispatch(RecompCpu *cpu, const char *dll, const char *name);

/* Pad 640x480 paletted TGA (box01.tga) to centered 854x480 for 16:9 widescreen */
static uint8_t *try_pad_splash_tga_16_9(FILE *fp, size_t *out_size) {
    if (fseek(fp, 0, SEEK_END) != 0) return NULL;
    long fsz = ftell(fp);
    if (fsz < 18 + 768 + 640 * 480) { fseek(fp, 0, SEEK_SET); return NULL; }
    fseek(fp, 0, SEEK_SET);
    uint8_t *raw = (uint8_t *)malloc((size_t)fsz);
    if (!raw) return NULL;
    if (fread(raw, 1, (size_t)fsz, fp) != (size_t)fsz) {
        free(raw);
        fseek(fp, 0, SEEK_SET);
        return NULL;
    }
    uint16_t w = (uint16_t)(raw[12] | (raw[13] << 8));
    uint16_t h = (uint16_t)(raw[14] | (raw[15] << 8));
    if (raw[0] != 0 || raw[1] != 1 || raw[2] != 1 || raw[7] != 24 || raw[16] != 8 || w != 640 || h != 480) {
        free(raw);
        fseek(fp, 0, SEEK_SET);
        return NULL;
    }
    const size_t new_w = 854, new_h = 480, x_off = (new_w - 640) / 2;
    const size_t hdr_pal = 18 + 256 * 3;
    const size_t new_sz = hdr_pal + new_w * new_h;
    uint8_t *dst = (uint8_t *)calloc(1, new_sz);
    if (!dst) { free(raw); fseek(fp, 0, SEEK_SET); return NULL; }
    memcpy(dst, raw, hdr_pal);
    dst[12] = (uint8_t)(new_w & 0xFF);
    dst[13] = (uint8_t)((new_w >> 8) & 0xFF);
    for (size_t y = 0; y < new_h; ++y) {
        memcpy(dst + hdr_pal + y * new_w + x_off, raw + hdr_pal + y * 640, 640);
    }
    free(raw);
    *out_size = new_sz;
    return dst;
}

/* FindFirstFile handle table: 0x31000001.. */
#define MAX_FIND_HANDLES 32
#define FIND_HANDLE_BASE 0x31000001u
typedef struct FindState {
    DIR *dir;
    char pattern[128];
    char dir_path[1024];
} FindState;
static FindState g_finds[MAX_FIND_HANDLES];

static void fill_find_data(RecompCpu *cpu, uint32_t data_va, const char *dir_path, const char *fname) {
    if (!data_va) return;
    memset(cpu->mem + data_va, 0, 320);
    uint32_t attrs = 0x80u; /* FILE_ATTRIBUTE_NORMAL */
    uint64_t ftime = 132000000000000000ULL;
    uint64_t fsize = 0;
    char full[1400];
    snprintf(full, sizeof(full), "%s/%s", dir_path, fname);
    struct stat st;
    if (stat(full, &st) == 0) {
        if (S_ISDIR(st.st_mode)) attrs = 0x10u; /* FILE_ATTRIBUTE_DIRECTORY */
        fsize = (uint64_t)st.st_size;
        ftime = ((uint64_t)st.st_mtime + 11644473600ULL) * 10000000ULL;
    }
    mem_w32(cpu, data_va + 0, attrs);
    mem_w32(cpu, data_va + 4, (uint32_t)(ftime & 0xFFFFFFFFu));
    mem_w32(cpu, data_va + 8, (uint32_t)(ftime >> 32));
    mem_w32(cpu, data_va + 12, (uint32_t)(ftime & 0xFFFFFFFFu));
    mem_w32(cpu, data_va + 16, (uint32_t)(ftime >> 32));
    mem_w32(cpu, data_va + 20, (uint32_t)(ftime & 0xFFFFFFFFu));
    mem_w32(cpu, data_va + 24, (uint32_t)(ftime >> 32));
    mem_w32(cpu, data_va + 28, (uint32_t)(fsize >> 32));
    mem_w32(cpu, data_va + 32, (uint32_t)(fsize & 0xFFFFFFFFu));
    snprintf((char *)(cpu->mem + data_va + 44), 260, "%s", fname);
}

static int wildcard_match(const char *pat, const char *str) {
    while (*pat) {
        if (*pat == '*') {
            pat++;
            if (!*pat) return 1;
            while (*str) {
                if (wildcard_match(pat, str)) return 1;
                str++;
            }
            return 0;
        } else if (*pat == '?' || tolower((unsigned char)*pat) == tolower((unsigned char)*str)) {
            if (!*str) return 0;
            pat++;
            str++;
        } else {
            return 0;
        }
    }
    return *str == '\0';
}

/* Dynamic DLL handle table: 0x40000001.. */
#define MAX_DLL_HANDLES 32
#define DLL_HANDLE_BASE 0x40000001u
static char g_dll_names[MAX_DLL_HANDLES][64];
static uint32_t g_dll_count = 0;

/* Registered window proc */
static uint32_t g_wndproc_va = 0;
static uint32_t g_hwnd = 0x50000001u;
static uint32_t g_peek_count = 0;

/* Windows VK <-> PS/2 Set-1 scancode mapping for Source Engine MapKey(lParam) */
static uint32_t vk_to_ps2_scancode(uint32_t vk, uint32_t *out_ext) {
    uint32_t sc = 0, ext = 0;
    switch (vk) {
        case 0x1B: sc = 0x01; break; /* ESC */
        case '1': sc = 0x02; break; case '2': sc = 0x03; break; case '3': sc = 0x04; break;
        case '4': sc = 0x05; break; case '5': sc = 0x06; break; case '6': sc = 0x07; break;
        case '7': sc = 0x08; break; case '8': sc = 0x09; break; case '9': sc = 0x0A; break;
        case '0': sc = 0x0B; break;
        case 0x08: sc = 0x0E; break; /* BACKSPACE */
        case 0x09: sc = 0x0F; break; /* TAB */
        case 'Q': sc = 0x10; break; case 'W': sc = 0x11; break; case 'E': sc = 0x12; break;
        case 'R': sc = 0x13; break; case 'T': sc = 0x14; break; case 'Y': sc = 0x15; break;
        case 'U': sc = 0x16; break; case 'I': sc = 0x17; break; case 'O': sc = 0x18; break;
        case 'P': sc = 0x19; break;
        case 0x0D: sc = 0x1C; break; /* RETURN */
        case 0x11: sc = 0x1D; break; /* CTRL */
        case 'A': sc = 0x1E; break; case 'S': sc = 0x1F; break; case 'D': sc = 0x20; break;
        case 'F': sc = 0x21; break; case 'G': sc = 0x22; break; case 'H': sc = 0x23; break;
        case 'J': sc = 0x24; break; case 'K': sc = 0x25; break; case 'L': sc = 0x26; break;
        case 0xC0: sc = 0x29; break; /* GRAVE / TILDE */
        case 0x10: sc = 0x2A; break; /* SHIFT */
        case 'Z': sc = 0x2C; break; case 'X': sc = 0x2D; break; case 'C': sc = 0x2E; break;
        case 'V': sc = 0x2F; break; case 'B': sc = 0x30; break; case 'N': sc = 0x31; break;
        case 'M': sc = 0x32; break;
        case 0x12: sc = 0x38; break; /* ALT */
        case 0x20: sc = 0x39; break; /* SPACE */
        case 0x70: sc = 0x3B; break; case 0x71: sc = 0x3C; break; case 0x72: sc = 0x3D; break;
        case 0x73: sc = 0x3E; break; case 0x74: sc = 0x3F; break; case 0x75: sc = 0x40; break;
        case 0x76: sc = 0x41; break; case 0x77: sc = 0x42; break; case 0x78: sc = 0x43; break;
        case 0x79: sc = 0x44; break; case 0x7A: sc = 0x57; break; case 0x7B: sc = 0x58; break;
        case 0x26: sc = 0x48; ext = 1; break; /* UP */
        case 0x25: sc = 0x4B; ext = 1; break; /* LEFT */
        case 0x27: sc = 0x4D; ext = 1; break; /* RIGHT */
        case 0x28: sc = 0x50; ext = 1; break; /* DOWN */
        default: sc = 0; break;
    }
    if (out_ext) *out_ext = ext;
    return sc;
}

static uint32_t vk_to_ps2_lparam(uint32_t vk, int down) {
    uint32_t ext = 0;
    uint32_t sc = vk_to_ps2_scancode(vk, &ext);
    uint32_t lp = 1u | (sc << 16) | (ext << 24);
    if (!down) lp |= 0xC0000000u;
    return lp;
}

uint32_t recomp_map_virtual_key(uint32_t code, uint32_t map_type) {
    if (map_type == 0u || map_type == 4u) { /* MAPVK_VK_TO_VSC / EX */
        return vk_to_ps2_scancode(code, NULL);
    }
    if (map_type == 1u || map_type == 3u) { /* MAPVK_VSC_TO_VK / EX */
        for (uint32_t vk = 1; vk < 256; ++vk) {
            if (vk_to_ps2_scancode(vk, NULL) == (code & 0xFFu)) return vk;
        }
        return 0u;
    }
    if (map_type == 2u) { /* MAPVK_VK_TO_CHAR */
        if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9') || code == ' ') return code;
        return 0u;
    }
    return code;
}

/* Real Win32 message queue for PostMessageA / PeekMessageA / GetMessageA */
typedef struct WinMsg {
    uint32_t hwnd;
    uint32_t msg;
    uint32_t wp;
    uint32_t lp;
} WinMsg;
#define WIN_MSG_Q_SIZE 256
static WinMsg g_msg_q[WIN_MSG_Q_SIZE];
static uint32_t g_msg_head = 0, g_msg_tail = 0;

uint32_t recomp_get_wndproc(void) { return g_wndproc_va; }
uint32_t recomp_get_hwnd(void) { return g_hwnd; }

static pthread_mutex_t g_msg_mtx = PTHREAD_MUTEX_INITIALIZER;

void recomp_post_win32_msg(uint32_t hwnd, uint32_t msg, uint32_t wp, uint32_t lp) {
    pthread_mutex_lock(&g_msg_mtx);
    if (msg == 0x0200u && g_msg_head != g_msg_tail) {
        uint32_t prev = (g_msg_tail + WIN_MSG_Q_SIZE - 1u) % WIN_MSG_Q_SIZE;
        if (g_msg_q[prev].msg == 0x0200u) {
            g_msg_q[prev].wp = wp;
            g_msg_q[prev].lp = lp;
            pthread_mutex_unlock(&g_msg_mtx);
            return;
        }
    }
    uint32_t next = (g_msg_tail + 1u) % WIN_MSG_Q_SIZE;
    if (next == g_msg_head) { pthread_mutex_unlock(&g_msg_mtx); return; }
    g_msg_q[g_msg_tail].hwnd = hwnd ? hwnd : g_hwnd;
    g_msg_q[g_msg_tail].msg = msg;
    g_msg_q[g_msg_tail].wp = wp;
    g_msg_q[g_msg_tail].lp = lp;
    g_msg_tail = next;
    pthread_mutex_unlock(&g_msg_mtx);
}

static int pop_win32_msg(WinMsg *out, int remove) {
    pthread_mutex_lock(&g_msg_mtx);
    if (g_msg_head == g_msg_tail) { pthread_mutex_unlock(&g_msg_mtx); return 0; }
    *out = g_msg_q[g_msg_head];
    if (remove) g_msg_head = (g_msg_head + 1u) % WIN_MSG_Q_SIZE;
    pthread_mutex_unlock(&g_msg_mtx);
    return 1;
}

static void ensure_process_strings(RecompCpu *cpu) {
    if (g_cmdline_va == 0) {
#ifdef __PS4__
        const char *cmd = "\"C:\\DarkMessiah\\mm.exe\" -game mm -sw -w 1280 -h 720 +mat_disable_bloom 1 +mat_colorcorrection 0 +r_shadowrendertotexture 0 +r_waterforceexpensive 0 +r_waterforcereflectentities 0 +r_drawdetailprops 0 +r_rootlod 1 +cl_ragdoll_collide 0 +dsp_slow_cpu 1 +dsp_enhance_stereo 0 +snd_pitchquality 0";
#else
        const char *env_cmd = getenv("DM_CMD");
        const char *cmd = env_cmd ? env_cmd
            : (getenv("DM_NOVID")
                ? "\"C:\\DarkMessiah\\mm.exe\" -game mm -sw -w 1280 -h 720 -novid"
                : "\"C:\\DarkMessiah\\mm.exe\" -game mm -sw -w 1280 -h 720");
#endif
        g_cmdline_va = recomp_heap_alloc(cpu, (uint32_t)strlen(cmd) + 1u, 1);
        memcpy(cpu->mem + g_cmdline_va, cmd, strlen(cmd) + 1u);
    }
    if (g_env_a_va == 0) {
        const char env[] = "PATH=C:\\DarkMessiah\\bin;C:\\DarkMessiah\0\0";
        g_env_a_va = recomp_heap_alloc(cpu, (uint32_t)sizeof(env), 1);
        memcpy(cpu->mem + g_env_a_va, env, sizeof(env));
    }
    if (g_env_w_va == 0) {
        const char env[] = "PATH=C:\\DarkMessiah\\bin;C:\\DarkMessiah";
        g_env_w_va = recomp_heap_alloc(cpu, (uint32_t)(sizeof(env) + 2) * 2u, 1);
        for (size_t i = 0; i < sizeof(env); ++i) {
            mem_w16(cpu, g_env_w_va + (uint32_t)i * 2u, (uint16_t)(uint8_t)env[i]);
        }
    }
}

/* O(1) fast-path tag table for hot Win32 imports (eliminates ~75% strcmp() CPU overhead) */
enum {
    FAST_UNKNOWN = 0, FAST_SLOW = 1,
    FAST_ENTER_CS, FAST_LEAVE_CS,
    FAST_INTERLOCKED_INC, FAST_INTERLOCKED_DEC, FAST_INTERLOCKED_XCHG,
    FAST_INTERLOCKED_CMPXCHG, FAST_INTERLOCKED_XADD,
    FAST_TLS_GET, FAST_TLS_SET, FAST_FLS_GET, FAST_FLS_SET,
    FAST_GET_TID, FAST_GET_TICK, FAST_QPC, FAST_QPF,
    FAST_GET_LAST_ERR, FAST_SET_LAST_ERR,
    FAST_HEAP_ALLOC, FAST_HEAP_FREE, FAST_HEAP_REALLOC, FAST_HEAP_SIZE
};
#define MAX_FAST_IMPORTS 16384u
static uint8_t g_fast_import_tag[MAX_FAST_IMPORTS];

extern void recomp_enter_critical_section(RecompCpu *cpu);
extern void recomp_leave_critical_section(RecompCpu *cpu);
extern uint32_t recomp_sc_tls_get(uint32_t idx);
extern uint32_t recomp_sc_tls_set(uint32_t idx, uint32_t val);
extern uint32_t recomp_dm_fls_get(uint32_t idx);
extern uint32_t recomp_dm_fls_set(uint32_t idx, uint32_t val);
extern __thread uint32_t g_recomp_tid_override;

/* Resolve these tiny, frequent CRT support imports once at load time. Keep
 * the same TLS/error state and stdcall behavior as the generic dispatcher. */
static void hot_tls_get(RecompCpu *cpu) {
    stdcall_ret(cpu, 1, recomp_sc_tls_get(arg32(cpu, 0)));
}
static void hot_tls_set(RecompCpu *cpu) {
    stdcall_ret(cpu, 2, recomp_sc_tls_set(arg32(cpu, 0), arg32(cpu, 1)));
}
static void hot_fls_get(RecompCpu *cpu) {
    stdcall_ret(cpu, 1, recomp_dm_fls_get(arg32(cpu, 0)));
}
static void hot_fls_set(RecompCpu *cpu) {
    stdcall_ret(cpu, 2, recomp_dm_fls_set(arg32(cpu, 0), arg32(cpu, 1)));
}
static void hot_get_last_error(RecompCpu *cpu) {
    stdcall_ret(cpu, 0, g_last_error);
}
static void hot_set_last_error(RecompCpu *cpu) {
    g_last_error = arg32(cpu, 0);
    stdcall_ret(cpu, 1, 0);
}
RecompFn recomp_win32_resolve_hot_import(const char *dll, const char *name) {
    if (!dll || !name || strcasecmp(dll, "kernel32.dll") != 0) return NULL;
    if (strcmp(name, "TlsGetValue") == 0) return hot_tls_get;
    if (strcmp(name, "TlsSetValue") == 0) return hot_tls_set;
    if (strcmp(name, "FlsGetValue") == 0) return hot_fls_get;
    if (strcmp(name, "FlsSetValue") == 0) return hot_fls_set;
    if (strcmp(name, "GetLastError") == 0) return hot_get_last_error;
    if (strcmp(name, "SetLastError") == 0) return hot_set_last_error;
    return NULL;
}

/* The CRT getter saves/restores last error around TLS/FLS access. These exact
 * handlers leave it unchanged. Validate every IAT target before eliding them;
 * an unresolved/replaced target or missing TLS value uses the lifted path. */
uint32_t recomp_win32_existing_thread_data(uint32_t get_error, uint32_t tls_get,
                                    uint32_t set_error, uint32_t slot) {
    const uint32_t base = RECOMP_IAT_TRAMPOLINE_BASE;
    const uint32_t limit = RECOMP_COM_TRAMPOLINE_BASE;
    if (get_error < base || get_error >= limit || (get_error & 3u) ||
        tls_get < base || tls_get >= limit || (tls_get & 3u) ||
        set_error < base || set_error >= limit || (set_error & 3u)) return 0;
    if (recomp_import_handler((get_error-base)/4u) != hot_get_last_error ||
        recomp_import_handler((set_error-base)/4u) != hot_set_last_error) return 0;
    RecompFn getter = recomp_import_handler((tls_get-base)/4u);
    if (getter == hot_tls_get) return recomp_sc_tls_get(slot);
    if (getter == hot_fls_get) return recomp_dm_fls_get(slot);
    return 0;
}

static inline int dispatch_fast_import(RecompCpu *cpu, uint8_t tag) {
    switch (tag) {
        case FAST_ENTER_CS: recomp_enter_critical_section(cpu); return 1;
        case FAST_LEAVE_CS: recomp_leave_critical_section(cpu); return 1;
        case FAST_INTERLOCKED_INC: {
            uint32_t p = arg32(cpu, 0);
            int32_t v = p ? __sync_add_and_fetch((int32_t *)(cpu->mem + p), 1) : 1;
            stdcall_ret(cpu, 1, (uint32_t)v); return 1;
        }
        case FAST_INTERLOCKED_DEC: {
            uint32_t p = arg32(cpu, 0);
            int32_t v = p ? __sync_sub_and_fetch((int32_t *)(cpu->mem + p), 1) : 0;
            stdcall_ret(cpu, 1, (uint32_t)v); return 1;
        }
        case FAST_INTERLOCKED_XCHG: {
            uint32_t p = arg32(cpu, 0), val = arg32(cpu, 1);
            uint32_t old = p ? __sync_lock_test_and_set((uint32_t *)(cpu->mem + p), val) : 0u;
            stdcall_ret(cpu, 2, old); return 1;
        }
        case FAST_INTERLOCKED_CMPXCHG: {
            uint32_t p = arg32(cpu, 0), exch = arg32(cpu, 1), comp = arg32(cpu, 2);
            uint32_t old = p ? __sync_val_compare_and_swap((uint32_t *)(cpu->mem + p), comp, exch) : 0u;
            stdcall_ret(cpu, 3, old); return 1;
        }
        case FAST_INTERLOCKED_XADD: {
            uint32_t p = arg32(cpu, 0), val = arg32(cpu, 1);
            uint32_t old = p ? __sync_fetch_and_add((uint32_t *)(cpu->mem + p), val) : 0u;
            stdcall_ret(cpu, 2, old); return 1;
        }
        case FAST_TLS_GET: stdcall_ret(cpu, 1, recomp_sc_tls_get(arg32(cpu, 0))); return 1;
        case FAST_TLS_SET: stdcall_ret(cpu, 2, recomp_sc_tls_set(arg32(cpu, 0), arg32(cpu, 1))); return 1;
        case FAST_FLS_GET: stdcall_ret(cpu, 1, recomp_dm_fls_get(arg32(cpu, 0))); return 1;
        case FAST_FLS_SET: stdcall_ret(cpu, 2, recomp_dm_fls_set(arg32(cpu, 0), arg32(cpu, 1))); return 1;
        case FAST_GET_TID: {
            uint32_t tid = g_recomp_tid_override ? g_recomp_tid_override : ((uint32_t)((uintptr_t)pthread_self() & 0x7FFFFFFFu) | 1u);
            stdcall_ret(cpu, 0, tid); return 1;
        }
        case FAST_GET_TICK: stdcall_ret(cpu, 0, hal_get_time_ms()); return 1;
        case FAST_QPC: {
            uint32_t p = arg32(cpu, 0);
#ifdef __PS4__
            uint64_t ticks = __builtin_ia32_rdtsc();
#else
            struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
            uint64_t ticks = (uint64_t)ts.tv_sec * 10000000ULL + (uint64_t)(ts.tv_nsec / 100);
#endif
            if (p) { mem_w32(cpu, p, (uint32_t)(ticks & 0xFFFFFFFFu)); mem_w32(cpu, p + 4, (uint32_t)(ticks >> 32)); }
            stdcall_ret(cpu, 1, 1); return 1;
        }
        case FAST_QPF: {
            uint32_t p = arg32(cpu, 0);
#ifdef __PS4__
            extern uint64_t sceKernelGetTscFrequency(void);
            static uint64_t s_ps4_tsc_freq = 0;
            if (!s_ps4_tsc_freq) {
                s_ps4_tsc_freq = sceKernelGetTscFrequency();
                if (!s_ps4_tsc_freq) s_ps4_tsc_freq = 1594000000ULL;
            }
            if (p) { mem_w32(cpu, p, (uint32_t)(s_ps4_tsc_freq & 0xFFFFFFFFu)); mem_w32(cpu, p + 4, (uint32_t)(s_ps4_tsc_freq >> 32)); }
#else
            if (p) { mem_w32(cpu, p, 10000000u); mem_w32(cpu, p + 4, 0u); }
#endif
            stdcall_ret(cpu, 1, 1); return 1;
        }
        case FAST_GET_LAST_ERR: stdcall_ret(cpu, 0, g_last_error); return 1;
        case FAST_SET_LAST_ERR: g_last_error = arg32(cpu, 0); stdcall_ret(cpu, 1, 0); return 1;
        case FAST_HEAP_ALLOC: {
            uint32_t p = recomp_heap_alloc(cpu, arg32(cpu, 2), (arg32(cpu, 1) & 8u) != 0);
            stdcall_ret(cpu, 3, p); return 1;
        }
        case FAST_HEAP_FREE: recomp_heap_free(cpu, arg32(cpu, 2)); stdcall_ret(cpu, 3, 1); return 1;
        case FAST_HEAP_REALLOC: {
            uint32_t oldp = arg32(cpu, 2), bytes = arg32(cpu, 3);
            uint32_t old_sz = oldp ? recomp_heap_size(cpu, oldp) : 0u;
            uint32_t newp = recomp_heap_alloc(cpu, bytes, (arg32(cpu, 1) & 8u) != 0);
            if (oldp && newp && bytes) {
                uint32_t copy_sz = (old_sz && old_sz < bytes) ? old_sz : bytes;
                memcpy(cpu->mem + newp, cpu->mem + oldp, copy_sz);
                recomp_heap_free(cpu, oldp);
            }
            stdcall_ret(cpu, 4, newp); return 1;
        }
        case FAST_HEAP_SIZE: {
            uint32_t sz = recomp_heap_size(cpu, arg32(cpu, 2));
            stdcall_ret(cpu, 3, sz ? sz : 4096u); return 1;
        }
        default: return 0;
    }
}

void recomp_win32_dispatch(RecompCpu *cpu, uint32_t idx) {
    if (__builtin_expect(idx < MAX_FAST_IMPORTS, 1)) {
        uint8_t tag = g_fast_import_tag[idx];
        if (__builtin_expect(tag >= FAST_ENTER_CS, 1)) {
            dispatch_fast_import(cpu, tag);
            return;
        }
        if (tag == FAST_UNKNOWN) {
            const char *fn = recomp_import_name(idx);
            uint8_t nt = FAST_SLOW;
            if (fn) {
                if      (strcmp(fn, "EnterCriticalSection") == 0)       nt = FAST_ENTER_CS;
                else if (strcmp(fn, "LeaveCriticalSection") == 0)       nt = FAST_LEAVE_CS;
                else if (strcmp(fn, "InterlockedIncrement") == 0)       nt = FAST_INTERLOCKED_INC;
                else if (strcmp(fn, "InterlockedDecrement") == 0)       nt = FAST_INTERLOCKED_DEC;
                else if (strcmp(fn, "InterlockedExchange") == 0)        nt = FAST_INTERLOCKED_XCHG;
                else if (strcmp(fn, "InterlockedCompareExchange") == 0) nt = FAST_INTERLOCKED_CMPXCHG;
                else if (strcmp(fn, "InterlockedExchangeAdd") == 0)     nt = FAST_INTERLOCKED_XADD;
                else if (strcmp(fn, "TlsGetValue") == 0)                nt = FAST_TLS_GET;
                else if (strcmp(fn, "TlsSetValue") == 0)                nt = FAST_TLS_SET;
                else if (strcmp(fn, "FlsGetValue") == 0)                nt = FAST_FLS_GET;
                else if (strcmp(fn, "FlsSetValue") == 0)                nt = FAST_FLS_SET;
                else if (strcmp(fn, "GetCurrentThreadId") == 0)         nt = FAST_GET_TID;
                else if (strcmp(fn, "GetTickCount") == 0)               nt = FAST_GET_TICK;
                else if (strcmp(fn, "QueryPerformanceCounter") == 0)    nt = FAST_QPC;
                else if (strcmp(fn, "QueryPerformanceFrequency") == 0)  nt = FAST_QPF;
                else if (strcmp(fn, "GetLastError") == 0)               nt = FAST_GET_LAST_ERR;
                else if (strcmp(fn, "SetLastError") == 0)               nt = FAST_SET_LAST_ERR;
                else if (strcmp(fn, "HeapAlloc") == 0)                  nt = FAST_HEAP_ALLOC;
                else if (strcmp(fn, "HeapFree") == 0)                   nt = FAST_HEAP_FREE;
                else if (strcmp(fn, "HeapReAlloc") == 0)                nt = FAST_HEAP_REALLOC;
                else if (strcmp(fn, "HeapSize") == 0)                   nt = FAST_HEAP_SIZE;
            }
            g_fast_import_tag[idx] = nt;
            if (nt >= FAST_ENTER_CS) {
                dispatch_fast_import(cpu, nt);
                return;
            }
        }
    }
    ensure_process_strings(cpu);
    RecompFn handler = recomp_import_handler(idx);
    if (handler) {
        handler(cpu);
        return;
    }
    const char *dll = recomp_import_dll(idx);
    const char *name = recomp_import_name(idx);

    /* ---- DirectDraw / DirectInput / COM ---- */
    if (strcmp(name, "DirectDrawEnumerateA") == 0) {
        uint32_t r = recomp_ddraw_enumerate_a(cpu, arg32(cpu, 0), arg32(cpu, 1));
        stdcall_ret(cpu, 2, r);
        return;
    }
    if (strcmp(name, "DirectDrawEnumerateExA") == 0) {
        uint32_t r = recomp_ddraw_enumerate_ex_a(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2));
        stdcall_ret(cpu, 3, r);
        return;
    }
    if (strcmp(name, "DirectDrawCreate") == 0) {
        uint32_t r = recomp_ddraw_create_ex(cpu, arg32(cpu, 0), arg32(cpu, 1), 0, arg32(cpu, 2));
        stdcall_ret(cpu, 3, r);
        return;
    }
    if (strcmp(name, "DirectDrawCreateEx") == 0) {
        uint32_t r = recomp_ddraw_create_ex(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2), arg32(cpu, 3));
        stdcall_ret(cpu, 4, r);
        return;
    }
    if (strcmp(name, "DirectInputCreateA") == 0) {
        uint32_t r = recomp_dinput_create_ex(cpu, arg32(cpu, 0), arg32(cpu, 1), 0, arg32(cpu, 2), arg32(cpu, 3));
        stdcall_ret(cpu, 4, r);
        return;
    }
    if (strcmp(name, "DirectInputCreateEx") == 0) {
        uint32_t r = recomp_dinput_create_ex(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2), arg32(cpu, 3), arg32(cpu, 4));
        stdcall_ret(cpu, 5, r);
        return;
    }
    if (strcmp(name, "DirectSoundCreate") == 0) {
        uint32_t r = recomp_dsound_create(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2));
        stdcall_ret(cpu, 3, r);
        return;
    }
    if (strcmp(name, "CoCreateInstance") == 0) {
        uint32_t r = recomp_co_create_instance(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2), arg32(cpu, 3), arg32(cpu, 4));
        stdcall_ret(cpu, 5, r);
        return;
    }

    /* ---- KERNEL32 CRT / process / memory ---- */
    if (strcmp(name, "GetVersion") == 0) { stdcall_ret(cpu, 0, 0x08930005u); return; }
    if (strcmp(name, "GetVersionExA") == 0) {
        uint32_t ptr = arg32(cpu, 0);
        if (ptr) {
            mem_w32(cpu, ptr + 4, 5); mem_w32(cpu, ptr + 8, 0);
            mem_w32(cpu, ptr + 12, 2195); mem_w32(cpu, ptr + 16, 2);
            mem_w8(cpu, ptr + 20, 0);
        }
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "HeapCreate") == 0) { stdcall_ret(cpu, 3, 0x10000001u); return; }
    if (strcmp(name, "HeapDestroy") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "HeapAlloc") == 0) {
        uint32_t p = recomp_heap_alloc(cpu, arg32(cpu, 2), (arg32(cpu, 1) & 8u) != 0);
        stdcall_ret(cpu, 3, p);
        return;
    }
    if (strcmp(name, "HeapReAlloc") == 0) {
        uint32_t oldp = arg32(cpu, 2), bytes = arg32(cpu, 3);
        uint32_t old_sz = oldp ? recomp_heap_size(cpu, oldp) : 0u;
        uint32_t newp = recomp_heap_alloc(cpu, bytes, (arg32(cpu, 1) & 8u) != 0);
        if (oldp && newp && bytes) {
            uint32_t copy_sz = (old_sz && old_sz < bytes) ? old_sz : bytes;
            memcpy(cpu->mem + newp, cpu->mem + oldp, copy_sz);
            recomp_heap_free(cpu, oldp);
        }
        stdcall_ret(cpu, 4, newp);
        return;
    }
    if (strcmp(name, "HeapFree") == 0) {
        recomp_heap_free(cpu, arg32(cpu, 2));
        stdcall_ret(cpu, 3, 1);
        return;
    }
    if (strcmp(name, "HeapSize") == 0) {
        uint32_t sz = recomp_heap_size(cpu, arg32(cpu, 2));
        stdcall_ret(cpu, 3, sz ? sz : 4096u);
        return;
    }
    if (strcmp(name, "VirtualAlloc") == 0) {
        uint32_t lpAddr = arg32(cpu, 0);
        uint32_t dwSize = arg32(cpu, 1);
        uint32_t flType = arg32(cpu, 2);
        /* MEM_COMMIT (0x1000) on an already-reserved address returns lpAddr in-place */
        if (lpAddr != 0 && (flType & 0x2000u) == 0 && lpAddr < cpu->mem_size) {
            stdcall_ret(cpu, 4, lpAddr);
            return;
        }
        uint32_t sz = (dwSize + 0xFFFFu) & ~0xFFFFu;
        if (sz == 0) sz = 0x10000u;
        /* Tracked 64 KB-aligned VirtualAlloc so VirtualQuery & VirtualFree work accurately for dlmalloc */
        extern uint32_t recomp_valloc_record(RecompCpu *cpu, uint32_t sz);
        uint32_t p = recomp_valloc_record(cpu, sz);
        stdcall_ret(cpu, 4, p);
        return;
    }
    if (strcmp(name, "VirtualFree") == 0) {
        uint32_t lpAddr = arg32(cpu, 0);
        uint32_t dwSize = arg32(cpu, 1);
        uint32_t dwType = arg32(cpu, 2);
        extern void recomp_valloc_free(RecompCpu *cpu, uint32_t lpAddr, uint32_t dwSize, uint32_t dwType);
        recomp_valloc_free(cpu, lpAddr, dwSize, dwType);
        stdcall_ret(cpu, 3, 1);
        return;
    }
    if (strcmp(name, "VirtualProtect") == 0) {
        uint32_t oldp = arg32(cpu, 3);
        if (oldp) mem_w32(cpu, oldp, 0x40u);
        stdcall_ret(cpu, 4, 1);
        return;
    }
    if (strcmp(name, "GlobalAlloc") == 0) {
        uint32_t p = recomp_heap_alloc(cpu, arg32(cpu, 1), (arg32(cpu, 0) & 0x40u) != 0);
        stdcall_ret(cpu, 2, p);
        return;
    }
    if (strcmp(name, "GlobalLock") == 0) { stdcall_ret(cpu, 1, arg32(cpu, 0)); return; }
    if (strcmp(name, "GlobalUnlock") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "GetStartupInfoA") == 0) {
        uint32_t ptr = arg32(cpu, 0);
        if (ptr) { memset(cpu->mem + ptr, 0, 68); mem_w32(cpu, ptr, 68); }
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "GetCommandLineA") == 0) { stdcall_ret(cpu, 0, g_cmdline_va); return; }
    if (strcmp(name, "GetEnvironmentStrings") == 0 || strcmp(name, "GetEnvironmentStringsA") == 0) {
        stdcall_ret(cpu, 0, g_env_a_va); return;
    }
    if (strcmp(name, "GetEnvironmentStringsW") == 0) { stdcall_ret(cpu, 0, g_env_w_va); return; }
    if (strcmp(name, "FreeEnvironmentStringsA") == 0 || strcmp(name, "FreeEnvironmentStringsW") == 0) {
        stdcall_ret(cpu, 1, 1); return;
    }
    if (strcmp(name, "GetModuleHandleA") == 0) {
        uint32_t p = arg32(cpu, 0);
        if (!p) {
            stdcall_ret(cpu, 1, 0x00400000u);
            return;
        }
        const char *dname = (const char *)(cpu->mem + p);
        uint32_t loaded_base = recomp_find_module_base(dname);
        if (loaded_base != 0) {
            stdcall_ret(cpu, 1, loaded_base);
            return;
        }
        for (uint32_t i = 0; i < g_dll_count; ++i) {
            if (strcasecmp(g_dll_names[i], dname) == 0) {
                stdcall_ret(cpu, 1, DLL_HANDLE_BASE + i);
                return;
            }
        }
        if (g_dll_count < MAX_DLL_HANDLES) {
            uint32_t id = g_dll_count++;
            snprintf(g_dll_names[id], sizeof(g_dll_names[id]), "%s", dname);
            stdcall_ret(cpu, 1, DLL_HANDLE_BASE + id);
        } else {
            stdcall_ret(cpu, 1, 0u);
        }
        return;
    }
    if (strcmp(name, "GetModuleFileNameA") == 0) {
        uint32_t buf = arg32(cpu, 1), sz = arg32(cpu, 2);
        const char *path = "C:\\DarkMessiah\\mm.exe";
        uint32_t len = (uint32_t)strlen(path);
        uint32_t n = (buf && sz > 0) ? (len < sz - 1u ? len : sz - 1u) : 0u;
        if (n) { memcpy(cpu->mem + buf, path, n); cpu->mem[buf + n] = 0; }
        stdcall_ret(cpu, 3, n);
        return;
    }
    if (strcmp(name, "GetCurrentDirectoryA") == 0) {
        uint32_t sz = arg32(cpu, 0), buf = arg32(cpu, 1);
        uint32_t len = (uint32_t)strlen(g_cur_dir);
        if (buf && sz > len) {
            memcpy(cpu->mem + buf, g_cur_dir, len + 1u);
            stdcall_ret(cpu, 2, len);
        } else {
            stdcall_ret(cpu, 2, len + 1u);
        }
        return;
    }
    if (strcmp(name, "SetCurrentDirectoryA") == 0) {
        uint32_t p = arg32(cpu, 0);
        if (p) snprintf(g_cur_dir, sizeof(g_cur_dir), "%s", (const char *)(cpu->mem + p));
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "SetEnvironmentVariableA") == 0) { stdcall_ret(cpu, 2, 1); return; }
    if (strcmp(name, "IsBadStringPtrA") == 0) {
        uint32_t addr = arg32(cpu, 0), limit = arg32(cpu, 1);
        int bad = 0;
        if (limit) {
            if (addr < 0x10000u || addr >= cpu->mem_size) bad = 1;
            else {
                size_t available = cpu->mem_size - addr;
                if (limit > available) bad = memchr(cpu->mem + addr, 0, available) == NULL;
            }
        }
        stdcall_ret(cpu, 2, bad);
        return;
    }
    if (strcmp(name, "IsBadReadPtr") == 0 || strcmp(name, "IsBadWritePtr") == 0) { stdcall_ret(cpu, 2, 0); return; }
    if (strcmp(name, "IsBadCodePtr") == 0) { stdcall_ret(cpu, 1, 0); return; }
    if (strcmp(name, "WaitForSingleObject") == 0) {
        extern uint32_t recomp_wait_for_single_object(uint32_t h, uint32_t ms);
        uint32_t r = recomp_wait_for_single_object(arg32(cpu, 0), arg32(cpu, 1));
        stdcall_ret(cpu, 2, r);
        return;
    }
    if (strcmp(name, "FileTimeToLocalFileTime") == 0) {
        uint32_t s = arg32(cpu, 0), d = arg32(cpu, 1);
        if (s && d) mem_w64(cpu, d, mem_r64(cpu, s));
        stdcall_ret(cpu, 2, 1); return;
    }
    if (strcmp(name, "FileTimeToSystemTime") == 0) {
        uint32_t d = arg32(cpu, 1);
        if (d) { memset(cpu->mem + d, 0, 16); mem_w16(cpu, d, 2000); mem_w16(cpu, d + 2, 3); mem_w16(cpu, d + 6, 31); }
        stdcall_ret(cpu, 2, 1); return;
    }
    if (strcmp(name, "CompareStringA") == 0) {
        uint32_t s1 = arg32(cpu, 2), s2 = arg32(cpu, 4);
        int c = (s1 && s2) ? strcasecmp((const char *)(cpu->mem + s1), (const char *)(cpu->mem + s2)) : 0;
        stdcall_ret(cpu, 6, c < 0 ? 1u : (c > 0 ? 3u : 2u));
        return;
    }
    if (strcmp(name, "CompareStringW") == 0) { stdcall_ret(cpu, 6, 2); return; }
    if (strcmp(name, "CreateProcessA") == 0) {
        uint32_t app = arg32(cpu, 0), cmd = arg32(cpu, 1);
        fprintf(stderr, "[win32] CreateProcessA(app=\"%s\", cmd=\"%s\") -> 0 (skipped)\n",
                app ? (const char *)(cpu->mem + app) : "",
                cmd ? (const char *)(cpu->mem + cmd) : "");
        stdcall_ret(cpu, 10, 0);
        return;
    }
    if (strcmp(name, "GetExitCodeProcess") == 0) {
        uint32_t p = arg32(cpu, 1);
        if (p) mem_w32(cpu, p, 0);
        stdcall_ret(cpu, 2, 1);
        return;
    }
    if (strcmp(name, "GetFullPathNameA") == 0) {
        uint32_t fn = arg32(cpu, 0), sz = arg32(cpu, 1), buf = arg32(cpu, 2), fpart = arg32(cpu, 3);
        const char *s = fn ? (const char *)(cpu->mem + fn) : "";
        char full[512];
        if (s[0] && s[1] == ':') snprintf(full, sizeof(full), "%s", s);
        else snprintf(full, sizeof(full), "%s\\%s", g_cur_dir, s);
        uint32_t len = (uint32_t)strlen(full);
        if (buf && sz > len) {
            memcpy(cpu->mem + buf, full, len + 1u);
            if (fpart) {
                const char *sl = strrchr(full, '\\');
                mem_w32(cpu, fpart, buf + (uint32_t)(sl ? (sl - full + 1) : 0));
            }
        }
        stdcall_ret(cpu, 4, len);
        return;
    }
    if (strcmp(name, "GetDriveTypeA") == 0) {
        uint32_t p = arg32(cpu, 0);
        uint32_t ret_va = mem_r32(cpu, cpu->esp);
        const char *drv = (p && p < cpu->mem_size) ? (const char *)(cpu->mem + p) : "";
        /* Report D: as DRIVE_CDROM (5) to StarCraft.exe, but DRIVE_FIXED (3) to storm.dll so MPQ reads are synchronous */
        uint32_t dt = ((drv[0] == 'D' || drv[0] == 'd') && ret_va < 0x01000000u) ? 5u : 3u;
        stdcall_ret(cpu, 1, dt);
        return;
    }
    if (strcmp(name, "GetComputerNameA") == 0) {
        uint32_t buf = arg32(cpu, 0), psz = arg32(cpu, 1);
        const char *nm = "PS4HOST";
        if (buf) memcpy(cpu->mem + buf, nm, strlen(nm) + 1);
        if (psz) mem_w32(cpu, psz, (uint32_t)strlen(nm));
        stdcall_ret(cpu, 2, 1);
        return;
    }

    /* ---- File I/O ---- */
    if (strcmp(name, "GetFileAttributesA") == 0 || strcmp(name, "GetFileAttributesW") == 0) {
        uint32_t fn = arg32(cpu, 0);
        char wname[512];
        wname[0] = '\0';
        if (strcmp(name, "GetFileAttributesW") == 0) {
            size_t i = 0;
            while (fn && i + 1 < sizeof(wname) && fn + (uint32_t)(i * 2u) + 2u <= cpu->mem_size) {
                uint16_t ch = mem_r16(cpu, fn + (uint32_t)(i * 2u));
                if (!ch) break;
                wname[i++] = (ch < 128u) ? (char)ch : '?';
            }
            wname[i] = '\0';
        } else if (fn && fn < cpu->mem_size) {
            snprintf(wname, sizeof(wname), "%s", (const char *)(cpu->mem + fn));
        }
        char path[1024];
        recomp_resolve_game_path(wname, path, sizeof(path), 0);
        struct stat st;
        if (stat(path, &st) == 0) {
            uint32_t attr = S_ISDIR(st.st_mode) ? 0x10u : 0x80u;
            fprintf(stderr, "[fs] %s(\"%s\") -> 0x%x (%s)\n", name, wname, attr, path);
            stdcall_ret(cpu, 1, attr);
        } else {
            g_last_error = 2;
            stdcall_ret(cpu, 1, 0xFFFFFFFFu);
        }
        return;
    }
    if (strcmp(name, "GetFileAttributesExW") == 0) {
        uint32_t fn = arg32(cpu, 0), pinfo = arg32(cpu, 2);
        char wname[512];
        size_t i = 0;
        while (fn && i + 1 < sizeof(wname) && fn + (uint32_t)(i * 2u) + 2u <= cpu->mem_size) {
            uint16_t ch = mem_r16(cpu, fn + (uint32_t)(i * 2u));
            if (!ch) break;
            wname[i++] = (ch < 128u) ? (char)ch : '?';
        }
        wname[i] = '\0';
        char path[1024];
        recomp_resolve_game_path(wname, path, sizeof(path), 0);
        struct stat st;
        if (stat(path, &st) == 0) {
            if (pinfo && pinfo + 36u <= cpu->mem_size) {
                memset(cpu->mem + pinfo, 0, 36u);
                mem_w32(cpu, pinfo + 0u, S_ISDIR(st.st_mode) ? 0x10u : 0x80u);
                uint64_t sz = S_ISDIR(st.st_mode) ? 0ull : (uint64_t)st.st_size;
                mem_w32(cpu, pinfo + 28u, (uint32_t)(sz >> 32));
                mem_w32(cpu, pinfo + 32u, (uint32_t)(sz & 0xFFFFFFFFu));
            }
            fprintf(stderr, "[fs] GetFileAttributesExW(\"%s\") -> OK (%s)\n", wname, path);
            stdcall_ret(cpu, 3, 1u);
        } else {
            g_last_error = 2;
            stdcall_ret(cpu, 3, 0u);
        }
        return;
    }
    if (strcmp(name, "CreateFileA") == 0 || strcmp(name, "CreateFileW") == 0) {
        uint32_t fn = arg32(cpu, 0);
        uint32_t access = arg32(cpu, 1);
        uint32_t disp = arg32(cpu, 4);
        char wname_buf[512];
        wname_buf[0] = '\0';
        if (strcmp(name, "CreateFileW") == 0) {
            size_t i = 0;
            while (fn && i + 1 < sizeof(wname_buf) && fn + (uint32_t)(i * 2u) + 2u <= cpu->mem_size) {
                uint16_t ch = mem_r16(cpu, fn + (uint32_t)(i * 2u));
                if (!ch) break;
                wname_buf[i++] = (ch < 128u) ? (char)ch : '?';
            }
            wname_buf[i] = '\0';
        } else if (fn && fn < cpu->mem_size) {
            snprintf(wname_buf, sizeof(wname_buf), "%s", (const char *)(cpu->mem + fn));
        }
        const char *wname = wname_buf;
        if (!wname[0]) {
            g_last_error = 2;
            stdcall_ret(cpu, 7, 0xFFFFFFFFu);
            return;
        }
        /* Skip MVE intro movies by default (set RECOMP_PLAY_MOVIES=1 to attempt) */
        size_t wlen = strlen(wname);
        if (!getenv("RECOMP_PLAY_MOVIES") && wlen > 4 && strcasecmp(wname + wlen - 4, ".mve") == 0) {
            fprintf(stderr, "[fs] Skipping movie \"%s\"\n", wname);
            g_last_error = 2;
            stdcall_ret(cpu, 7, 0xFFFFFFFFu);
            return;
        }
        int want_write = (access & 0x40000000u) != 0;
        char path[1024];
        recomp_resolve_game_path(wname, path, sizeof(path), want_write);
        struct stat st;
        if (!want_write && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            g_last_error = 2;
            stdcall_ret(cpu, 7, 0xFFFFFFFFu);
            return;
        }
        const char *mode = "rb";
        if (want_write) {
            if (disp == 2 || disp == 1) mode = "w+b";
            else mode = "r+b";
        }
        DmLoadSpan open_timer=dm_load_begin();
        FILE *fp = fopen(path, mode);
        if (!fp && want_write && disp == 4) fp = fopen(path, "w+b");
        if (!fp && want_write && disp == 3) {
            recomp_resolve_game_path(wname, path, sizeof(path), 0);
            fp = fopen(path, "rb");
        }
        dm_load_end(DM_LOAD_OPEN,open_timer,0);
#ifdef __PS4__
        const char *basename = strrchr(path, '/');
        if (basename && (!strcasecmp(basename, "/Variables.txt") ||
                         !strcasecmp(basename, "/Variables-Low720.txt"))) {
            char quality[1152];
            snprintf(quality, sizeof quality, "[quality-file] %s %s %s",
                     want_write ? "write" : "read", fp ? "open" : "failed", path);
            extern void ps4_trace(const char *);
            ps4_trace(quality);
        }
        const char *ext = strrchr(wname, '.');
        if (ext && (!strcasecmp(ext, ".SC2Map") || !strcasecmp(ext, ".SC2Bank") ||
                    !strcasecmp(ext, ".SC2Maps") || !strcasecmp(ext, ".txt") ||
                    !strcasecmp(ext, ".bin"))) {
            char marker[620];
            snprintf(marker, sizeof(marker), "[load-file] %s %s %s",
                     want_write ? "write" : "read", fp ? "open" : "failed", wname);
            extern void ps4_trace(const char *);
            ps4_trace(marker);
        }
#endif
        if (!fp) {
            fprintf(stderr, "[fs] CreateFileA(\"%s\") -> NOT FOUND (%s)\n", wname, path);
            g_last_error = 2;
            stdcall_ret(cpu, 7, 0xFFFFFFFFu);
            return;
        }
        uint32_t h;
        if (!want_write && wlen >= 9 && strcasecmp(wname + wlen - 9, "box01.tga") == 0) {
            size_t padded_sz = 0;
            uint8_t *padded = try_pad_splash_tga_16_9(fp, &padded_sz);
            if (padded) {
                fclose(fp);
                h = alloc_mem_file_handle(padded, padded_sz);
                fprintf(stderr, "[fs] CreateFileA(\"%s\") -> 0x%08x (padded 854x480 16:9)\n", wname, h);
                g_last_error = 0;
                stdcall_ret(cpu, 7, h);
                return;
            }
        }
        h = alloc_file_handle(fp);
        fprintf(stderr, "[fs] CreateFileA(\"%s\") -> 0x%08x (%s)\n", wname, h, path);
        g_last_error = 0;
        stdcall_ret(cpu, 7, h);
        return;
    }
    if (strcmp(name, "ReadFile") == 0) {
        uint32_t h = arg32(cpu, 0), buf = arg32(cpu, 1), nbytes = arg32(cpu, 2), pout = arg32(cpu, 3), povl = arg32(cpu, 4);
        size_t got = 0;
        DmLoadSpan lock_timer=dm_load_begin();
        pthread_mutex_lock(&g_files_mtx);
        dm_load_end(DM_LOAD_LOCK,lock_timer,0);
        OpenFile *of = get_open_file(h);
        if (!of || (!of->mem && !of->fp)) { pthread_mutex_unlock(&g_files_mtx); stdcall_ret(cpu, 5, 0); return; }
        DmLoadSpan io_timer={0,0};
        int io_kind=of->mem?DM_LOAD_COPY:DM_LOAD_READ;
        if (of->mem) {
            io_timer=dm_load_begin();
            if (povl) {
                uint32_t off = mem_r32(cpu, povl + 8u);
                of->pos = (off < of->size) ? off : of->size;
            }
            size_t avail = (of->pos < of->size) ? (of->size - of->pos) : 0;
            got = (nbytes < avail) ? nbytes : avail;
            if (got > 0 && (uint64_t)buf + got <= cpu->mem_size) {
                memcpy(cpu->mem + buf, of->mem + of->pos, got);
                of->pos += got;
            }
        } else {
            if (povl) {
                uint64_t lo = (uint64_t)mem_r32(cpu, povl + 8u);
                uint64_t hi = (uint64_t)mem_r32(cpu, povl + 12u);
                profiled_seek(of->fp, (off_t)((hi << 32) | lo), SEEK_SET);
            }
            if ((uint64_t)buf + nbytes <= cpu->mem_size) {
                io_timer=dm_load_begin();
                got = fread(cpu->mem + buf, 1, nbytes, of->fp);
            }
        }
        dm_load_end(io_kind,io_timer,got);
        pthread_mutex_unlock(&g_files_mtx);
        if (pout) mem_w32(cpu, pout, (uint32_t)got);
        if (povl) {
            mem_w32(cpu, povl + 0u, 0u);          /* Internal = STATUS_SUCCESS */
            mem_w32(cpu, povl + 4u, (uint32_t)got); /* InternalHigh = bytes transferred */
            uint32_t hev = mem_r32(cpu, povl + 16u);
            if (hev) {
                extern void recomp_signal_event(uint32_t h);
                recomp_signal_event(hev);
            }
        }
        stdcall_ret(cpu, 5, 1);
        return;
    }
    if (strcmp(name, "WriteFile") == 0) {
        uint32_t h = arg32(cpu, 0), buf = arg32(cpu, 1), nbytes = arg32(cpu, 2), pout = arg32(cpu, 3);
        OpenFile *of = get_open_file(h);
        if (!of || !of->fp) {
            /* Stdout/stderr handle */
            if (pout) mem_w32(cpu, pout, nbytes);
            stdcall_ret(cpu, 5, 1);
            return;
        }
        size_t put = fwrite(cpu->mem + buf, 1, nbytes, of->fp);
        if (pout) mem_w32(cpu, pout, (uint32_t)put);
        stdcall_ret(cpu, 5, 1);
        return;
    }
    if (strcmp(name, "SetFilePointer") == 0) {
        uint32_t h = arg32(cpu, 0);
        uint32_t lo = arg32(cpu, 1);
        uint32_t p_hi = arg32(cpu, 2);
        uint32_t method = arg32(cpu, 3);
        int64_t dist;
        if (p_hi && p_hi + 4u <= cpu->mem_size) {
            int32_t hi = (int32_t)mem_r32(cpu, p_hi);
            dist = ((int64_t)hi << 32) | (uint64_t)lo;
        } else {
            dist = (int64_t)(int32_t)lo;
        }
        OpenFile *of = get_open_file(h);
        if (!of) { stdcall_ret(cpu, 4, 0xFFFFFFFFu); return; }
        if (of->mem) {
            int64_t base = (method == 1) ? (int64_t)of->pos : (method == 2 ? (int64_t)of->size : 0);
            int64_t np = base + dist;
            if (np < 0) np = 0;
            if ((size_t)np > of->size) np = (int64_t)of->size;
            of->pos = (size_t)np;
            if (p_hi && p_hi + 4u <= cpu->mem_size) mem_w32(cpu, p_hi, (uint32_t)((uint64_t)of->pos >> 32));
            stdcall_ret(cpu, 4, (uint32_t)of->pos);
            return;
        }
        int whence = (method == 1) ? SEEK_CUR : (method == 2 ? SEEK_END : SEEK_SET);
        pthread_mutex_lock(&g_files_mtx);
        profiled_seek(of->fp, (off_t)dist, whence);
        off_t pos = ftello(of->fp);
        pthread_mutex_unlock(&g_files_mtx);
        if (p_hi && p_hi + 4u <= cpu->mem_size) mem_w32(cpu, p_hi, (uint32_t)((uint64_t)pos >> 32));
        stdcall_ret(cpu, 4, (uint32_t)pos);
        return;
    }
    if (strcmp(name, "SetFilePointerEx") == 0) {
        uint32_t h = arg32(cpu, 0);
        uint64_t dist_u = (uint64_t)arg32(cpu, 1) | ((uint64_t)arg32(cpu, 2) << 32);
        int64_t dist = (int64_t)dist_u;
        uint32_t p_new = arg32(cpu, 3);
        uint32_t method = arg32(cpu, 4);
        OpenFile *of = get_open_file(h);
        if (!of) { stdcall_ret(cpu, 5, 0u); return; }
        int64_t pos = 0;
        if (of->mem) {
            int64_t base = (method == 1) ? (int64_t)of->pos : (method == 2 ? (int64_t)of->size : 0);
            int64_t np = base + dist;
            if (np < 0) np = 0;
            if ((size_t)np > of->size) np = (int64_t)of->size;
            of->pos = (size_t)np;
            pos = (int64_t)of->pos;
        } else {
            int whence = (method == 1) ? SEEK_CUR : (method == 2 ? SEEK_END : SEEK_SET);
            pthread_mutex_lock(&g_files_mtx);
            profiled_seek(of->fp, (off_t)dist, whence);
            pos = (int64_t)ftello(of->fp);
            pthread_mutex_unlock(&g_files_mtx);
        }
        if (p_new && p_new + 8u <= cpu->mem_size) mem_w64(cpu, p_new, (uint64_t)pos);
        stdcall_ret(cpu, 5, 1u);
        return;
    }
    if (strcmp(name, "GetFileSizeEx") == 0) {
        uint32_t h = arg32(cpu, 0), p_sz = arg32(cpu, 1);
        OpenFile *of = get_open_file(h);
        if (!of) { stdcall_ret(cpu, 2, 0u); return; }
        uint64_t sz = 0;
        if (of->mem) {
            sz = (uint64_t)of->size;
        } else {
            pthread_mutex_lock(&g_files_mtx);
            off_t cur = ftello(of->fp);
            profiled_seek(of->fp, 0, SEEK_END);
            sz = (uint64_t)ftello(of->fp);
            profiled_seek(of->fp, cur, SEEK_SET);
            pthread_mutex_unlock(&g_files_mtx);
        }
        if (p_sz && p_sz + 8u <= cpu->mem_size) mem_w64(cpu, p_sz, sz);
        stdcall_ret(cpu, 2, 1u);
        return;
    }
    if (strcmp(name, "FlushFileBuffers") == 0) {
        OpenFile *of = get_open_file(arg32(cpu, 0));
        if (of && of->fp) fflush(of->fp);
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "SetEndOfFile") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "DeleteFileA") == 0) {
        uint32_t p = arg32(cpu, 0);
        if (p) {
            char hp[1024];
            recomp_resolve_game_path((const char *)(cpu->mem + p), hp, sizeof(hp), 1);
            remove(hp);
        }
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "MoveFileA") == 0 || strcmp(name, "MoveFileExA") == 0) {
        int is_ex = (name[8] == 'E');
        uint32_t ps = arg32(cpu, 0), pd = arg32(cpu, 1);
        int ok = 0;
        if (ps && pd) {
            char hs[1024], hd[1024];
            recomp_resolve_game_path((const char *)(cpu->mem + ps), hs, sizeof(hs), 0);
            recomp_resolve_game_path((const char *)(cpu->mem + pd), hd, sizeof(hd), 1);
            ok = (rename(hs, hd) == 0);
        }
        stdcall_ret(cpu, is_ex ? 3 : 2, ok ? 1u : 0u);
        return;
    }
    if (strcmp(name, "CopyFileA") == 0) {
        uint32_t ps = arg32(cpu, 0), pd = arg32(cpu, 1);
        int ok = 0;
        if (ps && pd) {
            char hs[1024], hd[1024];
            recomp_resolve_game_path((const char *)(cpu->mem + ps), hs, sizeof(hs), 0);
            recomp_resolve_game_path((const char *)(cpu->mem + pd), hd, sizeof(hd), 1);
            FILE *fi = fopen(hs, "rb"), *fo = fi ? fopen(hd, "wb") : NULL;
            if (fi && fo) {
                char buf[4096]; size_t n;
                while ((n = fread(buf, 1, sizeof(buf), fi)) > 0) fwrite(buf, 1, n, fo);
                ok = 1;
            }
            if (fo) fclose(fo);
            if (fi) fclose(fi);
        }
        stdcall_ret(cpu, 3, ok ? 1u : 0u);
        return;
    }
    if (strcmp(name, "CloseHandle") == 0) {
        uint32_t h = arg32(cpu, 0);
        if (h >= FILE_HANDLE_BASE && h < FILE_HANDLE_BASE + MAX_OPEN_FILES) {
            pthread_mutex_lock(&g_files_mtx);
            uint32_t i = h - FILE_HANDLE_BASE;
            if (g_files[i].fp) { fclose(g_files[i].fp); g_files[i].fp = NULL; }
            if (g_files[i].mem) { free(g_files[i].mem); g_files[i].mem = NULL; g_files[i].size = 0; g_files[i].pos = 0; }
            pthread_mutex_unlock(&g_files_mtx);
        } else if (h >= 0x41000001u && h < 0x41000801u) {
            extern void recomp_close_event(uint32_t h);
            recomp_close_event(h);
        }
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "FindFirstFileA") == 0) {
        uint32_t p = arg32(cpu, 0), data_va = arg32(cpu, 1);
        const char *pat = p ? (const char *)(cpu->mem + p) : "*";
        char dir_part[512] = "";
        const char *file_pat = pat;
        const char *sl = strrchr(pat, '\\');
        if (!sl) sl = strrchr(pat, '/');
        if (sl) {
            size_t dl = (size_t)(sl - pat);
            if (dl >= sizeof(dir_part)) dl = sizeof(dir_part) - 1;
            memcpy(dir_part, pat, dl); dir_part[dl] = 0;
            file_pat = sl + 1;
        }
        char resolved_dir[1024];
        int rw_dir = 0;
#ifdef __PS4__
        if (strstr(dir_part, "characters") || strstr(dir_part, "CHARACTERS") ||
            strstr(dir_part, "Characters") || strstr(dir_part, "save") ||
            strstr(dir_part, "SAVE") || strstr(dir_part, "Save")) {
            rw_dir = 1;
        }
#endif
        recomp_resolve_game_path(dir_part, resolved_dir, sizeof(resolved_dir), rw_dir);
        DIR *d = opendir(resolved_dir);
        if (!d) { g_last_error = 2; stdcall_ret(cpu, 2, 0xFFFFFFFFu); return; }
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            if (wildcard_match(file_pat, ent->d_name)) {
                uint32_t slot = 0;
                while (slot < MAX_FIND_HANDLES && g_finds[slot].dir != NULL) slot++;
                if (slot == MAX_FIND_HANDLES) { closedir(d); stdcall_ret(cpu, 2, 0xFFFFFFFFu); return; }
                g_finds[slot].dir = d;
                snprintf(g_finds[slot].pattern, sizeof(g_finds[slot].pattern), "%s", file_pat);
                snprintf(g_finds[slot].dir_path, sizeof(g_finds[slot].dir_path), "%s", resolved_dir);
                fill_find_data(cpu, data_va, resolved_dir, ent->d_name);
                stdcall_ret(cpu, 2, FIND_HANDLE_BASE + slot);
                return;
            }
        }
        closedir(d);
        g_last_error = 18;
        stdcall_ret(cpu, 2, 0xFFFFFFFFu);
        return;
    }
    if (strcmp(name, "FindNextFileA") == 0) {
        uint32_t h = arg32(cpu, 0), data_va = arg32(cpu, 1);
        if (h < FIND_HANDLE_BASE || h >= FIND_HANDLE_BASE + MAX_FIND_HANDLES) { stdcall_ret(cpu, 2, 0); return; }
        FindState *fs = &g_finds[h - FIND_HANDLE_BASE];
        if (!fs->dir) { stdcall_ret(cpu, 2, 0); return; }
        struct dirent *ent;
        while ((ent = readdir(fs->dir)) != NULL) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            if (wildcard_match(fs->pattern, ent->d_name)) {
                fill_find_data(cpu, data_va, fs->dir_path, ent->d_name);
                stdcall_ret(cpu, 2, 1);
                return;
            }
        }
        stdcall_ret(cpu, 2, 0);
        return;
    }
    if (strcmp(name, "FindClose") == 0) {
        uint32_t h = arg32(cpu, 0);
        if (h >= FIND_HANDLE_BASE && h < FIND_HANDLE_BASE + MAX_FIND_HANDLES) {
            FindState *fs = &g_finds[h - FIND_HANDLE_BASE];
            if (fs->dir) { closedir(fs->dir); fs->dir = NULL; }
        }
        stdcall_ret(cpu, 1, 1);
        return;
    }

    /* ---- Dynamic DLL loading ---- */
    if (strcmp(name, "LoadLibraryA") == 0 || strcmp(name, "LoadLibraryExA") == 0) {
        int nargs = (strcmp(name, "LoadLibraryExA") == 0) ? 3 : 1;
        uint32_t p = arg32(cpu, 0);
        const char *dname = p ? (const char *)(cpu->mem + p) : "";
        uint32_t loaded_base = recomp_find_module_base(dname);
        if (loaded_base != 0) {
            extern uint32_t recomp_ensure_module_attached(RecompCpu *cpu, uint32_t base);
            fprintf(stderr, "[win32] %s(\"%s\") -> loaded PE 0x%08x\n", name, dname, loaded_base);
            recomp_ensure_module_attached(cpu, loaded_base);
            stdcall_ret(cpu, nargs, loaded_base);
            return;
        }
        /* Optional unloaded Source tool / legacy shader DLLs -> return NULL */
        if (strstr(dname, "hammer") || strstr(dname, "p4lib") ||
            strstr(dname, "stdshader_dbg") || strstr(dname, "game_shader_")) {
            fprintf(stderr, "[win32] %s(\"%s\") -> NULL (optional)\n", name, dname);
            stdcall_ret(cpu, nargs, 0u);
            return;
        }
        fprintf(stderr, "[win32] %s(\"%s\") (stub)\n", name, dname);
        if (g_dll_count < MAX_DLL_HANDLES) {
            uint32_t id = g_dll_count++;
            snprintf(g_dll_names[id], sizeof(g_dll_names[id]), "%s", dname);
            stdcall_ret(cpu, nargs, DLL_HANDLE_BASE + id);
        } else {
            stdcall_ret(cpu, nargs, 0);
        }
        return;
    }
    if (strcmp(name, "FreeLibrary") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "GetProcAddress") == 0) {
        uint32_t hmod = arg32(cpu, 0), pname = arg32(cpu, 1);
        char ord_buf[32];
        const char *fn = NULL;
        if (pname > 0xFFFFu) {
            fn = (const char *)(cpu->mem + pname);
        } else {
            snprintf(ord_buf, sizeof(ord_buf), "ord#%u", pname & 0xFFFFu);
            fn = ord_buf;
        }
        if (strcmp(fn, "BuiltDebug") == 0) {
            stdcall_ret(cpu, 2, 0u);
            return;
        }
        /* First check if hmod is a loaded lifted PE module */
        extern int recomp_is_loaded_module_base(uint32_t base);
        uint32_t lifted = recomp_find_export_by_base(hmod, fn);
        if (lifted != 0) {
            if (strcmp(fn, "CreateInterface") != 0) {
                fprintf(stderr, "[win32] GetProcAddress(0x%08x, \"%s\") -> lifted 0x%08x\n", hmod, fn, lifted);
            }
            stdcall_ret(cpu, 2, lifted);
            return;
        }
        if (recomp_is_loaded_module_base(hmod)) {
            fprintf(stderr, "[win32] GetProcAddress(0x%08x, \"%s\") -> NULL (not exported)\n", hmod, fn);
            stdcall_ret(cpu, 2, 0u);
            return;
        }
        if (hmod == 0x7D00B7E7u) {
            fprintf(stderr, "[win32] GetProcAddress(Battle.net.dll, \"%s\") -> NULL\n", fn);
            stdcall_ret(cpu, 2, 0u);
            return;
        }
        const char *dname = "DYNAMIC";
        if (hmod >= DLL_HANDLE_BASE && hmod < DLL_HANDLE_BASE + g_dll_count) {
            dname = g_dll_names[hmod - DLL_HANDLE_BASE];
        }
        fprintf(stderr, "[win32] GetProcAddress(%s, \"%s\")\n", dname, fn);
        int didx = recomp_register_dynamic_import(dname, fn);
        stdcall_ret(cpu, 2, (didx >= 0) ? (RECOMP_IAT_TRAMPOLINE_BASE + (uint32_t)didx * 4u) : 0u);
        return;
    }

    /* ---- Time & Locale ---- */
    if (strcmp(name, "timeGetTime") == 0) {
        stdcall_ret(cpu, 0, hal_get_time_ms());
        return;
    }
    if (strcmp(name, "QueryPerformanceFrequency") == 0) {
        uint32_t ptr = arg32(cpu, 0);
        if (ptr) mem_w64(cpu, ptr, 1000000ull);
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "QueryPerformanceCounter") == 0) {
        uint32_t ptr = arg32(cpu, 0);
        if (ptr) mem_w64(cpu, ptr, (uint64_t)hal_get_time_ms() * 1000ull);
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "GetLocalTime") == 0 || strcmp(name, "GetSystemTime") == 0) {
        uint32_t ptr = arg32(cpu, 0);
        if (ptr) {
            memset(cpu->mem + ptr, 0, 16);
            mem_w16(cpu, ptr + 0, 2000); mem_w16(cpu, ptr + 2, 3); mem_w16(cpu, ptr + 6, 31);
        }
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "GetTimeZoneInformation") == 0) {
        uint32_t ptr = arg32(cpu, 0);
        if (ptr) memset(cpu->mem + ptr, 0, 172);
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "GetStdHandle") == 0) { stdcall_ret(cpu, 1, 0x100u + (arg32(cpu, 0) & 0xFFu)); return; }
    if (strcmp(name, "GetFileType") == 0) { stdcall_ret(cpu, 1, 2); return; }
    if (strcmp(name, "SetHandleCount") == 0) { stdcall_ret(cpu, 1, arg32(cpu, 0)); return; }
    if (strcmp(name, "GetACP") == 0 || strcmp(name, "GetOEMCP") == 0) { stdcall_ret(cpu, 0, 1252); return; }
    if (strcmp(name, "GetCPInfo") == 0) {
        uint32_t ptr = arg32(cpu, 1);
        if (ptr) { memset(cpu->mem + ptr, 0, 20); mem_w32(cpu, ptr, 1); mem_w8(cpu, ptr + 4, '?'); }
        stdcall_ret(cpu, 2, 1);
        return;
    }
    if (strcmp(name, "WideCharToMultiByte") == 0) {
        uint32_t src = arg32(cpu, 2), dst = arg32(cpu, 4);
        int32_t srclen = (int32_t)arg32(cpu, 3), dstlen = (int32_t)arg32(cpu, 5);
        int32_t count = 0;
        if (srclen < 0) { while (mem_r16(cpu, src + (uint32_t)count * 2u) != 0) count++; count++; }
        else count = srclen;
        if (dst == 0 || dstlen == 0) { stdcall_ret(cpu, 8, (uint32_t)count); return; }
        int32_t n = (count < dstlen) ? count : dstlen;
        for (int32_t i = 0; i < n; ++i) {
            uint16_t ch = mem_r16(cpu, src + (uint32_t)i * 2u);
            mem_w8(cpu, dst + (uint32_t)i, (uint8_t)(ch < 256 ? ch : '?'));
        }
        stdcall_ret(cpu, 8, (uint32_t)n);
        return;
    }
    if (strcmp(name, "MultiByteToWideChar") == 0) {
        uint32_t src = arg32(cpu, 2), dst = arg32(cpu, 4);
        int32_t srclen = (int32_t)arg32(cpu, 3), dstlen = (int32_t)arg32(cpu, 5);
        int32_t count = (srclen < 0) ? (int32_t)strlen((const char *)(cpu->mem + src)) + 1 : srclen;
        if (dst == 0 || dstlen == 0) { stdcall_ret(cpu, 6, (uint32_t)count); return; }
        int32_t n = (count < dstlen) ? count : dstlen;
        for (int32_t i = 0; i < n; ++i) mem_w16(cpu, dst + (uint32_t)i * 2u, (uint16_t)mem_r8(cpu, src + (uint32_t)i));
        stdcall_ret(cpu, 6, (uint32_t)n);
        return;
    }
    if (strcmp(name, "GetStringTypeA") == 0 || strcmp(name, "GetStringTypeW") == 0) {
        int is_w = (name[13] == 'W');
        uint32_t info = arg32(cpu, is_w ? 0 : 1);
        uint32_t src  = arg32(cpu, is_w ? 1 : 2);
        int32_t  cnt  = (int32_t)arg32(cpu, is_w ? 2 : 3);
        uint32_t dst  = arg32(cpu, is_w ? 3 : 4);
        if (src && dst && info == 1u) { /* CT_CTYPE1 */
            if (cnt < 0) {
                cnt = 0;
                if (is_w) { while (mem_r16(cpu, src + (uint32_t)cnt * 2u)) cnt++; cnt++; }
                else      { while (cpu->mem[src + (uint32_t)cnt]) cnt++; cnt++; }
            }
            for (int32_t i = 0; i < cnt; ++i) {
                uint16_t ch = is_w ? mem_r16(cpu, src + (uint32_t)i * 2u) : (uint16_t)cpu->mem[src + (uint32_t)i];
                uint16_t f = 0;
                if (ch < 128u) {
                    if (ch >= 'A' && ch <= 'Z') f |= 0x0001u | 0x0100u; /* C1_UPPER | C1_ALPHA */
                    if (ch >= 'a' && ch <= 'z') f |= 0x0002u | 0x0100u; /* C1_LOWER | C1_ALPHA */
                    if (ch >= '0' && ch <= '9') f |= 0x0004u | 0x0080u; /* C1_DIGIT | C1_XDIGIT */
                    if ((ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f')) f |= 0x0080u;
                    if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f') f |= 0x0008u; /* C1_SPACE */
                    if (ch == ' ' || ch == '\t') f |= 0x0040u; /* C1_BLANK */
                    if (ch < 0x20u || ch == 0x7Fu) f |= 0x0020u; /* C1_CNTRL */
                    if ((ch >= 0x21u && ch <= 0x2Fu) || (ch >= 0x3Au && ch <= 0x40u) ||
                        (ch >= 0x5Bu && ch <= 0x60u) || (ch >= 0x7Bu && ch <= 0x7Eu)) f |= 0x0010u; /* C1_PUNCT */
                }
                mem_w16(cpu, dst + (uint32_t)i * 2u, f);
            }
        }
        stdcall_ret(cpu, is_w ? 4 : 5, 1);
        return;
    }
    if (strcmp(name, "LCMapStringW") == 0 || strcmp(name, "LCMapStringA") == 0) { stdcall_ret(cpu, 6, 0); return; }
    if (strcmp(name, "GetLastError") == 0) { stdcall_ret(cpu, 0, g_last_error); return; }
    if (strcmp(name, "SetLastError") == 0) { g_last_error = arg32(cpu, 0); stdcall_ret(cpu, 1, 0); return; }
    if (strcmp(name, "SetUnhandledExceptionFilter") == 0) { stdcall_ret(cpu, 1, 0); return; }
    if (strcmp(name, "RaiseException") == 0) {
        /* When _CxxThrowException (fn_202b21a4) throws in offline Steam GeneralDirectoryServers
         * (0x201fe642), ensure ecx == edx on fall-through so std::random_shuffle is skipped and
         * fn_201fe530 cleanly returns an empty server vector. */
        uint32_t ret0 = mem_r32(cpu, cpu->esp);
        if (ret0 == 0x202b21d8u && cpu->ebp > 0x1000u && cpu->ebp < cpu->mem_size - 8u) {
            uint32_t throw_site = mem_r32(cpu, cpu->ebp + 4u);
            if (throw_site == 0x201fe642u) {
                cpu->ecx = 0u;
                cpu->edx = 0u;
            }
        }
        stdcall_ret(cpu, 4, 0);
        return;
    }
    if (strcmp(name, "OutputDebugStringA") == 0) {
        uint32_t s = arg32(cpu, 0);
        if (s) { dm_load_debug((const char *)(cpu->mem+s));
            fprintf(stderr, "[OutputDebugStringA] %s", (const char *)(cpu->mem + s)); }
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "ExitProcess") == 0) {
        fprintf(stderr, "[win32] ExitProcess(%u)\n", arg32(cpu, 0));
#ifdef __PS4__
        {
            extern void ps4_trace(const char *msg);
            char m[96];
            snprintf(m, sizeof(m), "[win32] ExitProcess(%u)", arg32(cpu, 0));
            ps4_trace(m);
        }
#endif
        cpu->halted = 1; cpu->exit_code = arg32(cpu, 0);
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "GetCurrentProcess") == 0) { stdcall_ret(cpu, 0, 0xFFFFFFFFu); return; }
    if (strcmp(name, "SetPriorityClass") == 0) { stdcall_ret(cpu, 2, 1); return; }
    if (strcmp(name, "CreateMutexA") == 0) { g_last_error = 0; stdcall_ret(cpu, 3, 0x20000001u); return; }
    if (strcmp(name, "ReleaseMutex") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "GlobalMemoryStatus") == 0) {
        uint32_t ptr = arg32(cpu, 0);
        if (ptr) {
            memset(cpu->mem + ptr, 0, 32);
            mem_w32(cpu, ptr + 0, 32); mem_w32(cpu, ptr + 4, 25);
            mem_w32(cpu, ptr + 8, 512u << 20); mem_w32(cpu, ptr + 12, 384u << 20);
            mem_w32(cpu, ptr + 16, 512u << 20); mem_w32(cpu, ptr + 20, 384u << 20);
            mem_w32(cpu, ptr + 24, 512u << 20); mem_w32(cpu, ptr + 28, 384u << 20);
        }
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "CoInitialize") == 0) { stdcall_ret(cpu, 1, 0); return; }
    if (strcmp(name, "CoUninitialize") == 0) { stdcall_ret(cpu, 0, 0); return; }
    /* Persistent lightweight Win32 Registry store (saves Video/Gamma/FirstRun settings to mm/cfg/dm_registry.ini) */
    if (strcmp(name, "RegOpenKeyExA") == 0) {
        uint32_t pout = arg32(cpu, 4);
        if (pout) mem_w32(cpu, pout, 0x50000001u);
        stdcall_ret(cpu, 5, 0);
        return;
    }
    if (strcmp(name, "RegCreateKeyExA") == 0) {
        uint32_t pout = arg32(cpu, 7), pdisp = arg32(cpu, 8);
        if (pout) mem_w32(cpu, pout, 0x50000001u);
        /* Our flat store exposes logical keys even when a value is absent.
         * Claiming NEW_KEY makes the game overwrite saved gamma/first-run
         * values with defaults before it even tries RegQueryValueExA. */
        if (pdisp) mem_w32(cpu, pdisp, 2u); /* REG_OPENED_EXISTING_KEY */
        stdcall_ret(cpu, 9, 0);
        return;
    }
    if (strcmp(name, "RegSetValueExA") == 0 || strcmp(name, "RegQueryValueExA") == 0) {
        typedef struct { char name[96]; uint32_t type; uint32_t dval; char sval[256]; } DmRegEnt;
        static DmRegEnt s_reg[128];
        static int s_reg_n = 0, s_reg_loaded = 0;
        static char s_reg_path[1024];
        if (!s_reg_loaded) {
            s_reg_loaded = 1;
            recomp_resolve_game_path("mm/cfg/dm_registry.ini", s_reg_path, sizeof(s_reg_path), 1);
            FILE *f = fopen(s_reg_path, "r");
            if (f) {
                char line[512];
                while (fgets(line, sizeof(line), f) && s_reg_n < 128) {
                    char *nl = strpbrk(line, "\r\n"); if (nl) *nl = '\0';
                    char *eq = strchr(line, '='); if (!eq) continue;
                    *eq = '\0';
                    const char *k = line, *v = eq + 1;
                    DmRegEnt *e = &s_reg[s_reg_n++];
                    snprintf(e->name, sizeof(e->name), "%s", k);
                    if (strncmp(v, "D:", 2) == 0) { e->type = 4u; e->dval = (uint32_t)strtoul(v + 2, NULL, 10); e->sval[0] = '\0'; }
                    else if (strncmp(v, "S:", 2) == 0) { e->type = 1u; e->dval = 0; snprintf(e->sval, sizeof(e->sval), "%s", v + 2); }
                    else { e->type = 1u; e->dval = 0; snprintf(e->sval, sizeof(e->sval), "%s", v); }
                }
                fclose(f);
            }
        }
        uint32_t pname = arg32(cpu, 1);
        const char *vname = (pname && pname < cpu->mem_size) ? (const char *)(cpu->mem + pname) : "";
        if (strcmp(name, "RegSetValueExA") == 0) {
            uint32_t rtype = arg32(cpu, 3), pdata = arg32(cpu, 4), cb = arg32(cpu, 5);
            if (vname[0]) {
                int idx = -1;
                for (int i = 0; i < s_reg_n; ++i) if (strcasecmp(s_reg[i].name, vname) == 0) { idx = i; break; }
                if (idx < 0 && s_reg_n < 128) idx = s_reg_n++;
                if (idx >= 0) {
                    snprintf(s_reg[idx].name, sizeof(s_reg[idx].name), "%s", vname);
                    s_reg[idx].type = rtype;
                    if (rtype == 4u && pdata && cb >= 4) {
                        s_reg[idx].dval = mem_r32(cpu, pdata);
                        s_reg[idx].sval[0] = '\0';
                    } else if (pdata && cb > 0) {
                        size_t n = cb < sizeof(s_reg[idx].sval) - 1 ? cb : sizeof(s_reg[idx].sval) - 1;
                        memcpy(s_reg[idx].sval, cpu->mem + pdata, n);
                        s_reg[idx].sval[n] = '\0';
                    }
                    FILE *f = fopen(s_reg_path, "w");
                    if (f) {
                        for (int i = 0; i < s_reg_n; ++i) {
                            if (s_reg[i].type == 4u) fprintf(f, "%s=D:%u\n", s_reg[i].name, s_reg[i].dval);
                            else                     fprintf(f, "%s=S:%s\n", s_reg[i].name, s_reg[i].sval);
                        }
                        fclose(f);
                    }
                }
            }
            stdcall_ret(cpu, 6, 0);
            return;
        }
        /* RegQueryValueExA */
        uint32_t ptype = arg32(cpu, 3), pdata = arg32(cpu, 4), psize = arg32(cpu, 5);
        for (int i = 0; i < s_reg_n; ++i) {
            if (strcasecmp(s_reg[i].name, vname) == 0) {
                if (ptype) mem_w32(cpu, ptype, s_reg[i].type);
                if (s_reg[i].type == 4u) {
                    if (pdata && psize && mem_r32(cpu, psize) >= 4u) mem_w32(cpu, pdata, s_reg[i].dval);
                    if (psize) mem_w32(cpu, psize, 4u);
                } else {
                    uint32_t need = (uint32_t)strlen(s_reg[i].sval) + 1u;
                    if (pdata && psize && mem_r32(cpu, psize) >= need) memcpy(cpu->mem + pdata, s_reg[i].sval, need);
                    if (psize) mem_w32(cpu, psize, need);
                }
                stdcall_ret(cpu, 6, 0);
                return;
            }
        }
        const char *val = NULL;
        if (strcasecmp(vname, "InstallPath") == 0 || strcasecmp(vname, "Program") == 0) val = "C:\\DarkMessiah";
        else if (strcasecmp(vname, "StarCD") == 0) val = "D:";
        if (val) {
            uint32_t need = (uint32_t)strlen(val) + 1u;
            if (ptype) mem_w32(cpu, ptype, 1u); /* REG_SZ */
            if (pdata && psize && mem_r32(cpu, psize) >= need) {
                memcpy(cpu->mem + pdata, val, need);
            }
            if (psize) mem_w32(cpu, psize, need);
            stdcall_ret(cpu, 6, 0);
            return;
        }
        stdcall_ret(cpu, 6, 2);
        return;
    }
    if (strcmp(name, "RegCloseKey") == 0) { stdcall_ret(cpu, 1, 0); return; }
    if (strcmp(name, "lstrcpyA") == 0) {
        uint32_t d = arg32(cpu, 0), s = arg32(cpu, 1);
        if (d && s) strcpy((char *)(cpu->mem + d), (const char *)(cpu->mem + s));
        stdcall_ret(cpu, 2, d); return;
    }
    if (strcmp(name, "lstrcatA") == 0) {
        uint32_t d = arg32(cpu, 0), s = arg32(cpu, 1);
        if (d && s) strcat((char *)(cpu->mem + d), (const char *)(cpu->mem + s));
        stdcall_ret(cpu, 2, d); return;
    }
    if (strcmp(name, "lstrlenA") == 0) {
        uint32_t s = arg32(cpu, 0);
        stdcall_ret(cpu, 1, s ? (uint32_t)strlen((const char *)(cpu->mem + s)) : 0u); return;
    }

    /* ---- USER32 / GDI32 / WINMM ---- */
    if (strcmp(name, "DialogBoxParamA") == 0) {
        /* GOG launcher dialog writes chosen resolution to 0x00819014 / 0x00819018 */
        mem_w32(cpu, 0x00819014u, 854u);
        mem_w32(cpu, 0x00819018u, 480u);
        stdcall_ret(cpu, 5, 1);
        return;
    }
    if (strcmp(name, "LoadIconA") == 0) { stdcall_ret(cpu, 2, 0x60000001u); return; }
    if (strcmp(name, "LoadImageA") == 0) { stdcall_ret(cpu, 6, 0x60000002u); return; }
    if (strcmp(name, "LoadAcceleratorsA") == 0) { stdcall_ret(cpu, 2, 0x60000003u); return; }
    if (strcmp(name, "GetStockObject") == 0) { stdcall_ret(cpu, 1, 0x60000004u); return; }
    if (strcmp(name, "DeleteObject") == 0) {
        extern void dm_gdi_delete_object(uint32_t hobj);
        dm_gdi_delete_object(arg32(cpu, 0));
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "GetSystemMetrics") == 0) {
        uint32_t m = arg32(cpu, 0);
        uint32_t v = (m == 0) ? 1280u : (m == 1 ? 720u : 0u);
        stdcall_ret(cpu, 1, v);
        return;
    }
    if (strcmp(name, "RegisterClassA") == 0 || strcmp(name, "RegisterClassW") == 0 ||
        strcmp(name, "RegisterClassExA") == 0 || strcmp(name, "RegisterClassExW") == 0) {
        uint32_t wc = arg32(cpu, 0);
        int is_ex = (strstr(name, "Ex") != NULL);
        uint32_t wp = wc ? mem_r32(cpu, wc + (is_ex ? 8u : 4u)) : 0u;
        /* Keep engine.dll's main game WndProc (RegisterClassW) instead of letting
         * shaderapidx9.dll's dummy "shaderdx8" RegisterClassA overwrite it! */
        if (wp && (name[strlen(name) - 1] == 'W' || g_wndproc_va == 0u)) {
            g_wndproc_va = wp;
        }
        fprintf(stderr, "[win32] %s(wndproc=0x%08x, active_game_wndproc=0x%08x)\n", name, wp, g_wndproc_va);
        stdcall_ret(cpu, 1, 1);
        return;
    }
    if (strcmp(name, "CreateWindowExA") == 0 || strcmp(name, "CreateWindowExW") == 0) {
        uint32_t title = arg32(cpu, 2);
        fprintf(stderr, "[win32] %s(\"%s\") -> 0x%08x\n", name,
                (name[14] == 'A' && title) ? (const char *)(cpu->mem + title) : "<wide>", g_hwnd);
        /* Enqueue initial focus/activation messages */
        recomp_post_win32_msg(g_hwnd, 0x001Cu, 1u, 0u); /* WM_ACTIVATEAPP (TRUE) */
        recomp_post_win32_msg(g_hwnd, 0x0006u, 1u, 0u); /* WM_ACTIVATE (WA_ACTIVE) */
        recomp_post_win32_msg(g_hwnd, 0x0007u, 0u, 0u); /* WM_SETFOCUS */
        recomp_post_win32_msg(g_hwnd, 0x000Fu, 0u, 0u); /* WM_PAINT */
        stdcall_ret(cpu, 12, g_hwnd);
        return;
    }
    if (strcmp(name, "DestroyWindow") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "UnregisterClassA") == 0 || strcmp(name, "UnregisterClassW") == 0) { stdcall_ret(cpu, 2, 1); return; }
    if (strcmp(name, "DefWindowProcW") == 0) { stdcall_ret(cpu, 4, 0); return; }
    if (strcmp(name, "UpdateWindow") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "SetFocus") == 0) { stdcall_ret(cpu, 1, g_hwnd); return; }
    if (strcmp(name, "SetCursor") == 0) { stdcall_ret(cpu, 1, dm_ui_set_cursor(arg32(cpu, 0))); return; }
    if (strcmp(name, "SetWindowPos") == 0) { stdcall_ret(cpu, 7, 1); return; }
    if (strcmp(name, "SetWindowLongA") == 0) { stdcall_ret(cpu, 3, 0); return; }
    if (strcmp(name, "GetWindowLongA") == 0) { stdcall_ret(cpu, 2, 0); return; }
    if (strcmp(name, "GetClientRect") == 0 || strcmp(name, "GetWindowRect") == 0) {
        uint32_t rc = arg32(cpu, 1);
        if (rc) {
            mem_w32(cpu, rc + 0, 0); mem_w32(cpu, rc + 4, 0);
            mem_w32(cpu, rc + 8, 1280); mem_w32(cpu, rc + 12, 720);
        }
        stdcall_ret(cpu, 2, 1);
        return;
    }
    if (strcmp(name, "ClientToScreen") == 0) { stdcall_ret(cpu, 2, 1); return; }
    if (strcmp(name, "SetRect") == 0) {
        uint32_t rc = arg32(cpu, 0);
        if (rc) {
            mem_w32(cpu, rc + 0, arg32(cpu, 1)); mem_w32(cpu, rc + 4, arg32(cpu, 2));
            mem_w32(cpu, rc + 8, arg32(cpu, 3)); mem_w32(cpu, rc + 12, arg32(cpu, 4));
        }
        stdcall_ret(cpu, 5, 1);
        return;
    }
    if (strcmp(name, "OffsetRect") == 0) {
        uint32_t rc = arg32(cpu, 0);
        int32_t dx = (int32_t)arg32(cpu, 1), dy = (int32_t)arg32(cpu, 2);
        if (rc) {
            mem_w32(cpu, rc + 0, (uint32_t)((int32_t)mem_r32(cpu, rc + 0) + dx));
            mem_w32(cpu, rc + 4, (uint32_t)((int32_t)mem_r32(cpu, rc + 4) + dy));
            mem_w32(cpu, rc + 8, (uint32_t)((int32_t)mem_r32(cpu, rc + 8) + dx));
            mem_w32(cpu, rc + 12, (uint32_t)((int32_t)mem_r32(cpu, rc + 12) + dy));
        }
        stdcall_ret(cpu, 3, 1);
        return;
    }
    if (strcmp(name, "PeekMessageA") == 0 || strcmp(name, "PeekMessageW") == 0) {
        uint32_t pmsg = arg32(cpu, 0);
        uint32_t wremove = arg32(cpu, 4);
        uint32_t vk = 0; int dn = 0;
        WinMsg wm;
        g_peek_count++;
        hal_poll_input(NULL);
        { extern void recomp_pump_win32_timers(RecompCpu *cpu); recomp_pump_win32_timers(cpu); }
        if (hal_quit_requested()) { cpu->halted = 1; cpu->exit_code = 0; stdcall_ret(cpu, 5, 0); return; }
        if (pmsg && pop_win32_msg(&wm, (wremove & 1u) != 0)) {
            memset(cpu->mem + pmsg, 0, 28);
            mem_w32(cpu, pmsg + 0, wm.hwnd);
            mem_w32(cpu, pmsg + 4, wm.msg);
            mem_w32(cpu, pmsg + 8, wm.wp);
            mem_w32(cpu, pmsg + 12, wm.lp);
            stdcall_ret(cpu, 5, 1);
            return;
        }
        if (pmsg && hal_pop_win32_key(&vk, &dn, (wremove & 1u) != 0)) {
            memset(cpu->mem + pmsg, 0, 28);
            mem_w32(cpu, pmsg + 0, g_hwnd);
            mem_w32(cpu, pmsg + 4, dn ? 0x0100u : 0x0101u); /* WM_KEYDOWN / WM_KEYUP */
            mem_w32(cpu, pmsg + 8, vk);
            mem_w32(cpu, pmsg + 12, vk_to_ps2_lparam(vk, dn));
            stdcall_ret(cpu, 5, 1);
            return;
        }
        stdcall_ret(cpu, 5, 0); /* No pending messages */
        return;
    }
    if (strcmp(name, "GetMessageA") == 0) {
        uint32_t pmsg = arg32(cpu, 0);
        uint32_t vk = 0; int dn = 0;
        WinMsg wm;
        hal_poll_input(NULL);
        { extern void recomp_pump_win32_timers(RecompCpu *cpu); recomp_pump_win32_timers(cpu); }
        if (hal_quit_requested()) { cpu->halted = 1; cpu->exit_code = 0; stdcall_ret(cpu, 4, 0); return; }
        if (pmsg) {
            memset(cpu->mem + pmsg, 0, 28);
            if (pop_win32_msg(&wm, 1)) {
                mem_w32(cpu, pmsg + 0, wm.hwnd);
                mem_w32(cpu, pmsg + 4, wm.msg);
                mem_w32(cpu, pmsg + 8, wm.wp);
                mem_w32(cpu, pmsg + 12, wm.lp);
            } else if (hal_pop_win32_key(&vk, &dn, 1)) {
                mem_w32(cpu, pmsg + 0, g_hwnd);
                mem_w32(cpu, pmsg + 4, dn ? 0x0100u : 0x0101u);
                mem_w32(cpu, pmsg + 8, vk);
                mem_w32(cpu, pmsg + 12, vk_to_ps2_lparam(vk, dn));
            } else {
                mem_w32(cpu, pmsg + 0, g_hwnd);
                mem_w32(cpu, pmsg + 4, 0x0000u); /* WM_NULL */
            }
        }
        stdcall_ret(cpu, 4, 1);
        return;
    }
    if (strcmp(name, "PostQuitMessage") == 0) {
        cpu->halted = 1;
        cpu->exit_code = arg32(cpu, 0);
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "TranslateMessage") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "TranslateAcceleratorA") == 0) { stdcall_ret(cpu, 3, 0); return; }
    if (strcmp(name, "DispatchMessageA") == 0 || strcmp(name, "DispatchMessageW") == 0) {
        uint32_t pmsg = arg32(cpu, 0);
        if (pmsg && g_wndproc_va) {
            uint32_t hwnd = mem_r32(cpu, pmsg + 0);
            uint32_t msg  = mem_r32(cpu, pmsg + 4);
            uint32_t wp   = mem_r32(cpu, pmsg + 8);
            uint32_t lp   = mem_r32(cpu, pmsg + 12);
            push32(cpu, lp); push32(cpu, wp); push32(cpu, msg); push32(cpu, hwnd);
            push32(cpu, RECOMP_RETURN_SENTINEL);
            recomp_call(cpu, g_wndproc_va);
        }
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "DefWindowProcA") == 0) { stdcall_ret(cpu, 4, 0); return; }
    if (strcmp(name, "MessageBoxA") == 0) {
        uint32_t text = arg32(cpu, 1), cap = arg32(cpu, 2), utype = arg32(cpu, 3);
        const char *cs = cap ? (const char *)(cpu->mem + cap) : "";
        const char *ts = text ? (const char *)(cpu->mem + text) : "";
        fprintf(stderr, "[win32] MessageBoxA(\"%s\", \"%s\")\n", cs, ts);
#ifdef __PS4__
        {
            extern void ps4_trace(const char *msg);
            char mb[256];
            snprintf(mb, sizeof(mb), "[MessageBoxA] \"%s\": \"%s\"", cs, ts);
            ps4_trace(mb);
        }
#endif
        stdcall_ret(cpu, 4, ((utype & 0xFu) == 4u) ? 7u : 1u); /* IDNO for MB_YESNO */
        return;
    }
    if (strcmp(name, "SetWindowsHookExW") == 0) {
        /* The guest requests a desktop-wide WH_KEYBOARD_LL on focus.
         * Controller messages already enter its ordinary window queue. */
        g_last_error = 50u; /* ERROR_NOT_SUPPORTED */
#ifdef __PS4__
        extern void ps4_trace(const char *);
        ps4_trace("[input] SetWindowsHookExW unavailable; returning NULL");
#endif
        stdcall_ret(cpu, 4, 0);
        return;
    }
    if (strcmp(name, "SetWindowsHookExA") == 0) { stdcall_ret(cpu, 4, 0x70000001u); return; }
    if (strcmp(name, "UnhookWindowsHookEx") == 0) { stdcall_ret(cpu, 1, 1); return; }
    if (strcmp(name, "MapVirtualKeyA") == 0) { stdcall_ret(cpu, 2, arg32(cpu, 0)); return; }
    if (strcmp(name, "GetKeyNameTextA") == 0) {
        uint32_t buf = arg32(cpu, 1), sz = arg32(cpu, 2);
        if (buf && sz > 1) { cpu->mem[buf] = 'K'; cpu->mem[buf + 1] = 0; }
        stdcall_ret(cpu, 3, 1);
        return;
    }
    if (strcmp(name, "mixerGetNumDevs") == 0) { stdcall_ret(cpu, 0, 0); return; }
    if (strcmp(name, "mixerOpen") == 0) { stdcall_ret(cpu, 5, 1); return; }
    if (strcmp(name, "mixerGetDevCapsA") == 0) { stdcall_ret(cpu, 3, 1); return; }
    if (strcmp(name, "mixerGetLineInfoA") == 0) { stdcall_ret(cpu, 3, 1); return; }
    if (strcmp(name, "mixerGetLineControlsA") == 0) { stdcall_ret(cpu, 3, 1); return; }
    if (strcmp(name, "mixerGetControlDetailsA") == 0) { stdcall_ret(cpu, 3, 1); return; }
    if (strcmp(name, "mixerSetControlDetails") == 0) { stdcall_ret(cpu, 3, 1); return; }
    if (strcmp(name, "mciSendCommandA") == 0) { stdcall_ret(cpu, 4, 0); return; }
    if (strcmp(name, "mciGetErrorStringA") == 0) { stdcall_ret(cpu, 3, 1); return; }

    /* ---- Audiere / A3D dynamic imports ---- */
    if (strcmp(name, "Sleep") == 0) {
        extern pthread_t g_recomp_main_thread;
        uint32_t ms = arg32(cpu, 0);
        if (ms > 0) {
#ifdef __PS4__
            /* Main presenting thread calls Sleep(10) every frame even when well
             * behind 60 Hz; yield instead of burning 10.5 ms wall time. Worker
             * threads keep full nanosleep to avoid busy-spin starvation. */
            if (ms <= 15u && pthread_equal(pthread_self(), g_recomp_main_thread)) {
                sched_yield();
                stdcall_ret(cpu, 1, 0);
                return;
            }
#endif
            if (ms > 50u) ms = 50u;
            struct timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec = (long)ms * 1000000L;
            nanosleep(&ts, NULL);
        }
        stdcall_ret(cpu, 1, 0);
        return;
    }
    if (strcmp(name, "wvsprintfA") == 0) {
        uint32_t dst = arg32(cpu, 0), fmt = arg32(cpu, 1), va = arg32(cpu, 2);
        const char *f = fmt ? (const char *)(cpu->mem + fmt) : "";
        char *out = (char *)(cpu->mem + dst);
        char *o = out;
        uint32_t ap = va;
        while (*f) {
            if (*f == '%' && f[1]) {
                f++;
                while (*f == '-' || *f == '+' || *f == '0' || (*f >= '1' && *f <= '9')) f++;
                if (*f == 's') {
                    uint32_t sp = mem_r32(cpu, ap); ap += 4;
                    const char *s = sp ? (const char *)(cpu->mem + sp) : "(null)";
                    while (*s) *o++ = *s++;
                } else if (*f == 'd' || *f == 'i') {
                    int32_t v = (int32_t)mem_r32(cpu, ap); ap += 4;
                    o += sprintf(o, "%d", v);
                } else if (*f == 'u') {
                    uint32_t v = mem_r32(cpu, ap); ap += 4;
                    o += sprintf(o, "%u", v);
                } else if (*f == 'x' || *f == 'X') {
                    uint32_t v = mem_r32(cpu, ap); ap += 4;
                    o += sprintf(o, (*f == 'X') ? "%X" : "%x", v);
                } else if (*f == 'c') {
                    *o++ = (char)mem_r32(cpu, ap); ap += 4;
                } else {
                    *o++ = *f;
                }
                if (*f) f++;
            } else {
                *o++ = *f++;
            }
        }
        *o = '\0';
        stdcall_ret(cpu, 3, (uint32_t)(o - out));
        return;
    }
    if (strcasecmp(dll, "audiere.dll") == 0) {
        if (strcmp(name, "_AdrOpenDevice@8") == 0) {
            stdcall_ret(cpu, 2, recomp_audiere_open_device(cpu, arg32(cpu, 0), arg32(cpu, 1)));
            return;
        }
        if (strcmp(name, "_AdrOpenSampleSource@8") == 0) {
            stdcall_ret(cpu, 2, recomp_audiere_open_sample_source(cpu, arg32(cpu, 0), arg32(cpu, 1)));
            return;
        }
        if (strcmp(name, "_AdrOpenSound@12") == 0) {
            stdcall_ret(cpu, 3, recomp_audiere_open_sound(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2)));
            return;
        }
        int nargs = 0;
        const char *at = strrchr(name, '@');
        if (at && at[1] >= '0' && at[1] <= '9') nargs = atoi(at + 1) / 4;
        fprintf(stderr, "[audiere] stub %s (nargs=%d) -> 0\n", name, nargs);
        stdcall_ret(cpu, nargs, 0);
        return;
    }

    if (recomp_win32_sc_dispatch(cpu, dll, name)) {
        return;
    }

    extern int recomp_dm_dispatch(RecompCpu *cpu, const char *dll, const char *name);
    if (recomp_dm_dispatch(cpu, dll, name)) {
        return;
    }

    fprintf(stderr, "[win32] UNIMPLEMENTED IMPORT: %s!%s (ret=0x%08x, arg0=0x%08x, arg1=0x%08x)\n",
            dll, name, mem_r32(cpu, cpu->esp), arg32(cpu, 0), arg32(cpu, 1));
    cpu->halted = 1;
    cpu->exit_code = 3;
}
