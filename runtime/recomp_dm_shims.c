#include "recomp_cpu.h"
#include "recomp_import_handlers.h"

#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

/* --------------------------------------------------------------------------
 * Dark Messiah / Source Engine specific import shims
 * (FLS, Steam.dll, steam_api.dll, d3d9.dll bootstrap, etc.)
 * -------------------------------------------------------------------------- */
static inline uint32_t arg32(RecompCpu *cpu, int idx) {
    return mem_r32(cpu, cpu->esp + 4u + (uint32_t)idx * 4u);
}

static inline void stdcall_ret(RecompCpu *cpu, int num_args, uint32_t retval) {
    cpu->eax = retval;
    cpu->esp += 4u + (uint32_t)num_args * 4u;
}

static inline void cdecl_ret(RecompCpu *cpu, uint32_t retval) {
    cpu->eax = retval;
    cpu->esp += 4u;
}

/* Fiber Local Storage (FLS) for MSVC 2005 CRT across all 22 Source DLLs */
#define MAX_FLS_SLOTS 128
static pthread_mutex_t g_fls_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint8_t g_fls_used[MAX_FLS_SLOTS];
static __thread uint32_t g_fls_vals[MAX_FLS_SLOTS];

RecompFn recomp_resolve_import_handler(const char *dll, const char *name) {
    (void)dll;
    (void)name;
    return NULL;
}

