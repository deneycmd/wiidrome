#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cover.h"
#include "gfx.h"
#include "options.h"
#include "player.h"
#include "saver.h"
#include "scenes.h"

const char *const saver_names[] = {"Now playing", "Spinning Earth", "Matrix", "Snowfall", "Cityscape", "Starfield", "Fireworks", "Bouncing cover", "Day and night", "Pipes", "Aquarium"};
const char *const wait_names[] = {"Never", "1 minute", "2 minutes", "3 minutes", "5 minutes", "10 minutes", "15 minutes", "30 minutes"};
static const int minutes[] = {0, 1, 2, 3, 5, 10, 15, 30};
const int saver_count = 11, wait_count = 8;
int saver_which, saver_wait = 4, saver_preview;

/* counted as 60 a second, on a 50 Hz tv it takes a bit longer */
int saver_frames(void) { return minutes[saver_wait] * 60 * 60; }

static const char *files[] = {"sd:/apps/wiidrome/saver.txt", "usb:/apps/wiidrome/saver.txt"};

void saver_load(void) {
    for (int d = 0; d < 2; d++) {
        FILE *f = fopen(files[d], "r");
        if (!f) continue;
        int a, b;
        if (fscanf(f, "%d %d", &a, &b) == 2 && a >= 0 && a < saver_count && b >= 0 && b < wait_count) saver_which = a, saver_wait = b;
        fclose(f);
        break;
    }
}

int saver_save(void) {     /* the folder was made by the login */
    for (int d = 0; d < 2; d++) {
        FILE *f = fopen(files[d], "w");
        if (!f) continue;
        int ok = fprintf(f, "%d %d\n", saver_which, saver_wait) > 0;
        if (fclose(f) == 0 && ok) return 1;
    }
    return 0;
}

float music_level, music_beat, music_bar[BARS];
int music_hit;

static void listen(const float *bars) {
    static float usual;
    static int rest;
    float all = 0, low = 0;
    int on = !opt[SYNC_MUSIC];
    for (int i = 0; i < BARS; i++) {
        music_bar[i] = on ? bars[i] : 0;
        all += music_bar[i] / BARS;
        if (i < BARS / 4) low += music_bar[i] / (BARS / 4);
    }
    music_level += (all - music_level) * 0.15f;
    /* a beat is the low end jumping over what it has been lately */
    music_hit = rest <= 0 && low > usual * 1.15f + 0.04f;
    usual += (low - usual) * 0.08f;
    rest = music_hit ? 12 : rest - 1;
    music_beat = music_hit ? 1 : music_beat * 0.9f;
}

static float rnd(float a, float b) { return a + (b - a) * (rand() % 10000) / 10000.0f; }

static void disc(float cx, float cy, float r, u32 c) {
    for (float y = -r; y < r; y += 2) {
        float w = sqrtf(r * r - (y + 1) * (y + 1));
        rect(cx - w, cy + y, w * 2, 2, c);
    }
}

static void stars(int t, int height) {
    for (int i = 0; i < 90; i++) {
        unsigned h = (i + 1) * 2654435761u;
        rect((h >> 8) % 640, (h >> 20) % height, 2, 2, 0xFFFFFF00 | (80 + 60 * ((t / 40 + i) % 3)));
    }
}

/* cover in the middle and the equalizer, the whole thing drifts so nothing burns in */
static void now_playing(int t, const void *cover, int fresh, const float *bars, const char *song, const char *by) {
    int dx = 60 * sinf(t / 700.0f), dy = 20 * sinf(t / 430.0f);    /* whole pixels, or the letters smear */
    int grow = music_beat * 12;
    if (cover) picture(200 + dx - grow / 2, 50 + dy - grow / 2, 240 + grow, cover, fresh);
    else { disc(320 + dx, 170 + dy, 110 + grow / 2, 0x303038FF); disc(320 + dx, 170 + dy, 34, 0x905020FF); }
    text(200 + dx, 300 + dy, 0xEEEEEEFF, song, 30);
    text(200 + dx, 318 + dy, 0x999999FF, by, 30);
    for (int i = 0; i < BARS; i++) {
        float h = 4 + bars[i] * 90, w = 400.0f / BARS;
        rect(120 + dx + i * w, 440 + dy - h, w - 2, h, 0x40C0A0FF);
    }
}

