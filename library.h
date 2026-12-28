#ifndef LIBRARY_H
#define LIBRARY_H
#include <wiiuse/wpad.h>

enum { LOGIN, LIBRARY, PLAYER };
extern int screen;

void lib_reset(void);           /* back to an empty home menu */
void lib_update(void);          /* call every frame, picks up what the server sent */
int lib_typing(void);           /* 1 = the keyboard is open, buttons mean something else */
void lib_type(u32 down, u32 nav, ir_t *ir);
void lib_move(u32 nav);
void lib_open(void);            /* A */
void lib_more(void);            /* A held, the menu for what's selected */
void lib_more_playing(void);    /* same for the song that is playing */
int lib_back(void);             /* B, 0 = already at the home menu */
int lib_home(void);             /* 1 = the home menu is open */
const char *lib_title(void);
void lib_draw(void);

#endif
