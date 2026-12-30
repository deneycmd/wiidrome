#ifndef OPTIONS_H
#define OPTIONS_H

/* small settings that A steps through, saved in options.txt */
enum {
    CLOCK_SHOW, CLOCK_FORMAT, CLOCK_SECONDS, CLOCK_DATE, CLOCK_COLOR, CLOCK_ICON, CLOCK_BLINK,
    SKY_TIME, SKY_RISE, SKY_SET,
    PIPE_STYLE, PIPE_COLOR, PIPE_COUNT, PIPE_SPEED, PIPE_TURNS, PIPE_LINE, PIPE_JOINT, PIPE_RESET,
    SYNC_MUSIC,
    OPTIONS
};
extern int opt[OPTIONS];

void options_load(void);
int options_step(int i);                        /* next choice and save, 0 = could not write */
void options_label(int i, char *out, int max);  /* "Name: choice" */

#endif
