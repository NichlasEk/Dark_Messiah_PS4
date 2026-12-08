#include "recomp_cpu.h"
#include "recomp_import_handlers.h"

#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"

extern int recomp_resolve_game_path(const char *win_path, char *out, size_t out_sz, int for_write);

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

/* Compact 8x8 ASCII bitmap font (chars 0x20..0x7E, MSB=left) shared by
 * GetGlyphOutlineA/W (antialiased VGUI fonts) and ExtTextOutW/A + TextOutA/W
 * (non-antialiased VGUI dialog & console fonts rendered into CreateDIBSection). */
static const uint8_t k_font8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, /* '!' */
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, /* '"' */
    {0x6C,0xFE,0x6C,0x6C,0xFE,0x6C,0x00,0x00}, /* '#' */
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, /* '$' */
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, /* '%' */
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, /* '&' */
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, /* '\'' */
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, /* '(' */
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, /* ')' */
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, /* '*' */
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, /* '+' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, /* ',' */
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, /* '-' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, /* '.' */
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, /* '/' */
    {0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00}, /* '0' */
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, /* '1' */
    {0x7C,0xC6,0x06,0x1C,0x30,0x66,0xFE,0x00}, /* '2' */
    {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00}, /* '3' */
    {0x0C,0x1C,0x3C,0x6C,0xFE,0x0C,0x1E,0x00}, /* '4' */
    {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00}, /* '5' */
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, /* '6' */
    {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00}, /* '7' */
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, /* '8' */
    {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00}, /* '9' */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, /* ':' */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, /* ';' */
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, /* '<' */
    {0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00}, /* '=' */
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, /* '>' */
    {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00}, /* '?' */
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, /* '@' */
    {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, /* 'A' */
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, /* 'B' */
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00}, /* 'C' */
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, /* 'D' */
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00}, /* 'E' */
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, /* 'F' */
    {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00}, /* 'G' */
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, /* 'H' */
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 'I' */
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, /* 'J' */
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00}, /* 'K' */
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, /* 'L' */
    {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00}, /* 'M' */
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, /* 'N' */
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, /* 'O' */
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, /* 'P' */
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06}, /* 'Q' */
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, /* 'R' */
    {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00}, /* 'S' */
    {0x7E,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 'T' */
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, /* 'U' */
    {0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x10,0x00}, /* 'V' */
    {0xC6,0xC6,0xD6,0xFE,0xFE,0xEE,0xC6,0x00}, /* 'W' */
    {0xC6,0x6C,0x38,0x38,0x6C,0xC6,0xC6,0x00}, /* 'X' */
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00}, /* 'Y' */
    {0xFE,0xC6,0x8C,0x18,0x32,0x66,0xFE,0x00}, /* 'Z' */
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, /* '[' */
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, /* '\\' */
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, /* ']' */
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, /* '^' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, /* '_' */
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, /* '`' */
    {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00}, /* 'a' */
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, /* 'b' */
    {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00}, /* 'c' */
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, /* 'd' */
    {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00}, /* 'e' */
    {0x38,0x6C,0x60,0xF8,0x60,0x60,0xF0,0x00}, /* 'f' */
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x78}, /* 'g' */
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, /* 'h' */
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, /* 'i' */
    {0x06,0x00,0x0E,0x06,0x06,0x66,0x66,0x3C}, /* 'j' */
    {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00}, /* 'k' */
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 'l' */
    {0x00,0x00,0xCC,0xFE,0xFE,0xD6,0xC6,0x00}, /* 'm' */
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, /* 'n' */
    {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, /* 'o' */
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, /* 'p' */
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E}, /* 'q' */
    {0x00,0x00,0xDC,0x76,0x66,0x60,0xF0,0x00}, /* 'r' */
    {0x00,0x00,0x7C,0xC0,0x7C,0x06,0xFC,0x00}, /* 's' */
    {0x30,0x30,0x7C,0x30,0x30,0x34,0x18,0x00}, /* 't' */
    {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, /* 'u' */
    {0x00,0x00,0xC6,0xC6,0x6C,0x38,0x10,0x00}, /* 'v' */
    {0x00,0x00,0xC6,0xD6,0xFE,0xFE,0x6C,0x00}, /* 'w' */
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, /* 'x' */
    {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0x7C}, /* 'y' */
    {0x00,0x00,0xFE,0x8C,0x18,0x32,0xFE,0x00}, /* 'z' */
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, /* '{' */
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, /* '|' */
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, /* '}' */
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}, /* '~' */
};

/* Marlett symbol font 8x8 glyphs used by Source Engine VGUI2 for
 * RadioButton circles/dot ('n','j','k','l','m','i'), CheckButton check ('a','b'),
 * ScrollBar/ComboBox arrows ('3','4','5','6'), and Window buttons ('r','0','1','2'). */
#define DM_HFONT_DEFAULT 0x65000001u
#define DM_HFONT_MARLETT 0x65000002u

static const uint8_t *dm_marlett_glyph(uint32_t ch) {
    static const uint8_t g_radio_bg[8]  = {0x3C,0x7E,0xFF,0xFF,0xFF,0xFF,0x7E,0x3C}; /* 'n' */
    static const uint8_t g_radio_tl[8]  = {0x3C,0x40,0x80,0x80,0x80,0x80,0x00,0x00}; /* 'j' */
    static const uint8_t g_radio_br[8]  = {0x00,0x02,0x01,0x01,0x01,0x01,0x42,0x3C}; /* 'k' */
    static const uint8_t g_radio_itl[8] = {0x00,0x3C,0x40,0x40,0x40,0x40,0x00,0x00}; /* 'l' */
    static const uint8_t g_radio_ibr[8] = {0x00,0x00,0x02,0x02,0x02,0x02,0x3C,0x00}; /* 'm' */
    static const uint8_t g_radio_dot[8] = {0x00,0x00,0x3C,0x3C,0x3C,0x3C,0x00,0x00}; /* 'i' / 'h' */
    static const uint8_t g_check[8]     = {0x00,0x01,0x03,0x06,0x8C,0xD8,0x70,0x20}; /* 'a' / 'b' */
    static const uint8_t g_box_bg[8]    = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}; /* 'g' */
    static const uint8_t g_arr_l[8]     = {0x04,0x0C,0x1C,0x3C,0x1C,0x0C,0x04,0x00}; /* '3' */
    static const uint8_t g_arr_r[8]     = {0x20,0x30,0x38,0x3C,0x38,0x30,0x20,0x00}; /* '4' */
    static const uint8_t g_arr_u[8]     = {0x00,0x18,0x3C,0x7E,0xFF,0x00,0x00,0x00}; /* '5' */
    static const uint8_t g_arr_d[8]     = {0x00,0x00,0xFF,0x7E,0x3C,0x18,0x00,0x00}; /* '6' */
    static const uint8_t g_close[8]     = {0x00,0x42,0x24,0x18,0x18,0x24,0x42,0x00}; /* 'r' */
    static const uint8_t g_min[8]       = {0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x7E}; /* '0' */
    static const uint8_t g_max[8]       = {0x7E,0x7E,0x42,0x42,0x42,0x42,0x7E,0x00}; /* '1' */
    static const uint8_t g_rest[8]      = {0x3E,0x22,0x7A,0x4A,0x4E,0x42,0x7E,0x00}; /* '2' */
    switch (ch) {
        case 'n': return g_radio_bg;
        case 'j': return g_radio_tl;
        case 'k': return g_radio_br;
        case 'l': return g_radio_itl;
        case 'm': return g_radio_ibr;
        case 'i': case 'h': return g_radio_dot;
        case 'a': case 'b': return g_check;
        case 'g': return g_box_bg;
        case '3': return g_arr_l;
        case '4': return g_arr_r;
        case '5': return g_arr_u;
        case '6': return g_arr_d;
        case 'r': return g_close;
        case '0': return g_min;
        case '1': return g_max;
        case '2': return g_rest;
        default: return NULL;
    }
}

static int dm_is_marlett_name_a(const char *s) {
    if (!s) return 0;
    return strcasecmp(s, "Marlett") == 0;
}

