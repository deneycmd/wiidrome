#ifndef PLAYER_H
#define PLAYER_H
#include "audio.h"
#include "net.h"

enum { STOPPED, LOADING, PLAYING, PAUSED };

extern Item *queue, now;
extern int qlen, qpos, state, shuffle, repeat, volume;
extern char status[96];
extern int status_good;         /* 1 = good news, 0 = something went wrong */

void player_begin(void);
void player_update(void);       /* call every frame */
void player_queue(const Item *items, int n, int at);
void player_add(const Item *items, int n, int next);   /* next 1 = right after this song, 0 = at the end */
void player_remove(int i);
void player_jump(int i);
void player_toggle(void);
void player_seek(int seconds);
void player_next(void);
void player_prev(void);
void player_stop(void);
void player_volume(int change);
int player_ms(void);            /* position in the song */
void player_bars(float *out);   /* BARS levels from 0 to 1, from the real sound */

#endif
