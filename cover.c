#include <stdio.h>
#include <gctypes.h>
#include <jpeglib.h>
#include <png.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include "cover.h"

#define BIGGEST 1600            /* the server makes them small, this is for ones that don't */

struct trouble { struct jpeg_error_mgr mgr; jmp_buf out; };
static void give_up(j_common_ptr j) { longjmp(((struct trouble *)j->err)->out, 1); }
static void quiet(j_common_ptr j) {}

static u8 *read_jpg(const u8 *data, int len, int *w, int *h) {
    struct jpeg_decompress_struct j;
    struct trouble t;
    u8 *volatile rgb = NULL;
    j.err = jpeg_std_error(&t.mgr);
    t.mgr.error_exit = give_up;
    t.mgr.output_message = quiet;
    if (setjmp(t.out)) { jpeg_destroy_decompress(&j); free(rgb); return NULL; }
    jpeg_create_decompress(&j);
    jpeg_mem_src(&j, data, len);
    jpeg_read_header(&j, TRUE);
    if (j.image_width > BIGGEST || j.image_height > BIGGEST) longjmp(t.out, 1);
    j.out_color_space = JCS_RGB;
    jpeg_start_decompress(&j);
    *w = j.output_width;
    *h = j.output_height;
    if (!(rgb = malloc(*w * *h * 3))) longjmp(t.out, 1);
    while (j.output_scanline < j.output_height) {
        JSAMPROW row = rgb + j.output_scanline * *w * 3;
        jpeg_read_scanlines(&j, &row, 1);
    }
    jpeg_finish_decompress(&j);
    jpeg_destroy_decompress(&j);
    return rgb;
}

static u8 *read_png(const u8 *data, int len, int *w, int *h) {
    png_image p;
    u8 *rgb = NULL;
    static const png_color black = {0, 0, 0};
    memset(&p, 0, sizeof p);
    p.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&p, data, len)) return NULL;
    p.format = PNG_FORMAT_RGB;
    if (p.width <= BIGGEST && p.height <= BIGGEST) rgb = malloc(PNG_IMAGE_SIZE(p));
    if (!rgb || !png_image_finish_read(&p, &black, rgb, 0, NULL)) { png_image_free(&p); free(rgb); return NULL; }
    *w = p.width;
    *h = p.height;
    return rgb;
}

int cover_decode(const u8 *data, int len, u16 *out) {
    int w = 0, h = 0;
    if (len < 8) return 0;
    u8 *rgb = data[0] == 0xFF ? read_jpg(data, len, &w, &h) : data[0] == 0x89 ? read_png(data, len, &w, &h) : NULL;
    if (!rgb) return 0;
    int big = w > h ? w : h, dx = (COVER - w * COVER / big) / 2, dy = (COVER - h * COVER / big) / 2;
    memset(out, 0, COVER * COVER * 2);
    for (int y = dy; y < COVER - dy; y++)
        for (int x = dx; x < COVER - dx; x++) {
            int sx = (x - dx) * big / COVER, sy = (y - dy) * big / COVER;
            const u8 *c = rgb + ((sy < h ? sy : h - 1) * w + (sx < w ? sx : w - 1)) * 3;
            /* the wii wants its pixels in blocks of 4x4 */
            out[(y / 4 * (COVER / 4) + x / 4) * 16 + (y & 3) * 4 + (x & 3)] = c[0] >> 3 << 11 | c[1] >> 2 << 5 | c[2] >> 3;
        }
    free(rgb);
    return 1;
}
