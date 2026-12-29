#ifndef THEME_H
#define THEME_H
#include <gctypes.h>

typedef struct {
    const char *name;
    u32 bg;         /* the screen */
    u32 text;
    u32 frame;      /* the +---+ box */
    u32 accent;     /* title, pointer, good news */
    u32 playing;    /* status line and equalizer */
    u32 select;     /* the bar behind the selected row */
    u32 on_select;  /* letters on that bar */
    u32 error;
} Theme;

extern const Theme themes[], *theme;    /* theme = the one in use */
extern const int theme_count;

void theme_load(void);      /* call after fatInitDefault */
int theme_set(int i);       /* use and remember it, 0 = could not write it */

#endif
