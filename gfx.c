#include <gccore.h>
#include <malloc.h>
#include <string.h>
#include "gfx.h"
#include "letters.h"

#define FIFO (256 * 1024)
extern u8 console_font_8x16[];      /* the font libogc already ships with */

static GXRModeObj *rm;
static void *fb[2];
static int cur;
static u8 atlas[256 * 512 / 2] ATTRIBUTE_ALIGN(32);
static GXTexObj tex;

/* 32x32 letters in one texture: the first 256 are the font libogc has, then the
   ones from letters.h. Letter 0 is made solid so boxes and
   text can be drawn without switching anything. */
static void make_font(void) {
    int extra = sizeof letter_bits / sizeof letter_bits[0];
    for (int c = 0; c < 256 + extra; c++)
        for (int y = 0; y < 16; y++) {
            u8 bits = c > 255 ? letter_bits[c - 256][y] : c ? console_font_8x16[c * 16 + y] : 0xFF;
            for (int x = 0; x < 8; x++) {
                int px = c % 32 * 8 + x, py = c / 32 * 16 + y;
                int at = (py / 8 * 32 + px / 8) * 32 + (py & 7) * 4 + (px & 7) / 2;
                if (bits & (0x80 >> x)) atlas[at] |= px & 1 ? 0x0F : 0xF0;
            }
        }
    DCFlushRange(atlas, sizeof atlas);
    GX_InvalidateTexAll();
    GX_InitTexObj(&tex, atlas, 256, 512, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&tex, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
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
    GX_InvVtxCache();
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
    quad(x, y, w, h, 4 / 256.0f, 8 / 512.0f, 0, 0, color);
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

/* where a letter is in the font, -1 = takes no space */
static int find_letter(u32 c) {
    if (c < 0x80) return c;
    if ((c >= 0x300 && c < 0x370) || (c >= 0x200B && c < 0x2010) || (c >= 0x202A && c < 0x202F) ||
        (c >= 0x2060 && c < 0x2070) || (c >= 0xFE00 && c < 0xFE10) || c == 0xFEFF) return -1;
    if (c > 0xFF00 && c < 0xFF5F) return c - 0xFEE0;                    /* wide ascii */
    if (c >= 0x1D7CE && c < 0x1D800) return '0' + (c - 0x1D7CE) % 10;   /* fancy math letters */
    if (c >= 0x1D400 && c < 0x1D6A4) { c = (c - 0x1D400) % 52; return c < 26 ? 'A' + c : 'a' + c - 26; }
    int lo = 0, hi = sizeof letters / sizeof letters[0] - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (letters[mid].letter == c) return letters[mid].cell;
        if (letters[mid].letter < c) lo = mid + 1;
        else hi = mid - 1;
    }
    return '?';
}

int fits(const char *s, int max) {
    const char *p = s, *end = s;
    while (*p) {
        if (find_letter(next_letter(&p)) >= 0 && max-- <= 0) break;
        end = p;
    }
    return end - s;
}

void text(float x, float y, u32 color, const char *s, int max) {
    while (*s && max > 0) {
        int c = find_letter(next_letter(&s));
        if (c < 0) continue;
        if (c != ' ') quad(x, y, 8, 16, c % 32 / 32.0f, c / 32 / 32.0f, 1 / 32.0f, 1 / 32.0f, color);
        x += 8;
        max--;
    }
}

void line(int row, u32 color, const char *s) {
    text(COL_X(2), ROW_Y(row), CYAN, "|", 1);
    text(COL_X(4), ROW_Y(row), color, s, 68);
    text(COL_X(73), ROW_Y(row), CYAN, "|", 1);
}

void picked(int row, const char *s) {
    rect(COL_X(3), ROW_Y(row), 70 * 8, 16, YELLOW);
    line(row, BLACK, s);
}

void rule(int row) {
    char r[73];
    memset(r, '-', 72);
    r[0] = r[71] = '+';
    r[72] = 0;
    text(COL_X(2), ROW_Y(row), CYAN, r, 72);
}