/* ---- TrueType font engine (stb_truetype) for Dark Messiah mm/resource/*.ttf ---- */
typedef struct {
    const char    *filename;
    uint8_t       *data;
    stbtt_fontinfo info;
    int            loaded;
} DmTtfFile;

enum {
    TTF_DM = 0, TTF_DMB, TTF_DMI, TTF_DMZ,
    TTF_ARIAL, TTF_IGL, TTF_BOXROCKET, TTF_HL2, TTF_HL2CROSS,
    TTF_COUNT
};

static DmTtfFile g_ttf_files[TTF_COUNT] = {
    [TTF_DM]       = { "mm/resource/DM.ttf", NULL, {0}, 0 },
    [TTF_DMB]      = { "mm/resource/DMb.ttf", NULL, {0}, 0 },
    [TTF_DMI]      = { "mm/resource/DMi.ttf", NULL, {0}, 0 },
    [TTF_DMZ]      = { "mm/resource/DMz.ttf", NULL, {0}, 0 },
    [TTF_ARIAL]    = { "mm/resource/arial.ttf", NULL, {0}, 0 },
    [TTF_IGL]      = { "mm/resource/igl.ttf", NULL, {0}, 0 },
    [TTF_BOXROCKET]= { "mm/resource/boxrocket.ttf", NULL, {0}, 0 },
    [TTF_HL2]      = { "mm/resource/halflife2.ttf", NULL, {0}, 0 },
    [TTF_HL2CROSS] = { "mm/resource/hl2crosshairs.ttf", NULL, {0}, 0 },
};
static int g_ttf_inited = 0;

static void dm_ttf_ensure_loaded(void) {
    if (g_ttf_inited) return;
    g_ttf_inited = 1;
    int loaded_cnt = 0;
    for (int i = 0; i < TTF_COUNT; ++i) {
        char host_path[1024];
        if (recomp_resolve_game_path(g_ttf_files[i].filename, host_path, sizeof(host_path), 0) != 0)
            continue;
        FILE *f = fopen(host_path, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 100 && sz < 8 * 1024 * 1024) {
            uint8_t *buf = (uint8_t *)malloc((size_t)sz);
            if (buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz) {
                int off = stbtt_GetFontOffsetForIndex(buf, 0);
                if (off >= 0 && stbtt_InitFont(&g_ttf_files[i].info, buf, off)) {
                    g_ttf_files[i].data = buf;
                    g_ttf_files[i].loaded = 1;
                    loaded_cnt++;
                } else {
                    free(buf);
                }
            } else {
                free(buf);
            }
        }
        fclose(f);
    }
    fprintf(stderr, "[gdi-ttf] Loaded %d/%d Dark Messiah TrueType fonts\n", loaded_cnt, TTF_COUNT);
}

#define DM_MAX_FONTS 512
#define DM_HFONT_BASE 0x65000010u
typedef struct {
    int   in_use;
    int   is_marlett;
    int   ttf_idx;
    int   height;
    int   ascent;
    int   descent;
    int   ave_w;
    int   max_w;
    float scale;
    char  face[32];
} DmFont;

static DmFont g_dm_fonts[DM_MAX_FONTS];
static int    g_dm_font_count = 0;

static const DmFont *dm_find_font(uint32_t hfont) {
    if (hfont >= DM_HFONT_BASE && hfont < DM_HFONT_BASE + DM_MAX_FONTS) {
        uint32_t idx = hfont - DM_HFONT_BASE;
        if (g_dm_fonts[idx].in_use) return &g_dm_fonts[idx];
    }
    return NULL;
}

static int dm_pick_ttf(const char *face, int weight, int italic) {
    dm_ttf_ensure_loaded();
    int bold = (weight >= 600);
    int want = TTF_DM;
    if (face && face[0]) {
        if (strncasecmp(face, "Arial", 5) == 0 || strncasecmp(face, "Tahoma", 6) == 0 ||
            strncasecmp(face, "Verdana", 7) == 0 || strncasecmp(face, "Courier", 7) == 0 ||
            strncasecmp(face, "Lucida", 6) == 0 || strncasecmp(face, "MS ", 3) == 0) {
            want = TTF_ARIAL;
        } else if (strncasecmp(face, "IGaramond", 9) == 0) {
            want = TTF_IGL;
        } else if (strncasecmp(face, "HalfLife2", 9) == 0) {
            want = TTF_HL2;
        } else if (strncasecmp(face, "HL2cross", 8) == 0) {
            want = TTF_HL2CROSS;
        } else if (strncasecmp(face, "BoxRocket", 9) == 0) {
            want = TTF_BOXROCKET;
        } else {
            if (bold && italic) want = TTF_DMZ;
            else if (bold) want = TTF_DMB;
            else if (italic) want = TTF_DMI;
            else want = TTF_DM;
        }
    } else {
        if (bold && italic) want = TTF_DMZ;
        else if (bold) want = TTF_DMB;
        else if (italic) want = TTF_DMI;
        else want = TTF_DM;
    }
    if (g_ttf_files[want].loaded) return want;
    if (g_ttf_files[TTF_DM].loaded) return TTF_DM;
    if (g_ttf_files[TTF_ARIAL].loaded) return TTF_ARIAL;
    return -1;
}

static uint32_t dm_gdi_create_font_ex(const char *face, int32_t cHeight, int32_t cWeight, uint32_t bItalic) {
    if (dm_is_marlett_name_a(face)) return DM_HFONT_MARLETT;
    int h = (cHeight < 0) ? -cHeight : cHeight;
    if (h < 6) h = 16;
    if (h > 128) h = 128;
    int ttf_idx = dm_pick_ttf(face, cWeight, bItalic != 0);
    if (ttf_idx < 0) return DM_HFONT_DEFAULT;

    int slot = g_dm_font_count;
    if (slot >= DM_MAX_FONTS) slot = DM_MAX_FONTS - 1;
    else g_dm_font_count++;

    DmFont *f = &g_dm_fonts[slot];
    memset(f, 0, sizeof(*f));
    f->in_use = 1;
    f->is_marlett = 0;
    f->ttf_idx = ttf_idx;
    f->height = h;
    f->scale = stbtt_ScaleForPixelHeight(&g_ttf_files[ttf_idx].info, (float)h);
    int asc = 0, desc = 0, lg = 0;
    stbtt_GetFontVMetrics(&g_ttf_files[ttf_idx].info, &asc, &desc, &lg);
    f->ascent = (int)ceilf((float)asc * f->scale);
    f->descent = (int)ceilf((float)(-desc) * f->scale);
    if (f->ascent < 1) f->ascent = (h * 4) / 5;
    if (f->descent < 1) f->descent = h - f->ascent;
    if (f->descent < 1) f->descent = 1;
    f->height = f->ascent + f->descent;
    int adv_m = 0, lsb_m = 0;
    stbtt_GetCodepointHMetrics(&g_ttf_files[ttf_idx].info, 'W', &adv_m, &lsb_m);
    f->max_w = (int)ceilf((float)adv_m * f->scale);
    if (f->max_w < 4) f->max_w = h;
    int adv_a = 0, lsb_a = 0;
    stbtt_GetCodepointHMetrics(&g_ttf_files[ttf_idx].info, 'n', &adv_a, &lsb_a);
    f->ave_w = (int)ceilf((float)adv_a * f->scale);
    if (f->ave_w < 4) f->ave_w = (h + 1) / 2;
    snprintf(f->face, sizeof(f->face), "%s", (face && face[0]) ? face : "DM");
    return DM_HFONT_BASE + (uint32_t)slot;
}

uint32_t dm_gdi_create_font_a(RecompCpu *cpu, int32_t h, int32_t weight, uint32_t italic, uint32_t face_va) {
    const char *face = face_va ? (const char *)(cpu->mem + face_va) : NULL;
    return dm_gdi_create_font_ex(face, h, weight, italic);
}

