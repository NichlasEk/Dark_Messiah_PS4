#include "recomp_cpu.h"
#include "dm_load_profile.h"
#include "dm_image_workers.h"
#include "recomp_hal.h"
#include "dm_dll_map.h"

#include <pthread.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

uint8_t *g_recomp_mem = NULL;
uint32_t g_recomp_mem_size = 0;
pthread_t g_recomp_main_thread;

extern void recomp_set_game_root(const char *root);
extern void recomp_rebind_all_imports(RecompCpu *cpu);
extern uint32_t recomp_ensure_module_attached(RecompCpu *cpu, uint32_t base);

#ifdef __PS4__
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
static int g_ps4_log_fd = -1;
void ps4_trace(const char *msg) {
    if (!msg) return;
    if (g_ps4_log_fd < 0) {
        mkdir("/data/darkmessiah", 0777);
        g_ps4_log_fd = open("/data/darkmessiah/dm_ps4.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
    }
    if (g_ps4_log_fd >= 0) {
        size_t n = strlen(msg);
        if (n) (void)write(g_ps4_log_fd, msg, n);
        (void)write(g_ps4_log_fd, "\n", 1);
    }
}
void ps4_log_memory(const char *tag) {
    size_t flexible = 0, largest = 0;
    off_t offset = 0;
    int fr = sceKernelAvailableFlexibleMemorySize((size_t)&flexible);
    int dr = sceKernelAvailableDirectMemorySize(0, (off_t)sceKernelGetDirectMemorySize(),
                                                16384, (off_t)&offset, (size_t)&largest);
    char line[160];
    snprintf(line, sizeof line, "[memory-pools] event=%s flex_rc=%d flex=%zu direct_rc=%d direct=%zu",
             tag ? tag : "?", fr, flexible, dr, largest);
    ps4_trace(line);
}
volatile const char *g_ps4_wd_phase = "boot";
volatile uint64_t g_ps4_wd_frame = 0;
volatile uint32_t g_ps4_draw_stage = 0;
volatile uint32_t g_ps4_wd_flip_stage = 0;
int sc2_ps4_profile_guest = 0;
void sc2_gap_com_enter(void) {}
void sc2_gap_com_leave(void) {}
void sc2_audio_bilan(void) {}
volatile float g_ps4_gamma_exp = 0.80f; /* balanced sRGB lift without washing out blacks; adjusted live by SetGammaRamp */
void hal_sc2_set_gamma_ramp(const uint16_t r[256], const uint16_t g[256], const uint16_t b[256]) {
    (void)r; (void)b;
    if (!g) return;
    float mid = (float)g[128] / 65535.0f;
    if (mid < 0.05f) mid = 0.05f;
    if (mid > 0.95f) mid = 0.95f;
    /* ramp_exp = log(mid)/log(0.5): ~0.454 at default mat_monitorgamma=2.2 (<0.454 brighter, >0.454 darker).
     * Center at 0.80f so we never double-gamma the sRGB backbuffer into overexposed white/bloom. */
    float ramp_exp = logf(mid) / -0.69314718f;
    float exp_val = 0.80f + (ramp_exp - 0.454f);
    if (exp_val < 0.55f) exp_val = 0.55f;
    if (exp_val > 1.50f) exp_val = 1.50f;
    g_ps4_gamma_exp = exp_val;
}
static void ps4_crash_sig(int sig) {
    void **fp = (void **)__builtin_frame_address(0);
    uintptr_t bt[6] = { 0 };
    for (int i = 0; i < 6 && fp && ((uintptr_t)fp & 7u) == 0 && (uintptr_t)fp > 0x10000u; ++i) {
        bt[i] = (uintptr_t)fp[1];
        void **next = (void **)fp[0];
        if (next <= fp || (uintptr_t)next - (uintptr_t)fp > 0x100000u) break;
        fp = next;
    }
    char m[256];
    snprintf(m, sizeof(m), "[CRASH] sig=%d phase=%s draw=%u frame=%llu ref=%p bt=%lx,%lx,%lx,%lx,%lx,%lx",
             sig, g_ps4_wd_phase ? g_ps4_wd_phase : "?", (unsigned)g_ps4_draw_stage, (unsigned long long)g_ps4_wd_frame,
             (void *)&ps4_crash_sig,
             (unsigned long)bt[0], (unsigned long)bt[1], (unsigned long)bt[2],
             (unsigned long)bt[3], (unsigned long)bt[4], (unsigned long)bt[5]);
    ps4_trace(m);
    _exit(128 + sig);
}
#define RECOMP_ARENA_SIZE (0x78000000u) /* 1920 MB WB_ONION DirectMemory on PS4 (leaves ~2.9 GB for GPU!) */
#else
#define RECOMP_ARENA_SIZE (0x7F000000u) /* ~2 GB flat 32-bit arena on Linux */
#endif
#define RECOMP_STACK_TOP  0x04800000u   /* 8 MB stack above 0x00400000..0x02DC0000 DLLs */
#define RECOMP_HEAP_BASE  0x26000000u   /* Above native engine/server/client (0x20000000..0x245B5000) */

int main(int argc, char **argv) {
    g_recomp_main_thread = pthread_self();

#ifdef __PS4__
    const char *root_dir = "/data/darkmessiah";
    mkdir("/data/darkmessiah", 0777);
    unlink("/data/darkmessiah/dm_ps4.log");
    freopen("/data/darkmessiah/dm_ps4.log", "a", stderr);
    setvbuf(stderr, NULL, _IONBF, 0);
    signal(SIGSEGV, ps4_crash_sig);
    signal(SIGBUS, ps4_crash_sig);
    signal(SIGILL, ps4_crash_sig);
    signal(SIGABRT, ps4_crash_sig);
    setenv("SC2_VK_ANNEAU_MO", "32", 0);
    ps4_trace("[dm-ps4] Dark Messiah PS4 booting...");
    ps4_log_memory("boot");
#else
    const char *root_dir = "data/Dark Messiah Might and Magic Single Player";
#endif
    dm_load_init();
    const char *screenshot = NULL;
#ifdef __PS4__
    const char *game_args = "-game mm -sw -w 1280 -h 720 +mat_disable_bloom 1 +mat_colorcorrection 0 +r_shadowrendertotexture 0 +r_waterforceexpensive 0 +r_waterforcereflectentities 0 +r_drawdetailprops 0 +r_rootlod 1 +cl_ragdoll_collide 0 +dsp_slow_cpu 1 +dsp_enhance_stereo 0 +snd_pitchquality 0";
#else
    const char *game_args = "-game mm -sw -w 1280 -h 720";
#endif
    int headless = 0;
    int max_frames = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--headless") == 0) {
            headless = 1;
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshot = argv[++i];
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            max_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--args") == 0 && i + 1 < argc) {
            game_args = argv[++i];
        } else {
            root_dir = argv[i];
        }
    }
    recomp_set_game_root(root_dir);