/* very rough continents as longitude, latitude pairs, 999 ends each one */
static const short land[] = {
    -168,66, -125,72, -80,73, -55,52, -81,31, -81,25, -97,26, -97,17, -83,9, -105,20, -125,40, -135,58, -165,55, 999,
    -80,9, -60,11, -35,-6, -48,-26, -68,-55, -75,-45, -70,-18, -81,-5, 999,
    -17,15, -9,32, 10,37, 33,31, 43,12, 51,12, 40,-15, 33,-29, 19,-35, 12,-17, 9,4, -8,4, 999,
    -10,36, -5,48, 8,57, 5,62, 25,71, 70,73, 110,76, 180,69, 160,60, 140,55, 142,46, 122,39, 122,30, 108,18, 105,9, 98,8, 90,22, 80,8, 72,21, 57,25, 48,30, 57,18, 43,13, 35,30, 27,37, 23,37, 12,45, 0,39, 999,
    114,-22, 131,-12, 142,-11, 153,-27, 146,-39, 115,-34, 999,
    -55,60, -20,70, -20,82, -60,82, -73,78, 999,
    999};

static int is_land(float lon, float lat) {
    if (lat < -68) return 1;
    const short *p = land;
    while (*p != 999) {
        int in = 0, n = 0;
        while (p[n * 2] != 999) n++;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            float xi = p[i * 2], yi = p[i * 2 + 1], xj = p[j * 2], yj = p[j * 2 + 1];
            if ((yi > lat) != (yj > lat) && lon < (xj - xi) * (lat - yi) / (yj - yi) + xi) in = !in;
        }
        if (in) return 1;
        p += n * 2 + 1;
    }
    return 0;
}

static void earth(int t) {
    static u8 map[90][180];
    static short lon[80][80], lat[80][80];
    static int ready;
    if (!ready) {
        for (int y = 0; y < 90; y++)
            for (int x = 0; x < 180; x++) map[y][x] = is_land(x * 2 - 179, 89 - y * 2);
        for (int j = 0; j < 80; j++)
            for (int i = 0; i < 80; i++) {
                float x = (i - 39.5f) / 40, y = (j - 39.5f) / 40, z2 = 1 - x * x - y * y;
                lat[j][i] = z2 > 0 ? (int)(asinf(-y) * 57.3f) : 999;
                if (z2 > 0) lon[j][i] = (int)(atan2f(x, sqrtf(z2)) * 57.3f);
            }
        ready = 1;
    }
    static float spin;
    spin = fmodf(spin + 0.2f + music_level * 1.2f, 360);
    stars(t, 480);
    if (music_beat > 0.05f) disc(320, 240, 160 + 14 * music_beat, 0x4090FF00 | (int)(60 * music_beat));
    for (int j = 0; j < 80; j++)
        for (int i = 0; i < 80; i++) {
            if (lat[j][i] == 999) continue;
            int lo = (lon[j][i] + 720 - (int)spin) % 360, la = lat[j][i];
            u32 base = la > 76 || la < -68 ? 0xE0E8F0 : map[(89 - la) / 2][lo / 2] ? 0x38A048 : 0x1858B0;
            float x = (i - 39.5f) / 40, y = (j - 39.5f) / 40;
            float light = 0.25f + 0.75f * sqrtf(1 - x * x - y * y);
            u32 r = (base >> 16) * light, g = (base >> 8 & 255) * light, b = (base & 255) * light;
            rect(160 + i * 4, 80 + j * 4, 4, 4, r << 24 | g << 16 | b << 8 | 255);
        }
}

static void matrix(int t) {
    static float head[64], speed[64];
    for (int c = 0; c < 64; c++) {
        if (!speed[c] || head[c] > 48) head[c] = rnd(-30, 0), speed[c] = rnd(0.12f, 0.45f);
        head[c] += speed[c] * (1 + 2.5f * music_level);
        for (int i = 0; i < 18; i++) {
            int row = (int)head[c] - i;
            if (row < 0 || row >= 30) continue;
            char s[2] = {33 + (c * 31 + row * 17 + (t + c * 7) / (20 + row % 9)) % 90, 0};
            text(c * 10 + 1, row * 16, i ? 0x20E04000 | (255 - i * 14) : 0xE0FFE0FF, s, 1);
        }
    }
}

static void snow(int t) {
    static float x[260], y[260];
    static int ready;
    for (int i = 0; i < 260; i++) {
        int near = i % 3 + 1;
        if (!ready || y[i] > 460) x[i] = rnd(0, 640), y[i] = ready ? rnd(-20, 0) : rnd(0, 460);
        y[i] += near * 0.45f * (1 + 2 * music_level);
        x[i] += sinf(t / 90.0f + i) * 0.3f * near;
        rect(x[i], y[i], near + 1 + 2 * music_beat, near + 1 + 2 * music_beat, 0xFFFFFF00 | (60 + near * 60));
    }
    ready = 1;
    for (int i = 0; i < 640; i += 4) {
        float top = 440 + 12 * sinf(i / 90.0f) + 5 * sinf(i / 31.0f);
        rect(i, top, 4, 480 - top, 0xD8E4F0FF);
    }
}

