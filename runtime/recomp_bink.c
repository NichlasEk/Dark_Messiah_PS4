#include "dm_load_profile.h"
#include "dm_ui_state.h"
#include "recomp_cpu.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ============================================================================
 * Native FFmpeg-backed binkw32.dll shim for Dark Messiah (Linux + PS4)
 *
 * Replaces the slow statically-lifted x86-32 binkw32.dll (~50-70 ms/frame on
 * PS4 Jaguar) with native x86-64 -O3 -march=btver2 FFmpeg binkvideo +
 * binkaudio_dct/rdft decoding (~3-5 ms/frame = smooth 25 FPS real-time!).
 * ============================================================================ */

extern int recomp_resolve_game_path(const char *win_path, char *out, size_t out_sz, int for_write);
extern uint32_t hal_get_time_ms(void);
extern void hal_bink_push_pcm(const int16_t *stereo_s16, uint32_t frames) __attribute__((weak));
extern void hal_bink_flush_pcm(void) __attribute__((weak));

static inline uint32_t b_arg32(RecompCpu *cpu, int idx) {
    return mem_r32(cpu, cpu->esp + 4u + (uint32_t)idx * 4u);
}

static inline void b_stdcall_ret(RecompCpu *cpu, int num_args, uint32_t retval) {
    cpu->eax = retval;
    cpu->esp += 4u + (uint32_t)num_args * 4u;
}

typedef struct {
    int             in_use;
    int             cursor_suppressed;
    char            profile_name[96];
    uint32_t        guest_bink;   /* 32-bit guest HBINK struct VA */
    uint32_t        guest_fb;     /* 32-bit guest BINKFRAMEBUFFERS VA */
    AVFormatContext *fmt;
    AVCodecContext  *vctx;
    AVCodecContext  *actx;
    AVFrame         *vframe;
    AVFrame         *aframe;
    AVPacket        *pkt;
    int             vstream;
    int             astream;
    uint32_t        width;
    uint32_t        height;
    uint32_t        frames;
    uint32_t        frame_num;    /* 1-based */
    uint32_t        fps_num;
    uint32_t        fps_den;
    int             has_alpha;
    int             eof;
    int             total_fb;
    int             cur_fb;
    uint64_t        start_ms;
    uint32_t        decoded_frames;
} DmBinkSlot;

#define MAX_BINK_SLOTS 8
static DmBinkSlot g_binks[MAX_BINK_SLOTS];
static uint32_t g_bink_sound_track = 0u;

static DmBinkSlot *find_bink(uint32_t guest_va) {
    if (!guest_va) return NULL;
    for (int i = 0; i < MAX_BINK_SLOTS; ++i) {
        if (g_binks[i].in_use && g_binks[i].guest_bink == guest_va) return &g_binks[i];
    }
    return NULL;
}

static void bink_close_slot(RecompCpu *cpu, DmBinkSlot *b) {
    if (!b || !b->in_use) return;
    int opened = b->cursor_suppressed;
    DmLoadSpan close_span = dm_load_begin();
    char close_event[128];
    snprintf(close_event,sizeof close_event,"video-closed:%s",b->profile_name);
    if (b->cursor_suppressed) dm_ui_video_close();
    uint32_t elapsed = hal_get_time_ms() - (uint32_t)b->start_ms;
    fprintf(stderr, "[bink-ff] Closed 0x%08x (decoded=%u, frame_num=%u/%u, eof=%d, elapsed=%ums)\n",
            b->guest_bink, b->decoded_frames, b->frame_num, b->frames, b->eof, elapsed);
    if (hal_bink_flush_pcm) hal_bink_flush_pcm();
    if (b->pkt) av_packet_free(&b->pkt);
    if (b->vframe) av_frame_free(&b->vframe);
    if (b->aframe) av_frame_free(&b->aframe);
    if (b->vctx) avcodec_free_context(&b->vctx);
    if (b->actx) avcodec_free_context(&b->actx);
    if (b->fmt) avformat_close_input(&b->fmt);
    if (b->guest_bink) recomp_heap_free(cpu, b->guest_bink);
    memset(b, 0, sizeof(*b));
    if (opened) {
        dm_load_stage("video-close",close_span,0);
        dm_load_mark(close_event);
    }
}

static inline int16_t flt_to_s16(float v) {
    if (v > 1.0f) v = 1.0f;
    else if (v < -1.0f) v = -1.0f;
    return (int16_t)(v * 32767.0f);
}

