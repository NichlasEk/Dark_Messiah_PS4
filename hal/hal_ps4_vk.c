#include "dm_ui_state.h"
#include "recomp_hal.h"
#include "ps4_overlay.h"

#include <math.h>
#include <pthread.h>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_AUDIO_BUFS 256
#define VO_WIDTH       1920
#define VO_HEIGHT      1080
#define VO_BUFFERS     3
#define VO_ALIGN       0x200000u

/* --------------------------------------------------------------------------
 * Native PS4 Triple-Buffered 1080p sceVideoOut (2D Software Blit)
 * -------------------------------------------------------------------------- */
static int               g_vo_handle = -1;
static OrbisKernelEqueue g_vo_queue = 0;
static off_t             g_vo_dm_off = -1;
static void             *g_vo_base = NULL;
static uint32_t         *g_vo_scanout[VO_BUFFERS];
static size_t            g_vo_mem_size = 0;
static int64_t           g_vo_flips = 0;
static int               g_vo_registered = 0;
static int               g_vo_last_aspect = -1;

/* CPU-side game framebuffer (BGRA/ARGB32: 0xFFRRGGBB in little-endian = B,G,R,A) */
static uint32_t         *g_fb = NULL;
static int               g_fb_w = 640;
static int               g_fb_h = 480;
static int               g_fb_dirty = 0;
static uint32_t          g_next_tex_id = 1;

static uint16_t          g_lut_x43[1440];
static uint16_t          g_lut_x169[1920];
static uint16_t          g_lut_y[1080];
static int               g_lut_w = 0, g_lut_h = 0;

static int               g_width = 640;
static int               g_height = 480;
static int               g_max_frames = 0;
static int               g_frame_count = 0;
static uint32_t          g_last_present_ms = 0;
static uint32_t          g_last_poll_ms = 0;

static uint32_t         *g_cur_scanout = NULL;

static void rebuild_scale_luts(int sw, int sh) {
    if (sw <= 0 || sh <= 0) return;
    if (sw == g_lut_w && sh == g_lut_h) return;
    for (int x = 0; x < 1440; ++x) g_lut_x43[x]  = (uint16_t)((x * sw) / 1440);
    for (int x = 0; x < 1920; ++x) g_lut_x169[x] = (uint16_t)((x * sw) / 1920);
    for (int y = 0; y < 1080; ++y) g_lut_y[y]    = (uint16_t)((y * sh) / 1080);
    g_lut_w = sw;
    g_lut_h = sh;
}

static int ps4_video_init(void) {
    extern void ps4_trace(const char *msg);
    const size_t img_size = (size_t)VO_WIDTH * VO_HEIGHT * 4u;
    g_vo_mem_size = (img_size * VO_BUFFERS + VO_ALIGN - 1u) & ~((size_t)VO_ALIGN - 1u);

    g_vo_handle = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, NULL);
    if (g_vo_handle < 0) {
        ps4_trace("  [vo-ERR] sceVideoOutOpen failed");
        return -1;
    }
    if (sceKernelCreateEqueue(&g_vo_queue, "sc-flips") < 0 ||
        sceVideoOutAddFlipEvent(g_vo_queue, g_vo_handle, NULL) < 0 ||
        sceKernelAllocateDirectMemory(0, (off_t)sceKernelGetDirectMemorySize(), g_vo_mem_size,
                                      VO_ALIGN, 3 /* WB_ONION */, &g_vo_dm_off) < 0 ||
        sceKernelMapDirectMemory(&g_vo_base, g_vo_mem_size, 0x33, 0, g_vo_dm_off, VO_ALIGN) < 0) {
        ps4_trace("  [vo-ERR] DirectMemory / Equeue failed");
        return -1;
    }
    memset(g_vo_base, 0, g_vo_mem_size);
    void *ptrs[VO_BUFFERS];
    for (int i = 0; i < VO_BUFFERS; ++i) {
        g_vo_scanout[i] = (uint32_t *)((uint8_t *)g_vo_base + (size_t)i * img_size);
        ptrs[i] = g_vo_scanout[i];
    }
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000u /* B8G8R8A8_SRGB */, 1, 0, VO_WIDTH, VO_HEIGHT, VO_WIDTH);
    if (sceVideoOutRegisterBuffers(g_vo_handle, 0, ptrs, VO_BUFFERS, &attr) < 0) {
        ps4_trace("  [vo-ERR] sceVideoOutRegisterBuffers failed");
        return -1;
    }
    g_vo_registered = 1;
    sceVideoOutSetFlipRate(g_vo_handle, 0);
    g_fb = (uint32_t *)calloc(640u * 480u, sizeof(uint32_t));
    rebuild_scale_luts(640, 480);
    ps4_trace("  [vo] 1080p triple-buffered sceVideoOut OK");
    return 0;
}

static void ps4_video_shutdown(void) {
    if (g_vo_registered) sceVideoOutUnregisterBuffers(g_vo_handle, 0);
    if (g_vo_handle >= 0) sceVideoOutClose(g_vo_handle);
    if (g_vo_queue) sceKernelDeleteEqueue(g_vo_queue);
    if (g_vo_base) sceKernelMunmap(g_vo_base, g_vo_mem_size);
    if (g_vo_dm_off >= 0) sceKernelReleaseDirectMemory(g_vo_dm_off, g_vo_mem_size);
    free(g_fb);
    g_fb = NULL;
    g_vo_registered = 0;
    g_vo_handle = -1;
    g_vo_queue = 0;
    g_vo_base = NULL;
    g_vo_dm_off = -1;
}

/* --------------------------------------------------------------------------
 * Input state (ScePad -> StarCraft Win32 virtual mouse + keyboard)
 * -------------------------------------------------------------------------- */
extern void recomp_post_win32_msg(uint32_t hwnd, uint32_t msg, uint32_t wp, uint32_t lp);
static void sc2_push_msg(uint32_t msg, uint32_t wp, uint32_t lp);
static inline void ps4_post_win32_msg(uint32_t hwnd, uint32_t msg, uint32_t wp, uint32_t lp) {
    recomp_post_win32_msg(hwnd, msg, wp, lp);
    sc2_push_msg(msg, wp, lp);
}
#define recomp_post_win32_msg ps4_post_win32_msg

static int g_user_id = -1;
static int g_pad_handle = -1;
static uint32_t g_prev_buttons = 0;
static uint32_t g_prev_dir_mask = 0;
static uint32_t g_key_queue_vk[32];
static int      g_key_queue_dn[32];
static int      g_key_q_head = 0, g_key_q_tail = 0;

static float    g_cursor_x = 640.0f;
static float    g_cursor_y = 360.0f;
static int      g_mouse_x = 640;
static int      g_mouse_y = 360;
static int      g_fps_mode = 0;
static uint32_t g_last_setcursor_ms = 0;
static uint32_t g_mouse_mk = 0;
static uint32_t g_last_lclick_ms = 0;
static uint8_t  g_vk_down[256];

void hal_get_mouse_pos(int *out_x, int *out_y) {
    if (out_x) *out_x = g_mouse_x;
    if (out_y) *out_y = g_mouse_y;
}

