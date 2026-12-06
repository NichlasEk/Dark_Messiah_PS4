/* Native Linux Wayland + Vulkan-ready HAL for Dark Messiah Static Recomp */
#include "recomp_hal.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_AUDIO_BUFS 256

static SDL_Window *g_win = NULL;
static SDL_Renderer *g_ren = NULL;
static SDL_Texture *g_tex = NULL;
static int g_tex_w = 0, g_tex_h = 0;
static char g_screenshot_path[512] = "";
static int g_width = 1280;
static int g_height = 720;
static int g_headless = 0;
static int g_max_frames = 0;
static int g_frame_count = 0;
static int g_quit = 0;

static int g_mouse_x = 640;
static int g_mouse_y = 360;
static int32_t g_mouse_dx = 0;
static int32_t g_mouse_dy = 0;
static uint8_t g_mouse_btn[4] = {0};
static uint8_t g_vk_state[256] = {0};
static uint8_t g_dik_state[256] = {0};

static uint32_t g_key_queue_vk[64];
static int      g_key_queue_dn[64];
static int      g_key_q_head = 0, g_key_q_tail = 0;

static void push_win32_key(uint32_t vk, int down) {
    if (vk < 256) g_vk_state[vk] = down ? 1 : 0;
    int next = (g_key_q_tail + 1) & 63;
    if (next != g_key_q_head) {
        g_key_queue_vk[g_key_q_tail] = vk;
        g_key_queue_dn[g_key_q_tail] = down;
        g_key_q_tail = next;
    }
}

static uint32_t sdl_scancode_to_vk(SDL_Scancode sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return 'A' + (uint32_t)(sc - SDL_SCANCODE_A);
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return '1' + (uint32_t)(sc - SDL_SCANCODE_1);
    if (sc == SDL_SCANCODE_0) return '0';
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return 0x70u + (uint32_t)(sc - SDL_SCANCODE_F1);
    switch (sc) {
        case SDL_SCANCODE_RETURN:    return 0x0D;
        case SDL_SCANCODE_ESCAPE:    return 0x1B;
        case SDL_SCANCODE_BACKSPACE: return 0x08;
        case SDL_SCANCODE_TAB:       return 0x09;
        case SDL_SCANCODE_SPACE:     return 0x20;
        case SDL_SCANCODE_LSHIFT:
        case SDL_SCANCODE_RSHIFT:    return 0x10;
        case SDL_SCANCODE_LCTRL:
        case SDL_SCANCODE_RCTRL:     return 0x11;
        case SDL_SCANCODE_LALT:
        case SDL_SCANCODE_RALT:      return 0x12;
        case SDL_SCANCODE_LEFT:      return 0x25;
        case SDL_SCANCODE_UP:        return 0x26;
        case SDL_SCANCODE_RIGHT:     return 0x27;
        case SDL_SCANCODE_DOWN:      return 0x28;
        case SDL_SCANCODE_GRAVE:     return 0xC0; /* Console tilde */
        default: return 0;
    }
}

/* --------------------------------------------------------------------------
 * 48 kHz stereo SDL2 audio mixer
 * -------------------------------------------------------------------------- */
typedef struct AudioBuf {
    int used;
    int playing;
    int loop;
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t bits;
    uint8_t *data;
    uint32_t bytes;
    double   pos_frames;
    float    vol_l;
    float    vol_r;
} AudioBuf;

static AudioBuf g_audio_bufs[MAX_AUDIO_BUFS];
static SDL_AudioDeviceID g_audio_dev = 0;
static pthread_mutex_t g_audio_mtx = PTHREAD_MUTEX_INITIALIZER;

