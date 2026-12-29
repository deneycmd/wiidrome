#ifndef SAVER_H
#define SAVER_H

extern const char *const saver_names[], *const wait_names[];
extern const int saver_count, wait_count;
extern int saver_which, saver_wait;     /* indexes into the lists above */
extern int saver_preview;               /* set by the menu, main picks it up */

void saver_load(void);                  /* after fatInitDefault */
int saver_save(void);                   /* 0 = could not write it */
int saver_frames(void);                 /* frames of nothing before it starts, 0 = never */
void saver_draw(const void *cover, int fresh, const float *bars, const char *song, const char *by);

#endif
