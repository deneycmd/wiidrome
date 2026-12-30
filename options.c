#include <stdio.h>
#include <string.h>
#include "options.h"

static const struct { const char *key, *name, *choices; int start; } defs[OPTIONS] = {
    {"clock", "Clock", "On|Off", 0},
    {"format", "Format", "24 hour|12 hour", 0},
    {"seconds", "Show seconds", "No|Yes", 0},
    {"date", "Date", "Off|Weekday|Day and month", 0},
    {"color", "Color", "Theme|Follows the sky|Rainbow", 1},
    {"icon", "Sun and moon icon", "Yes|No", 0},
    {"blink", "Blinking colon", "Yes|No", 0},
    {"skytime", "Time", "Wii clock|Fast demo (one day a minute)", 0},
    {"sunrise", "Sunrise at", "05:00|06:00|07:00|08:00|09:00", 1},
    {"sunset", "Sunset at", "16:00|17:00|18:00|19:00|20:00|21:00", 2},
    {"pstyle", "Style", "Windows 95|pipes.sh|Take turns", 0},
    {"pcolor", "Color", "Many|Theme|Red|Green|Blue|Gold|Silver", 0},
    {"pcount", "Pipes at once", "1|2|3|5|8", 2},
    {"pspeed", "Speed", "Slow|Normal|Fast", 1},
    {"pturns", "Turns", "Rarely|Sometimes|Often", 1},
    {"pline", "pipes.sh line", "Heavy|Light|Double|Dotted|Rounded|ASCII", 0},
    {"pjoint", "Windows 95 joints", "Mixed|Elbows|Balls|Teapots", 0},
    {"preset", "Start over when", "Half full|Full|Every 30 seconds", 0},
    {"sync", "Sync with music", "Yes|No", 0},
};
int opt[OPTIONS];

static const char *files[] = {"sd:/apps/wiidrome/options.txt", "usb:/apps/wiidrome/options.txt"};

/* the i-th of the choices and how long it is, NULL = there is no such one */
static const char *choice(int o, int i, int *len) {
    const char *c = defs[o].choices;
    while (i-- > 0) { if (!(c = strchr(c, '|'))) return NULL; c++; }
    *len = strcspn(c, "|");
    return c;
}

void options_load(void) {
    for (int i = 0; i < OPTIONS; i++) opt[i] = defs[i].start;
    for (int d = 0; d < 2; d++) {
        FILE *f = fopen(files[d], "r");
        if (!f) continue;
        char key[16];
        int v, len;
        while (fscanf(f, "%15s %d", key, &v) == 2)
            for (int i = 0; i < OPTIONS; i++)
                if (!strcmp(key, defs[i].key) && v >= 0 && choice(i, v, &len)) opt[i] = v;
        fclose(f);
        break;
    }
}

int options_step(int i) {
    int len;
    if (!choice(i, ++opt[i], &len)) opt[i] = 0;
    for (int d = 0; d < 2; d++) {
        FILE *f = fopen(files[d], "w");
        if (!f) continue;
        for (int o = 0; o < OPTIONS; o++) fprintf(f, "%s %d\n", defs[o].key, opt[o]);
        if (fclose(f) == 0) return 1;
    }
    return 0;
}

void options_label(int i, char *out, int max) {
    int len;
    const char *c = choice(i, opt[i], &len);
    snprintf(out, max, "%s: %.*s", defs[i].name, len, c);
}