static void sdl_audio_cb(void *userdata, Uint8 *stream, int len) {
    (void)userdata;
    int16_t *out = (int16_t *)stream;
    int frames = len / 4;
    memset(out, 0, (size_t)len);
    pthread_mutex_lock(&g_audio_mtx);
    for (int i = 1; i < MAX_AUDIO_BUFS; ++i) {
        AudioBuf *b = &g_audio_bufs[i];
        if (!b->used || !b->playing || !b->data || !b->bytes) continue;
        uint32_t bpf = (b->bits / 8u) * b->channels;
        if (!bpf) continue;
        uint32_t total_frames = b->bytes / bpf;
        if (!total_frames) continue;
        double step = (double)b->sample_rate / 48000.0;
        for (int f = 0; f < frames; ++f) {
            uint32_t fi = (uint32_t)b->pos_frames;
            if (fi >= total_frames) {
                if (b->loop) {
                    b->pos_frames = fmod(b->pos_frames, (double)total_frames);
                    fi = (uint32_t)b->pos_frames;
                } else {
                    b->playing = 0;
                    break;
                }
            }
            float sl = 0.0f, sr = 0.0f;
            const uint8_t *p = b->data + fi * bpf;
            if (b->bits == 16) {
                int16_t l = (int16_t)(p[0] | (p[1] << 8));
                int16_t r = (b->channels > 1) ? (int16_t)(p[2] | (p[3] << 8)) : l;
                sl = (float)l * b->vol_l;
                sr = (float)r * b->vol_r;
            } else {
                float l = ((float)p[0] - 128.0f) * 256.0f;
                float r = (b->channels > 1) ? (((float)p[1] - 128.0f) * 256.0f) : l;
                sl = l * b->vol_l;
                sr = r * b->vol_r;
            }
            int32_t ml = (int32_t)out[f * 2 + 0] + (int32_t)sl;
            int32_t mr = (int32_t)out[f * 2 + 1] + (int32_t)sr;
            if (ml > 32767) ml = 32767; else if (ml < -32768) ml = -32768;
            if (mr > 32767) mr = 32767; else if (mr < -32768) mr = -32768;
            out[f * 2 + 0] = (int16_t)ml;
            out[f * 2 + 1] = (int16_t)mr;
            b->pos_frames += step;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

/* --------------------------------------------------------------------------
 * Public HAL API
 * -------------------------------------------------------------------------- */
int hal_init(int width, int height, const char *title, int headless, const char *screenshot_path, int max_frames) {
    if (screenshot_path && screenshot_path[0]) {
        snprintf(g_screenshot_path, sizeof(g_screenshot_path), "%s", screenshot_path);
    }
    g_width = width > 0 ? width : 1280;
    g_height = height > 0 ? height : 720;
    g_headless = headless;
    g_max_frames = max_frames;

    if (g_headless) {
        SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
        if (SDL_Init(SDL_INIT_TIMER) != 0) {
            fprintf(stderr, "[hal-wayland] SDL_Init(headless) failed: %s\n", SDL_GetError());
            return -1;
        }
        fprintf(stderr, "[hal-wayland] Initialized in headless mode (%dx%d)\n", g_width, g_height);
        return 0;
    }

    /* Prefer native Wayland on Linux unless user explicitly overrode SDL_VIDEODRIVER */
    if (!getenv("SDL_VIDEODRIVER")) {
        SDL_SetHint(SDL_HINT_VIDEODRIVER, "wayland,x11");
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "[hal-wayland] SDL_Init failed: %s\n", SDL_GetError());
        return -1;
    }

    const char *drv = SDL_GetCurrentVideoDriver();
    fprintf(stderr, "[hal-wayland] Active SDL video driver: %s\n", drv ? drv : "(none)");

    g_win = SDL_CreateWindow(
        title ? title : "Dark Messiah of Might and Magic (Native Wayland)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        g_width, g_height,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    if (!g_win) {
        fprintf(stderr, "[hal-wayland] SDL_CreateWindow failed: %s\n", SDL_GetError());
        return -1;
    }
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g_ren) g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE);

    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof(want));
    want.freq = 48000;
    want.format = AUDIO_S16LSB;
    want.channels = 2;
    want.samples = 1024;
    want.callback = sdl_audio_cb;
    g_audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (g_audio_dev) {
        SDL_PauseAudioDevice(g_audio_dev, 0);
        fprintf(stderr, "[hal-wayland] Audio online: %d Hz, %d ch\n", have.freq, have.channels);
    }

    return 0;
}