void hal_set_mouse_pos(int x, int y) {
    if (x < 0) x = 0;
    if (x >= g_width) x = g_width - 1;
    if (y < 0) y = 0;
    if (y >= g_height) y = g_height - 1;
    g_mouse_x = x;
    g_mouse_y = y;
    g_cursor_x = (float)x;
    g_cursor_y = (float)y;
    int cx = g_width / 2, cy = g_height / 2;
    if (x >= cx - 8 && x <= cx + 8 && y >= cy - 8 && y <= cy + 8) {
        g_last_setcursor_ms = hal_get_time_ms();
        g_fps_mode = 1;
    }
}

int hal_get_vk_down(uint32_t vk) {
    return (vk < 256u) ? (g_vk_down[vk] != 0) : 0;
}

int hal_quit_requested(void) {
    return 0;
}

static void push_win32_key(uint32_t vk, int down) {
    if (vk < 256u) g_vk_down[vk] = down ? 1u : 0u;
    int next = (g_key_q_tail + 1) & 31;
    if (next != g_key_q_head) {
        g_key_queue_vk[g_key_q_tail] = vk;
        g_key_queue_dn[g_key_q_tail] = down;
        g_key_q_tail = next;
    }
    recomp_post_win32_msg(0, down ? 0x0100u : 0x0101u, vk, down ? 1u : 0xC0000001u);
}

int hal_pop_win32_key(uint32_t *out_vk, int *out_down, int remove) {
    if (g_key_q_head == g_key_q_tail) return 0;
    *out_vk = g_key_queue_vk[g_key_q_head];
    *out_down = g_key_queue_dn[g_key_q_head];
    if (remove) g_key_q_head = (g_key_q_head + 1) & 31;
    return 1;
}

uint32_t hal_get_time_ms(void) {
    return (uint32_t)(sceKernelGetProcessTime() / 1000ull);
}

/* --------------------------------------------------------------------------
 * Audio state (SceAudioOut 48 kHz S16 stereo software mixer)
 * -------------------------------------------------------------------------- */
typedef struct HalAudioBuf {
    int      used;
    uint8_t *pcm;
    uint32_t pcm_bytes;
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t bits;
    double   play_pos;
    int      playing;
    int      loop;
    float    gain_l;
    float    gain_r;
    float    vol_linear;
    float    pan_norm;
} HalAudioBuf;

static HalAudioBuf       g_abufs[MAX_AUDIO_BUFS];
static int               g_audio_port = -1;
static OrbisPthread      g_audio_thread;
static OrbisPthreadMutex g_audio_mutex;
static int               g_audio_running = 0;
static int               g_audio_stop = 0;
static const uint32_t    g_out_rate = 48000u;

/* Lock-protected 48 kHz stereo PCM ring buffer for Bink / streaming audio */
#define SC2_PCM_RING_FRAMES 65536u
static int16_t           g_sc2_pcm_ring[SC2_PCM_RING_FRAMES * 2u];
static uint32_t          g_sc2_pcm_r = 0;
static uint32_t          g_sc2_pcm_w = 0;