uint32_t dm_gdi_create_font_w(RecompCpu *cpu, int32_t h, int32_t weight, uint32_t italic, uint32_t face_va) {
    char buf[32] = "";
    if (face_va) {
        int i = 0;
        for (; i < 31; ++i) {
            uint16_t w = mem_r16(cpu, face_va + (uint32_t)i * 2u);
            buf[i] = (w < 128u) ? (char)w : '?';
            if (w == 0u) break;
        }
        buf[i] = '\0';
    }
    return dm_gdi_create_font_ex(buf, h, weight, italic);
}

/* GDI DIBSection + Memory DC tracking for VGUI ExtTextOutW/A & TextOutA/W */
#define DM_MAX_DIBS 2048
#define DM_MAX_DCS  2048

typedef struct {
    uint32_t handle;
    uint32_t bits_va;
    int32_t  width;
    int32_t  height;
    int      top_down;
    uint16_t bpp;
    int      in_use;
} DmGdiDib;

typedef struct {
    uint32_t hdc;
    uint32_t selected_dib;
    uint32_t selected_font;
    uint32_t text_color; /* COLORREF 0x00BBGGRR */
    uint32_t bk_color;   /* COLORREF 0x00BBGGRR */
    uint32_t bk_mode;    /* 1=TRANSPARENT, 2=OPAQUE */
    int      in_use;
} DmGdiDc;

static DmGdiDib g_dm_dibs[DM_MAX_DIBS];
static DmGdiDc  g_dm_dcs[DM_MAX_DCS];
static uint32_t g_dm_next_dib = 0x67000100u;
static uint32_t g_dm_next_dc  = 0x63000100u;
static uint32_t g_dm_last_dib = 0;

static DmGdiDib *dm_find_dib(uint32_t h) {
    for (int i = 0; i < DM_MAX_DIBS; ++i) {
        if (g_dm_dibs[i].in_use && g_dm_dibs[i].handle == h) return &g_dm_dibs[i];
    }
    return NULL;
}

static DmGdiDc *dm_find_dc(uint32_t hdc) {
    for (int i = 0; i < DM_MAX_DCS; ++i) {
        if (g_dm_dcs[i].in_use && g_dm_dcs[i].hdc == hdc) return &g_dm_dcs[i];
    }
    return NULL;
}

uint32_t dm_gdi_create_dc(void) {
    for (int i = 0; i < DM_MAX_DCS; ++i) {
        if (!g_dm_dcs[i].in_use) {
            g_dm_dcs[i].in_use = 1;
            g_dm_dcs[i].hdc = g_dm_next_dc++;
            g_dm_dcs[i].selected_dib = 0;
            g_dm_dcs[i].selected_font = DM_HFONT_DEFAULT;
            g_dm_dcs[i].text_color = 0x00FFFFFFu;
            g_dm_dcs[i].bk_color = 0x00000000u;
            g_dm_dcs[i].bk_mode = 2u; /* OPAQUE */
            return g_dm_dcs[i].hdc;
        }
    }
    return 0x63000001u;
}

void dm_gdi_delete_dc(uint32_t hdc) {
    DmGdiDc *dc = dm_find_dc(hdc);
    if (dc) dc->in_use = 0;
}

uint32_t dm_gdi_create_dib(RecompCpu *cpu, uint32_t pbmi, uint32_t ppbits) {
    int32_t w = pbmi ? (int32_t)mem_r32(cpu, pbmi + 4u) : 640;
    int32_t h_raw = pbmi ? (int32_t)mem_r32(cpu, pbmi + 8u) : -480;
    uint16_t bpp = pbmi ? mem_r16(cpu, pbmi + 14u) : 32u;
    int top_down = (h_raw < 0) ? 1 : 0;
    int32_t h = (h_raw < 0) ? -h_raw : h_raw;
    if (w < 0) w = -w;
    if (w <= 0) w = 640;
    if (h <= 0) h = 480;
    if (bpp != 24u && bpp != 32u) bpp = 32u;
    uint32_t stride = (bpp == 24u) ? (uint32_t)((w * 3 + 3) & ~3) : (uint32_t)(w * 4);
    uint32_t bits = recomp_heap_alloc(cpu, stride * (uint32_t)h, 1);
    if (ppbits) mem_w32(cpu, ppbits, bits);

    int slot = -1;
    for (int i = 0; i < DM_MAX_DIBS; ++i) {
        if (!g_dm_dibs[i].in_use) { slot = i; break; }
    }
    if (slot < 0) slot = (int)(g_dm_next_dib % DM_MAX_DIBS);
    g_dm_dibs[slot].in_use = 1;
    g_dm_dibs[slot].handle = g_dm_next_dib++;
    g_dm_dibs[slot].bits_va = bits;
    g_dm_dibs[slot].width = w;
    g_dm_dibs[slot].height = h;
    g_dm_dibs[slot].top_down = top_down;
    g_dm_dibs[slot].bpp = bpp;
    g_dm_last_dib = g_dm_dibs[slot].handle;
    return g_dm_dibs[slot].handle;
}

uint32_t dm_gdi_select_object(uint32_t hdc, uint32_t hobj) {
    DmGdiDc *dc = dm_find_dc(hdc);
    if (dc) {
        if ((hobj & 0xFFFF0000u) == 0x65000000u) {
            uint32_t prev = dc->selected_font ? dc->selected_font : DM_HFONT_DEFAULT;
            dc->selected_font = hobj;
            return prev;
        }
        if (dm_find_dib(hobj)) {
            uint32_t prev = dc->selected_dib ? dc->selected_dib : 0x64000001u;
            dc->selected_dib = hobj;
            return prev;
        }
    }
    return 0x64000001u;
}

void dm_gdi_delete_object(uint32_t hobj) {
    DmGdiDib *dib = dm_find_dib(hobj);
    if (dib) {
        dib->in_use = 0;
        if (g_dm_last_dib == hobj) g_dm_last_dib = 0;
    }
}

uint32_t dm_gdi_set_text_color(uint32_t hdc, uint32_t color) {
    DmGdiDc *dc = dm_find_dc(hdc);
    if (!dc) return 0u;
    uint32_t prev = dc->text_color;
    dc->text_color = color;
    return prev;
}

uint32_t dm_gdi_set_bk_color(uint32_t hdc, uint32_t color) {
    DmGdiDc *dc = dm_find_dc(hdc);
    if (!dc) return 0u;
    uint32_t prev = dc->bk_color;
    dc->bk_color = color;
    return prev;
}

uint32_t dm_gdi_set_bk_mode(uint32_t hdc, uint32_t mode) {
    DmGdiDc *dc = dm_find_dc(hdc);
    if (!dc) return 2u;
    uint32_t prev = dc->bk_mode;
    dc->bk_mode = mode;
    return prev;
}

static inline void dm_dib_put_pixel(RecompCpu *cpu, const DmGdiDib *dib,
                                    int32_t px, int32_t py, uint32_t colorref, int is_fg) {
    if (px < 0 || px >= dib->width || py < 0 || py >= dib->height) return;
    int32_t row = dib->top_down ? py : (dib->height - 1 - py);
    uint8_t r = (uint8_t)(colorref & 0xFFu);
    uint8_t g = (uint8_t)((colorref >> 8) & 0xFFu);
    uint8_t b = (uint8_t)((colorref >> 16) & 0xFFu);
    if (dib->bpp == 32u) {
        uint32_t off = dib->bits_va + ((uint32_t)row * (uint32_t)dib->width + (uint32_t)px) * 4u;
        uint8_t a = (is_fg || r || g || b) ? 0xFFu : 0x00u;
        uint32_t bgra = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        mem_w32(cpu, off, bgra);
    } else if (dib->bpp == 24u) {
        uint32_t stride = (uint32_t)((dib->width * 3 + 3) & ~3);
        uint32_t off = dib->bits_va + (uint32_t)row * stride + (uint32_t)px * 3u;
        cpu->mem[off + 0u] = b;
        cpu->mem[off + 1u] = g;
        cpu->mem[off + 2u] = r;
    }
}

