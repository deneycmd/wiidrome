#ifndef NET_H
#define NET_H

typedef struct { char id[64], name[128]; int dur; } Item;
typedef struct { char host[128]; int port; char user[64], token[33], salt[17]; } Account;

/* everything here runs on a background thread, the main loop only asks
   and then checks every frame if an answer is there */
typedef struct { int level, count; Item *items; char err[96]; } ListResult;
typedef struct { int sock, len, off; char data[4096]; char err[96]; } StreamResult;

void net_begin(void);
void net_account(const Account *a);

void net_list(int level, const char *method, const char *id);
void net_list_cancel(void);
int net_list_busy(void);
int net_list_done(ListResult *r);     /* 1 = r is filled in, caller owns r->items */

void net_stream(const char *id, int offset);
void net_stream_cancel(void);
int net_stream_done(StreamResult *r); /* 1 = r is filled in, caller owns r->sock */

/* final 0 = "now playing", 1 = count it as a play */
void net_scrobble(const char *id, int final);

/* reads until something arrives; 0 = end, negative = error, timeout or *quit set */
int net_read_wait(int sock, void *buf, int size, int timeout_ms, volatile int *quit);

#endif