void hal_bink_push_pcm(const int16_t *stereo_s16, uint32_t frames) {
    if (!g_audio_running || !stereo_s16 || frames == 0u) return;
    scePthreadMutexLock(&g_audio_mutex);
    for (uint32_t i = 0; i < frames; ++i) {
        if ((g_sc2_pcm_w - g_sc2_pcm_r) >= (SC2_PCM_RING_FRAMES - 1u)) break;
        uint32_t idx = (g_sc2_pcm_w & (SC2_PCM_RING_FRAMES - 1u)) * 2u;
        g_sc2_pcm_ring[idx + 0u] = stereo_s16[i * 2u + 0u];
        g_sc2_pcm_ring[idx + 1u] = stereo_s16[i * 2u + 1u];
        g_sc2_pcm_w++;
    }
    scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_bink_flush_pcm(void) {
    if (!g_audio_running) return;
    scePthreadMutexLock(&g_audio_mutex);
    g_sc2_pcm_r = g_sc2_pcm_w;
    scePthreadMutexUnlock(&g_audio_mutex);
}

static void update_gains(HalAudioBuf *b) {
    float vl = b->vol_linear;
    float vr = b->vol_linear;
    if (b->pan_norm > 0.0f) vl *= (1.0f - b->pan_norm);
    if (b->pan_norm < 0.0f) vr *= (1.0f + b->pan_norm);
    b->gain_l = vl;
    b->gain_r = vr;
}

/* Audio callback unused in Dark Messiah (uses DirectSound -> hal_audio_*) */
extern void ps4_trace(const char *msg);

static void *ps4_audio_thread_fn(void *arg) {
    (void)arg;
    int16_t out[512 * 2];
    float mix[512 * 2];
    int reported_pcm = 0;

    for (;;) {
        scePthreadMutexLock(&g_audio_mutex);
        if (g_audio_stop) {
            scePthreadMutexUnlock(&g_audio_mutex);
            break;
        }
        memset(mix, 0, sizeof(mix));
        for (int bi = 1; bi < MAX_AUDIO_BUFS; ++bi) {
            HalAudioBuf *b = &g_abufs[bi];
            if (!b->used || !b->playing || !b->pcm || b->pcm_bytes == 0) continue;
            uint32_t fb = (b->bits / 8u) * b->channels;
            if (fb == 0) continue;
            uint32_t total_frames = b->pcm_bytes / fb;
            if (total_frames == 0) continue;
            double step = (double)b->sample_rate / (double)g_out_rate;

            for (int i = 0; i < 512; ++i) {
                uint32_t idx = (uint32_t)b->play_pos;
                if (idx >= total_frames) {
                    if (b->loop) {
                        b->play_pos = fmod(b->play_pos, (double)total_frames);
                        idx = (uint32_t)b->play_pos;
                    } else {
                        b->playing = 0;
                        b->play_pos = 0.0;
                        break;
                    }
                }
                float sl = 0.0f, sr = 0.0f;
                const uint8_t *p = b->pcm + idx * fb;
                if (b->bits == 16) {
                    int16_t s0;
                    memcpy(&s0, p, 2);
                    sl = s0 / 32768.0f;
                    if (b->channels >= 2) {
                        int16_t s1;
                        memcpy(&s1, p + 2, 2);
                        sr = s1 / 32768.0f;
                    } else {
                        sr = sl;
                    }
                } else {
                    sl = ((int)p[0] - 128) / 128.0f;
                    sr = (b->channels >= 2) ? (((int)p[1] - 128) / 128.0f) : sl;
                }
                mix[i * 2 + 0] += sl * b->gain_l;
                mix[i * 2 + 1] += sr * b->gain_r;
                b->play_pos += step;
            }
        }
        int fmod_signal = 0;
        /* Mix SC2 FMOD Ex 48 kHz stereo ring buffer */
        for (int i = 0; i < 512; ++i) {
            if (g_sc2_pcm_r != g_sc2_pcm_w) {
                uint32_t idx = (g_sc2_pcm_r & (SC2_PCM_RING_FRAMES - 1u)) * 2u;
                if (!reported_pcm && (g_sc2_pcm_ring[idx] || g_sc2_pcm_ring[idx + 1])) fmod_signal = 1;
                mix[i * 2 + 0] += g_sc2_pcm_ring[idx + 0] / 32768.0f;
                mix[i * 2 + 1] += g_sc2_pcm_ring[idx + 1] / 32768.0f;
                g_sc2_pcm_r++;
            }
        }
        scePthreadMutexUnlock(&g_audio_mutex);

        for (int i = 0; i < 512 * 2; ++i) {
            float v = mix[i] * 0.65f;
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            out[i] = (int16_t)(v * 32767.0f);
        }
        int rc = sceAudioOutOutput(g_audio_port, out);
        if (rc < 0) {
            char msg[96];
            snprintf(msg, sizeof msg, "[audio-ERR] sceAudioOutOutput=0x%x", (unsigned)rc);
            ps4_trace(msg);
            break;
        }
        if (fmod_signal) {
            for (unsigned i = 0; i < 512 * 2; ++i) {
                if (out[i]) {
                    ps4_trace("[audio] AudioOut accepted non-silent block with FMOD PCM");
                    reported_pcm = 1;
                    break;
                }
            }
        }
    }
    return NULL;
}

static void ps4_audio_init(void) {
    extern void ps4_trace(const char *msg);
    char msg[128];
    int rc = sceAudioOutInit();
    if (rc < 0 && (unsigned)rc != ORBIS_AUDIO_OUT_ERROR_ALREADY_INIT) {
        snprintf(msg, sizeof(msg), "  [audio-ERR] sceAudioOutInit=0x%x", rc);
        ps4_trace(msg);
        return;
    }
    g_audio_port = sceAudioOutOpen(0xFF, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, 512, 48000,
                                   ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (g_audio_port < 0 && g_user_id >= 0) {
        g_audio_port = sceAudioOutOpen(g_user_id, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, 512, 48000,
                                       ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    }
    if (g_audio_port < 0) {
        snprintf(msg, sizeof(msg), "  [audio-ERR] sceAudioOutOpen=0x%x", g_audio_port);
        ps4_trace(msg);
        return;
    }
    int32_t vols[2] = { 32768, 32768 };
    sceAudioOutSetVolume(g_audio_port, 3, vols);
    if (scePthreadMutexInit(&g_audio_mutex, NULL, "recomp_audio") != 0) {
        sceAudioOutClose(g_audio_port);
        g_audio_port = -1;
        return;
    }
    g_audio_stop = 0;
    if (scePthreadCreate(&g_audio_thread, NULL, ps4_audio_thread_fn, NULL, "recomp_audio") == 0) {
        g_audio_running = 1;
        snprintf(msg, sizeof(msg), "  [audio] OK port=%d (48kHz stereo, vol=0dB)", g_audio_port);
        ps4_trace(msg);
    }
}

/* --------------------------------------------------------------------------
 * Lifecycle
 * -------------------------------------------------------------------------- */
int hal_init(int width, int height, const char *title, int headless, const char *screenshot_path, int max_frames) {
    (void)title; (void)headless; (void)screenshot_path;
    g_width = width > 0 ? width : 1280;
    g_height = height > 0 ? height : 720;
    g_max_frames = max_frames;
    g_ovl_aspect_43 = 0; /* 16:9 widescreen default for SC2 */
    g_cursor_x = (float)(g_width / 2);
    g_cursor_y = (float)(g_height / 2);
    g_mouse_x = g_width / 2;
    g_mouse_y = g_height / 2;

    extern void ps4_trace(const char *msg);
    ps4_trace("  [hal] sceUserServiceInitialize");
    sceUserServiceInitialize(NULL);
    if (sceUserServiceGetInitialUser(&g_user_id) == 0) {
        ps4_trace("  [hal] scePadInit");
        if (scePadInit() == 0) {
            g_pad_handle = scePadOpen(g_user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0, NULL);
            if (g_pad_handle < 0) {
                g_pad_handle = scePadGetHandle(g_user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0);
            }
        }
        ps4_trace("  [hal] ps4_audio_init");
        ps4_audio_init();
    }

    ps4_trace("  [hal] skipping software sceVideoOut (using direct Vulkan VkSwapchainKHR)");
    sceSystemServiceHideSplashScreen();
    return 0;
}

void hal_shutdown(void) {
#ifdef SC2_PACK_WORKER
    extern void sc2_pack_worker_stop(void);
    sc2_pack_worker_stop();
#endif
#ifdef SC2_AUDIO_THREAD
    extern void sc2_audio_worker_stop(void);
    sc2_audio_worker_stop();
#endif
    if (g_audio_running) {
        scePthreadMutexLock(&g_audio_mutex);
        g_audio_stop = 1;
        scePthreadMutexUnlock(&g_audio_mutex);
        scePthreadJoin(g_audio_thread, NULL);
        sceAudioOutOutput(g_audio_port, NULL);
        sceAudioOutClose(g_audio_port);
        scePthreadMutexDestroy(&g_audio_mutex);
        g_audio_running = 0;
        g_audio_port = -1;
    }
    if (g_pad_handle >= 0) {
        scePadClose(g_pad_handle);
        g_pad_handle = -1;
    }
    ps4_video_shutdown();
}

/* --------------------------------------------------------------------------
 * Input polling (DualShock 4 -> StarCraft Virtual Mouse + Hotkeys)
 * -------------------------------------------------------------------------- */
static void edge_vk_char(uint32_t prev, uint32_t curr, uint32_t mask, uint32_t vk, uint32_t ch) {
    int p = (prev & mask) != 0;
    int c = (curr & mask) != 0;
    if (c != p) {
        push_win32_key(vk, c);
        if (c && ch) recomp_post_win32_msg(0, 0x0102u, ch, 1u);
    }
}

static void pump_ovl_typed_text(void) {
    if (g_ovl_type_pos >= g_ovl_type_len) return;
    if (g_ovl_type_delay > 0) {
        g_ovl_type_delay--;
        return;
    }
    char c = g_ovl_type_buf[g_ovl_type_pos++];
    g_ovl_type_delay = 1;
    if (c == '\n') {
        recomp_post_win32_msg(0, 0x0100u, 0x0Du, 1u);
        recomp_post_win32_msg(0, 0x0102u, 0x0Du, 1u);
        recomp_post_win32_msg(0, 0x0101u, 0x0Du, 0xC0000001u);
    } else if (c == '\b') {
        recomp_post_win32_msg(0, 0x0100u, 0x08u, 1u);
        recomp_post_win32_msg(0, 0x0102u, 0x08u, 1u);
        recomp_post_win32_msg(0, 0x0101u, 0x08u, 0xC0000001u);
    } else {
        uint32_t vk = (uint32_t)(unsigned char)c;
        if (c >= 'a' && c <= 'z') vk = (uint32_t)(c - 'a' + 'A');
        recomp_post_win32_msg(0, 0x0100u, vk, 1u);
        recomp_post_win32_msg(0, 0x0102u, (uint32_t)(unsigned char)c, 1u);
        recomp_post_win32_msg(0, 0x0101u, vk, 0xC0000001u);
    }
}

void hal_poll_input(HalInput *out) {
    if (out) memset(out, 0, sizeof(*out));

    uint32_t now = hal_get_time_ms();
    uint32_t dt_ms = (g_last_poll_ms > 0 && now >= g_last_poll_ms) ? (now - g_last_poll_ms) : 16u;
    if (dt_ms < 8u) return;
    if (dt_ms > 50u) dt_ms = 50u;
    g_last_poll_ms = now;

    OrbisPadData pad;
    memset(&pad, 0, sizeof(pad));
    int read_status = g_pad_handle >= 0 ? scePadReadState(g_pad_handle, &pad) : g_pad_handle;
    int ok = read_status >= 0 && pad.connected;
    static int last_connected = -1;
    if (ok != last_connected) {
        char message[112];
        snprintf(message, sizeof(message), "[input] handle=%d read=%d connected=%d",
                 g_pad_handle, read_status, ok);
        extern void ps4_trace(const char *);
        ps4_trace(message);
        last_connected = ok;
    }
    uint32_t b = ok ? pad.buttons : 0u;

    /* Note: The old CPU-scanout L3+R3 overlay (ovl_handle_input) is disabled on
     * Dark Messiah because GPU swapchain rendering does not display it — pressing
     * L3+R3 while sprinting would invisibly set g_ovl_open=1 and freeze all input! */
    if (g_fb_dirty && (now - g_last_present_ms) >= 16u) {
        hal_present();
    }

    /* Auto-release FPS mode when Source Engine stops centering cursor (Pause/Main Menu) */
    if (g_fps_mode && (now - g_last_setcursor_ms) > 250u) {
        g_fps_mode = 0;
    }

    int l2_held = ok && ((b & ORBIS_PAD_BUTTON_L2) || pad.analogButtons.l2 > 80);
    int r2_held = ok && ((b & ORBIS_PAD_BUTTON_R2) || pad.analogButtons.r2 > 80);
    static int s_prev_r2_btn = 0, s_prev_l2_btn = 0;
    static int s_sprint_latched = 0;
    static int s_prev_sprint_sent = 0;
    static uint32_t s_prev_wasd_mask = 0;

    if (g_fps_mode) {
        /* ---- Dark Messiah 3D FPS DualShock 4 Controls ----
         * Left Stick: WASD movement, L3: Sprint (Shift)
         * Right Stick: Smooth analog FPS mouselook (GetCursorPos delta from center)
         * R2: Attack (MOUSE1), L2: Block/Cast (MOUSE2), R1: Kick (F), L1: Crouch (Ctrl)
         * Cross: Jump (Space), Square: Use (E), Triangle: Objectives (O), Circle: Inventory (Tab)
         * D-Pad Left/Right: Quickbar prev/next, D-Pad Up/Down: QuickSave (F6) / QuickLoad (F9)
         * Options: Pause Menu (ESC) */
        uint32_t wasd = 0;
        if (ok) {
            int lx = (int)pad.leftStick.x - 128;
            int ly = (int)pad.leftStick.y - 128;
            if (ly < -36) wasd |= 1u; /* W */
            if (ly >  36) wasd |= 2u; /* S */
            if (lx < -36) wasd |= 4u; /* A */
            if (lx >  36) wasd |= 8u; /* D */

            int rx = (int)pad.rightStick.x - 128;
            int ry = (int)pad.rightStick.y - 128;
            const int rdead = 16;
            float fx = 0.0f, fy = 0.0f;
            if (abs(rx) > rdead) {
                float n = (float)(abs(rx) - rdead) / (float)(128 - rdead);
                fx = (rx < 0 ? -1.0f : 1.0f) * (0.25f * n + 0.75f * n * n);
            }
            if (abs(ry) > rdead) {
                float n = (float)(abs(ry) - rdead) / (float)(128 - rdead);
                fy = (ry < 0 ? -1.0f : 1.0f) * (0.25f * n + 0.75f * n * n);
            }
            if (fx != 0.0f || fy != 0.0f) {
                static const float sens_tbl[3] = { 0.75f, 1.15f, 1.60f };
                float sens = 14.0f * sens_tbl[g_ovl_cursor_speed % 3] * ((float)dt_ms / 16.67f);
                g_cursor_x += fx * sens;
                g_cursor_y += fy * sens;
                g_mouse_x = (int)(g_cursor_x + 0.5f);
                g_mouse_y = (int)(g_cursor_y + 0.5f);
            }
        }
        edge_vk_char(s_prev_wasd_mask, wasd, 1u, 'W', 0);
        edge_vk_char(s_prev_wasd_mask, wasd, 2u, 'S', 0);
        edge_vk_char(s_prev_wasd_mask, wasd, 4u, 'A', 0);
        edge_vk_char(s_prev_wasd_mask, wasd, 8u, 'D', 0);
        s_prev_wasd_mask = wasd;

        uint32_t lp = ((uint32_t)(g_mouse_y & 0xFFFF) << 16) | (uint32_t)(g_mouse_x & 0xFFFF);
        if (r2_held != s_prev_r2_btn) {
            s_prev_r2_btn = r2_held;
            g_vk_down[0x01] = r2_held ? 1u : 0u;
            if (r2_held) g_mouse_mk |= 0x0001u; else g_mouse_mk &= ~0x0001u;
            recomp_post_win32_msg(0, r2_held ? 0x0201u : 0x0202u, g_mouse_mk, lp);
        }
        if (l2_held != s_prev_l2_btn) {
            s_prev_l2_btn = l2_held;
            g_vk_down[0x02] = l2_held ? 1u : 0u;
            if (l2_held) g_mouse_mk |= 0x0002u; else g_mouse_mk &= ~0x0002u;
            recomp_post_win32_msg(0, l2_held ? 0x0204u : 0x0205u, g_mouse_mk, lp);
        }

        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_CROSS,     0x20, 0); /* Space = Jump */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_SQUARE,    'E',  0); /* E = Use */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_R1,        'F',  0); /* F = Kick */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_L1,        0x11, 0); /* Ctrl = Crouch */
        if ((b & ORBIS_PAD_BUTTON_L3) && !(g_prev_buttons & ORBIS_PAD_BUTTON_L3)) {
            s_sprint_latched = !s_sprint_latched;
        }
        if (s_sprint_latched != s_prev_sprint_sent) {
            s_prev_sprint_sent = s_sprint_latched;
            push_win32_key(0x10, s_sprint_latched); /* Shift = latching Sprint toggle */
        }
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_TRIANGLE,  'O',  0); /* O = Objectives */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_CIRCLE,    0x09, 0); /* Tab = Char sheet */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_OPTIONS,   0x1B, 0x1B); /* ESC = Pause */
        /* D-Pad Up/Down unbound from QuickSave/QuickLoad to prevent accidental triggers;
         * use Options -> Save Game / Load Game in the Pause menu instead. */
        if ((b & ORBIS_PAD_BUTTON_LEFT) && !(g_prev_buttons & ORBIS_PAD_BUTTON_LEFT))
            recomp_post_win32_msg(0, 0x020Au, ((uint32_t)(120 & 0xFFFF) << 16), lp);
        if ((b & ORBIS_PAD_BUTTON_RIGHT) && !(g_prev_buttons & ORBIS_PAD_BUTTON_RIGHT))
            recomp_post_win32_msg(0, 0x020Au, ((uint32_t)((-120) & 0xFFFF) << 16), lp);
    } else {
        /* Release any held WASD keys & latched sprint when leaving FPS mode */
        if (s_sprint_latched || s_prev_sprint_sent) {
            s_sprint_latched = 0;
            if (s_prev_sprint_sent) {
                s_prev_sprint_sent = 0;
                push_win32_key(0x10, 0);
            }
        }
        if (s_prev_wasd_mask) {
            edge_vk_char(s_prev_wasd_mask, 0u, 1u, 'W', 0);
            edge_vk_char(s_prev_wasd_mask, 0u, 2u, 'S', 0);
            edge_vk_char(s_prev_wasd_mask, 0u, 4u, 'A', 0);
            edge_vk_char(s_prev_wasd_mask, 0u, 8u, 'D', 0);
            s_prev_wasd_mask = 0;
        }
        /* ---- Menu Mode: Left or Right Stick -> Virtual Mouse Cursor ---- */
        if (ok) {
            int lx = (int)pad.leftStick.x - 128;
            int ly = (int)pad.leftStick.y - 128;
            int rx = (int)pad.rightStick.x - 128;
            int ry = (int)pad.rightStick.y - 128;
            if (abs(rx) > abs(lx)) lx = rx;
            if (abs(ry) > abs(ly)) ly = ry;
            const int dead = 18;
            float fx = 0.0f, fy = 0.0f;
            if (abs(lx) > dead) {
                float n = (float)(abs(lx) - dead) / (float)(128 - dead);
                fx = (lx < 0 ? -1.0f : 1.0f) * (0.35f * n + 0.65f * n * n);
            }
            if (abs(ly) > dead) {
                float n = (float)(abs(ly) - dead) / (float)(128 - dead);
                fy = (ly < 0 ? -1.0f : 1.0f) * (0.35f * n + 0.65f * n * n);
            }
            if (fx != 0.0f || fy != 0.0f) {
                static const float speed_tbl[3] = { 0.65f, 1.00f, 1.45f };
                float spd = 10.0f * speed_tbl[g_ovl_cursor_speed % 3] * (l2_held ? 0.35f : 1.0f) * ((float)dt_ms / 16.67f);
                g_cursor_x += fx * spd;
                g_cursor_y += fy * spd;
                if (g_cursor_x < 0.0f) g_cursor_x = 0.0f;
                if (g_cursor_x > (float)(g_width - 1)) g_cursor_x = (float)(g_width - 1);
                if (g_cursor_y < 0.0f) g_cursor_y = 0.0f;
                if (g_cursor_y > (float)(g_height - 1)) g_cursor_y = (float)(g_height - 1);
                int nx = (int)(g_cursor_x + 0.5f);
                int ny = (int)(g_cursor_y + 0.5f);
                if (nx != g_mouse_x || ny != g_mouse_y) {
                    g_mouse_x = nx;
                    g_mouse_y = ny;
                    uint32_t lp = ((uint32_t)(g_mouse_y & 0xFFFF) << 16) | (uint32_t)(g_mouse_x & 0xFFFF);
                    recomp_post_win32_msg(0, 0x0200u, g_mouse_mk, lp);
                }
            }
        }

        uint32_t lp = ((uint32_t)(g_mouse_y & 0xFFFF) << 16) | (uint32_t)(g_mouse_x & 0xFFFF);
        int prev_x = (g_prev_buttons & ORBIS_PAD_BUTTON_CROSS) != 0;
        int curr_x = (b & ORBIS_PAD_BUTTON_CROSS) != 0;
        if (curr_x != prev_x) {
            g_vk_down[0x01] = curr_x ? 1u : 0u;
            if (curr_x) g_mouse_mk |= 0x0001u; else g_mouse_mk &= ~0x0001u;
            uint32_t msg = curr_x ? 0x0201u : 0x0202u;
            if (curr_x && g_last_lclick_ms > 0 && (now - g_last_lclick_ms) < 320u) {
                msg = 0x0203u;
                g_last_lclick_ms = 0;
            } else if (curr_x) {
                g_last_lclick_ms = now;
            }
            recomp_post_win32_msg(0, msg, g_mouse_mk, lp);
        }
        int prev_o = (g_prev_buttons & ORBIS_PAD_BUTTON_CIRCLE) != 0;
        int curr_o = (b & ORBIS_PAD_BUTTON_CIRCLE) != 0;
        if (curr_o != prev_o) {
            g_vk_down[0x02] = curr_o ? 1u : 0u;
            if (curr_o) g_mouse_mk |= 0x0002u; else g_mouse_mk &= ~0x0002u;
            recomp_post_win32_msg(0, curr_o ? 0x0204u : 0x0205u, g_mouse_mk, lp);
        }
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_TRIANGLE,  'O',  0);    /* O = Objectives */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_SQUARE,    0x09, 0);    /* Tab = Close/Toggle Inventory */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_TOUCH_PAD, 0x09, 0);    /* Tab = Close/Toggle Inventory */
        edge_vk_char(g_prev_buttons, b, ORBIS_PAD_BUTTON_OPTIONS,   0x1B, 0x1B); /* ESC = Close Menu */
    }

    g_prev_buttons = b;
}

