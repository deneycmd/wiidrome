#include <stdio.h>
#include <string.h>
#include <time.h>
#include "clock.h"
#include "gfx.h"
#include "options.h"
#include "theme.h"

static void make(char *s, int max) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char date[16] = "", sec[8] = "";
    if (opt[CLOCK_DATE]) strftime(date, sizeof date, opt[CLOCK_DATE] == 1 ? "%a %d  " : "%d %b  ", t);
    if (opt[CLOCK_SECONDS]) snprintf(sec, sizeof sec, ":%02d", t->tm_sec);
    int h = opt[CLOCK_FORMAT] ? (t->tm_hour + 11) % 12 + 1 : t->tm_hour;
    snprintf(s, max, "%s%2d%c%02d%s%s", date, h, opt[CLOCK_BLINK] == 0 && t->tm_sec % 2 ? ' ' : ':', t->tm_min, sec,
             !opt[CLOCK_FORMAT] ? "" : t->tm_hour < 12 ? " AM" : " PM");
}

int clock_left(void) {
    char s[48];
    if (opt[CLOCK_SHOW]) return 74;
    make(s, sizeof s);
    return 72 - (int)strlen(s) - (opt[CLOCK_ICON] ? 0 : 3);
}

void clock_draw(void) {
    static int frame;
    frame++;
    if (opt[CLOCK_SHOW]) return;
    char s[48];
    make(s, sizeof s);
    time_t now = time(NULL);
    int h = localtime(&now)->tm_hour, day = h >= 6 && h < 18;
    int col = 72 - (int)strlen(s);
    /* night, dawn, day, dusk */
    u32 sky = h < 5 || h >= 21 ? 0x8090FFFF : h < 9 ? 0xFF9070FF : h < 17 ? 0xFFC020FF : 0xD070E0FF;
    u32 color = opt[CLOCK_COLOR] ? sky : theme->accent;
    int light = (theme->bg >> 24) > 0x80;
    for (int i = 0; s[i]; i++) {
        if (opt[CLOCK_COLOR] == 2) {
            static const u32 bow[] = {0xFF6060FF, 0xFFA040FF, 0xE8D830FF, 0x50D860FF, 0x40C8F0FF, 0x8080FFFF, 0xE070E0FF};
            color = bow[(i + frame / 8) % 7];
        }
        u32 c = light && opt[CLOCK_COLOR] ? (color >> 1 & 0x7F7F7F00) | 255 : color;    /* darker on paper */
        char one[2] = {s[i], 0};
        text(COL_X(col + i), ROW_Y(3), c, one, 1);
    }
    if (opt[CLOCK_ICON]) return;
    float x = COL_X(col - 3) + 2, y = ROW_Y(3) + 2;
    if (day) {          /* a little sun with rays that pulse */
        u32 c = 0xFFB020FF;
        float r = frame / 30 % 2 ? 1 : 0;
        rect(x + 3, y + 3, 6, 6, c);
        rect(x + 5, y - r, 2, 2, c); rect(x + 5, y + 10 + r, 2, 2, c);
        rect(x - r, y + 5, 2, 2, c); rect(x + 10 + r, y + 5, 2, 2, c);
    } else {            /* a crescent and a twinkle */
        u32 c = 0xC0C8F0FF;
        rect(x + 3, y + 1, 5, 2, c); rect(x + 1, y + 3, 4, 6, c); rect(x + 3, y + 9, 5, 2, c);
        if (frame / 40 % 3) rect(x + 9, y + 3, 2, 2, c);
    }
}