static void cityscape(int t) {
    for (int i = 0; i < 12; i++) rect(0, i * 40, 640, 40, (u32)(8 + i * 4) << 24 | (u32)(8 + i * 2) << 16 | (u32)(32 + i * 6) << 8 | 255);
    stars(t, 220);
    disc(540, 80, 34, 0xF0ECC8FF);
    for (int layer = 0; layer < 2; layer++) {
        int x = -10 - layer * 25;
        for (int b = 0; x < 640; b++) {
            int w = 46 + (b * 37 + layer * 19) % 42, h = 90 + (b * 71 + layer * 53) % 150 + (layer ? 0 : 70);
            rect(x, 480 - h, w, h, layer ? 0x0A0C18FF : 0x242A48FF);
            for (int wy = 480 - h + 10; wy < 462; wy += 18)
                for (int wx = x + 8; wx + 6 < x + w - 4; wx += 14) {
                    u32 n = (wx * 7919u + wy * 104729u) >> 3;   /* some lights go on and off */
                    float eq = music_level > 0.02f ? music_bar[(wx < 0 ? 0 : wx) * BARS / 700] : 0;
                    if (eq > 0 ? 480 - wy < eq * h : (n + (t + n % 900) / (600 + n % 900)) % 4 == 0)
                        rect(wx, wy, 6, 9, layer ? 0xFFD060FF : 0x908050FF);
                }
            x += w + 4;
        }
    }
}

static void starfield(void) {
    static float x[300], y[300], z[300];
    for (int i = 0; i < 300; i++) {
        z[i] -= 0.006f + 0.025f * music_level;
        if (z[i] < 0.05f) x[i] = rnd(-1, 1), y[i] = rnd(-1, 1), z[i] = rnd(0.3f, 1);
        float sx = 320 + x[i] / z[i] * 160, sy = 240 + y[i] / z[i] * 160, s = 1 + (1 - z[i]) * 3;
        if (sx < 0 || sx > 640 || sy < 0 || sy > 480) z[i] = 0;
        else rect(sx, sy, s, s, 0xD0E0FF00 | (int)(80 + 175 * (1 - z[i])));
    }
}

static void fireworks(int t) {
    static struct { float x, y, vx, vy; int life; u32 color; } p[400];
    static const u32 colors[] = {0xFF505000, 0x50FF7000, 0x60A0FF00, 0xFFD04000, 0xFF60E000, 0x50F0F000};
    static int next;
    stars(t, 400);
    if (music_level > 0.02f ? music_hit : t % 35 == 0) {
        float cx = rnd(100, 540), cy = rnd(70, 250);
        u32 c = colors[rand() % 6];
        for (int i = 0; i < 80; i++, next = (next + 1) % 400) {
            float a = rnd(0, 6.283f), v = rnd(0.4f, 3);
            p[next].x = cx, p[next].y = cy, p[next].vx = cosf(a) * v, p[next].vy = sinf(a) * v, p[next].life = 100, p[next].color = c;
        }
    }
    for (int i = 0; i < 400; i++) {
        if (!p[i].life) continue;
        p[i].life--;
        p[i].x += p[i].vx *= 0.98f;
        p[i].y += p[i].vy = p[i].vy * 0.98f + 0.025f;
        rect(p[i].x, p[i].y, 3, 3, p[i].color | (p[i].life * 255 / 100));
    }
}

static void bouncing(const void *cover, int fresh) {
    static float x = 100, y = 80, vx = 1.6f, vy = 1.2f;
    static int c;
    static const u32 colors[] = {0xFF5050FF, 0x50FF70FF, 0x60A0FFFF, 0xFFD040FF, 0xFF60E0FF};
    float w = COVER, h = COVER;
    float go = 1 + 2 * music_level;
    x += vx * go, y += vy * go;
    if (x < 0 || x > 640 - w) vx = -vx, x += vx * go, c = (c + 1) % 5;
    if (y < 0 || y > 480 - h) vy = -vy, y += vy * go, c = (c + 1) % 5;
    float rim = 4 + 8 * music_beat;
    rect(x - rim, y - rim, w + 2 * rim, h + 2 * rim, colors[c]);
    if (cover) picture(x, y, COVER, cover, fresh);
    else { rect(x, y, w, h, 0x101018FF); text(x + 40, y + 64, colors[c], "WIIDROME", 8); }
}

void saver_draw(const void *cover, int fresh, const float *bars, const char *song, const char *by) {
    static int t;
    t++;
    listen(bars);
    rect(0, 0, 640, 480, saver_which == 3 ? 0x101C38FF : 0x000000FF);
    switch (saver_which) {
    case 0: now_playing(t, cover, fresh, bars, song, by); break;
    case 1: earth(t); break;
    case 2: matrix(t); break;
    case 3: snow(t); break;
    case 4: cityscape(t); break;
    case 5: starfield(); break;
    case 6: fireworks(t); break;
    case 7: bouncing(cover, fresh); break;
    case 8: sky_draw(t); break;
    case 9: pipes_draw(t); break;
    default: aquarium_draw(t);
    }
}
