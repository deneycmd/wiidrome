#ifndef KEYBOARD_H
#define KEYBOARD_H
#include <wiiuse/wpad.h>

/* the on-screen keyboard, used by the login and by search */
enum { KB_NOTHING, KB_TYPED, KB_ERASED, KB_DONE, KB_CLICK };

void kb_reset(int on_done);     /* 1 = start on the last button instead of the letters */
int kb_input(u32 down, u32 nav, ir_t *ir, char *text, int max); /* KB_CLICK = pointed at a line above the keys */
int kb_row(void);               /* which screen line the pointer is on */
void kb_draw(const char *done); /* done = what the last button says */

#endif