/* --------------------------------------------------------------------------
 * Textures & 2D Rendering (fast CPU buffer -> 1080p sceVideoOut)
 * -------------------------------------------------------------------------- */
uint32_t hal_alloc_texture_id(void) { return g_next_tex_id++; }
void hal_free_texture_id(uint32_t tex_id) { (void)tex_id; }

void hal_upload_texture(uint32_t tex_id, int width, int height, const uint8_t *rgba8) {
    (void)tex_id;
    if (!rgba8 || width <= 0 || height <= 0) return;
    if (width != g_fb_w || height != g_fb_h || !g_fb) {
        uint32_t *nb = (uint32_t *)realloc(g_fb, (size_t)width * (size_t)height * 4u);
        if (!nb) return;
        g_fb = nb;
        g_fb_w = width;
        g_fb_h = height;
        rebuild_scale_luts(width, height);
    }
    /* Convert RGBA8888 -> 0xFFRRGGBB (B8G8R8A8_SRGB little-endian) */
    const size_t n = (size_t)width * (size_t)height;
    const uint32_t *src = (const uint32_t *)rgba8;
    uint32_t *dst = g_fb;
    for (size_t i = 0; i < n; ++i) {
        uint32_t p = src[i]; /* 0xAABBGGRR in LE */
        uint32_t r = p & 0xFFu;
        uint32_t g = (p >> 8) & 0xFFu;
        uint32_t b = (p >> 16) & 0xFFu;
        dst[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    g_fb_dirty = 1;
}

void hal_clear(uint32_t flags, uint32_t argb, float z) { (void)flags; (void)argb; (void)z; }
void hal_set_viewport(int x, int y, int w, int h) { (void)x; (void)y; if (w > 0 && h > 0) { g_width = w; g_height = h; } }
void hal_set_texture(int stage, uint32_t tex_id) { (void)stage; (void)tex_id; }
void hal_set_render_state(uint32_t state, uint32_t value) { (void)state; (void)value; }
void hal_set_texture_stage_state(int stage, uint32_t type, uint32_t value) { (void)stage; (void)type; (void)value; }
void hal_draw_tlverts(uint32_t prim_type, const HalVertex *verts, uint32_t vcount,
                      const uint16_t *indices, uint32_t icount) {
    (void)prim_type; (void)verts; (void)vcount; (void)indices; (void)icount;
}
void hal_draw_backbuffer_2d(uint32_t tex_id) { (void)tex_id; }

static void ovl_draw_rect_1080p(float x0, float y0, float x1, float y1, float r, float g, float b, float a) {
    if (!g_cur_scanout) return;
    int px0 = (int)((x0 * 0.5f + 0.5f) * (float)VO_WIDTH);
    int py0 = (int)((y0 * 0.5f + 0.5f) * (float)VO_HEIGHT);
    int px1 = (int)((x1 * 0.5f + 0.5f) * (float)VO_WIDTH);
    int py1 = (int)((y1 * 0.5f + 0.5f) * (float)VO_HEIGHT);
    if (px0 < 0) px0 = 0; if (px1 > VO_WIDTH) px1 = VO_WIDTH;
    if (py0 < 0) py0 = 0; if (py1 > VO_HEIGHT) py1 = VO_HEIGHT;
    if (px0 >= px1 || py0 >= py1) return;

    uint32_t cr = (uint32_t)(r * 255.0f); if (cr > 255u) cr = 255u;
    uint32_t cg = (uint32_t)(g * 255.0f); if (cg > 255u) cg = 255u;
    uint32_t cb = (uint32_t)(b * 255.0f); if (cb > 255u) cb = 255u;
    uint32_t col = 0xFF000000u | (cr << 16) | (cg << 8) | cb;
    (void)a;
    for (int y = py0; y < py1; ++y) {
        uint32_t *row = g_cur_scanout + (size_t)y * VO_WIDTH;
        for (int x = px0; x < px1; ++x) row[x] = col;
    }
}

int hal_present(void) {
    static int s_in_present = 0;
    if (s_in_present || g_vo_handle < 0 || !g_fb) return 0;

    /* Throttle to ~60 Hz so dirty-rect Unlock() bursts never stall on VSync */
    uint32_t now = hal_get_time_ms();
    if (g_frame_count > 0 && (now - g_last_present_ms) < 15u) {
        return 0;
    }
    s_in_present = 1;
    g_last_present_ms = now;
    g_frame_count++;
    if (g_frame_count == 1) {
        extern void ps4_trace(const char *msg);
        ps4_trace("[8] first hal_present() submitting 1080p VideoOut frame");
    }

    int idx = (int)(g_vo_flips % VO_BUFFERS);
    if (g_vo_flips >= VO_BUFFERS) {
        OrbisVideoOutFlipStatus status;
        for (;;) {
            if (sceVideoOutGetFlipStatus(g_vo_handle, &status) < 0) break;
            if (status.flipArg >= g_vo_flips - VO_BUFFERS + 2) break;
            OrbisKernelEvent ev;
            OrbisKernelUseconds timeout = 100000;
            int n = 0;
            if (sceKernelWaitEqueue(g_vo_queue, &ev, 1, &n, &timeout) < 0) break;
        }
    }

    uint32_t *dst_base = g_vo_scanout[idx];
    if (g_vo_last_aspect != g_ovl_aspect_43) {
        for (int i = 0; i < VO_BUFFERS; ++i) {
            memset(g_vo_scanout[i], 0, (size_t)VO_WIDTH * VO_HEIGHT * 4u);
        }
        g_vo_last_aspect = g_ovl_aspect_43;
    }

    const int sw = g_fb_w;
    if (g_ovl_aspect_43) {
        /* Crisp 4:3 pillarbox: 1440x1080 centered at x=240..1680 */
        for (int y = 0; y < VO_HEIGHT; ++y) {
            const uint32_t *srow = g_fb + (size_t)g_lut_y[y] * (size_t)sw;
            uint32_t *drow = dst_base + (size_t)y * VO_WIDTH + 240;
            for (int x = 0; x < 1440; ++x) {
                drow[x] = srow[g_lut_x43[x]];
            }
        }
    } else {
        /* 16:9 widescreen: 1920x1080 */
        for (int y = 0; y < VO_HEIGHT; ++y) {
            const uint32_t *srow = g_fb + (size_t)g_lut_y[y] * (size_t)sw;
            uint32_t *drow = dst_base + (size_t)y * VO_WIDTH;
            for (int x = 0; x < VO_WIDTH; ++x) {
                drow[x] = srow[g_lut_x169[x]];
            }
        }
    }

    if (g_ovl_open || g_ovl_kbd_open) {
        g_cur_scanout = dst_base;
        ovl_render_menu(ovl_draw_rect_1080p);
        g_cur_scanout = NULL;
    } else if (dm_ui_cursor_visible(g_fps_mode)) {
        /* Draw crisp Terran-green RTS arrow cursor on PS4 1080p scanout */
        static const uint16_t k_cur_mask[16] = {
            0x8000,0xC000,0xE000,0xF000,0xF800,0xFC00,0xFE00,0xFF00,
            0xFF80,0xF800,0xD800,0x8C00,0x0C00,0x0600,0x0600,0x0000
        };
        static const uint16_t k_cur_fill[16] = {
            0x0000,0x4000,0x6000,0x7000,0x7800,0x7C00,0x7E00,0x7F00,
            0x7800,0x5800,0x0C00,0x0400,0x0200,0x0200,0x0000,0x0000
        };
        int cx = (g_width > 0)  ? (g_mouse_x * VO_WIDTH) / g_width : 960;
        int cy = (g_height > 0) ? (g_mouse_y * VO_HEIGHT) / g_height : 540;
        for (int dy = 0; dy < 16; ++dy) {
            uint16_t m = k_cur_mask[dy];
            uint16_t f = k_cur_fill[dy];
            for (int dx = 0; dx < 16; ++dx) {
                if (!(m & (0x8000u >> dx))) continue;
                uint32_t col = (f & (0x8000u >> dx)) ? 0xFF33FF88u : 0xFF001810u;
                for (int sy = 0; sy < 2; ++sy) {
                    int py = cy + dy * 2 + sy;
                    if (py < 0 || py >= VO_HEIGHT) continue;
                    uint32_t *row = dst_base + (size_t)py * VO_WIDTH;
                    for (int sx = 0; sx < 2; ++sx) {
                        int px = cx + dx * 2 + sx;
                        if (px >= 0 && px < VO_WIDTH) row[px] = col;
                    }
                }
            }
        }
    }

    sceVideoOutSubmitFlip(g_vo_handle, idx, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_vo_flips + 1);
    g_vo_flips++;
    g_fb_dirty = 0;

    hal_poll_input(NULL);
    s_in_present = 0;
    if (g_max_frames > 0 && g_frame_count >= g_max_frames) return 1;
    return 0;
}

/* --------------------------------------------------------------------------
 * Audio API
 * -------------------------------------------------------------------------- */
uint32_t hal_audio_create_buffer(uint32_t sample_rate, uint32_t channels, uint32_t bits_per_sample) {
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    uint32_t id = 0;
    for (uint32_t i = 1; i < MAX_AUDIO_BUFS; ++i) {
        if (!g_abufs[i].used) {
            HalAudioBuf *b = &g_abufs[i];
            memset(b, 0, sizeof(*b));
            b->used = 1;
            b->sample_rate = sample_rate ? sample_rate : 22050u;
            b->channels = (channels == 2u) ? 2u : 1u;
            b->bits = (bits_per_sample == 8u) ? 8u : 16u;
            b->vol_linear = 1.0f;
            b->pan_norm = 0.0f;
            update_gains(b);
            id = i;
            break;
        }
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
    return id;
}

void hal_audio_upload_pcm(uint32_t buf_id, const uint8_t *data, uint32_t bytes) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS || !data || bytes == 0) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) {
        uint8_t *copy = (uint8_t *)realloc(b->pcm, bytes);
        if (copy) {
            memcpy(copy, data, bytes);
            b->pcm = copy;
            b->pcm_bytes = bytes;
        }
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_audio_play(uint32_t buf_id, int loop) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) {
        b->loop = loop ? 1 : 0;
        b->playing = 1;
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_audio_stop(uint32_t buf_id) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) b->playing = 0;
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_audio_set_volume(uint32_t buf_id, int32_t dsound_mb) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) {
        if (dsound_mb <= -10000) b->vol_linear = 0.0f;
        else if (dsound_mb >= 0) b->vol_linear = 1.0f;
        else b->vol_linear = powf(10.0f, (float)dsound_mb / 2000.0f);
        update_gains(b);
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_audio_set_volume_linear(uint32_t buf_id, float vol) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) {
        if (vol < 0.0f) vol = 0.0f;
        if (vol > 1.0f) vol = 1.0f;
        b->vol_linear = vol;
        update_gains(b);
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_audio_set_pan(uint32_t buf_id, int32_t dsound_pan) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) {
        float p = (float)dsound_pan / 10000.0f;
        if (p < -1.0f) p = -1.0f;
        if (p > 1.0f) p = 1.0f;
        b->pan_norm = p;
        update_gains(b);
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_audio_set_frequency(uint32_t buf_id, uint32_t hz) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS || hz < 100u || hz > 192000u) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) b->sample_rate = hz;
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