static void bink_push_audio_frame(const AVFrame *af, int sample_rate) {
    if (!hal_bink_push_pcm || !af || af->nb_samples <= 0) return;
    int ch = af->ch_layout.nb_channels;
    if (ch <= 0) ch = 2;
    int nsamp = af->nb_samples;
    /* Simple linear resample to 48000 Hz if needed (Dark Messiah .bik are 48000 Hz stereo) */
    int16_t out[4096 * 2];
    int out_n = (sample_rate == 48000 || sample_rate <= 0)
                    ? nsamp
                    : (int)((int64_t)nsamp * 48000 / sample_rate);
    if (out_n > 4096) out_n = 4096;
    if (out_n <= 0) return;

    for (int i = 0; i < out_n; ++i) {
        int si = (sample_rate == 48000 || sample_rate <= 0)
                     ? i
                     : (int)((int64_t)i * nsamp / out_n);
        if (si >= nsamp) si = nsamp - 1;
        int16_t l = 0, r = 0;
        if (af->format == AV_SAMPLE_FMT_FLTP) {
            const float *p0 = (const float *)af->data[0];
            const float *p1 = (ch >= 2 && af->data[1]) ? (const float *)af->data[1] : p0;
            l = flt_to_s16(p0[si]);
            r = flt_to_s16(p1[si]);
        } else if (af->format == AV_SAMPLE_FMT_FLT) {
            const float *p = (const float *)af->data[0];
            l = flt_to_s16(p[si * ch]);
            r = flt_to_s16(p[si * ch + (ch >= 2 ? 1 : 0)]);
        } else if (af->format == AV_SAMPLE_FMT_S16P) {
            const int16_t *p0 = (const int16_t *)af->data[0];
            const int16_t *p1 = (ch >= 2 && af->data[1]) ? (const int16_t *)af->data[1] : p0;
            l = p0[si];
            r = p1[si];
        } else if (af->format == AV_SAMPLE_FMT_S16) {
            const int16_t *p = (const int16_t *)af->data[0];
            l = p[si * ch];
            r = p[si * ch + (ch >= 2 ? 1 : 0)];
        }
        out[i * 2 + 0] = l;
        out[i * 2 + 1] = r;
    }
    hal_bink_push_pcm(out, (uint32_t)out_n);
}

static void copy_plane_to_guest(RecompCpu *cpu, uint32_t dst_va, uint32_t dst_pitch,
                                const uint8_t *src, int src_linesize, uint32_t w, uint32_t h) {
    if (!dst_va || !src || !w || !h) return;
    if (dst_pitch == 0) dst_pitch = w;
    if (dst_va + (uint64_t)dst_pitch * h > cpu->mem_size) return;
    for (uint32_t y = 0; y < h; ++y) {
        memcpy(cpu->mem + dst_va + (size_t)y * dst_pitch, src + (size_t)y * src_linesize, w);
    }
}

