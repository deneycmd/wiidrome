#ifndef AUDIO_H
#define AUDIO_H
#include <gctypes.h>

/* our own mp3 player: libogc's one only repeats samples to get from 44.1 to
   48 kHz, which sounds metallic, and asndlib drops a sample between blocks,
   which buzzes. This one converts properly and feeds the hardware directly. */

#define BARS 32

void audio_begin(void);
void audio_end(void);
void audio_play(s32 (*reader)(void *out, s32 size));
void audio_stop(void);
void audio_pause(int on);
void audio_volume(int v);
int audio_finished(void);       /* everything that was decoded has been heard */
int audio_ms(void);             /* how much has been heard */
void audio_bars(float *out);    /* levels from 0 to 1 of what is heard right now */

#endif