void *hal_get_sdl_window(void) {
    return (void *)g_win;
}

void hal_shutdown(void) {
    if (g_audio_dev) {
        SDL_CloseAudioDevice(g_audio_dev);
        g_audio_dev = 0;
    }
    if (g_tex) { SDL_DestroyTexture(g_tex); g_tex = NULL; }
    if (g_ren) { SDL_DestroyRenderer(g_ren); g_ren = NULL; }
    if (g_win) {
        SDL_DestroyWindow(g_win);
        g_win = NULL;
    }
    SDL_Quit();
}

static void pump_sdl_events(void) {
    if (g_headless) return;
    SDL_Event ev;
    int lw = g_width, lh = g_height;
    if (g_win) SDL_GetWindowSize(g_win, &lw, &lh);
    if (lw <= 0) lw = g_width;
    if (lh <= 0) lh = g_height;

    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
            case SDL_QUIT:
                g_quit = 1;
                break;
            case SDL_KEYDOWN:
            case SDL_KEYUP: {
                int dn = (ev.type == SDL_KEYDOWN);
                uint32_t vk = sdl_scancode_to_vk(ev.key.keysym.scancode);
                if (vk) push_win32_key(vk, dn);
                break;
            }
            case SDL_MOUSEMOTION:
                /* Wayland HiDPI-safe scaling using logical SDL_GetWindowSize */
                g_mouse_x = (ev.motion.x * g_width) / lw;
                g_mouse_y = (ev.motion.y * g_height) / lh;
                g_mouse_dx += ev.motion.xrel;
                g_mouse_dy += ev.motion.yrel;
                break;
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP: {
                uint8_t v = (ev.type == SDL_MOUSEBUTTONDOWN) ? 0x80u : 0x00u;
                if (ev.button.button == SDL_BUTTON_LEFT)   g_mouse_btn[0] = v;
                if (ev.button.button == SDL_BUTTON_RIGHT)  g_mouse_btn[1] = v;
                if (ev.button.button == SDL_BUTTON_MIDDLE) g_mouse_btn[2] = v;
                break;
            }
            default:
                break;
        }
    }
}

void hal_poll_input(HalInput *out) {
    pump_sdl_events();
    if (!out) return;
    memcpy(out->keys, g_dik_state, sizeof(out->keys));
    out->mouse_dx = g_mouse_dx;
    out->mouse_dy = g_mouse_dy;
    g_mouse_dx = 0;
    g_mouse_dy = 0;
    memcpy(out->mouse_btn, g_mouse_btn, sizeof(out->mouse_btn));
    out->quit_requested = g_quit;
}

/* Live Wayland presentation hooks called by runtime/d3d9/sc2_d3d9v.c on Present() */
int hal_sc2_is_live_window(void) {
    return (!g_headless && g_ren != NULL) || (g_screenshot_path[0] != '\0');
}

void hal_sc2_get_cursor(int *x, int *y) {
    if (x) *x = g_mouse_x;
    if (y) *y = g_mouse_y;
}

