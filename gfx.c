#include <gccore.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "cover.h"
#include "gfx.h"
#include "letters.h"
#include "theme.h"

#define FIFO (256 * 1024)
extern u8 console_font_8x16[];      /* the font libogc already ships with */

static GXRModeObj *rm;
static void *fb[2];
static int cur;
static u8 atlas[512 * 256 / 2] ATTRIBUTE_ALIGN(32);
static GXTexObj tex;

/* One texture that is always there: the font libogc has, then the ones from
   letters.h, 64 per row. Letter 0 is made solid so boxes and text can be drawn
   without switching anything.
   The letters from unifont get a tiny texture each, made when something on
   screen needs them. There's room for SLOTS of them. */
#define SLOTS 512
extern const u16 unifont[];     /* made by tools/unifont.py */
static const u16 *uni_letter[2];
static const u8 *uni_bits[2];
static u16 *uni_slot[2];        /* where each letter is now, 0 = nowhere, else slot + 1 */
static u16 *slot_owner[SLOTS];
static u32 slot_used[SLOTS], frame = 1;
static u8 slot_bits[SLOTS][128] ATTRIBUTE_ALIGN(32);
static GXTexObj slot_tex[SLOTS];
static int loaded;              /* which one the chip has now, 0 = the big one, else slot + 1 */

static void put_pixels(u8 *t, int width, int px, int py, u8 bits) {
    for (int x = 0; x < 8; x++, px++) {
        u8 *p = &t[(py / 8 * (width / 8) + px / 8) * 32 + (py & 7) * 4 + (px & 7) / 2], half = px & 1 ? 0x0F : 0xF0;
        *p = bits & (0x80 >> x) ? *p | half : *p & ~half;
    }
}