void hal_audio_set_play_pos(uint32_t buf_id, uint32_t byte_pos) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) {
        uint32_t fb = (b->bits / 8u) * b->channels;
        if (fb > 0) b->play_pos = (double)(byte_pos / fb);
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

int hal_audio_is_playing(uint32_t buf_id) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return 0;
    return g_abufs[buf_id].used ? g_abufs[buf_id].playing : 0;
}

uint32_t hal_audio_get_play_pos(uint32_t buf_id) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return 0;
    HalAudioBuf *b = &g_abufs[buf_id];
    if (!b->used) return 0;
    uint32_t fb = (b->bits / 8u) * b->channels;
    return (uint32_t)b->play_pos * fb;
}

void hal_audio_destroy_buffer(uint32_t buf_id) {
    if (buf_id == 0 || buf_id >= MAX_AUDIO_BUFS) return;
    if (g_audio_running) scePthreadMutexLock(&g_audio_mutex);
    HalAudioBuf *b = &g_abufs[buf_id];
    if (b->used) {
        free(b->pcm);
        memset(b, 0, sizeof(*b));
    }
    if (g_audio_running) scePthreadMutexUnlock(&g_audio_mutex);
}

/* --------------------------------------------------------------------------
 * StarCraft II Live Vulkan -> PS4 SceVideoOut, ScePad & SceAudioOut Bridge
 * -------------------------------------------------------------------------- */