void hal_sc2_submit_frame(const uint8_t *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return;
    g_frame_count++;
    if (g_frame_count == 1 || (g_frame_count % 60) == 0) {
        fprintf(stderr, "[hal-wayland] Present frame #%d (%dx%d)\n", g_frame_count, w, h);
    }
    if (g_screenshot_path[0] && (g_frame_count == 1 || (g_max_frames > 0 && g_frame_count == g_max_frames))) {
        FILE *f = fopen(g_screenshot_path, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (int i = 0; i < w * h; ++i) {
                uint8_t rgb[3] = { rgba[i * 4 + 0], rgba[i * 4 + 1], rgba[i * 4 + 2] };
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
            fprintf(stderr, "[hal-wayland] Saved screenshot -> %s\n", g_screenshot_path);
        }
    }
    if (!g_headless && g_ren) {
        if (!g_tex || g_tex_w != w || g_tex_h != h) {
            if (g_tex) SDL_DestroyTexture(g_tex);
            g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, w, h);
            g_tex_w = w; g_tex_h = h;
        }
        if (g_tex) {
            SDL_UpdateTexture(g_tex, NULL, rgba, w * 4);
            SDL_RenderClear(g_ren);
            SDL_RenderCopy(g_ren, g_tex, NULL, NULL);
            SDL_RenderPresent(g_ren);
        }
        pump_sdl_events();
    }
    if (g_max_frames > 0 && g_frame_count >= g_max_frames) {
        g_quit = 1;
    }
}

int hal_pop_win32_key(uint32_t *out_vk, int *out_down, int remove) {
    pump_sdl_events();
    if (g_key_q_head == g_key_q_tail) return 0;
    *out_vk = g_key_queue_vk[g_key_q_head];
    *out_down = g_key_queue_dn[g_key_q_head];
    if (remove) g_key_q_head = (g_key_q_head + 1) & 63;
    return 1;
}

uint32_t hal_get_time_ms(void) { return SDL_GetTicks(); }
void hal_get_mouse_pos(int *out_x, int *out_y) {
    pump_sdl_events();
    if (out_x) *out_x = g_mouse_x;
    if (out_y) *out_y = g_mouse_y;
}
void hal_set_mouse_pos(int x, int y) { g_mouse_x = x; g_mouse_y = y; }
int  hal_get_vk_down(uint32_t vk) { return (vk < 256) ? (int)g_vk_state[vk] : 0; }
int  hal_quit_requested(void) { pump_sdl_events(); return g_quit; }