static inline void dm_dib_blend_pixel(RecompCpu *cpu, const DmGdiDib *dib,
                                      int32_t px, int32_t py, uint32_t colorref, uint8_t alpha) {
    if (px < 0 || px >= dib->width || py < 0 || py >= dib->height || alpha == 0u) return;
    int32_t row = dib->top_down ? py : (dib->height - 1 - py);
    uint8_t r = (uint8_t)(colorref & 0xFFu);
    uint8_t g = (uint8_t)((colorref >> 8) & 0xFFu);
    uint8_t b = (uint8_t)((colorref >> 16) & 0xFFu);
    if (dib->bpp == 32u) {
        uint32_t off = dib->bits_va + ((uint32_t)row * (uint32_t)dib->width + (uint32_t)px) * 4u;
        uint8_t rr = (uint8_t)(((uint32_t)r * alpha) / 255u);
        uint8_t gg = (uint8_t)(((uint32_t)g * alpha) / 255u);
        uint8_t bb = (uint8_t)(((uint32_t)b * alpha) / 255u);
        uint32_t bgra = ((uint32_t)alpha << 24) | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
        mem_w32(cpu, off, bgra);
    } else if (dib->bpp == 24u) {
        uint32_t stride = (uint32_t)((dib->width * 3 + 3) & ~3);
        uint32_t off = dib->bits_va + (uint32_t)row * stride + (uint32_t)px * 3u;
        uint8_t ob = cpu->mem[off + 0u];
        uint8_t og = cpu->mem[off + 1u];
        uint8_t or_ = cpu->mem[off + 2u];
        uint32_t ia = 255u - alpha;
        cpu->mem[off + 0u] = (uint8_t)(((uint32_t)b * alpha + (uint32_t)ob * ia) / 255u);
        cpu->mem[off + 1u] = (uint8_t)(((uint32_t)g * alpha + (uint32_t)og * ia) / 255u);
        cpu->mem[off + 2u] = (uint8_t)(((uint32_t)r * alpha + (uint32_t)or_ * ia) / 255u);
    }
}

void dm_gdi_get_text_metrics(RecompCpu *cpu, uint32_t hdc, uint32_t tm, int is_wide) {
    if (!tm) return;
    DmGdiDc *dc = dm_find_dc(hdc);
    const DmFont *f = dc ? dm_find_font(dc->selected_font) : NULL;
    memset(cpu->mem + tm, 0, is_wide ? 60 : 56);
    if (f) {
        mem_w32(cpu, tm + 0u, (uint32_t)f->height);  /* tmHeight */
        mem_w32(cpu, tm + 4u, (uint32_t)f->ascent);  /* tmAscent */
        mem_w32(cpu, tm + 8u, (uint32_t)f->descent); /* tmDescent */
        mem_w32(cpu, tm + 20u, (uint32_t)f->ave_w);  /* tmAveCharWidth */
        mem_w32(cpu, tm + 24u, (uint32_t)f->max_w);  /* tmMaxCharWidth */
        mem_w32(cpu, tm + 28u, 400u);                /* tmWeight */
    } else {
        mem_w32(cpu, tm + 0u, 16u);
        mem_w32(cpu, tm + 4u, 13u);
        mem_w32(cpu, tm + 8u, 3u);
        mem_w32(cpu, tm + 20u, 8u);
        mem_w32(cpu, tm + 24u, 12u);
        mem_w32(cpu, tm + 28u, 400u);
    }
    if (!is_wide) {
        cpu->mem[tm + 49u] = 32;
        cpu->mem[tm + 50u] = 126;
        cpu->mem[tm + 51u] = '?';
        cpu->mem[tm + 52u] = ' ';
    }
}

void dm_gdi_get_char_abc(RecompCpu *cpu, uint32_t hdc, uint32_t first, uint32_t last, uint32_t dst) {
    if (!dst || last < first || (last - first) >= 65536u) return;
    DmGdiDc *dc = dm_find_dc(hdc);
    const DmFont *f = dc ? dm_find_font(dc->selected_font) : NULL;
    const stbtt_fontinfo *info = (f && f->ttf_idx >= 0) ? &g_ttf_files[f->ttf_idx].info : NULL;
    for (uint32_t i = 0; i <= (last - first); ++i) {
        uint32_t ch = first + i;
        int32_t a = 0, b = 8, c = 0;
        if (info) {
            int adv = 0, lsb = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            stbtt_GetCodepointHMetrics(info, (int)ch, &adv, &lsb);
            stbtt_GetCodepointBitmapBox(info, (int)ch, f->scale, f->scale, &x0, &y0, &x1, &y1);
            int adv_px = (int)floorf((float)adv * f->scale + 0.5f);
            if (x1 > x0) {
                a = x0;
                b = x1 - x0;
                c = adv_px - a - b;
            } else {
                a = 0;
                b = 1;
                c = adv_px - 1;
            }
        }
        mem_w32(cpu, dst + i * 12u + 0u, (uint32_t)a);
        mem_w32(cpu, dst + i * 12u + 4u, (uint32_t)b);
        mem_w32(cpu, dst + i * 12u + 8u, (uint32_t)c);
    }
}

void dm_gdi_get_text_extent(RecompCpu *cpu, uint32_t hdc, uint32_t str_va, uint32_t len, uint32_t sz_va, int is_wide) {
    if (!sz_va) return;
    DmGdiDc *dc = dm_find_dc(hdc);
    const DmFont *f = dc ? dm_find_font(dc->selected_font) : NULL;
    const stbtt_fontinfo *info = (f && f->ttf_idx >= 0) ? &g_ttf_files[f->ttf_idx].info : NULL;
    if (!info || !str_va) {
        mem_w32(cpu, sz_va, len * 8u);
        mem_w32(cpu, sz_va + 4u, f ? (uint32_t)f->height : 16u);
        return;
    }
    float total_w = 0.0f;
    for (uint32_t i = 0; i < len && i < 4096u; ++i) {
        uint32_t ch = is_wide ? (uint32_t)mem_r16(cpu, str_va + i * 2u) : (uint32_t)cpu->mem[str_va + i];
        if (ch == 0u) break;
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(info, (int)ch, &adv, &lsb);
        total_w += (float)adv * f->scale;
    }
    mem_w32(cpu, sz_va, (uint32_t)ceilf(total_w));
    mem_w32(cpu, sz_va + 4u, (uint32_t)f->height);
}