typedef struct Sc2Win32Msg {
    uint32_t msg;
    uint32_t wp;
    uint32_t lp;
} Sc2Win32Msg;

#define SC2_MSG_Q_SIZE 512
static OrbisPthreadMutex g_sc2_live_mtx;
static OrbisPthreadMutex g_sc2_msg_mtx;
static int               g_sc2_mtx_init = 0;

static uint8_t          *g_sc2_rgba = NULL;
static int               g_sc2_w = 0, g_sc2_h = 0, g_sc2_dirty = 0;

static Sc2Win32Msg       g_sc2_msgs[SC2_MSG_Q_SIZE];
static int               g_sc2_msg_head = 0, g_sc2_msg_tail = 0;

static void sc2_ensure_mtx(void) {
    if (!g_sc2_mtx_init) {
        scePthreadMutexInit(&g_sc2_live_mtx, NULL, "sc2_live");
        scePthreadMutexInit(&g_sc2_msg_mtx, NULL, "sc2_msg");
        g_sc2_mtx_init = 1;
    }
}

static void sc2_push_msg(uint32_t msg, uint32_t wp, uint32_t lp) {
    sc2_ensure_mtx();
    scePthreadMutexLock(&g_sc2_msg_mtx);
    int nxt = (g_sc2_msg_tail + 1) & (SC2_MSG_Q_SIZE - 1);
    if (nxt != g_sc2_msg_head) {
        g_sc2_msgs[g_sc2_msg_tail].msg = msg;
        g_sc2_msgs[g_sc2_msg_tail].wp  = wp;
        g_sc2_msgs[g_sc2_msg_tail].lp  = lp;
        g_sc2_msg_tail = nxt;
    }
    scePthreadMutexUnlock(&g_sc2_msg_mtx);
}

