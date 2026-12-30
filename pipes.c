#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "options.h"
#include "scenes.h"
#include "theme.h"

#define S 20                    /* one step */
#define W (640 / S)
#define H (480 / S)
#define MAXSEG 800

/* every piece is kept and redrawn in the order it was laid, so newer ones pass over older */
typedef struct { short x, y; signed char from, to; u32 color; unsigned char ball; } Seg;
static Seg seg[MAXSEG];
static struct { int x, y, dir; u32 color; } head[8];
static unsigned char used[H][W];
static int nseg, filled, style, age;
static const int DX[] = {1, 0, -1, 0}, DY[] = {0, 1, 0, -1};     /* right down left up */

static u32 pick(void) {
    static const u32 many[] = {0xD83838FF, 0x38C048FF, 0x3868E0FF, 0xE0C030FF, 0xC048C8FF, 0x30C0C8FF, 0xC8C8D0FF};
    static const u32 one[] = {0xD83838FF, 0x38C048FF, 0x3868E0FF, 0xE0B030FF, 0xB8BCC8FF};
    int c = opt[PIPE_COLOR];
    return c == 0 ? many[rand() % 7] : c == 1 ? theme->select : one[c - 2];
}

static void start(int i) {
    for (int n = 0; n < 40; n++) {
        head[i].x = rand() % W, head[i].y = rand() % H;
        if (!used[head[i].y][head[i].x]) break;
    }
    head[i].dir = rand() % 4;
    head[i].color = pick();
}

static void restart(void) {
    memset(used, 0, sizeof used);
    nseg = filled = age = 0;
    style = opt[PIPE_STYLE] == 2 ? !style : opt[PIPE_STYLE];
    for (int i = 0; i < 8; i++) start(i);
}

/* add one piece to pipe i */
static void grow(int i) {
    static const int turny[] = {9, 5, 2};
    int d = head[i].dir;
    if (rand() % turny[opt[PIPE_TURNS]] == 0) d = (d + (rand() & 1 ? 1 : 3)) % 4;
    if (style == 0) {       /* windows 95 pipes don't run into each other */
        int ok = -1;
        for (int n = 0; n < 4 && ok < 0; n++) {
            int e = (d + n) % 4, x = head[i].x + DX[e], y = head[i].y + DY[e];
            if (e != (head[i].dir + 2) % 4 && x >= 0 && y >= 0 && x < W && y < H && !used[y][x]) ok = e;
        }
        if (ok < 0) { start(i); return; }
        d = ok;
    }
    Seg *s = &seg[nseg++];
    int j = opt[PIPE_JOINT];
    *s = (Seg){head[i].x, head[i].y, head[i].dir, d, head[i].color, 0};
    if (d != head[i].dir) s->ball = j == 0 ? (rand() % 2) + (rand() % 60 == 0 ? 2 : 0) : j - 1;
    head[i].x = (head[i].x + DX[d] + W) % W;     /* pipes.sh comes back on the other side */
    head[i].y = (head[i].y + DY[d] + H) % H;
    head[i].dir = d;
    if (!used[head[i].y][head[i].x]) used[head[i].y][head[i].x] = 1, filled++;
}

static u32 shade(u32 c, float k) {       /* under 1 darker, over 1 towards white */
    u32 out = 255;
    for (int s = 8; s < 32; s += 8) {
        float v = c >> s & 255;
        v = k < 1 ? v * k : v + (255 - v) * (k - 1);
        out |= (u32)v << s;
    }
    return out;
}

static void ball(float x, float y, float r, u32 c) {
    for (int l = 0; l < 3; l++) {
        float q = r * (1 - l * .3f), o = -l * r * .12f;
        u32 k = shade(c, .55f + l * .45f);
        rect(x + o - q, y + o - q * .5f, q * 2, q, k);
        rect(x + o - q * .5f, y + o - q, q, q * 2, k);
        rect(x + o - q * .75f, y + o - q * .75f, q * 1.5f, q * 1.5f, k);
    }
}

