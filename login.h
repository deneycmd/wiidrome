#ifndef LOGIN_H
#define LOGIN_H
#include <wiiuse/wpad.h>
#include "net.h"

int login_read(Account *a);                         /* 1 = there is a saved login */
int login_save(const Account *a);                   /* 0 = could not write it */
void login_open(const Account *a);                  /* fill in the form, a may be empty */
int login_input(u32 down, u32 nav, ir_t *ir, Account *out); /* 1 = connect with out */
void login_draw(const char *msg, int busy, int can_go_back);

#endif