static uint32_t bink_open_impl(RecompCpu *cpu, uint32_t name_va, uint32_t flags) {
    if (!name_va) return 0u;
    const char *raw = (const char *)(cpu->mem + name_va);
    char host_path[1024];
    if (recomp_resolve_game_path(raw, host_path, sizeof(host_path), 0) != 0) {
        fprintf(stderr, "[bink-ff] File not found: %s\n", raw);
        return 0u;
    }

    int slot = -1;
    for (int i = 0; i < MAX_BINK_SLOTS; ++i) {
        if (!g_binks[i].in_use) { slot = i; break; }
    }
    if (slot < 0) return 0u;

    DmBinkSlot *b = &g_binks[slot];
    memset(b, 0, sizeof(*b));
    b->vstream = -1;
    b->astream = -1;

    if (avformat_open_input(&b->fmt, host_path, NULL, NULL) < 0) {
        fprintf(stderr, "[bink-ff] avformat_open_input failed: %s\n", host_path);
        return 0u;
    }
    if (avformat_find_stream_info(b->fmt, NULL) < 0) {
        avformat_close_input(&b->fmt);
        return 0u;
    }

    int first_astream = -1;
    int audio_idx = 0;
    for (unsigned i = 0; i < b->fmt->nb_streams; ++i) {
        AVCodecParameters *par = b->fmt->streams[i]->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO && b->vstream < 0) {
            b->vstream = (int)i;
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (first_astream < 0) first_astream = (int)i;
            if ((uint32_t)audio_idx == g_bink_sound_track) b->astream = (int)i;
            audio_idx++;
        }
    }
    if (b->astream < 0) b->astream = first_astream;
    if (b->vstream < 0) {
        avformat_close_input(&b->fmt);
        return 0u;
    }

    AVStream *vs = b->fmt->streams[b->vstream];
    const AVCodec *vc = avcodec_find_decoder(vs->codecpar->codec_id);
    if (!vc) { avformat_close_input(&b->fmt); return 0u; }
    b->vctx = avcodec_alloc_context3(vc);
    avcodec_parameters_to_context(b->vctx, vs->codecpar);
    if (avcodec_open2(b->vctx, vc, NULL) < 0) {
        avcodec_free_context(&b->vctx);
        avformat_close_input(&b->fmt);
        return 0u;
    }

    if (b->astream >= 0) {
        AVStream *as = b->fmt->streams[b->astream];
        const AVCodec *ac = avcodec_find_decoder(as->codecpar->codec_id);
        if (ac) {
            b->actx = avcodec_alloc_context3(ac);
            avcodec_parameters_to_context(b->actx, as->codecpar);
            if (avcodec_open2(b->actx, ac, NULL) < 0) {
                avcodec_free_context(&b->actx);
            }
        }
    }

    b->vframe = av_frame_alloc();
    b->aframe = av_frame_alloc();
    b->pkt = av_packet_alloc();
    b->width = (uint32_t)b->vctx->width;
    b->height = (uint32_t)b->vctx->height;

    /* Read exact frame count from Bink header (+0x08), as FFmpeg bink demuxer may leave nb_frames=0 */
    uint32_t hdr_frames = 0u;
    {
        FILE *fp = fopen(host_path, "rb");
        if (fp) {
            uint8_t hdr[16];
            if (fread(hdr, 1, sizeof(hdr), fp) == sizeof(hdr) &&
                hdr[0] == 'B' && hdr[1] == 'I' && hdr[2] == 'K') {
                hdr_frames = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8) |
                             ((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
            }
            fclose(fp);
        }
    }
    if (hdr_frames > 0u) b->frames = hdr_frames;
    else if (vs->nb_frames > 0) b->frames = (uint32_t)vs->nb_frames;
    else if (vs->duration > 0) b->frames = (uint32_t)vs->duration;
    else b->frames = 1000u;

    b->frame_num = 1u;
    b->fps_num = (vs->r_frame_rate.num > 0) ? (uint32_t)vs->r_frame_rate.num : 25u;
    b->fps_den = (vs->r_frame_rate.den > 0) ? (uint32_t)vs->r_frame_rate.den : 1u;
    b->has_alpha = (b->vctx->pix_fmt == AV_PIX_FMT_YUVA420P) ? 1 : 0;
    b->total_fb = 2;
    b->cur_fb = 0;
    b->start_ms = hal_get_time_ms();
    b->decoded_frames = 0;

    uint32_t gva = recomp_heap_alloc(cpu, 0x260u, 1);
    if (!gva) {
        b->in_use = 1;
        bink_close_slot(cpu, b);
        return 0u;
    }
    b->guest_bink = gva;
    b->in_use = 1;

    /* Populate BINK 1.x header fields read by engine.dll */
    mem_w32(cpu, gva + 0x00u, b->width);
    mem_w32(cpu, gva + 0x04u, b->height);
    mem_w32(cpu, gva + 0x08u, b->frames);
    mem_w32(cpu, gva + 0x0Cu, b->frame_num);
    mem_w32(cpu, gva + 0x10u, 0u);          /* LastFrameNum */
    mem_w32(cpu, gva + 0x14u, b->fps_num);
    mem_w32(cpu, gva + 0x18u, b->fps_den);
    mem_w32(cpu, gva + 0x20u, flags | (b->has_alpha ? 0x00100000u : 0u));
    mem_w32(cpu, gva + 0x23Cu, b->width);
    mem_w32(cpu, gva + 0x240u, b->height);

    fprintf(stderr, "[bink-ff] Opened %s (flags=0x%x, %ux%u, %u frames @ %u/%u fps, audio=%d) -> 0x%08x\n",
            host_path, flags, b->width, b->height, b->frames, b->fps_num, b->fps_den, b->actx != NULL, gva);
    const char *profile_base = strrchr(host_path,'/');
    snprintf(b->profile_name,sizeof b->profile_name,"%s",profile_base?profile_base+1:host_path);
    char open_event[128];
    snprintf(open_event,sizeof open_event,"video-open:%s",b->profile_name);
    dm_load_mark(open_event);
    dm_ui_video_open();
    b->cursor_suppressed = 1;
    return gva;
}