/* Legacy D3D7 HAL hooks (no-ops; Dark Messiah renders via D3D9->Vulkan) */
uint32_t hal_alloc_texture_id(void) { return 1; }
void hal_free_texture_id(uint32_t tex_id) { (void)tex_id; }
void hal_upload_texture(uint32_t tex_id, int w, int h, const uint8_t *rgba8) { (void)tex_id; (void)w; (void)h; (void)rgba8; }
void hal_clear(uint32_t flags, uint32_t argb, float z) { (void)flags; (void)argb; (void)z; }
void hal_set_viewport(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void hal_set_texture(int stage, uint32_t tex_id) { (void)stage; (void)tex_id; }
void hal_set_render_state(uint32_t state, uint32_t value) { (void)state; (void)value; }
void hal_set_texture_stage_state(int stage, uint32_t type, uint32_t value) { (void)stage; (void)type; (void)value; }
void hal_draw_tlverts(uint32_t pt, const HalVertex *v, uint32_t vc, const uint16_t *idx, uint32_t ic) {
    (void)pt; (void)v; (void)vc; (void)idx; (void)ic;
}
void hal_draw_backbuffer_2d(uint32_t tex_id) { (void)tex_id; }
int hal_present(void) {
    pump_sdl_events();
    g_frame_count++;
    if (g_max_frames > 0 && g_frame_count >= g_max_frames) return 1;
    return g_quit;
}

/* Audio buffer API */
uint32_t hal_audio_create_buffer(uint32_t sample_rate, uint32_t channels, uint32_t bits_per_sample) {
    pthread_mutex_lock(&g_audio_mtx);
    for (uint32_t i = 1; i < MAX_AUDIO_BUFS; ++i) {
        if (!g_audio_bufs[i].used) {
            memset(&g_audio_bufs[i], 0, sizeof(AudioBuf));
            g_audio_bufs[i].used = 1;
            g_audio_bufs[i].sample_rate = sample_rate ? sample_rate : 44100;
            g_audio_bufs[i].channels = channels ? channels : 2;
            g_audio_bufs[i].bits = bits_per_sample ? bits_per_sample : 16;
            g_audio_bufs[i].vol_l = 1.0f;
            g_audio_bufs[i].vol_r = 1.0f;
            pthread_mutex_unlock(&g_audio_mtx);
            return i;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);
    return 0;
}
void hal_audio_upload_pcm(uint32_t id, const uint8_t *data, uint32_t bytes) {
    if (!id || id >= MAX_AUDIO_BUFS) return;
    pthread_mutex_lock(&g_audio_mtx);
    AudioBuf *b = &g_audio_bufs[id];
    free(b->data);
    b->data = bytes ? (uint8_t *)malloc(bytes) : NULL;
    if (b->data && data) memcpy(b->data, data, bytes);
    b->bytes = b->data ? bytes : 0;
    pthread_mutex_unlock(&g_audio_mtx);
}
void hal_audio_play(uint32_t id, int loop) {
    if (!id || id >= MAX_AUDIO_BUFS) return;
    pthread_mutex_lock(&g_audio_mtx);
    g_audio_bufs[id].loop = loop;
    g_audio_bufs[id].playing = 1;
    pthread_mutex_unlock(&g_audio_mtx);
}
void hal_audio_stop(uint32_t id) {
    if (!id || id >= MAX_AUDIO_BUFS) return;
    pthread_mutex_lock(&g_audio_mtx);
    g_audio_bufs[id].playing = 0;
    pthread_mutex_unlock(&g_audio_mtx);
}
void hal_audio_set_volume(uint32_t id, int32_t mb) {
    if (!id || id >= MAX_AUDIO_BUFS) return;
    float lin = (mb <= -10000) ? 0.0f : powf(10.0f, (float)mb / 2000.0f);
    pthread_mutex_lock(&g_audio_mtx);
    g_audio_bufs[id].vol_l = lin;
    g_audio_bufs[id].vol_r = lin;
    pthread_mutex_unlock(&g_audio_mtx);
}
void hal_audio_set_volume_linear(uint32_t id, float vol) {
    if (!id || id >= MAX_AUDIO_BUFS) return;
    pthread_mutex_lock(&g_audio_mtx);
    g_audio_bufs[id].vol_l = vol;
    g_audio_bufs[id].vol_r = vol;
    pthread_mutex_unlock(&g_audio_mtx);
}
void hal_audio_set_pan(uint32_t id, int32_t pan) { (void)id; (void)pan; }
void hal_audio_set_frequency(uint32_t id, uint32_t hz) {
    if (!id || id >= MAX_AUDIO_BUFS || !hz) return;
    pthread_mutex_lock(&g_audio_mtx);
    g_audio_bufs[id].sample_rate = hz;
    pthread_mutex_unlock(&g_audio_mtx);
}
void hal_audio_set_play_pos(uint32_t id, uint32_t byte_pos) {
    if (!id || id >= MAX_AUDIO_BUFS) return;
    pthread_mutex_lock(&g_audio_mtx);
    AudioBuf *b = &g_audio_bufs[id];
    uint32_t bpf = (b->bits / 8u) * b->channels;
    b->pos_frames = bpf ? (double)(byte_pos / bpf) : 0.0;
    pthread_mutex_unlock(&g_audio_mtx);
}
int hal_audio_is_playing(uint32_t id) {
    if (!id || id >= MAX_AUDIO_BUFS) return 0;
    return g_audio_bufs[id].playing;
}
uint32_t hal_audio_get_play_pos(uint32_t id) {
    if (!id || id >= MAX_AUDIO_BUFS) return 0;
    AudioBuf *b = &g_audio_bufs[id];
    return (uint32_t)b->pos_frames * (b->bits / 8u) * b->channels;
}
void hal_audio_destroy_buffer(uint32_t id) {
    if (!id || id >= MAX_AUDIO_BUFS) return;
    pthread_mutex_lock(&g_audio_mtx);
    free(g_audio_bufs[id].data);
    memset(&g_audio_bufs[id], 0, sizeof(AudioBuf));
    pthread_mutex_unlock(&g_audio_mtx);
}