#ifdef __PS4__
    if (!getenv("SC2_SPIRV_PACK")) {
        struct stat st;
        if (stat("/app0/data/dm-spirv-atlas1.pak", &st) == 0)
            setenv("SC2_SPIRV_PACK", "/app0/data/dm-spirv-atlas1.pak", 0);
        else
            setenv("SC2_SPIRV_PACK", "/data/darkmessiah/dm-spirv-atlas1.pak", 0);
    }
#else
    if (!getenv("SC2_SPIRV_PACK") && access("data/dm-spirv.pak", R_OK) == 0) {
        setenv("SC2_SPIRV_PACK", "data/dm-spirv.pak", 0);
    }
#endif

    if (hal_init(1280, 720, "Dark Messiah of Might and Magic (Static Recomp - Wayland)",
                 headless, screenshot, max_frames) != 0) {
        fprintf(stderr, "[dm] HAL init failed\n");
        return 1;
    }

    RecompCpu cpu;
    memset(&cpu, 0, sizeof(cpu));
    cpu.mem_size = RECOMP_ARENA_SIZE;
#ifdef __PS4__
    ps4_trace("[dm-ps4] allocating guest arena via DirectMemory (WB_ONION)");
    off_t dm_off = 0;
    void *dm_base = NULL;
    static const size_t k_arena_try[] = { 0x78000000u, 0x68000000u, 0x50000000u };
    for (size_t ti = 0; ti < 3; ++ti) {
        size_t want = k_arena_try[ti];
        if (sceKernelAllocateDirectMemory(0, (off_t)sceKernelGetDirectMemorySize(), want, 0x200000u, ORBIS_KERNEL_WB_ONION, &dm_off) == 0 &&
            sceKernelMapDirectMemory(&dm_base, want, 0x3, 0, dm_off, 0x200000u) == 0 && dm_base) {
            memset(dm_base, 0, want);
            cpu.mem = (uint8_t *)dm_base;
            cpu.mem_size = (uint32_t)want;
            char amsg[96];
            snprintf(amsg, sizeof(amsg), "[dm-ps4] arena OK: %u MB WB_ONION", (unsigned)(want >> 20));
            ps4_trace(amsg);
            break;
        }
    }
    if (!cpu.mem) {
        ps4_trace("[dm-ps4] DirectMemory arena failed!");
        hal_shutdown();
        return 1;
    }