static void init_tex(GXTexObj *t, void *data, int w, int h) {
    GX_InitTexObj(t, data, w, h, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(t, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

static void use_tex(int which) {
    if (which != loaded) GX_LoadTexObj(which ? &slot_tex[which - 1] : &tex, GX_TEXMAP0);
    loaded = which;
}

static void make_font(void) {
    int extra = sizeof letter_bits / sizeof letter_bits[0];
    for (int c = 0; c < 256 + extra; c++)
        for (int y = 0; y < 16; y++)
            put_pixels(atlas, 512, c % 64 * 8, c / 64 * 16 + y,
                       c > 255 ? letter_bits[c - 256][y] : c ? console_font_8x16[c * 16 + y] : 0xFF);
    uni_letter[0] = unifont + 2;
    uni_letter[1] = uni_letter[0] + unifont[0];
    uni_bits[0] = (const u8 *)(uni_letter[1] + unifont[1]);
    uni_bits[1] = uni_bits[0] + unifont[0] * 16;
    for (int w = 0; w < 2; w++) uni_slot[w] = calloc(unifont[w], sizeof(u16));
    DCFlushRange(atlas, sizeof atlas);
    GX_InvalidateTexAll();
    init_tex(&tex, atlas, 512, 256);
    GX_LoadTexObj(&tex, GX_TEXMAP0);
}

void gfx_begin(void) {
    VIDEO_Init();
    rm = VIDEO_GetPreferredMode(NULL);
    for (int i = 0; i < 2; i++) {
        fb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rm));
        VIDEO_ClearFrameBuffer(rm, fb[i], COLOR_BLACK);
    }
    VIDEO_Configure(rm);
    VIDEO_SetNextFramebuffer(fb[0]);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rm->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

    void *fifo = MEM_K0_TO_K1(memalign(32, FIFO));
    memset(fifo, 0, FIFO);
    GX_Init(fifo, FIFO);
    GX_SetCopyClear((GXColor){0, 0, 0, 255}, GX_MAX_Z24);
    GX_SetViewport(0, 0, rm->fbWidth, rm->efbHeight, 0, 1);
    GX_SetDispCopyYScale(GX_GetYScaleFactor(rm->efbHeight, rm->xfbHeight));
    GX_SetScissor(0, 0, rm->fbWidth, rm->efbHeight);
    GX_SetDispCopySrc(0, 0, rm->fbWidth, rm->efbHeight);
    GX_SetDispCopyDst(rm->fbWidth, rm->xfbHeight);
    GX_SetCopyFilter(rm->aa, rm->sample_pattern, GX_TRUE, rm->vfilter);
    GX_SetFieldMode(rm->field_rendering, rm->viHeight == 2 * rm->xfbHeight ? GX_ENABLE : GX_DISABLE);
    GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetDispCopyGamma(GX_GM_1_0);

    GX_SetCullMode(GX_CULL_NONE);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GX_SetAlphaUpdate(GX_FALSE);
    GX_SetColorUpdate(GX_TRUE);

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    /* color comes from us, the font only decides how see-through it is */
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_RASA, GX_CA_TEXA, GX_CA_ZERO);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    Mtx m;
    Mtx44 p;
    guMtxIdentity(m);
    GX_LoadPosMtxImm(m, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    guOrtho(p, 0, 480, 0, 640, 0, 1);
    GX_LoadProjectionMtx(p, GX_ORTHOGRAPHIC);
    make_font();
    GX_CopyDisp(fb[1], GX_TRUE);    /* first copy only clears the screen memory */
    GX_DrawDone();
}

void gfx_frame(void) {
    u32 bg = theme->bg;         /* what the screen gets wiped to after this frame */
    GX_SetCopyClear((GXColor){bg >> 24, bg >> 16, bg >> 8, 255}, GX_MAX_Z24);
    GX_InvVtxCache();
    frame++;
}

void gfx_show(void) {
    cur ^= 1;
    GX_DrawDone();
    GX_CopyDisp(fb[cur], GX_TRUE);
    GX_DrawDone();
    VIDEO_SetNextFramebuffer(fb[cur]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}

static void quad(float x, float y, float w, float h, float s, float t, float sw, float th, u32 c) {
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(x, y);         GX_Color1u32(c); GX_TexCoord2f32(s, t);
    GX_Position2f32(x + w, y);     GX_Color1u32(c); GX_TexCoord2f32(s + sw, t);
    GX_Position2f32(x + w, y + h); GX_Color1u32(c); GX_TexCoord2f32(s + sw, t + th);
    GX_Position2f32(x, y + h);     GX_Color1u32(c); GX_TexCoord2f32(s, t + th);
    GX_End();
}

void rect(float x, float y, float w, float h, u32 color) {
    use_tex(0);
    quad(x, y, w, h, 4 / 512.0f, 8 / 256.0f, 0, 0, color);
}

void gradient(float x, float y, float w, float h, u32 top, u32 bottom) {
    use_tex(0);
    float s = 4 / 512.0f, t = 8 / 256.0f;
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(x, y);         GX_Color1u32(top);    GX_TexCoord2f32(s, t);
    GX_Position2f32(x + w, y);     GX_Color1u32(top);    GX_TexCoord2f32(s, t);
    GX_Position2f32(x + w, y + h); GX_Color1u32(bottom); GX_TexCoord2f32(s, t);
    GX_Position2f32(x, y + h);     GX_Color1u32(bottom); GX_TexCoord2f32(s, t);
    GX_End();
}

void picture(float x, float y, float size, const void *pixels, int fresh) {
    static GXTexObj t;
    if (fresh) {
        GX_InitTexObj(&t, (void *)pixels, COVER, COVER, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GX_InvalidateTexAll();
    }
    GX_LoadTexObj(&t, GX_TEXMAP0);
    loaded = -1;
    /* here the color comes from the picture instead of from us */
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    quad(x, y, size, size, 0, 0, 1, 1, 0xFFFFFFFF);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
}

/* reads one utf-8 letter and moves on to the next */
static u32 next_letter(const char **s) {
    const u8 *p = (const u8 *)*s;
    int more = p[0] >= 0xF0 ? 3 : p[0] >= 0xE0 ? 2 : p[0] >= 0xC0 ? 1 : 0;
    u32 c = more ? p[0] & (0x3F >> more) : p[0] < 0x80 ? p[0] : '?';
    for (p++; more && (*p & 0xC0) == 0x80; more--) c = c << 6 | (*p++ & 0x3F);
    *s = (const char *)p;
    return more ? '?' : c;
}

static int search(const u16 *list, int step, int n, u32 c) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (list[mid * step] == c) return mid;
        if (list[mid * step] < c) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

#define UNI 0x10000             /* + UNI if it's a wide one */
/* where a letter is in the font, -1 = takes no space, UNI and up = in unifont */
static int find_letter(u32 c) {
    if (c < 0x80) return c;
    if ((c >= 0x300 && c < 0x370) || (c >= 0x200B && c < 0x2010) || (c >= 0x202A && c < 0x202F) ||
        (c >= 0x2060 && c < 0x2070) || (c >= 0xFE00 && c < 0xFE10) || c == 0xFEFF) return -1;
    if (c > 0xFF00 && c < 0xFF5F) return c - 0xFEE0;                    /* wide ascii */
    if (c >= 0x1D7CE && c < 0x1D800) return '0' + (c - 0x1D7CE) % 10;   /* fancy math letters */
    if (c >= 0x1D400 && c < 0x1D6A4) { c = (c - 0x1D400) % 52; return c < 26 ? 'A' + c : 'a' + c - 26; }
    int i = search(&letters[0].letter, 2, sizeof letters / sizeof letters[0], c);
    if (i >= 0) return letters[i].cell;
    for (int w = 0; w < 2; w++)
        if (uni_slot[w] && (i = search(uni_letter[w], 1, unifont[w], c)) >= 0) return UNI + UNI * w + i;
    return '?';
}

/* makes sure a unifont letter has a texture, -1 = no room left this frame */
static int get_slot(int w, int i) {
    static int next;
    u16 *mine = &uni_slot[w][i];
    if (*mine) { slot_used[*mine - 1] = frame; return *mine - 1; }
    for (int tries = 0; tries < SLOTS; tries++) {
        int s = next;
        next = (next + 1) % SLOTS;
        if (slot_used[s] == frame) continue;        /* still being drawn */
        if (slot_owner[s]) *slot_owner[s] = 0;
        slot_owner[s] = mine;
        slot_used[s] = frame;
        *mine = s + 1;
        const u8 *b = uni_bits[w] + i * (16 << w);
        for (int y = 0; y < 16; y++) {
            put_pixels(slot_bits[s], 16, 0, y, w ? b[y * 2] : b[y]);
            put_pixels(slot_bits[s], 16, 8, y, w ? b[y * 2 + 1] : 0);
        }
        DCFlushRange(slot_bits[s], sizeof slot_bits[s]);
        init_tex(&slot_tex[s], slot_bits[s], 16, 16);
        loaded = -1;
        GX_InvalidateTexAll();
        return s;
    }
    return -1;
}

int fits(const char *s, int max) {
    const char *p = s, *end = s;
    while (*p) {
        int c = find_letter(next_letter(&p));
        if (c >= 0 && (max -= c >= 2 * UNI ? 2 : 1) < 0) break;
        end = p;
    }
    return end - s;
}

void text(float x, float y, u32 color, const char *s, int max) {
    while (*s) {
        int c = find_letter(next_letter(&s)), w = c >= 2 * UNI, slot;
        if (c < 0) continue;
        if ((max -= w + 1) < 0) break;
        if (c >= UNI && (slot = get_slot(w, c - UNI - UNI * w)) >= 0) {
            use_tex(slot + 1);
            quad(x, y, 8 << w, 16, 0, 0, w ? 1 : 0.5f, 1, color);
        } else if (c != ' ') {
            if (c >= UNI) c = '?';
            use_tex(0);
            quad(x, y, 8, 16, c % 64 / 64.0f, c / 64 / 16.0f, 1 / 64.0f, 1 / 16.0f, color);
        }
        x += 8 << w;
    }
}

void line(int row, u32 color, const char *s) {
    text(COL_X(2), ROW_Y(row), theme->frame, "|", 1);
    text(COL_X(4), ROW_Y(row), color, s, 68);
    text(COL_X(73), ROW_Y(row), theme->frame, "|", 1);
}

void picked(int row, const char *s) {
    rect(COL_X(3), ROW_Y(row), 70 * 8, 16, theme->select);
    line(row, theme->on_select, s);
}

void rule(int row) {
    char r[73];
    memset(r, '-', 72);
    r[0] = r[71] = '+';
    r[72] = 0;
    text(COL_X(2), ROW_Y(row), theme->frame, r, 72);
}