static void bink_do_frame_impl(RecompCpu *cpu, DmBinkSlot *b) {
    if (!b || !b->fmt || !b->vctx || b->eof) return;
    int got_video = 0;
    while (!got_video) {
        int rr = av_read_frame(b->fmt, b->pkt);
        if (rr < 0) {
            b->eof = 1;
            break;
        }
        if (b->pkt->stream_index == b->vstream) {
            if (avcodec_send_packet(b->vctx, b->pkt) == 0) {
                if (avcodec_receive_frame(b->vctx, b->vframe) == 0) {
                    got_video = 1;
                }
            }
        } else if (b->pkt->stream_index == b->astream && b->actx) {
            if (avcodec_send_packet(b->actx, b->pkt) == 0) {
                while (avcodec_receive_frame(b->actx, b->aframe) == 0) {
                    bink_push_audio_frame(b->aframe, b->actx->sample_rate);
                }
            }
        }
        av_packet_unref(b->pkt);
    }

    if (got_video && b->guest_fb) {
        int idx = b->cur_fb;
        uint32_t set_off = 0x18u + (uint32_t)idx * 0x30u;
        uint32_t y_buf  = mem_r32(cpu, b->guest_fb + set_off + 0x04u);
        uint32_t y_pit  = mem_r32(cpu, b->guest_fb + set_off + 0x08u);
        uint32_t cr_buf = mem_r32(cpu, b->guest_fb + set_off + 0x10u);
        uint32_t cr_pit = mem_r32(cpu, b->guest_fb + set_off + 0x14u);
        uint32_t cb_buf = mem_r32(cpu, b->guest_fb + set_off + 0x1Cu);
        uint32_t cb_pit = mem_r32(cpu, b->guest_fb + set_off + 0x20u);
        uint32_t a_buf  = mem_r32(cpu, b->guest_fb + set_off + 0x28u);
        uint32_t a_pit  = mem_r32(cpu, b->guest_fb + set_off + 0x2Cu);

        uint32_t cw = (b->width + 1u) >> 1;
        uint32_t ch = (b->height + 1u) >> 1;
        copy_plane_to_guest(cpu, y_buf, y_pit, b->vframe->data[0], b->vframe->linesize[0], b->width, b->height);
        copy_plane_to_guest(cpu, cr_buf, cr_pit, b->vframe->data[2], b->vframe->linesize[2], cw, ch);
        copy_plane_to_guest(cpu, cb_buf, cb_pit, b->vframe->data[1], b->vframe->linesize[1], cw, ch);
        if (b->has_alpha && a_buf && b->vframe->data[3]) {
            copy_plane_to_guest(cpu, a_buf, a_pit, b->vframe->data[3], b->vframe->linesize[3], b->width, b->height);
        }
        mem_w32(cpu, b->guest_fb + 0x14u, (uint32_t)idx);
        if (b->total_fb > 1) b->cur_fb = (idx + 1) % b->total_fb;
    }

    b->decoded_frames++;
    mem_w32(cpu, b->guest_bink + 0x10u, b->frame_num); /* LastFrameNum */
    /* FrameRects[0] = {0, 0, width, height}, NumRects = 1 */
    mem_w32(cpu, b->guest_bink + 0x34u, 0u);
    mem_w32(cpu, b->guest_bink + 0x38u, 0u);
    mem_w32(cpu, b->guest_bink + 0x3Cu, b->width);
    mem_w32(cpu, b->guest_bink + 0x40u, b->height);
    mem_w32(cpu, b->guest_bink + 0xB4u, 1u);
}