/* a round looking tube from the middle of a cell towards direction d */
static void tube(float x, float y, int d, float len, u32 c) {
    static const float wide[] = {12, 8, 3}, move[] = {0, -1, -2}, light[] = {.5f, 1, 1.6f};
    for (int l = 0; l < 3; l++) {
        float w = wide[l], x0 = x, y0 = y, x1 = x + DX[d] * len, y1 = y + DY[d] * len;
        if (DX[d]) rect(fminf(x0, x1), y0 + move[l] - w / 2, fabsf(x1 - x0), w, shade(c, light[l]));
        else rect(x0 + move[l] - w / 2, fminf(y0, y1), w, fabsf(y1 - y0), shade(c, light[l]));
    }
}

/* one stroke of a pipes.sh character, from the middle towards d */
static void stroke(float x, float y, int d, u32 c) {
    int line = opt[PIPE_LINE];
    float w = line == 0 ? 6 : 2, off = line == 2 ? 3 : 0;
    for (int twice = 0; twice <= (line == 2); twice++, off = -off) {
        float ox = DX[d] ? 0 : off, oy = DX[d] ? off : 0;
        for (int p = 0; p < S / 2; p += 2) {
            if (line == 3 && p % 4) continue;
            if (line == 4 && p < 4) continue;
            rect(x + ox + DX[d] * (p + 1) - (DX[d] ? 1 : w / 2), y + oy + DY[d] * (p + 1) - (DY[d] ? 1 : w / 2),
                 DX[d] ? 2 : w, DY[d] ? 2 : w, c);
        }
    }
}

static void piece(const Seg *s) {
    float x = s->x * S + S / 2, y = s->y * S + S / 2;
    int back = (s->from + 2) % 4, corner = s->from != s->to;
    if (style == 0) {
        tube(x, y, back, S / 2, s->color);
        tube(x, y, s->to, S / 2, s->color);
        if (!corner) return;
        if (s->ball == 0) ball(x, y, 7, s->color);
        else if (s->ball == 1) ball(x, y, 10, s->color);
        else {                  /* the famous teapot */
            ball(x, y, 9, s->color);
            rect(x - 3, y - 13, 6, 4, shade(s->color, 1.3f));
            rect(x + 8, y - 4, 7, 3, s->color); rect(x + 13, y - 7, 3, 4, s->color);
            rect(x - 15, y - 4, 7, 3, s->color); rect(x - 15, y - 4, 3, 10, s->color); rect(x - 15, y + 4, 7, 3, s->color);
        }
    } else if (opt[PIPE_LINE] == 5) {
        const char *ch = corner ? "+" : DX[s->to] ? "-" : "|";
        text(x - 4, y - 8, s->color, ch, 1);
        if (DX[s->to]) text(x + DX[s->to] * 8 - 4, y - 8, s->color, "-", 1);
    } else {
        stroke(x, y, back, s->color);
        stroke(x, y, s->to, s->color);
        if (opt[PIPE_LINE] == 0) rect(x - 3, y - 3, 6, 6, s->color);
    }
}

void pipes_draw(int t) {
    static int counts[] = {1, 2, 3, 5, 8}, was = -1, last;
    int now = 0;
    for (int i = PIPE_STYLE; i <= PIPE_RESET; i++) now = now * 8 + opt[i];
    if (now != was || t != last + 1) restart();     /* new settings or just opened */
    was = now;
    last = t;
    static const int wait[] = {12, 6, 2};
    static float due;
    due += 1 + 2 * music_level;
    int steps = music_hit;
    if (due >= wait[opt[PIPE_SPEED]]) due = 0, steps++;
    while (steps--)
        for (int i = 0; i < counts[opt[PIPE_COUNT]] && nseg < MAXSEG; i++) grow(i);
    age++;
    int full = opt[PIPE_RESET] == 0 ? filled > W * H / 2 : opt[PIPE_RESET] == 1 ? filled > W * H * 9 / 10 : age > 1800;
    for (int i = 0; i < nseg; i++) piece(&seg[i]);
    if (full || nseg >= MAXSEG) restart();
}
