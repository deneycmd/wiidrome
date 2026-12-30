#include <math.h>
#include <stdlib.h>
#include "gfx.h"
#include "scenes.h"

static void oval(float cx, float cy, float rx, float ry, u32 c) {
    for (float y = -ry; y < ry; y += 2) {
        float k = (y + 1) / ry, w = rx * sqrtf(1 - k * k);
        rect(cx - w, cy + y, w * 2, 2, c);
    }
}

static void weed(float x, float tall, int t, u32 c) {
    for (int i = 0; i < tall; i += 5) {
        float sway = sinf(t / 50.0f + x + i / 30.0f) * i / 12.0f * (1 + 1.5f * music_beat);
        float w = 9 - 6 * i / tall;
        rect(x + sway - w / 2, 440 - i, w, 6, c);
        if (i % 20 == 10) oval(x + sway + (i % 40 == 10 ? 7 : -7), 440 - i, 7, 3, c);
    }
}

typedef struct { float x, y, speed, size; u32 color; } Fish;

/* s is how big, the sign of speed is where it's heading */
static void fish(const Fish *f, int t) {
    float s = f->size, d = f->speed > 0 ? 1 : -1;
    float y = f->y + 6 * sinf(t / 45.0f + f->y);
    float wag = sinf(t * fabsf(f->speed) / 7.0f + f->y);
    u32 dark = (f->color >> 1 & 0x7F7F7F00) | 255;
    for (int i = 0; i < 6; i++) {      /* tail, gets taller towards the end */
        float h = s * (.25f + i * .13f), x = f->x - d * s * (.9f + i * .13f);
        rect(x - s * .07f, y - h + wag * i, s * .14f + 1, h * 2, dark);
    }
    oval(f->x - d * s * .1f, y - s * .5f, s * .4f, s * .3f, dark);     /* top fin */
    oval(f->x, y, s, s * .55f, f->color);
    for (int i = 0; i < 2; i++) rect(f->x - d * s * (.1f + i * .35f) - 2, y - s * .42f, 4, s * .84f, dark);
    oval(f->x + d * s * .55f, y - s * .12f, s * .16f + 1, s * .16f + 1, 0xFFFFFFFF);
    oval(f->x + d * s * .6f, y - s * .12f, s * .08f + 1, s * .08f + 1, 0x000000FF);
}

void aquarium_draw(int t) {
    static const u32 colors[] = {0xFF8020FF, 0xFFD830FF, 0x40C0FFFF, 0xFF5080FF, 0x90E050FF, 0xC080FFFF, 0xF0F0F0FF};
    static Fish school[10];
    static float bx[50], by[50];
    static int ready;
    if (!ready) {
        for (int i = 0; i < 10; i++)       /* small ones first, they're further back */
            school[i] = (Fish){rand() % 640, 60 + rand() % 320, (i & 1 ? 1 : -1) * (.4f + rand() % 100 / 120.0f), 11 + i * 2.6f, colors[i % 7]};
        for (int i = 0; i < 50; i++) bx[i] = i < 30 ? (i % 3 == 0 ? 110 : i % 3 == 1 ? 420 : 560) : rand() % 640, by[i] = rand() % 440;
        ready = 1;
    }
    gradient(0, 0, 640, 480, 0x2898C8FF, 0x041838FF);
    for (int i = 0; i < 6; i++) {      /* light coming down through the water */
        float x = i * 125 - 40 + 30 * sinf(t / 130.0f + i * 2);
        for (int y = 0; y < 330; y += 6) rect(x + y * .35f, y, 26 + y / 8, 6, 0xC0F0FF00 | (26 - y / 14));
    }
    for (int i = 0; i < 8; i++) weed(30 + i * 87, 70 + i * 53 % 90, t, 0x186848FF);
    for (int i = 0; i < 10; i++) {
        Fish *f = &school[i];
        f->x += f->speed * (1 + 2.5f * music_level);
        if (f->x > 720 || f->x < -80) {        /* turns around off screen, at a new depth */
            f->speed = -f->speed;
            f->x = f->x > 0 ? 720 : -80;
            f->y = 60 + rand() % 320;
        }
        fish(f, t);
    }
    for (int i = 0; i < 640; i += 4) {
        float top = 438 + 7 * sinf(i / 60.0f) + 3 * sinf(i / 17.0f);
        rect(i, top, 4, 480 - top, 0xC8A868FF);
    }
    for (int i = 0; i < 60; i++) rect(i * 97 % 640, 450 + i * 31 % 28, 3, 2, 0x90743CFF);
    oval(250, 446, 34, 18, 0x505868FF); oval(282, 452, 20, 11, 0x687080FF); oval(500, 450, 26, 13, 0x585060FF);
    for (int i = 0; i < 6; i++) weed(60 + i * 118 + i * i * 7 % 40, 50 + i * 37 % 70, t + i * 40, 0x30A850FF);
    for (int i = 0; i < 50; i++) {
        by[i] -= (.5f + i % 4 * .25f) * (1 + 3 * music_level);
        if (by[i] < -8) by[i] = 440;
        float x = bx[i] + 5 * sinf(t / 20.0f + i), r = 2 + i % 3 + 2 * music_beat;
        oval(x, by[i], r, r, 0xD0F0FF60);
        rect(x - r / 2, by[i] - r / 2, 2, 2, 0xFFFFFFC0);
    }
}