int hal_sc2_is_live_window(void) {
    return (g_vo_handle >= 0) ? 1 : 0;
}

void hal_sc2_submit_frame(const uint8_t *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return;
    sc2_ensure_mtx();
    size_t sz = (size_t)w * (size_t)h * 4u;
    scePthreadMutexLock(&g_sc2_live_mtx);
    if (w != g_sc2_w || h != g_sc2_h || !g_sc2_rgba) {
        free(g_sc2_rgba);
        g_sc2_rgba = (uint8_t *)malloc(sz);
        g_sc2_w = w;
        g_sc2_h = h;
    }
    if (g_sc2_rgba) {
        memcpy(g_sc2_rgba, rgba, sz);
        g_sc2_dirty = 1;
    }
    scePthreadMutexUnlock(&g_sc2_live_mtx);
}

int hal_sc2_pop_win32_msg(uint32_t *msg, uint32_t *wp, uint32_t *lp) {
    /* The Vulkan swapchain bypasses the software presentation/input pump. */
    hal_poll_input(NULL);
    if (!g_sc2_mtx_init) return 0;
    int ok = 0;
    scePthreadMutexLock(&g_sc2_msg_mtx);
    if (g_sc2_msg_head != g_sc2_msg_tail) {
        *msg = g_sc2_msgs[g_sc2_msg_head].msg;
        *wp  = g_sc2_msgs[g_sc2_msg_head].wp;
        *lp  = g_sc2_msgs[g_sc2_msg_head].lp;
        g_sc2_msg_head = (g_sc2_msg_head + 1) & (SC2_MSG_Q_SIZE - 1);
        ok = 1;
    }
    scePthreadMutexUnlock(&g_sc2_msg_mtx);
    return ok;
}

void hal_sc2_get_cursor(int *x, int *y) {
    if (x) *x = g_mouse_x;
    if (y) *y = g_mouse_y;
}

int hal_sc2_cursor_visible(void) {
    return dm_ui_cursor_visible(g_fps_mode);
}

uint16_t hal_sc2_get_key_state(int vk) {
    if (vk < 0 || vk >= 256) return 0u;
    return g_vk_down[vk] ? 0x8001u : 0u;
}

void hal_sc2_pump_and_present(void) {
    sc2_ensure_mtx();

    /* 1. Pump DualShock 4 ScePad -> Win32 MSG queue */
    hal_poll_input(NULL);

    if (g_vo_handle < 0) return;

    /* 2. Upload & present latest Vulkan frame if dirty */
    int has_frame = 0, w = 0, h = 0;
    static uint8_t *s_local = NULL;
    static size_t s_local_cap = 0;
    scePthreadMutexLock(&g_sc2_live_mtx);
    if (g_sc2_dirty && g_sc2_rgba && g_sc2_w > 0 && g_sc2_h > 0) {
        size_t sz = (size_t)g_sc2_w * (size_t)g_sc2_h * 4u;
        if (sz > s_local_cap) {
            free(s_local);
            s_local = (uint8_t *)malloc(sz);
            s_local_cap = sz;
        }
        if (s_local) {
            memcpy(s_local, g_sc2_rgba, sz);
            w = g_sc2_w;
            h = g_sc2_h;
            has_frame = 1;
        }
        g_sc2_dirty = 0;
    }
    scePthreadMutexUnlock(&g_sc2_live_mtx);

    if (has_frame) {
        hal_upload_texture(1, w, h, s_local);
        hal_present();
    }
}