#else
    cpu.mem = (uint8_t *)calloc(1, cpu.mem_size);
    if (!cpu.mem) {
        fprintf(stderr, "[dm] Failed to allocate %u-byte guest arena\n", cpu.mem_size);
        hal_shutdown();
        return 1;
    }
#endif
    g_recomp_mem = cpu.mem;
    g_recomp_mem_size = cpu.mem_size;
    {
        extern void sc2_set_active_cpu(RecompCpu *cpu);
        sc2_set_active_cpu(&cpu);
    }

    cpu.esp = RECOMP_STACK_TOP;
    cpu.heap_cursor = RECOMP_HEAP_BASE;
    cpu.fp_cw = 0x037Fu;
    cpu.fs0 = 0xFFFFFFFFu;
    cpu.fs_teb = 0x00100000u;

    /* Initialize minimal TEB self-pointer at fs:[0x18] and stack limits at fs:[4]/fs:[8] */
    mem_w32(&cpu, cpu.fs_teb + 0x00u, 0xFFFFFFFFu);
    mem_w32(&cpu, cpu.fs_teb + 0x04u, RECOMP_STACK_TOP);
    mem_w32(&cpu, cpu.fs_teb + 0x08u, RECOMP_STACK_TOP - 0x00800000u);
    mem_w32(&cpu, cpu.fs_teb + 0x18u, cpu.fs_teb);
    mem_w32(&cpu, cpu.fs_teb + 0x20u, 0x1000u); /* PID */
    mem_w32(&cpu, cpu.fs_teb + 0x24u, 0x1001u); /* TID */

    /* 1. Load all mapped Dark Messiah DLLs at their deterministic relocated bases */
#ifdef __PS4__
    ps4_trace("[dm-ps4] loading mapped DLLs...");
#endif
    for (uint32_t i = 0; i < DM_DLL_MAP_COUNT; ++i) {
        /* Route binkw32.dll to native FFmpeg-backed recomp_bink.c (~12x faster on PS4!) */
        if (strcasecmp(g_dm_dll_map[i].name, "binkw32.dll") == 0) continue;
        char full_path[1024];
        const char *load_path = g_dm_dll_map[i].override_path;
#ifdef __PS4__
        if (load_path) {
            const char *bn = strrchr(load_path, '/');
            snprintf(full_path, sizeof(full_path), "%s/reconstructed/%s", root_dir, bn ? bn + 1 : load_path);
            struct stat st;
            if (stat(full_path, &st) != 0) {
                snprintf(full_path, sizeof(full_path), "%s/bin/%s", root_dir, bn ? bn + 1 : load_path);
            }
            load_path = full_path;
        } else {
            snprintf(full_path, sizeof(full_path), "%s/%s", root_dir, g_dm_dll_map[i].rel_path);
            load_path = full_path;
        }
#else
        if (!load_path) {
            snprintf(full_path, sizeof(full_path), "%s/%s", root_dir, g_dm_dll_map[i].rel_path);
            load_path = full_path;
        }
#endif
        uint32_t entry = 0;
        if (recomp_load_pe_named(&cpu, load_path, g_dm_dll_map[i].name, g_dm_dll_map[i].base, &entry) != 0) {
#ifdef __PS4__
            char em[256]; snprintf(em, sizeof(em), "[dm-ps4] FAILED to load %s", load_path); ps4_trace(em);
#endif
            fprintf(stderr, "[dm] Failed to load %s\n", load_path);
#ifndef __PS4__
            free(cpu.mem);
#endif
            hal_shutdown();
            return 1;
        }
    }

    /* 2. Rebind cross-DLL IAT slots now that all exports are registered */
