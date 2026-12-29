#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "theme.h"

/* Classic is the old look and comes first, it's the default */
const Theme themes[] = {
    /* name       bg          text        frame       accent      playing     select      on_select   error */
    {"Classic",   0x000000FF, 0xCCCCCCFF, 0x008080FF, 0x808000FF, 0x008000FF, 0x808000FF, 0x000000FF, 0x800000FF},
    {"Amber",     0x140C00FF, 0xFFB000FF, 0x9A6A00FF, 0xFFD060FF, 0xE08800FF, 0xFFB000FF, 0x140C00FF, 0xFF5030FF},
    {"Phosphor",  0x001204FF, 0x40E060FF, 0x1C8838FF, 0xA0FFB0FF, 0x30B850FF, 0x40E060FF, 0x001204FF, 0xFF6050FF},
    {"Paper",     0xE8E4D8FF, 0x202020FF, 0x606878FF, 0x1C4C90FF, 0x206030FF, 0x1C4C90FF, 0xF8F8F0FF, 0xA01818FF},
    {"Midnight",  0x0C1430FF, 0xC8D4F0FF, 0x5870B0FF, 0x80C8FFFF, 0x60B0D0FF, 0x80C8FFFF, 0x0C1430FF, 0xFF7080FF},
    {"Synthwave", 0x1C0830FF, 0xF0D8FFFF, 0xC03898FF, 0x40E0E0FF, 0xFF70C0FF, 0xFF70C0FF, 0x1C0830FF, 0xFF6060FF},
    {"Rose Pine", 0x232136FF, 0xE0DEF4FF, 0x6E6A86FF, 0xC084FCFF, 0x9F94F5FF, 0xC084FCFF, 0x232136FF, 0xEB6F92FF},
};
const int theme_count = sizeof themes / sizeof themes[0];
const Theme *theme = themes;

static const char *drives[] = {"sd:", "usb:"};

void theme_load(void) {
    char path[64], name[32];
    for (int d = 0; d < 2; d++) {
        snprintf(path, sizeof path, "%s/apps/wiidrome/theme.txt", drives[d]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (fgets(name, sizeof name, f)) {
            name[strcspn(name, "\r\n")] = 0;
            for (int i = 0; i < theme_count; i++)
                if (!strcmp(name, themes[i].name)) theme = &themes[i];
        }
        fclose(f);
        break;
    }
}

int theme_set(int i) {
    char path[64];
    if (i < 0 || i >= theme_count) return 1;
    theme = &themes[i];
    for (int d = 0; d < 2; d++) {
        snprintf(path, sizeof path, "%s/apps", drives[d]);
        mkdir(path, 0777);
        strcat(path, "/wiidrome");
        mkdir(path, 0777);
        strcat(path, "/theme.txt");
        FILE *f = fopen(path, "w");
        if (!f) continue;
        int ok = fprintf(f, "%s\n", theme->name) > 0;
        if (fclose(f) == 0 && ok) return 1;
    }
    return 0;
}