/* Dark Messiah pushes audio via DirectSound -> hal_audio_* (no FMOD callback needed). */

/* Stubs for FreeBSD/POSIX symbols pulled in by libpsbc.orbis.a / musl that are
 * absent from PS4 firmware libkernel.sprx (prevents dynlib load crash before main) */
int cpuset_getaffinity(int level, int which, int64_t id, size_t setsize, void *mask) {
    (void)level; (void)which; (void)id;
    if (mask && setsize > 0) memset(mask, 0, setsize);
    return -1;
}
int _dup2(int a, int b) { (void)a; (void)b; return -1; }
int _execve(const char *p, char *const argv[], char *const envp[]) { (void)p; (void)argv; (void)envp; return -1; }
int getrlimit(int res, void *rlp) { (void)res; (void)rlp; return -1; }
int _ioctl(int fd, unsigned long req, ...) { (void)fd; (void)req; return -1; }
void pthread_testcancel(void) {}

/* Fix OpenOrbis musl-header vs PS4 libkernel.sprx ABI mismatches:
 *  - musl pthread_mutexattr_t / pthread_condattr_t / pthread_once_t are 4 bytes,
 *    while PS4 FreeBSD libkernel.sprx expects 8-byte pointers (16 bytes for once_t)!
 *  - Static PTHREAD_MUTEX_INITIALIZER is {0} (NULL), which FreeBSD libthr derefs
 *    if not lazily initialized before pthread_mutex_lock/trylock. */
extern int __real_pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a);
extern int __real_pthread_mutex_lock(pthread_mutex_t *m);
extern int __real_pthread_mutex_trylock(pthread_mutex_t *m);
extern int __real_pthread_mutex_unlock(pthread_mutex_t *m);
extern int __real_pthread_mutexattr_init(pthread_mutexattr_t *a);
extern int __real_pthread_mutexattr_settype(pthread_mutexattr_t *a, int type);
extern int __real_pthread_mutexattr_destroy(pthread_mutexattr_t *a);
extern int __real_pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a);
extern int __real_pthread_condattr_init(pthread_condattr_t *a);
extern int __real_pthread_condattr_setclock(pthread_condattr_t *a, clockid_t clk);
extern int __real_pthread_condattr_destroy(pthread_condattr_t *a);

static volatile int g_ps4_wrap_spin = 0;

int __wrap_pthread_mutexattr_init(pthread_mutexattr_t *a) {
    if (a) *(uint32_t *)a = 0;
    return 0;
}
int __wrap_pthread_mutexattr_settype(pthread_mutexattr_t *a, int type) {
    if (a) *(uint32_t *)a = (uint32_t)type;
    return 0;
}
int __wrap_pthread_mutexattr_destroy(pthread_mutexattr_t *a) {
    if (a) *(uint32_t *)a = 0;
    return 0;
}
int __wrap_pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) {
    if (!m) return 22; /* EINVAL */
    if (!a) return __real_pthread_mutex_init(m, NULL);
    int musl_type = (int)(*(const uint32_t *)a);
    /* FreeBSD libthr: ERRORCHECK=1, RECURSIVE=2, NORMAL=3 */
    int bsd_type = (musl_type == PTHREAD_MUTEX_RECURSIVE) ? 2 :
                   (musl_type == PTHREAD_MUTEX_ERRORCHECK) ? 1 : 3;
    uint64_t real_attr[2] = { 0, 0 };
    __real_pthread_mutexattr_init((pthread_mutexattr_t *)real_attr);
    __real_pthread_mutexattr_settype((pthread_mutexattr_t *)real_attr, bsd_type);
    int r = __real_pthread_mutex_init(m, (const pthread_mutexattr_t *)real_attr);
    __real_pthread_mutexattr_destroy((pthread_mutexattr_t *)real_attr);
    return r;
}

static void ps4_ensure_mutex_inited(pthread_mutex_t *m) {
    if (!m) return;
    if (__builtin_expect(*(void *volatile *)m != NULL, 1)) return;
    while (__sync_lock_test_and_set(&g_ps4_wrap_spin, 1)) {
        __asm__ volatile("pause" ::: "memory");
    }
    if (*(void *volatile *)m == NULL) {
        pthread_mutexattr_t a;
        __wrap_pthread_mutexattr_init(&a);
        __wrap_pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
        __wrap_pthread_mutex_init(m, &a);
        __wrap_pthread_mutexattr_destroy(&a);
    }
    __sync_lock_release(&g_ps4_wrap_spin);
}
int __wrap_pthread_mutex_lock(pthread_mutex_t *m) {
    ps4_ensure_mutex_inited(m);
    return __real_pthread_mutex_lock(m);
}
int __wrap_pthread_mutex_trylock(pthread_mutex_t *m) {
    ps4_ensure_mutex_inited(m);
    return __real_pthread_mutex_trylock(m);
}
int __wrap_pthread_mutex_unlock(pthread_mutex_t *m) {
    if (!m || *(void *volatile *)m == NULL) return 0;
    return __real_pthread_mutex_unlock(m);
}

int __wrap_pthread_condattr_init(pthread_condattr_t *a) {
    if (a) *(uint32_t *)a = 0xFFFFFFFFu;
    return 0;
}
int __wrap_pthread_condattr_setclock(pthread_condattr_t *a, clockid_t clk) {
    if (a) *(uint32_t *)a = (uint32_t)clk;
    return 0;
}
int __wrap_pthread_condattr_destroy(pthread_condattr_t *a) {
    if (a) *(uint32_t *)a = 0xFFFFFFFFu;
    return 0;
}
int __wrap_pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) {
    if (!c) return 22;
    if (!a || *(const uint32_t *)a == 0xFFFFFFFFu) {
        return __real_pthread_cond_init(c, NULL);
    }
    uint64_t real_attr[2] = { 0, 0 };
    __real_pthread_condattr_init((pthread_condattr_t *)real_attr);
    __real_pthread_condattr_setclock((pthread_condattr_t *)real_attr, (clockid_t)(*(const uint32_t *)a));
    int r = __real_pthread_cond_init(c, (const pthread_condattr_t *)real_attr);
    __real_pthread_condattr_destroy((pthread_condattr_t *)real_attr);
    return r;
}

int __wrap_pthread_once(pthread_once_t *once_control, void (*init_routine)(void)) {
    if (!once_control || !init_routine) return 22;
    volatile int *st = (volatile int *)once_control;
    if (__builtin_expect(*st == 2, 1)) return 0;
    if (__sync_val_compare_and_swap(st, 0, 1) == 0) {
        init_routine();
        __sync_synchronize();
        *st = 2;
    } else {
        while (*st != 2) {
            sceKernelUsleep(100);
        }
    }
    return 0;
}

/* Only forward shader compilation breadcrumbs. Draw calls also use this logger. */
void __wrap_vk_ps4_log(const char *fmt, ...) {
    if (!fmt || strncmp(fmt, "compile_shader:", sizeof("compile_shader:") - 1) != 0)
        return;

    char message[160];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    extern void ps4_trace(const char *msg);
    ps4_trace(message);
}
void __wrap_vk_ps4_log_raw(const char *msg) { (void)msg; }