int recomp_bink_dispatch(RecompCpu *cpu, const char *name) {
    if (strcmp(name, "_BinkOpen@8") == 0) {
        uint32_t h = bink_open_impl(cpu, b_arg32(cpu, 0), b_arg32(cpu, 1));
        b_stdcall_ret(cpu, 2, h);
        return 1;
    }
    if (strcmp(name, "_BinkClose@4") == 0) {
        DmBinkSlot *b = find_bink(b_arg32(cpu, 0));
        bink_close_slot(cpu, b);
        b_stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "_BinkGetFrameBuffersInfo@8") == 0) {
        DmBinkSlot *b = find_bink(b_arg32(cpu, 0));
        uint32_t fb = b_arg32(cpu, 1);
        if (b && fb) {
            memset(cpu->mem + fb, 0, 0x78u);
            uint32_t yw = (b->width + 7u) & ~7u;
            uint32_t yh = (b->height + 7u) & ~7u;
            uint32_t cw = (((b->width + 1u) >> 1) + 7u) & ~7u;
            uint32_t ch = (((b->height + 1u) >> 1) + 7u) & ~7u;
            mem_w32(cpu, fb + 0x00u, 2u); /* TotalFrames = 2 (required by engine.dll BINKFRAMETEXTURES[0..1]) */
            mem_w32(cpu, fb + 0x04u, yw);
            mem_w32(cpu, fb + 0x08u, yh);
            mem_w32(cpu, fb + 0x0Cu, cw);
            mem_w32(cpu, fb + 0x10u, ch);
            mem_w32(cpu, fb + 0x14u, 0u); /* FrameNum */
            /* Frames[0]: Y, cR, cB, A */
            mem_w32(cpu, fb + 0x18u, 1u);
            mem_w32(cpu, fb + 0x24u, 1u);
            mem_w32(cpu, fb + 0x30u, 1u);
            mem_w32(cpu, fb + 0x3Cu, b->has_alpha ? 1u : 0u);
            /* Frames[1]: Y, cR, cB, A */
            mem_w32(cpu, fb + 0x48u, 1u);
            mem_w32(cpu, fb + 0x54u, 1u);
            mem_w32(cpu, fb + 0x60u, 1u);
            mem_w32(cpu, fb + 0x6Cu, b->has_alpha ? 1u : 0u);
        }
        b_stdcall_ret(cpu, 2, 0u);
        return 1;
    }
    if (strcmp(name, "_BinkRegisterFrameBuffers@8") == 0) {
        DmBinkSlot *b = find_bink(b_arg32(cpu, 0));
        uint32_t fb = b_arg32(cpu, 1);
        if (b && fb) {
            b->guest_fb = fb;
            uint32_t tf = mem_r32(cpu, fb + 0x00u);
            b->total_fb = (tf >= 1u && tf <= 2u) ? (int)tf : 1;
            b->cur_fb = 0;
        }
        b_stdcall_ret(cpu, 2, 0u);
        return 1;
    }
    if (strcmp(name, "_BinkDoFrame@4") == 0) {
        DmBinkSlot *b = find_bink(b_arg32(cpu, 0));
        bink_do_frame_impl(cpu, b);
        b_stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "_BinkNextFrame@4") == 0) {
        DmBinkSlot *b = find_bink(b_arg32(cpu, 0));
        if (b) {
            if (b->eof || b->frame_num >= b->frames) {
                b->frame_num = b->frames;
            } else {
                b->frame_num++;
            }
            mem_w32(cpu, b->guest_bink + 0x0Cu, b->frame_num);
        }
        b_stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "_BinkWait@4") == 0) {
        DmBinkSlot *b = find_bink(b_arg32(cpu, 0));
        uint32_t wait = 0u;
        if (b && !b->eof && b->decoded_frames > 0u) {
            uint64_t target_ms = b->start_ms + ((uint64_t)b->decoded_frames * 1000ull * b->fps_den) / b->fps_num;
            uint64_t now = hal_get_time_ms();
            if (now < target_ms) wait = 1u;
        }
        b_stdcall_ret(cpu, 1, wait);
        return 1;
    }
    if (strcmp(name, "_BinkShouldSkip@4") == 0) {
        b_stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "_BinkGetRects@8") == 0) {
        DmBinkSlot *b = find_bink(b_arg32(cpu, 0));
        if (b) {
            mem_w32(cpu, b->guest_bink + 0x34u, 0u);
            mem_w32(cpu, b->guest_bink + 0x38u, 0u);
            mem_w32(cpu, b->guest_bink + 0x3Cu, b->width);
            mem_w32(cpu, b->guest_bink + 0x40u, b->height);
            mem_w32(cpu, b->guest_bink + 0xB4u, 1u);
        }
        b_stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "_BinkGetError@0") == 0) {
        b_stdcall_ret(cpu, 0, 0u);
        return 1;
    }
    if (strcmp(name, "_BinkOpenDirectSound@4") == 0) {
        b_stdcall_ret(cpu, 1, 1u);
        return 1;
    }
    if (strcmp(name, "_BinkSetSoundSystem@8") == 0) {
        b_stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "_BinkSetSoundTrack@8") == 0) {
        uint32_t cnt = b_arg32(cpu, 0);
        uint32_t ptr = b_arg32(cpu, 1);
        if (cnt > 0u && ptr && ptr + 4u <= cpu->mem_size) {
            g_bink_sound_track = mem_r32(cpu, ptr);
        } else {
            g_bink_sound_track = 0u;
        }
        b_stdcall_ret(cpu, 2, 0u);
        return 1;
    }
    return 0;
}
