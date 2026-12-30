#ifndef SCENES_H
#define SCENES_H

extern float music_level;           /* 0 to 1, how loud, smoothed */
extern float music_beat;            /* jumps to 1 on a beat and fades */
extern int music_hit;               /* 1 on the frame a beat lands */
extern float music_bar[];           /* the equalizer bars */

void sky_draw(int frame);       /* sun and moon that follow the clock */
void pipes_draw(int frame);
void aquarium_draw(int frame);

#endif
