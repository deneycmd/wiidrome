#ifndef NET_H
#define NET_H

/* what a row in a list is, also used to say which ones we want from the server */
enum { MENU = 0, ARTIST = 1, ALBUM = 2, SONG = 4, PLAYLIST = 8, GENRE = 16, LYRIC = 32 };

typedef struct {
    char id[64], name[128], by[64], artist_id[40], album_id[40];
    int dur;                    /* seconds, for lyrics the moment in ms or -1 */
    unsigned char kind, starred;
} Item;
typedef struct { char host[128]; int port; char user[64], token[33], salt[17]; } Account;

/* everything here runs on background threads, the main loop only asks
   and then checks every frame if an answer is there */
typedef struct { int count, online; Item *items; char err[96]; } ListResult;
typedef struct { int sock, len, off; char data[4096]; char err[96]; } StreamResult;

void net_begin(void);
void net_account(const Account *a);

/* adds &key=value to extra, value can be anything */
void net_arg(char *extra, int max, const char *key, const char *value);

/* copies text up to stop, xml 1 = also turns &amp; into & */
void net_text(const char *p, const char *end, char stop, int xml, char *out, int max);

void net_list(const char *method, const char *extra, int want);
void net_lyrics(const Item *song);    /* same, from the server or else online (then online = 1) */
void net_list_cancel(void);
int net_list_busy(void);
int net_list_done(ListResult *r);     /* 1 = r is filled in, caller owns r->items */

void net_stream(const char *id, int offset);
void net_stream_cancel(void);
int net_stream_done(StreamResult *r); /* 1 = r is filled in, caller owns r->sock */

/* the cover of an album or song, ready to draw */
void net_cover(const char *id);
const unsigned short *net_cover_done(void); /* NULL = not yet, or there is none */

/* tell the server something (favourite, add to playlist), said is shown when it worked */
void net_tell(const char *method, const char *extra, const char *said);
int net_told(char *msg, int max);     /* 0 = nothing new, 1 = it worked, -1 = it didn't */

/* final 0 = "now playing", 1 = count it as a play */
void net_scrobble(const char *id, int final);

/* reads until something arrives; 0 = end, negative = error, timeout or *quit set */
int net_read_wait(int sock, void *buf, int size, int timeout_ms, volatile int *quit);

#endif