void dm_gdi_ext_text_out(RecompCpu *cpu, uint32_t hdc, int32_t x, int32_t y,
                         uint32_t opts, uint32_t lprc, uint32_t str_va,
                         uint32_t count, int is_wide) {
    DmGdiDc *dc = dm_find_dc(hdc);
    uint32_t dib_h = (dc && dc->selected_dib) ? dc->selected_dib : g_dm_last_dib;
    DmGdiDib *dib = dib_h ? dm_find_dib(dib_h) : NULL;
    if (!dib || !dib->bits_va) return;

    uint32_t fg = dc ? dc->text_color : 0x00FFFFFFu;
    uint32_t bg = dc ? dc->bk_color : 0x00000000u;
    /* Clear background when ETO_OPAQUE (0x0002) or bk_mode == OPAQUE (2).
     * VGUI2 CWin32Font reuses one small DIBSection across all glyphs; failing to clear
     * the DIB in OPAQUE mode leaves every previous glyph burned behind the new one! */
    if (lprc && (opts & 2u)) {
        int32_t rl = (int32_t)mem_r32(cpu, lprc + 0u);
        int32_t rt = (int32_t)mem_r32(cpu, lprc + 4u);
        int32_t rr = (int32_t)mem_r32(cpu, lprc + 8u);
        int32_t rb = (int32_t)mem_r32(cpu, lprc + 12u);
        if (rl < 0) rl = 0;
        if (rt < 0) rt = 0;
        if (rr > dib->width) rr = dib->width;
        if (rb > dib->height) rb = dib->height;
        for (int32_t py = rt; py < rb; ++py) {
            for (int32_t px = rl; px < rr; ++px) {
                dm_dib_put_pixel(cpu, dib, px, py, bg, 0);
            }
        }
    } else if ((!dc || dc->bk_mode == 2u) && dib->width <= 256 && dib->height <= 256) {
        for (int32_t py = 0; py < dib->height; ++py) {
            for (int32_t px = 0; px < dib->width; ++px) {
                dm_dib_put_pixel(cpu, dib, px, py, bg, 0);
            }
        }
    }
    if (!str_va || count == 0u || count > 4096u) return;

    const DmFont *f = (dc && dc->selected_font != DM_HFONT_MARLETT) ? dm_find_font(dc->selected_font) : NULL;
    if (f && f->ttf_idx >= 0) {
        const stbtt_fontinfo *info = &g_ttf_files[f->ttf_idx].info;
        float pen_x = (float)x;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t ch = is_wide ? (uint32_t)mem_r16(cpu, str_va + i * 2u)
                                  : (uint32_t)cpu->mem[str_va + i];
            if (ch == 0u) break;
            int adv = 0, lsb = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            stbtt_GetCodepointHMetrics(info, (int)ch, &adv, &lsb);
            stbtt_GetCodepointBitmapBox(info, (int)ch, f->scale, f->scale, &x0, &y0, &x1, &y1);
            int bw = x1 - x0, bh = y1 - y0;
            if (bw > 0 && bh > 0 && bw <= 256 && bh <= 256) {
                uint8_t bmp[256 * 256];
                stbtt_MakeCodepointBitmap(info, bmp, bw, bh, bw, f->scale, f->scale, (int)ch);
                int32_t gx = (int32_t)floorf(pen_x + 0.5f) + x0;
                int32_t gy = y + f->ascent + y0;
                for (int row = 0; row < bh; ++row) {
                    for (int col = 0; col < bw; ++col) {
                        uint8_t a = bmp[row * bw + col];
                        if (a) dm_dib_blend_pixel(cpu, dib, gx + col, gy + row, fg, a);
                    }
                }
            }
            pen_x += (float)adv * f->scale;
        }
        return;
    }

    int32_t y_pad = (y + 10 <= dib->height) ? 2 : 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t ch = is_wide ? (uint32_t)mem_r16(cpu, str_va + i * 2u)
                              : (uint32_t)cpu->mem[str_va + i];
        if (ch == 0u) break;
        const uint8_t *glyph = NULL;
        if (dc && dc->selected_font == DM_HFONT_MARLETT) {
            glyph = dm_marlett_glyph(ch);
        }
        if (!glyph) {
            uint32_t idx = (ch >= 0x20u && ch <= 0x7Eu) ? (ch - 0x20u) : ('?' - 0x20u);
            glyph = k_font8x8[idx];
        }
        int32_t gx = x + (int32_t)(i * 8u);
        int32_t gy = y + y_pad;
        for (int row = 0; row < 8; ++row) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; ++col) {
                if (bits & (0x80u >> col)) {
                    dm_dib_put_pixel(cpu, dib, gx + col, gy + row, fg, 1);
                } else if (dc && dc->bk_mode == 2u && !(opts & 2u)) {
                    dm_dib_put_pixel(cpu, dib, gx + col, gy + row, bg, 0);
                }
            }
        }
    }
}

RecompFn recomp_resolve_import_handler(const char *dll, const char *name) {
    return recomp_win32_resolve_hot_import(dll, name);
}

uint32_t recomp_dm_fls_get(uint32_t idx) { return (idx < MAX_FLS_SLOTS) ? g_fls_vals[idx] : 0u; }
uint32_t recomp_dm_fls_set(uint32_t idx, uint32_t val) { if (idx < MAX_FLS_SLOTS) { g_fls_vals[idx] = val; return 1u; } return 0u; }

