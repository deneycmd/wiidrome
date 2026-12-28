#ifndef LYRICS_H
#define LYRICS_H
#include "net.h"

/* lyrics from lrc.red, for songs the server has none for. It's free, needs no
   account and is one of the few that still talks plain http */
#define LYRICS_HOST "lrc.red"

void lyrics_query(const Item *song, char *out, int max);            /* what to search for */
int lyrics_pick(const char *json, const Item *song, char isrc[][16], int max);  /* best first, returns how many */
Item *lyrics_lrc(const char *text, int *n);                         /* timed */
Item *lyrics_ttml(const char *text, int *n);                        /* not timed */

#endif
