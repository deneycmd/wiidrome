#ifndef GFX_H
#define GFX_H
#include <gctypes.h>

/* same grid and colors as the old text console: 8x16 letters, row and col start at 1 */
#define COL_X(c) (12 + (c) * 8)
#define ROW_Y(r) (4 + (r) * 16)
#define BLACK  0x000000FF
#define RED    0x800000FF
#define GREEN  0x008000FF
#define YELLOW 0x808000FF
#define CYAN   0x008080FF
#define WHITE  0xCCCCCCFF

void gfx_begin(void);
void gfx_frame(void);   /* start drawing */
void gfx_show(void);    /* show it, waits for the tv so this is what gives us 60 fps */
void rect(float x, float y, float w, float h, u32 color);
void text(float x, float y, u32 color, const char *s, int max);

int fits(const char *s, int max);   /* how many bytes of s are max letters */

void picture(float x, float y, float size, const void *pixels, int fresh);  /* a cover, fresh = pixels are new */

void line(int row, u32 color, const char *s);   /* one row of the box */
void picked(int row, const char *s);            /* same but highlighted */
void rule(int row);

#endif