int recomp_dm_dispatch(RecompCpu *cpu, const char *dll, const char *name) {
    /* Native FFmpeg-backed binkw32.dll video/audio decoder */
    if (dll && strcasecmp(dll, "binkw32.dll") == 0) {
        extern int recomp_bink_dispatch(RecompCpu *cpu, const char *name);
        if (recomp_bink_dispatch(cpu, name)) return 1;
    }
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
    if (strcmp(name, "SetThreadPriority") == 0 || strcmp(name, "SetThreadPriorityBoost") == 0 ||
        strcmp(name, "SetProcessPriorityBoost") == 0) {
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
    if (strcmp(name, "CoInitializeSecurity") == 0) {
        stdcall_ret(cpu, 9, 0x80004005u); /* E_FAIL: skip WMI hardware query cleanly */
        return 1;
    }
    if (strcmp(name, "AVIFileInit") == 0 || strcmp(name, "AVIFileExit") == 0) {
        stdcall_ret(cpu, 0, 0u);
        return 1;
    }
    if (strcmp(name, "GetKeyboardLayout") == 0) {
        stdcall_ret(cpu, 1, 0x04090409u); /* US English */
        return 1;
    }
    if (strcmp(name, "ActivateKeyboardLayout") == 0 || strcmp(name, "LoadKeyboardLayoutA") == 0) {
        stdcall_ret(cpu, 2, 0x04090409u);
        return 1;
    }
    if (strcmp(name, "GetKeyboardLayoutList") == 0) {
        uint32_t n = arg32(cpu, 0), buf = arg32(cpu, 1);
        if (n >= 1 && buf) mem_w32(cpu, buf, 0x04090409u);
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "MapVirtualKeyA") == 0 || strcmp(name, "MapVirtualKeyExA") == 0) {
        extern uint32_t recomp_map_virtual_key(uint32_t code, uint32_t map_type);
        int nargs = (strcmp(name, "MapVirtualKeyExA") == 0) ? 3 : 2;
        uint32_t code = arg32(cpu, 0), mtype = arg32(cpu, 1);
        stdcall_ret(cpu, nargs, recomp_map_virtual_key(code, mtype));
        return 1;
    }
    if (strcmp(name, "VkKeyScanA") == 0 || strcmp(name, "VkKeyScanExA") == 0) {
        int nargs = (strcmp(name, "VkKeyScanExA") == 0) ? 2 : 1;
        uint32_t ch = arg32(cpu, 0) & 0xFFu;
        if (ch >= 'a' && ch <= 'z') ch -= 32u;
        stdcall_ret(cpu, nargs, ch);
        return 1;
    }
    if (strcmp(name, "GetKeyNameTextA") == 0) {
        uint32_t dst = arg32(cpu, 1), sz = arg32(cpu, 2);
        if (dst && sz > 1) { cpu->mem[dst] = '?'; cpu->mem[dst + 1] = 0; }
        stdcall_ret(cpu, 3, 1u);
        return 1;
    }
    if (strcmp(name, "GetSystemDirectoryA") == 0 || strcmp(name, "GetWindowsDirectoryA") == 0) {
        uint32_t dst = arg32(cpu, 0), sz = arg32(cpu, 1);
        const char *val = (name[3] == 'S') ? "C:\\Windows\\System32" : "C:\\Windows";
        uint32_t len = (uint32_t)strlen(val);
        if (dst && sz > len) memcpy(cpu->mem + dst, val, len + 1u);
        stdcall_ret(cpu, 2, len);
        return 1;
    }
    if (strcmp(name, "ChangeDisplaySettingsA") == 0 || strcmp(name, "ChangeDisplaySettingsW") == 0) {
        stdcall_ret(cpu, 2, 0u); /* DISP_CHANGE_SUCCESSFUL */
        return 1;
    }
    if (strcmp(name, "ChangeDisplaySettingsExA") == 0 || strcmp(name, "ChangeDisplaySettingsExW") == 0) {
        stdcall_ret(cpu, 5, 0u); /* DISP_CHANGE_SUCCESSFUL */
        return 1;
    }
    if (strcmp(name, "SetViewportOrgEx") == 0 || strcmp(name, "SetWindowOrgEx") == 0 ||
        strcmp(name, "OffsetViewportOrgEx") == 0 || strcmp(name, "SetViewportExtEx") == 0 ||
        strcmp(name, "SetWindowExtEx") == 0) {
        uint32_t pt = arg32(cpu, 3);
        if (pt) { mem_w32(cpu, pt, 0u); mem_w32(cpu, pt + 4u, 0u); }
        stdcall_ret(cpu, 4, 1u);
        return 1;
    }
    if (strcmp(name, "SetMapMode") == 0) {
        stdcall_ret(cpu, 2, 1u); /* MM_TEXT */
        return 1;
    }
    if (strcmp(name, "GlobalMemoryStatusEx") == 0) {
        uint32_t p = arg32(cpu, 0);
        if (p) {
            uint64_t mem2g = 2ULL * 1024ULL * 1024ULL * 1024ULL;
            mem_w32(cpu, p + 0u, 64u);   /* dwLength */
            mem_w32(cpu, p + 4u, 25u);   /* dwMemoryLoad */
            memcpy(cpu->mem + p + 8u,  &mem2g, 8); /* ullTotalPhys */
            memcpy(cpu->mem + p + 16u, &mem2g, 8); /* ullAvailPhys */
            memcpy(cpu->mem + p + 24u, &mem2g, 8); /* ullTotalPageFile */
            memcpy(cpu->mem + p + 32u, &mem2g, 8); /* ullAvailPageFile */
            memcpy(cpu->mem + p + 40u, &mem2g, 8); /* ullTotalVirtual */
            memcpy(cpu->mem + p + 48u, &mem2g, 8); /* ullAvailVirtual */
            uint64_t zero = 0;
            memcpy(cpu->mem + p + 56u, &zero, 8);
        }
        stdcall_ret(cpu, 1, 1u);
        return 1;
    }
    if (strcmp(name, "AddFontResourceExA") == 0 || strcmp(name, "AddFontResourceExW") == 0 ||
        strcmp(name, "RemoveFontResourceExA") == 0 || strcmp(name, "RemoveFontResourceExW") == 0) {
        stdcall_ret(cpu, 3, 1u);
        return 1;
    }
    if (strcmp(name, "AddFontResourceA") == 0 || strcmp(name, "AddFontResourceW") == 0 ||
        strcmp(name, "RemoveFontResourceA") == 0 || strcmp(name, "RemoveFontResourceW") == 0) {
        stdcall_ret(cpu, 1, 1u);
        return 1;
    }
    if (strcmp(name, "GetCharABCWidthsW") == 0 || strcmp(name, "GetCharABCWidthsFloatA") == 0 ||
        strcmp(name, "GetCharABCWidthsFloatW") == 0) {
        dm_gdi_get_char_abc(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2), arg32(cpu, 3));
        stdcall_ret(cpu, 4, 1u);
        return 1;
    }
    if (strcmp(name, "GetTextMetricsW") == 0) {
        dm_gdi_get_text_metrics(cpu, arg32(cpu, 0), arg32(cpu, 1), 1);
        stdcall_ret(cpu, 2, 1u);
        return 1;
    }
    if (strcmp(name, "CreateFontW") == 0) {
        stdcall_ret(cpu, 14, dm_gdi_create_font_w(cpu, (int32_t)arg32(cpu, 0), (int32_t)arg32(cpu, 4), arg32(cpu, 5), arg32(cpu, 13)));
        return 1;
    }
    if (strcmp(name, "CreateFontIndirectW") == 0) {
        uint32_t lplf = arg32(cpu, 0);
        int32_t h = lplf ? (int32_t)mem_r32(cpu, lplf + 0u) : 16;
        int32_t w = lplf ? (int32_t)mem_r32(cpu, lplf + 16u) : 400;
        uint32_t it = lplf ? (uint32_t)cpu->mem[lplf + 20u] : 0u;
        stdcall_ret(cpu, 1, dm_gdi_create_font_w(cpu, h, w, it, lplf ? (lplf + 28u) : 0u));
        return 1;
    }
    if (strcmp(name, "ExtTextOutW") == 0) {
        /* 8 args: (hdc, x, y, options, lprc, lpString, c, lpDx) */
        dm_gdi_ext_text_out(cpu, arg32(cpu, 0), (int32_t)arg32(cpu, 1), (int32_t)arg32(cpu, 2),
                            arg32(cpu, 3), arg32(cpu, 4), arg32(cpu, 5), arg32(cpu, 6), 1);
        stdcall_ret(cpu, 8, 1u);
        return 1;
    }
    if (strcmp(name, "TextOutW") == 0) {
        /* 5 args: (hdc, x, y, lpString, c) */
        dm_gdi_ext_text_out(cpu, arg32(cpu, 0), (int32_t)arg32(cpu, 1), (int32_t)arg32(cpu, 2),
                            0u, 0u, arg32(cpu, 3), arg32(cpu, 4), 1);
        stdcall_ret(cpu, 5, 1u);
        return 1;
    }
    if (strcmp(name, "GetTextExtentPoint32W") == 0) {
        dm_gdi_get_text_extent(cpu, arg32(cpu, 0), arg32(cpu, 1), arg32(cpu, 2), arg32(cpu, 3), 1);
        stdcall_ret(cpu, 4, 1u);
        return 1;
    }
    if (strcmp(name, "EnumFontFamiliesExA") == 0 || strcmp(name, "EnumFontFamiliesExW") == 0) {
        /* 5 args: (hdc, lpLogfont, lpProc, lParam, dwFlags) */
        uint32_t lf = arg32(cpu, 1), proc = arg32(cpu, 2), lparam = arg32(cpu, 3);
        uint32_t ret = 1u;
        if (proc && proc < 0x40000000u) {
            uint32_t tm = recomp_heap_alloc(cpu, 128u, 1);
            mem_w32(cpu, tm + 0u, 16u);
            mem_w32(cpu, tm + 4u, 13u);
            mem_w32(cpu, tm + 8u, 3u);
            mem_w32(cpu, tm + 20u, 8u);
            mem_w32(cpu, tm + 24u, 12u);
            push32(cpu, lparam);
            push32(cpu, 4u); /* TRUETYPE_FONTTYPE */
            push32(cpu, tm);
            push32(cpu, lf);
            push32(cpu, RECOMP_RETURN_SENTINEL);
            recomp_call(cpu, proc);
            ret = cpu->eax;
            recomp_heap_free(cpu, tm);
        }
        stdcall_ret(cpu, 5, ret);
        return 1;
    }
    if (strcmp(name, "GetTextFaceA") == 0) {
        uint32_t hdc = arg32(cpu, 0), n = arg32(cpu, 1), dst = arg32(cpu, 2);
        DmGdiDc *dc = dm_find_dc(hdc);
        const DmFont *f = dc ? dm_find_font(dc->selected_font) : NULL;
        const char *face = (dc && dc->selected_font == DM_HFONT_MARLETT) ? "Marlett"
                         : (f ? f->face : "DM");
        uint32_t len = (uint32_t)strlen(face) + 1u;
        if (dst && n >= len) memcpy(cpu->mem + dst, face, len);
        stdcall_ret(cpu, 3, len);
        return 1;
    }
    if (strcmp(name, "GetFontUnicodeRanges") == 0) {
        stdcall_ret(cpu, 2, 0u);
        return 1;
    }
    if (strcmp(name, "timeBeginPeriod") == 0 || strcmp(name, "timeEndPeriod") == 0) {
        stdcall_ret(cpu, 1, 0u); /* TIMERR_NOERROR */
        return 1;
    }
    if (strcmp(name, "joyGetNumDevs") == 0) {
        stdcall_ret(cpu, 0, 0u);
        return 1;
    }
    if (strcmp(name, "joyGetDevCapsA") == 0) {
        stdcall_ret(cpu, 3, 165u); /* JOYERR_PARMS */
        return 1;
    }
    if (strcmp(name, "joyGetPosEx") == 0) {
        stdcall_ret(cpu, 2, 165u);
        return 1;
    }
    if (strcmp(name, "GetProfileStringA") == 0 || strcmp(name, "GetPrivateProfileStringA") == 0) {
        int is_priv = (name[3] == 'P' && name[4] == 'r' && name[5] == 'i');
        uint32_t def = arg32(cpu, 2), dst = arg32(cpu, 3), sz = arg32(cpu, 4);
        const char *d = def ? (const char *)(cpu->mem + def) : "";
        uint32_t len = (uint32_t)strlen(d);
        if (dst && sz > 0) {
            if (len >= sz) len = sz - 1u;
            memcpy(cpu->mem + dst, d, len);
            cpu->mem[dst + len] = '\0';
        }
        stdcall_ret(cpu, is_priv ? 6 : 5, len);
        return 1;
    }
    if (strcmp(name, "GetProfileIntA") == 0 || strcmp(name, "GetPrivateProfileIntA") == 0) {
        int is_priv = (name[3] == 'P' && name[4] == 'r' && name[5] == 'i');
        stdcall_ret(cpu, is_priv ? 4 : 3, arg32(cpu, 2));
        return 1;
    }
    if (strcmp(name, "GetProcessTimes") == 0 || strcmp(name, "GetThreadTimes") == 0) {
        for (int i = 1; i <= 4; ++i) {
            uint32_t ft = arg32(cpu, i);
            if (ft) { mem_w32(cpu, ft, 0u); mem_w32(cpu, ft + 4u, 0u); }
        }
        stdcall_ret(cpu, 5, 1u);
        return 1;
    }
    if (strcmp(name, "GlobalAlloc") == 0 || strcmp(name, "LocalAlloc") == 0) {
        uint32_t flags = arg32(cpu, 0), sz = arg32(cpu, 1);
        uint32_t p = recomp_heap_alloc(cpu, sz ? sz : 16u, (flags & 0x40u) ? 1 : 0);
        stdcall_ret(cpu, 2, p);
        return 1;
    }
    if (strcmp(name, "GlobalFree") == 0 || strcmp(name, "LocalFree") == 0) {
        uint32_t p = arg32(cpu, 0);
        if (p) recomp_heap_free(cpu, p);
        stdcall_ret(cpu, 1, 0u); /* NULL = success */
        return 1;
    }
    if (strcmp(name, "GlobalLock") == 0 || strcmp(name, "LocalLock") == 0) {
        stdcall_ret(cpu, 1, arg32(cpu, 0));
        return 1;
    }
    if (strcmp(name, "GlobalUnlock") == 0 || strcmp(name, "LocalUnlock") == 0) {
        stdcall_ret(cpu, 1, 0u);
        return 1;
    }
    if (strcmp(name, "GlobalSize") == 0 || strcmp(name, "LocalSize") == 0) {
        stdcall_ret(cpu, 1, recomp_heap_size(cpu, arg32(cpu, 0)));
        return 1;
    }
    if (strcmp(name, "GlobalReAlloc") == 0 || strcmp(name, "LocalReAlloc") == 0) {
        uint32_t oldp = arg32(cpu, 0), nsz = arg32(cpu, 1), flags = arg32(cpu, 2);
        uint32_t np = recomp_heap_alloc(cpu, nsz ? nsz : 16u, (flags & 0x40u) ? 1 : 0);
        if (oldp && np) {
            uint32_t osz = recomp_heap_size(cpu, oldp);
            uint32_t cp = (osz < nsz) ? osz : nsz;
            if (cp) memcpy(cpu->mem + np, cpu->mem + oldp, cp);
            recomp_heap_free(cpu, oldp);
        }
        stdcall_ret(cpu, 3, np);
        return 1;
    }
    if (strcmp(name, "MsgWaitForMultipleObjects") == 0 || strcmp(name, "MsgWaitForMultipleObjectsEx") == 0) {
        uint32_t ncount = arg32(cpu, 0);
        stdcall_ret(cpu, 5, ncount); /* WAIT_OBJECT_0 + nCount -> window message ready */
        return 1;
    }
    if (strcmp(name, "GetGlyphOutlineA") == 0 || strcmp(name, "GetGlyphOutlineW") == 0) {
        /* 7 args: (hdc, uChar, uFormat, lpgm, cbBuffer, lpvBuffer, lpmat2) */
        uint32_t hdc = arg32(cpu, 0), uch = arg32(cpu, 1), fmt = arg32(cpu, 2), lpgm = arg32(cpu, 3);
        uint32_t cbbuf = arg32(cpu, 4), buf = arg32(cpu, 5);
        DmGdiDc *dc = dm_find_dc(hdc);
        const DmFont *f = (dc && dc->selected_font != DM_HFONT_MARLETT) ? dm_find_font(dc->selected_font) : NULL;
        if (f && f->ttf_idx >= 0) {
            const stbtt_fontinfo *info = &g_ttf_files[f->ttf_idx].info;
            int adv = 0, lsb = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            stbtt_GetCodepointHMetrics(info, (int)uch, &adv, &lsb);
            stbtt_GetCodepointBitmapBox(info, (int)uch, f->scale, f->scale, &x0, &y0, &x1, &y1);
            int bw = x1 - x0, bh = y1 - y0;
            int adv_px = (int)floorf((float)adv * f->scale + 0.5f);
            if (bw <= 0 || bh <= 0 || bw > 256 || bh > 256) {
                if (lpgm) {
                    mem_w32(cpu, lpgm + 0u, 1u);
                    mem_w32(cpu, lpgm + 4u, 1u);
                    mem_w32(cpu, lpgm + 8u, 0u);
                    mem_w32(cpu, lpgm + 12u, 0u);
                    mem_w16(cpu, lpgm + 16u, (uint16_t)(adv_px > 0 ? adv_px : 4));
                    mem_w16(cpu, lpgm + 18u, 0u);
                }
                if (fmt == 0u) { stdcall_ret(cpu, 7, 0u); return 1; }
                if (!buf || cbbuf == 0u) { stdcall_ret(cpu, 7, 4u); return 1; }
                uint32_t n = (cbbuf < 4u) ? cbbuf : 4u;
                memset(cpu->mem + buf, 0, n);
                stdcall_ret(cpu, 7, n);
                return 1;
            }
            int is_mono = ((fmt & 0xFu) == 1u); /* GGO_BITMAP = 1-bit monochrome, DWORD-aligned rows */
            uint32_t stride = is_mono ? ((((uint32_t)bw + 31u) >> 5) * 4u)
                                      : (uint32_t)((bw + 3) & ~3);
            uint32_t need = stride * (uint32_t)bh;
            if (lpgm) {
                mem_w32(cpu, lpgm + 0u, (uint32_t)bw);
                mem_w32(cpu, lpgm + 4u, (uint32_t)bh);
                mem_w32(cpu, lpgm + 8u, (uint32_t)x0);
                mem_w32(cpu, lpgm + 12u, (uint32_t)(-y0)); /* GDI origin.y is upward from baseline */
                mem_w16(cpu, lpgm + 16u, (uint16_t)(adv_px > 0 ? adv_px : bw));
                mem_w16(cpu, lpgm + 18u, 0u);
            }
            if (fmt == 0u) {
                stdcall_ret(cpu, 7, 0u);
            } else if (!buf || cbbuf == 0u) {
                stdcall_ret(cpu, 7, need);
            } else {
                uint8_t raw[256 * 256];
                stbtt_MakeCodepointBitmap(info, raw, bw, bh, bw, f->scale, f->scale, (int)uch);
                uint32_t out_n = (cbbuf < need) ? cbbuf : need;
                memset(cpu->mem + buf, 0, out_n);
                if (is_mono) {
                    for (int yy = 0; yy < bh; ++yy) {
                        uint32_t row_off = (uint32_t)yy * stride;
                        for (int xx = 0; xx < bw; ++xx) {
                            if (raw[yy * bw + xx] >= 110u) {
                                uint32_t boff = row_off + ((uint32_t)xx >> 3);
                                if (boff < cbbuf) cpu->mem[buf + boff] |= (uint8_t)(0x80u >> (xx & 7));
                            }
                        }
                    }
                } else {
                    uint32_t max_val = ((fmt & 0xFu) == 4u) ? 4u : ((fmt & 0xFu) == 5u) ? 16u : 64u;
                    for (int yy = 0; yy < bh; ++yy) {
                        uint32_t row_off = (uint32_t)yy * stride;
                        for (uint32_t xx = 0; xx < stride; ++xx) {
                            if (row_off + xx >= cbbuf) break;
                            uint8_t p = (xx < (uint32_t)bw) ? raw[yy * bw + (int)xx] : 0u;
                            cpu->mem[buf + row_off + xx] = (uint8_t)(((uint32_t)p * max_val + 127u) / 255u);
                        }
                    }
                }
                stdcall_ret(cpu, 7, out_n);
            }
            return 1;
        }
        if (lpgm) {
            mem_w32(cpu, lpgm + 0u, 8u);   /* gmBlackBoxX (4-byte aligned stride) */
            mem_w32(cpu, lpgm + 4u, 8u);   /* gmBlackBoxY */
            mem_w32(cpu, lpgm + 8u, 0u);   /* gmptGlyphOrigin.x */
            mem_w32(cpu, lpgm + 12u, 8u);  /* gmptGlyphOrigin.y (centered in tmAscent=13, tmHeight=16) */
            mem_w16(cpu, lpgm + 16u, 8u);  /* gmCellIncX */
            mem_w16(cpu, lpgm + 18u, 0u);  /* gmCellIncY */
        }
        uint32_t need = 8u * 8u;
        if (fmt == 0u) { /* GGO_METRICS */
            stdcall_ret(cpu, 7, 0u);
        } else if (!buf || cbbuf == 0u) {
            stdcall_ret(cpu, 7, need);
        } else {
            const uint8_t *glyph = (dc && dc->selected_font == DM_HFONT_MARLETT) ? dm_marlett_glyph(uch) : NULL;
            if (!glyph) {
                uint32_t idx = (uch >= 0x20u && uch <= 0x7Eu) ? (uch - 0x20u) : ('?' - 0x20u);
                glyph = k_font8x8[idx];
            }
            uint8_t tmp[64];
            for (int y = 0; y < 8; ++y) {
                uint8_t row = glyph[y];
                for (int x = 0; x < 8; ++x) {
                    tmp[y * 8 + x] = (row & (0x80u >> x)) ? 0x40u : 0x00u;
                }
            }
            uint32_t n = (cbbuf < need) ? cbbuf : need;
            memcpy(cpu->mem + buf, tmp, n);
            stdcall_ret(cpu, 7, n);
        }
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
        if (strcmp(name, "ord#116") == 0 || strcmp(name, "WSACleanup") == 0) { stdcall_ret(cpu, 0, 0u); return 1; }
        if (strcmp(name, "ord#111") == 0 || strcmp(name, "WSAGetLastError") == 0) { stdcall_ret(cpu, 0, 10035u); return 1; }
        if (strcmp(name, "ord#8") == 0 || strcmp(name, "htonl") == 0 || strcmp(name, "ord#14") == 0 || strcmp(name, "ntohl") == 0) {
            uint32_t v = arg32(cpu, 0);
            uint32_t r = ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) | ((v >> 8) & 0xFF00u) | ((v >> 24) & 0xFFu);
            stdcall_ret(cpu, 1, r);
            return 1;
        }
        if (strcmp(name, "ord#9") == 0 || strcmp(name, "htons") == 0 || strcmp(name, "ord#15") == 0 || strcmp(name, "ntohs") == 0) {
            uint32_t v = arg32(cpu, 0) & 0xFFFFu;
            stdcall_ret(cpu, 1, ((v & 0xFFu) << 8) | (v >> 8));
            return 1;
        }
        if (strcmp(name, "ord#23") == 0 || strcmp(name, "socket") == 0) {
            static uint32_t s_sock = 0x100u;
            stdcall_ret(cpu, 3, s_sock++);
            return 1;
        }
        if (strcmp(name, "ord#2") == 0 || strcmp(name, "bind") == 0) { stdcall_ret(cpu, 3, 0u); return 1; }
        if (strcmp(name, "ord#3") == 0 || strcmp(name, "closesocket") == 0) { stdcall_ret(cpu, 1, 0u); return 1; }
        if (strcmp(name, "ord#6") == 0 || strcmp(name, "getsockname") == 0) {
            uint32_t sa = arg32(cpu, 1), slen = arg32(cpu, 2);
            if (sa) { memset(cpu->mem + sa, 0, 16); mem_w16(cpu, sa, 2u); mem_w16(cpu, sa + 2u, 0x8569u); mem_w32(cpu, sa + 4u, 0x0100007Fu); }
            if (slen) mem_w32(cpu, slen, 16u);
            stdcall_ret(cpu, 3, 0u);
            return 1;
        }
        if (strcmp(name, "ord#7") == 0 || strcmp(name, "getsockopt") == 0 ||
            strcmp(name, "ord#21") == 0 || strcmp(name, "setsockopt") == 0) { stdcall_ret(cpu, 5, 0u); return 1; }
        if (strcmp(name, "ord#10") == 0 || strcmp(name, "inet_addr") == 0) { stdcall_ret(cpu, 1, 0x0100007Fu); return 1; }
        if (strcmp(name, "ord#11") == 0 || strcmp(name, "inet_ntoa") == 0) {
            static uint32_t s_ip_va = 0;
            if (!s_ip_va) { s_ip_va = recomp_heap_alloc(cpu, 32u, 1); memcpy(cpu->mem + s_ip_va, "127.0.0.1", 10); }
            stdcall_ret(cpu, 1, s_ip_va);
            return 1;
        }
        if (strcmp(name, "ord#12") == 0 || strcmp(name, "ioctlsocket") == 0) { stdcall_ret(cpu, 3, 0u); return 1; }
        if (strcmp(name, "ord#16") == 0 || strcmp(name, "recv") == 0 || strcmp(name, "ord#19") == 0 || strcmp(name, "send") == 0) {
            stdcall_ret(cpu, 4, 0xFFFFFFFFu); return 1;
        }
        if (strcmp(name, "ord#17") == 0 || strcmp(name, "recvfrom") == 0 || strcmp(name, "ord#20") == 0 || strcmp(name, "sendto") == 0) {
            stdcall_ret(cpu, 6, 0xFFFFFFFFu); return 1;
        }
        if (strcmp(name, "ord#18") == 0 || strcmp(name, "select") == 0) { stdcall_ret(cpu, 5, 0u); return 1; }
        if (strcmp(name, "ord#22") == 0 || strcmp(name, "shutdown") == 0) { stdcall_ret(cpu, 2, 0u); return 1; }
        if (strcmp(name, "ord#52") == 0 || strcmp(name, "gethostbyname") == 0) { stdcall_ret(cpu, 1, 0u); return 1; }
        if (strcmp(name, "ord#57") == 0 || strcmp(name, "gethostname") == 0) {
            uint32_t dst = arg32(cpu, 0), sz = arg32(cpu, 1);
            if (dst && sz > 9) memcpy(cpu->mem + dst, "localhost", 10);
            stdcall_ret(cpu, 2, 0u);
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
        {
            extern int recomp_dm_steam_c_export(RecompCpu *cpu, const char *name);
            if (recomp_dm_steam_c_export(cpu, name)) return 1;
        }
        if (strcmp(name, "SteamGetUser") == 0) {
            uint32_t dst = arg32(cpu, 0), sz = arg32(cpu, 1), p_len = arg32(cpu, 2), p_err = arg32(cpu, 3);
            if (dst && sz > 7) memcpy(cpu->mem + dst, "Sareth", 7);
            if (p_len) mem_w32(cpu, p_len, 6u);
            if (p_err) mem_w32(cpu, p_err, 0u);
            cdecl_ret(cpu, 1u);
            return 1;
        }
        if (strcmp(name, "SteamAPI_RunCallbacks") == 0) {
            cdecl_ret(cpu, 0u);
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

    /* Direct3D 9 -> Vulkan backend */
    if (strcasecmp(dll, "d3d9.dll") == 0 && strcmp(name, "Direct3DCreate9") == 0) {
        extern void     sc2_set_active_cpu(RecompCpu *cpu);
        extern uint32_t sc2_d3d9_create(uint32_t sdk);
        uint32_t sdk = arg32(cpu, 0);
        sc2_set_active_cpu(cpu);
        uint32_t obj = sc2_d3d9_create(sdk);
        fprintf(stderr, "[d3d9] Direct3DCreate9(sdk_ver=0x%08x) -> 0x%08x\n", sdk, obj);
        stdcall_ret(cpu, 1, obj);
        return 1;
    }

    return 0;
}
