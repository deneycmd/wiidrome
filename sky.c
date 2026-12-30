#include <math.h>
#include <time.h>
#include "gfx.h"
#include "options.h"
#include "scenes.h"

static void disc(float cx, float cy, float r, u32 c) {
    for (float y = -r; y < r; y++) {
        float w = sqrtf(r * r - (y + .5f) * (y + .5f));
        rect(cx - w, cy + y, w * 2, 1, c);
    }
}

static u32 mix(u32 a, u32 b, float k) {
    u32 out = 0;
    for (int s = 0; s < 32; s += 8) {
        int x = a >> s & 255, y = b >> s & 255;
        out |= (u32)(x + (int)((y - x) * k)) << s;
    }
    return out;
}

/* what the sky looks like, by hours from sunrise or sunset */
typedef struct { float at; u32 top, low, land, water; } Look;
enum { NIGHT, FIRST_LIGHT, SUNUP, MORNING, NOON, AFTERNOON, GOLDEN, SUNDOWN, DUSK };
static const Look looks[] = {
    [NIGHT]       = {0, 0x040818FF, 0x141C40FF, 0x081018FF, 0x0C1430FF},
    [FIRST_LIGHT] = {0, 0x18204CFF, 0x804878FF, 0x101420FF, 0x282850FF},
    [SUNUP]       = {0, 0x4060A8FF, 0xFFA060FF, 0x243028FF, 0x806878FF},
    [MORNING]     = {0, 0x58A0E8FF, 0xF8E0B0FF, 0x386838FF, 0x5890B8FF},
    [NOON]        = {0, 0x2878D8FF, 0xA8DCFFFF, 0x3C8038FF, 0x2868A8FF},
    [AFTERNOON]   = {0, 0x3878C8FF, 0xD0DCE8FF, 0x3C7030FF, 0x386898FF},
    [GOLDEN]      = {0, 0x485898FF, 0xFFC050FF, 0x343820FF, 0x887050FF},
    [SUNDOWN]     = {0, 0x382868FF, 0xFF6838FF, 0x201820FF, 0x904050FF},
    [DUSK]        = {0, 0x101440FF, 0x603868FF, 0x0C1018FF, 0x201C40FF},
};

void sky_draw(int t) {
    static float demo;
    float rise = 5 + opt[SKY_RISE], set = 16 + opt[SKY_SET], h;
    if (opt[SKY_TIME]) h = demo = fmodf(demo + 24.0f / 3600, 24);
    else {
        time_t now = time(NULL);
        struct tm *m = localtime(&now);
        h = m->tm_hour + m->tm_min / 60.0f + m->tm_sec / 3600.0f;
    }
    const struct { float h; int look; } day[] = {
        {0, NIGHT}, {rise - 1.5f, NIGHT}, {rise - .7f, FIRST_LIGHT}, {rise, SUNUP}, {rise + 1.5f, MORNING},
        {(rise + set) / 2, NOON}, {set - 2.5f, AFTERNOON}, {set - 1, GOLDEN}, {set, SUNDOWN},
        {set + .7f, DUSK}, {set + 1.5f, NIGHT}, {24, NIGHT}};
    int i = 0;
    while (i < 10 && h >= day[i + 1].h) i++;
    float k = (h - day[i].h) / (day[i + 1].h - day[i].h);
    Look a = looks[day[i].look], b = looks[day[i + 1].look];
    u32 top = mix(a.top, b.top, k), low = mix(a.low, b.low, k), ground = mix(a.land, b.land, k), water = mix(a.water, b.water, k);

    gradient(0, 0, 640, 320, top, low);
    /* stars come out as it gets dark */
    float dark = h < rise ? (rise - h) / 1.2f : h > set ? (h - set) / 1.2f : 0;
    if (dark > 1) dark = 1;
    for (int n = 0; n < 110; n++) {
        unsigned r = (n + 1) * 2654435761u;
        float twinkle = .65f + .35f * sinf(t / 30.0f + n);
        rect((r >> 8) % 640, (r >> 20) % 270, 2, 2, 0xFFFFFF00 | (int)(230 * dark * twinkle));
    }

    /* the sun goes across by day, the moon by night, both rise and set behind the hills */
    int sun = h >= rise && h < set;
    float p = sun ? (h - rise) / (set - rise) : fmodf(h - set + 24, 24) / (24 - set + rise);
    float x = 60 + 520 * p, y = 372 - 310 * sinf(p * 3.14159f);     /* ends are under the horizon */
    float high = sinf(p * 3.14159f);
    if (sun) {
        u32 c = mix(0xFF5830FF, 0xFFF0A0FF, high);
        for (int g = 4; g > 0; g--) disc(x, y, 26 + g * 9 + 10 * music_beat, (c & 0xFFFFFF00) | 22);
        disc(x, y, 28, c);
    } else {
        for (int g = 3; g > 0; g--) disc(x, y, 24 + g * 7 + 8 * music_beat, 0xC0D0FF12);
        disc(x, y, 24, 0xE8E8F0FF);
        disc(x - 8, y - 6, 5, 0xC0C4D4FF); disc(x + 7, y + 7, 7, 0xC8CCD8FF); disc(x + 9, y - 10, 3, 0xC0C4D4FF);
    }

    /* a few clouds, tinted like the horizon */
    for (int n = 0; n < 4; n++) {
        float cx = fmodf(n * 211 + t * (.08f + n * .03f), 840) - 100, cy = 50 + n * 37;
        u32 c = (mix(low, 0xFFFFFFFF, .45f - .3f * dark) & 0xFFFFFF00) | 70;
        rect(cx, cy + 10, 110, 10, c); rect(cx + 18, cy + 3, 70, 7, c); rect(cx + 34, cy - 3, 34, 6, c);
    }

    /* far hills, near hills, then the lake with the light on it */
    for (int hx = 0; hx < 640; hx += 2) {
        float far = 270 + 22 * sinf(hx / 97.0f) + 9 * sinf(hx / 37.0f);
        float near = 302 + 14 * sinf(hx / 71.0f + 2) + 4 * sinf(hx / 19.0f);
        rect(hx, far, 2, 320 - far, mix(ground, low, .4f));
        rect(hx, near, 2, 320 - near, ground);
    }
    gradient(0, 320, 640, 160, water, mix(water, 0x000000FF, .6f));
    u32 shine = sun ? mix(0xFF704000, 0xFFF0C000, high) : 0xD0D8FF00;
    for (int n = 0; n < 24; n++) {
        float w = (14 + n * 3) * (.7f + .3f * sinf(t / 17.0f + n * 1.7f) + 1.6f * music_bar[n]), sway = 8 * sinf(t / 41.0f + n);
        rect(x - w / 2 + sway, 323 + n * 6, w, 2, shine | (int)((150 - n * 5) * (.35f + .65f * (1 - dark / 2)) * fminf(1, high * 5)));    /* fades at the ends */
    }
    /* the windows of one little house come on in the evening */
    rect(96, 296, 26, 20, mix(ground, 0x000000FF, .4f));
    for (int r = 0; r < 9; r++) rect(93 + r * 2, 295 - r, 32 - r * 4, 1, mix(ground, 0x000000FF, .55f));
    rect(102, 302, 6, 7, h < rise || h > set - .5f ? 0xFFD060FF : mix(water, low, .5f));
}