#ifdef __PS4__
    ps4_trace("[dm-ps4] all DLLs loaded, rebinding imports...");
#endif
    dm_load_mark("dlls-loaded");
    recomp_rebind_all_imports(&cpu);

    /* Pre-bind unicode.dll's unicows.lib manual-PE-lookup thunks to our USER32 W-trampolines */
    {
        extern int recomp_register_dynamic_import(const char *dll, const char *name);
        uint32_t ubase = recomp_find_module_base("unicode.dll");
        if (ubase) {
            static const struct { uint32_t rva; const char *fn; } u_thunks[] = {
                { 0xAF88u, "CreateWindowExW" },
                { 0xAF8Cu, "DefWindowProcW" },
                { 0xAF90u, "RegisterClassW" },
                { 0xAF94u, "UnregisterClassW" },
            };
            for (size_t i = 0; i < 4; ++i) {
                int idx = recomp_register_dynamic_import("user32.dll", u_thunks[i].fn);
                if (idx >= 0) {
                    mem_w32(&cpu, ubase + u_thunks[i].rva, RECOMP_IAT_TRAMPOLINE_BASE + (uint32_t)idx * 4u);
                }
            }
        }
    }

    /* 3. Attach core base DLLs in dependency order: tier0 -> vstdlib -> launcher */
#ifdef __PS4__
    ps4_trace("[dm-ps4] attaching core DLLs...");
#endif
    const char *boot_dlls[] = { "tier0.dll", "vstdlib.dll", "launcher.dll" };
    for (size_t i = 0; i < sizeof(boot_dlls) / sizeof(boot_dlls[0]); ++i) {
        uint32_t base = recomp_find_module_base(boot_dlls[i]);
        if (base) {
#ifdef __PS4__
            ps4_trace(boot_dlls[i]);
#endif
            recomp_ensure_module_attached(&cpu, base);
            if (cpu.halted) {
                fprintf(stderr, "[dm] Halted during DllMain(%s), exit_code=%u\n",
                        boot_dlls[i], cpu.exit_code);
                free(cpu.mem);
                hal_shutdown();
                return (int)cpu.exit_code;
            }
        }
    }

    dm_load_mark("dlls-attached");

    /* 4. Invoke bin/launcher.dll!LauncherMain(hInstance, hPrevInstance, lpCmdLine, nCmdShow) */
#ifdef __PS4__
    ps4_trace("[dm-ps4] entering LauncherMain...");
#endif
    uint32_t launcher_base = recomp_find_module_base("launcher.dll");
    uint32_t launcher_main = recomp_find_module_export("launcher.dll", "LauncherMain");
    if (!launcher_main) {
        fprintf(stderr, "[dm] Could not find launcher.dll!LauncherMain!\n");
        free(cpu.mem);
        hal_shutdown();
        return 1;
    }

    uint32_t cmdline_va = recomp_heap_alloc(&cpu, (uint32_t)strlen(game_args) + 16u, 1);
    memcpy(cpu.mem + cmdline_va, game_args, strlen(game_args) + 1u);

    fprintf(stderr, "[dm] Calling launcher.dll!LauncherMain @ 0x%08x (args=\"%s\")...\n",
            launcher_main, game_args);

    /* cdecl/stdcall args: (hInstance, hPrevInstance, lpCmdLine, nCmdShow) */
    push32(&cpu, 10u);          /* SW_SHOWDEFAULT */
    push32(&cpu, cmdline_va);   /* lpCmdLine */
    push32(&cpu, 0u);           /* hPrevInstance */
    push32(&cpu, launcher_base);/* hInstance */
    push32(&cpu, RECOMP_RETURN_SENTINEL);
    dm_load_mark("launcher-enter");
    recomp_call(&cpu, launcher_main);
    dm_image_workers_shutdown();
    dm_load_stop();

    fprintf(stderr, "[dm] LauncherMain returned eax=0x%08x halted=%d exit=%u calls=%llu\n",
            cpu.eax, cpu.halted, cpu.exit_code, (unsigned long long)cpu.call_count);

    /* Guest workers share cpu.mem and may still run after the frame limit or
     * LauncherMain returns. Keep this process-lifetime arena mapped until exit;
     * freeing it here races those workers. The OS reclaims it with the process. */
    hal_shutdown();
    return (int)cpu.exit_code;
}