int recomp_dm_dispatch(RecompCpu *cpu, const char *dll, const char *name) {
    /* FLS (Fiber Local Storage) */
    if (strcmp(name, "FlsAlloc") == 0) {
        pthread_mutex_lock(&g_fls_mtx);
        uint32_t slot = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < MAX_FLS_SLOTS; ++i) {
            if (!g_fls_used[i]) {
                g_fls_used[i] = 1;
                g_fls_vals[i] = 0;
                slot = i;
                break;
            }
        }
        pthread_mutex_unlock(&g_fls_mtx);
        stdcall_ret(cpu, 1, slot);
        return 1;
    }
    if (strcmp(name, "FlsGetValue") == 0) {
        uint32_t idx = arg32(cpu, 0);
        uint32_t v = (idx < MAX_FLS_SLOTS) ? g_fls_vals[idx] : 0u;
        stdcall_ret(cpu, 1, v);
        return 1;
    }
    if (strcmp(name, "FlsSetValue") == 0) {
        uint32_t idx = arg32(cpu, 0);
        uint32_t val = arg32(cpu, 1);
        if (idx < MAX_FLS_SLOTS) g_fls_vals[idx] = val;
        stdcall_ret(cpu, 2, (idx < MAX_FLS_SLOTS) ? 1u : 0u);
        return 1;
    }
    if (strcmp(name, "FlsFree") == 0) {
        uint32_t idx = arg32(cpu, 0);
        pthread_mutex_lock(&g_fls_mtx);
        if (idx < MAX_FLS_SLOTS) g_fls_used[idx] = 0;
        pthread_mutex_unlock(&g_fls_mtx);
        stdcall_ret(cpu, 1, 1u);
        return 1;
    }

    if (strcmp(name, "GetSystemTimeAsFileTime") == 0) {
        uint32_t dst = arg32(cpu, 0);
        if (dst) {
            struct timeval tv;
            gettimeofday(&tv, NULL);
            uint64_t ft = ((uint64_t)tv.tv_sec + 11644473600ULL) * 10000000ULL + (uint64_t)tv.tv_usec * 10ULL;
            mem_w32(cpu, dst + 0u, (uint32_t)(ft & 0xFFFFFFFFu));
            mem_w32(cpu, dst + 4u, (uint32_t)(ft >> 32));
        }
        stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "IsProcessorFeaturePresent") == 0) {
        uint32_t feat = arg32(cpu, 0);
        /* 3=MMX, 6=SSE, 10=SSE2, 12=CMPXCHG16B */
        uint32_t ok = (feat == 3u || feat == 6u || feat == 10u) ? 1u : 0u;
        stdcall_ret(cpu, 1, ok);
        return 1;
    }
    if (strcmp(name, "EncodePointer") == 0 || strcmp(name, "DecodePointer") == 0) {
        stdcall_ret(cpu, 1, arg32(cpu, 0));
        return 1;
    }
    if (strcmp(name, "SetUnhandledExceptionFilter") == 0) {
        stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "InitializeCriticalSectionAndSpinCount") == 0) {
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }

    if (strcmp(name, "InterlockedCompareExchange") == 0) {
        uint32_t dst = arg32(cpu, 0), exch = arg32(cpu, 1), comp = arg32(cpu, 2);
        uint32_t expected = comp;
        __atomic_compare_exchange_n((uint32_t *)(cpu->mem + dst), &expected, exch, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
        stdcall_ret(cpu, 3, expected);
        return 1;
    }
    if (strcmp(name, "InterlockedExchange") == 0) {
        uint32_t dst = arg32(cpu, 0), val = arg32(cpu, 1);
        uint32_t prev = __atomic_exchange_n((uint32_t *)(cpu->mem + dst), val, __ATOMIC_SEQ_CST);
        stdcall_ret(cpu, 2, prev);
        return 1;
    }
    if (strcmp(name, "InterlockedExchangeAdd") == 0) {
        uint32_t dst = arg32(cpu, 0), val = arg32(cpu, 1);
        uint32_t prev = __atomic_fetch_add((uint32_t *)(cpu->mem + dst), val, __ATOMIC_SEQ_CST);
        stdcall_ret(cpu, 2, prev);
        return 1;
    }
    if (strcmp(name, "InterlockedIncrement") == 0) {
        uint32_t dst = arg32(cpu, 0);
        uint32_t nv = __atomic_add_fetch((uint32_t *)(cpu->mem + dst), 1u, __ATOMIC_SEQ_CST);
        stdcall_ret(cpu, 1, nv);
        return 1;
    }
    if (strcmp(name, "InterlockedDecrement") == 0) {
        uint32_t dst = arg32(cpu, 0);
        uint32_t nv = __atomic_sub_fetch((uint32_t *)(cpu->mem + dst), 1u, __ATOMIC_SEQ_CST);
        stdcall_ret(cpu, 1, nv);
        return 1;
    }
    if (strcmp(name, "IsDebuggerPresent") == 0) {
        stdcall_ret(cpu, 0, 0u);
        return 1;
    }
    if (strcmp(name, "OutputDebugStringA") == 0) {
        uint32_t p = arg32(cpu, 0);
        if (p) fprintf(stderr, "[OutputDebugStringA] %s", (const char *)(cpu->mem + p));
        stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "SetErrorMode") == 0) {
        stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "DebugBreak") == 0) {
        stdcall_ret(cpu, 0, 0u);
        return 1;
    }
    if (strcmp(name, "GetEnvironmentVariableA") == 0) {
        uint32_t pname = arg32(cpu, 0), pbuf = arg32(cpu, 1), nsize = arg32(cpu, 2);
        const char *ename = pname ? (const char *)(cpu->mem + pname) : "";
        const char *val = NULL;
        if (strcasecmp(ename, "PATH") == 0) val = "C:\\DarkMessiah\\bin;C:\\DarkMessiah";
        else if (strcasecmp(ename, "SteamAppId") == 0) val = "2100";
        else val = getenv(ename);
        if (!val) {
            stdcall_ret(cpu, 3, 0u);
            return 1;
        }
        uint32_t len = (uint32_t)strlen(val);
        if (pbuf && nsize > len) {
            memcpy(cpu->mem + pbuf, val, len + 1u);
            stdcall_ret(cpu, 3, len);
        } else {
            stdcall_ret(cpu, 3, len + 1u);
        }
        return 1;
    }
    if (strcmp(name, "SetEnvironmentVariableA") == 0) {
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "GetThreadPriority") == 0) {
        stdcall_ret(cpu, 1, 0u); /* THREAD_PRIORITY_NORMAL */
        return 1;
    }
    if (strcmp(name, "SetThreadPriority") == 0) {
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "SetThreadAffinityMask") == 0) {
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "SuspendThread") == 0 || strcmp(name, "ResumeThread") == 0) {
        /* Return 1 (previous suspend count) so Source's CAsyncFileSystem::Suspend()
         * does not spin-wait for POSIX pthread suspension. */
        stdcall_ret(cpu, 1, 1u);
        return 1;
    }
    if (strcmp(name, "SwitchToThread") == 0) {
        sched_yield();
        stdcall_ret(cpu, 0, 1u);
        return 1;
    }
    if (strcmp(name, "GetCurrentThread") == 0) {
        stdcall_ret(cpu, 0, 0xFFFFFFFEu);
        return 1;
    }
    if (strcmp(name, "GetCurrentProcess") == 0) {
        stdcall_ret(cpu, 0, 0xFFFFFFFFu);
        return 1;
    }
    if (strcmp(name, "DuplicateHandle") == 0) {
        uint32_t hsrc = arg32(cpu, 1), ptgt = arg32(cpu, 3);
        if (ptgt) mem_w32(cpu, ptgt, hsrc);
        stdcall_ret(cpu, 7, 1u);
        return 1;
    }
    if (strcmp(name, "GetExitCodeThread") == 0 || strcmp(name, "GetExitCodeProcess") == 0) {
        uint32_t pcode = arg32(cpu, 1);
        if (pcode) mem_w32(cpu, pcode, 0u);
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "GetUserDefaultLCID") == 0 || strcmp(name, "GetSystemDefaultLCID") == 0) {
        stdcall_ret(cpu, 0, 0x0409u); /* en-US */
        return 1;
    }
    if (strcmp(name, "GetUserDefaultLangID") == 0 || strcmp(name, "GetSystemDefaultLangID") == 0 ||
        strcmp(name, "GetUserDefaultUILanguage") == 0 || strcmp(name, "GetSystemDefaultUILanguage") == 0) {
        stdcall_ret(cpu, 0, 0x0409u);
        return 1;
    }
    if (strcmp(name, "IsValidLocale") == 0) {
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "IsValidCodePage") == 0) {
        stdcall_ret(cpu, 1, 1u);
        return 1;
    }
    if (strcmp(name, "GetLocaleInfoA") == 0) {
        uint32_t lctype = arg32(cpu, 1), pbuf = arg32(cpu, 2), cch = arg32(cpu, 3);
        const char *val = "1252";
        if ((lctype & 0xFFFFu) == 0x0001u || (lctype & 0xFFFFu) == 0x0002u) val = "English";
        else if ((lctype & 0xFFFFu) == 0x0003u) val = "ENU";
        else if ((lctype & 0xFFFFu) == 0x000Eu) val = ".";
        else if ((lctype & 0xFFFFu) == 0x000Fu) val = ",";
        uint32_t len = (uint32_t)strlen(val) + 1u;
        if (pbuf && cch >= len) memcpy(cpu->mem + pbuf, val, len);
        stdcall_ret(cpu, 4, len);
        return 1;
    }
    if (strcmp(name, "EnumSystemLocalesA") == 0) {
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "RegisterWindowMessageA") == 0 || strcmp(name, "RegisterWindowMessageW") == 0) {
        static uint32_t next_msg = 0xC001u;
        stdcall_ret(cpu, 1, next_msg++);
        return 1;
    }
    if (strcmp(name, "OleInitialize") == 0 || strcmp(name, "CoInitialize") == 0) {
        stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "OleUninitialize") == 0 || strcmp(name, "CoUninitialize") == 0) {
        stdcall_ret(cpu, 0, 0u);
        return 1;
    }
    if (strcmp(name, "CoInitializeEx") == 0) {
        stdcall_ret(cpu, 2, 0u);
        return 1;
    }
    if (strcmp(name, "GetFullPathNameA") == 0) {
        uint32_t pfn = arg32(cpu, 0), nbuf = arg32(cpu, 1), pbuf = arg32(cpu, 2), ppart = arg32(cpu, 3);
        const char *fn = pfn ? (const char *)(cpu->mem + pfn) : "";
        char tmp[512];
        if (fn[0] && fn[1] == ':') snprintf(tmp, sizeof(tmp), "%s", fn);
        else snprintf(tmp, sizeof(tmp), "C:\\DarkMessiah\\%s", fn);
        uint32_t len = (uint32_t)strlen(tmp);
        if (pbuf && nbuf > len) {
            memcpy(cpu->mem + pbuf, tmp, len + 1u);
            if (ppart) {
                const char *sl = strrchr(tmp, '\\');
                mem_w32(cpu, ppart, sl ? (pbuf + (uint32_t)(sl - tmp + 1)) : pbuf);
            }
            stdcall_ret(cpu, 4, len);
        } else {
            stdcall_ret(cpu, 4, len + 1u);
        }
        return 1;
    }

    /* WSOCK32.dll / WS2_32.dll */
    if (strcasecmp(dll, "WSOCK32.dll") == 0 || strcasecmp(dll, "WS2_32.dll") == 0) {
        if (strcmp(name, "ord#115") == 0 || strcmp(name, "WSAStartup") == 0) {
            uint32_t ver = arg32(cpu, 0), pdata = arg32(cpu, 1);
            if (pdata) {
                memset(cpu->mem + pdata, 0, 400);
                mem_w16(cpu, pdata + 0u, (uint16_t)(ver & 0xFFFFu));
                mem_w16(cpu, pdata + 2u, 0x0202u);
            }
            stdcall_ret(cpu, 2, 0u);
            return 1;
        }
        if (strcmp(name, "ord#116") == 0 || strcmp(name, "WSACleanup") == 0) {
            stdcall_ret(cpu, 0, 0u);
            return 1;
        }
        if (strcmp(name, "ord#111") == 0 || strcmp(name, "WSAGetLastError") == 0) {
            stdcall_ret(cpu, 0, 0u);
            return 1;
        }
    }
    /* Steam.dll / steam_api.dll offline shims */
    if (strcasecmp(dll, "Steam.dll") == 0 || strcasecmp(dll, "steam_api.dll") == 0) {
        if (strcmp(name, "_f") == 0) {
            extern uint32_t recomp_dm_get_steam_interface(RecompCpu *cpu);
            uint32_t ver_va = arg32(cpu, 0);
            const char *ver = ver_va ? (const char *)(cpu->mem + ver_va) : "";
            uint32_t iface = recomp_dm_get_steam_interface(cpu);
            fprintf(stderr, "[steam-shim] Steam.dll!_f(\"%s\") -> 0x%08x\n", ver, iface);
            cdecl_ret(cpu, iface);
            return 1;
        }
        fprintf(stderr, "[steam-shim] %s!%s(arg0=0x%08x, arg1=0x%08x)\n",
                dll, name, arg32(cpu, 0), arg32(cpu, 1));
        if (strcmp(name, "SteamAPI_Init") == 0) {
            cdecl_ret(cpu, 1u);
            return 1;
        }
        if (strcmp(name, "SteamAPI_Shutdown") == 0) {
            cdecl_ret(cpu, 0u);
            return 1;
        }
        if (strcmp(name, "SteamStartup") == 0 || strcmp(name, "SteamCleanup") == 0) {
            cdecl_ret(cpu, 1u);
            return 1;
        }
        if (strcmp(name, "SteamIsAppSubscribed") == 0) {
            uint32_t p_sub = arg32(cpu, 1);
            uint32_t p_pend = arg32(cpu, 2);
            if (p_sub) mem_w32(cpu, p_sub, 1u);
            if (p_pend) mem_w32(cpu, p_pend, 0u);
            cdecl_ret(cpu, 1u);
            return 1;
        }
        /* Default cdecl return 0 for unrecognized Steam calls (logged above) */
        cdecl_ret(cpu, 0u);
        return 1;
    }

    /* Direct3D 9 entry point (to be wired to full D3D9->Vulkan backend in Phase 2) */
    if (strcasecmp(dll, "d3d9.dll") == 0 && strcmp(name, "Direct3DCreate9") == 0) {
        fprintf(stderr, "[d3d9] Direct3DCreate9(sdk_ver=0x%08x) — Phase 2 D3D9->Vulkan hook!\n",
                arg32(cpu, 0));
        stdcall_ret(cpu, 1, 0u);
        return 1;
    }

    return 0;
}
