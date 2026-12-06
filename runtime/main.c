#include "recomp_cpu.h"
#include "recomp_hal.h"
#include "dm_dll_map.h"

#include <pthread.h>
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
#include <sys/stat.h>
void ps4_trace(const char *msg) {
    static int s_init = 0;
    if (!s_init) { s_init = 1; mkdir("/data/darkmessiah", 0777); }
    FILE *f = fopen("/data/darkmessiah/dm_ps4.log", "a");
    if (f) { fprintf(f, "%s\n", msg ? msg : ""); fclose(f); }
}
void ps4_log_memory(const char *tag) { (void)tag; }
volatile const char *g_ps4_wd_phase = "boot";
volatile uint64_t g_ps4_wd_frame = 0;
volatile uint32_t g_ps4_draw_stage = 0;
volatile uint32_t g_ps4_wd_flip_stage = 0;
int sc2_ps4_profile_guest = 0;
void sc2_gap_com_enter(void) {}
void sc2_gap_com_leave(void) {}
void sc2_audio_bilan(void) {}
void hal_sc2_set_gamma_ramp(const uint16_t r[256], const uint16_t g[256], const uint16_t b[256]) { (void)r; (void)g; (void)b; }
#define RECOMP_ARENA_SIZE (0x60000000u) /* 1.5 GB flat 32-bit arena on PS4 */
#else
#define RECOMP_ARENA_SIZE (0x7F000000u) /* ~2 GB flat 32-bit arena on Linux */
#endif
#define RECOMP_STACK_TOP  0x04800000u   /* 8 MB stack above 0x00400000..0x02DC0000 DLLs */
#define RECOMP_HEAP_BASE  0x26000000u   /* Above native engine/server/client (0x20000000..0x245B5000) */

int main(int argc, char **argv) {
    g_recomp_main_thread = pthread_self();

#ifdef __PS4__
    const char *root_dir = "/data/darkmessiah";
    ps4_trace("[dm-ps4] Dark Messiah PS4 booting...");
#else
    const char *root_dir = "data/Dark Messiah Might and Magic Single Player";
#endif
    const char *screenshot = NULL;
    const char *game_args = "-game mm -sw -w 1280 -h 720 -novid -console";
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
        if (access("/data/darkmessiah/dm-spirv.pak", R_OK) == 0)
            setenv("SC2_SPIRV_PACK", "/data/darkmessiah/dm-spirv.pak", 0);
        else if (access("/app0/data/dm-spirv.pak", R_OK) == 0)
            setenv("SC2_SPIRV_PACK", "/app0/data/dm-spirv.pak", 0);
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
    cpu.mem = (uint8_t *)calloc(1, cpu.mem_size);
    if (!cpu.mem) {
        fprintf(stderr, "[dm] Failed to allocate %u-byte guest arena\n", cpu.mem_size);
        hal_shutdown();
        return 1;
    }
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
    for (uint32_t i = 0; i < DM_DLL_MAP_COUNT; ++i) {
        char full_path[1024];
        const char *load_path = g_dm_dll_map[i].override_path;
#ifdef __PS4__
        if (load_path) {
            const char *bn = strrchr(load_path, '/');
            snprintf(full_path, sizeof(full_path), "%s/reconstructed/%s", root_dir, bn ? bn + 1 : load_path);
            if (access(full_path, R_OK) != 0) {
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
            fprintf(stderr, "[dm] Failed to load %s\n", load_path);
            free(cpu.mem);
            hal_shutdown();
            return 1;
        }
    }

    /* 2. Rebind cross-DLL IAT slots now that all exports are registered */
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
    const char *boot_dlls[] = { "tier0.dll", "vstdlib.dll", "launcher.dll" };
    for (size_t i = 0; i < sizeof(boot_dlls) / sizeof(boot_dlls[0]); ++i) {
        uint32_t base = recomp_find_module_base(boot_dlls[i]);
        if (base) {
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

    /* 4. Invoke bin/launcher.dll!LauncherMain(hInstance, hPrevInstance, lpCmdLine, nCmdShow) */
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
    recomp_call(&cpu, launcher_main);

    fprintf(stderr, "[dm] LauncherMain returned eax=0x%08x halted=%d exit=%u calls=%llu\n",
            cpu.eax, cpu.halted, cpu.exit_code, (unsigned long long)cpu.call_count);

    free(cpu.mem);
    hal_shutdown();
    return (int)cpu.exit_code;
}
