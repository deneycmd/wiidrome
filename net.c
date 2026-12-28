#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cover.h"
#include "lyrics.h"
#include "net.h"

#define NONBLOCK 4          /* what the wii's IOS calls O_NONBLOCK */
#define CHUNK 8192          /* libogc copies through a small heap, keep reads small */
#define TIMEOUT 15000
#define SLOW 45000          /* top songs and the like can take the server a while */
#define EXTRA 460

static mutex_t lock, setup;     /* setup: only one thread connects the wi-fi or looks up the server */
static sem_t wake_list, wake_stream;
static Account acct;

/* one waiting request of each kind, a newer one replaces the older one */
static struct { int want, seq, kinds; char method[24], extra[EXTRA]; Item song; } lreq;
static struct { int want, seq, offset; char id[64]; } sreq;
static struct { int want, seq; char id[64]; } creq;
static ListResult lres;
static StreamResult sres;
static int lready, lbusy, sready;
static volatile int lquit;
static u16 covers[2][COVER * COVER] ATTRIBUTE_ALIGN(32);   /* one is shown while the next one is made */
static int cready, cshown;

/* things to tell the server wait here in order. Plays (no said text) are tried
   again later, so bad wi-fi doesn't lose any */
#define TELLS 32
static struct { Account a; char method[24], extra[EXTRA], said[80]; int tries, max; } tells[TELLS];
static int ntells, told;
static char told_msg[96];

static u32 ip_cache[2];
static char ip_host[2][128];

static const char *silly(int kind) {
    static const char *m[3][3] = {
        {"The internet tubes are clogged.", "Server is hiding under the bed.", "Yelled at the router. No reply."},
        {"Navidrome said 'new phone, who dis?'", "The server gave us the side-eye.", "Computer says no. Very rudely."},
        {"This song ran away from home.", "The band refused to come out.", "A goose ate that track."}};
    return m[kind][rand() % 3];
}

static u32 now_ms(void) { return (u32)ticks_to_millisecs(gettime()); }

static void urlenc(char *o, const char *s) {
    for (; *s; s++) o += sprintf(o, "%%%02X", (unsigned char)*s);
    *o = 0;
}

int net_read_wait(int sock, void *buf, int size, int timeout_ms, volatile int *quit) {
    u32 t = now_ms();
    if (size > CHUNK) size = CHUNK;
    while (!quit || !*quit) {
        int n = net_recv(sock, buf, size, 0);
        if (n != -EAGAIN) return n;
        if (now_ms() - t > (u32)timeout_ms) return -ETIMEDOUT;
        usleep(5000);
    }
    return -EINTR;
}

static int go_online(void) {
    static int online;
    char ip[16], mask[16], gw[16];
    LWP_MutexLock(setup);
    if (!online) online = if_config(ip, mask, gw, true, 20) >= 0;
    LWP_MutexUnlock(setup);
    return online;
}

static int http_open(const Account *a, const char *path) {
    int other = !strcmp(a->host, LYRICS_HOST);     /* remembered separately, so they don't push each other out */
    LWP_MutexLock(setup);
    if (!ip_cache[other] || strcmp(ip_host[other], a->host)) {
        struct hostent *h = net_gethostbyname(a->host);
        ip_cache[other] = 0;
        if (h && h->h_addr_list[0]) memcpy(&ip_cache[other], h->h_addr_list[0], 4);
        strcpy(ip_host[other], a->host);
    }
    u32 ip = ip_cache[other];
    LWP_MutexUnlock(setup);
    if (!ip) return -1;
    int sk = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sk < 0) return -1;
    net_fcntl(sk, F_SETFL, net_fcntl(sk, F_GETFL, 0) | NONBLOCK);
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(a->port);
    memcpy(&to.sin_addr, &ip, 4);
    u32 t = now_ms();
    int r;
    while ((r = net_connect(sk, (struct sockaddr *)&to, sizeof to)) < 0 && r != -EISCONN) {
        if ((r != -EINPROGRESS && r != -EALREADY && r != -EAGAIN) || now_ms() - t > TIMEOUT) goto fail;
        usleep(10000);
    }
    char req[1400];
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Wiidrome/0.2\r\n\r\n", path, a->host);
    for (int sent = 0; sent < n; ) {
        r = net_send(sk, req + sent, n - sent, 0);
        if (r > 0) { sent += r; continue; }
        if (r != -EAGAIN || now_ms() - t > TIMEOUT) goto fail;
        usleep(5000);
    }
    return sk;
fail:
    net_close(sk);
    ip_cache[other] = 0;
    return -1;
}

static int make_path(char *o, int max, const Account *a, const char *method, const char *extra) {
    char u[200];
    urlenc(u, a->user);
    return snprintf(o, max, "/rest/%s.view?u=%s&t=%s&s=%s&v=1.16.1&c=wii%s", method, u, a->token, a->salt, extra);
}

void net_arg(char *extra, int max, const char *key, const char *value) {
    int n = strlen(extra), need = strlen(key) + strlen(value) * 3 + 3;
    if (n + need < max) urlenc(extra + n + sprintf(extra + n, "&%s=", key), value);
}

/* look for a string but never past the end of the tag */
static const char *find(const char *p, const char *end, const char *s) {
    int n = strlen(s);
    for (; p + n <= end; p++)
        if (*p == *s && !memcmp(p, s, n)) return p + n;
    return NULL;
}

/* stays utf-8 */
void net_text(const char *p, const char *end, char stop, int xml, char *out, int max) {
    static const char *ent[] = {"&amp;", "&lt;", "&gt;", "&quot;", "&apos;", "&#34;", "&#39;"};
    static const char rep[] = "&<>\"'\"'";
    int i = 0, j;
    while (p < end && *p != stop && i < max - 1) {
        unsigned char c = *p;
        for (j = xml ? 0 : 7; c == '&' && j < 7; j++)
            if (!strncmp(p, ent[j], strlen(ent[j]))) break;
        if (c == '&' && j < 7) { out[i++] = rep[j]; p += strlen(ent[j]); continue; }
        int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (i + n >= max || p + n > end) break;     /* never cut a letter in half */
        while (n--) out[i++] = *p++;
    }
    out[i] = 0;
}

/* Read an XML attribute */
static void attr(const char *tag, const char *end, const char *key, char *out, int max) {
    char k[16];
    snprintf(k, sizeof k, " %s=\"", key);
    const char *p = find(tag, end, k);
    out[0] = 0;
    if (p) net_text(p, end, '"', 1, out, max);
}

/* the whole answer with its headers, *len < 0 = didn't work */
static char *fetch(const Account *a, const char *path, int *len, int timeout, volatile int *stop) {
    int sk = http_open(a, path), cap = 65536, n = 0;
    *len = -1;
    if (sk < 0) return NULL;
    char *b = malloc(cap);
    *len = 0;
    while (b && (n = net_read_wait(sk, b + *len, cap - *len - 1, timeout, stop)) > 0) {
        *len += n;
        if (cap - *len < CHUNK) {
            char *t = realloc(b, cap *= 2);
            if (!t) free(b);
            b = t;
        }
    }
    net_close(sk);
    if (b && n < 0) { free(b); b = NULL; *len = -1; }
    if (b) b[*len] = 0;
    return b;
}

/* say what went wrong, b is what the server answered */
static void complain(const char *b, int len, char *err, int max) {
    if (len < 0) snprintf(err, max, "%s", silly(0));
    else if (!b) snprintf(err, max, "Out of memory. Too much music!");
    else if (strstr(b, "code=\"40\"")) snprintf(err, max, "Wrong username or password.");
    else if (len > 12 && b[9] == '3') snprintf(err, max, "Server wants https, the Wii can't do that yet.");
    else snprintf(err, max, "%s [%.12s]", silly(1), len > 12 ? b + 9 : "no reply");
}

/* finds the next tag of a kind we want, sets where its attributes end and where it closes.
   NULL = no more, *after is then where to go on once more has arrived */
static char *next_tag(char *p, int kinds, int *kind, char **end, char **after) {
    static const struct { const char *tag; int kind; } tags[] = {
        {"artist", ARTIST}, {"album", ALBUM}, {"song", SONG}, {"entry", SONG},
        {"playlist", PLAYLIST}, {"genre", GENRE}, {"line", LYRIC}};
    char *last = p + strlen(p);
    for (; (p = strchr(p, '<')); p++) {
        last = p;
        for (int i = 0; i < 7; i++) {
            int n = strlen(tags[i].tag);
            if (!(kinds & tags[i].kind) || strncmp(p + 1, tags[i].tag, n) || (p[n + 1] != ' ' && p[n + 1] != '>')) continue;
            *kind = tags[i].kind;
            *after = p;
            if (!(*end = strchr(p, '>'))) return NULL;
            if ((*end)[-1] == '/') { *after = *end; return p; }
            /* skip what's inside, songs have their own artist tags */
            char close[16], *c;
            snprintf(close, sizeof close, "</%s>", tags[i].tag);
            if (!(c = strstr(*end, close))) return NULL;
            *after = c;
            return p;
        }
    }
    *after = last;
    return NULL;
}

static void fill_item(Item *it, int kind, const char *p, const char *end) {
    char num[12];
    it->kind = kind;
    if (kind == LYRIC) {
        attr(p, end, "start", num, sizeof num);
        it->dur = num[0] ? atoi(num) : -1;
        net_text(end + 1, end + 1 + strcspn(end + 1, "<"), '<', 1, it->name, sizeof it->name);
        return;
    }
    if (kind == GENRE) net_text(end + 1, end + 1 + strcspn(end + 1, "<"), '<', 1, it->name, sizeof it->name);
    else {
        attr(p, end, "id", it->id, sizeof it->id);
        attr(p, end, kind == SONG ? "title" : "name", it->name, sizeof it->name);
    }
    if (kind == GENRE || kind == PLAYLIST) {
        attr(p, end, "songCount", num, sizeof num);
        snprintf(it->by, sizeof it->by, "%s songs", num);
    } else attr(p, end, "artist", it->by, sizeof it->by);
    attr(p, end, "artistId", it->artist_id, sizeof it->artist_id);
    attr(p, end, "albumId", it->album_id, sizeof it->album_id);
    attr(p, end, "duration", num, sizeof num);
    it->dur = atoi(num);
    it->starred = find(p, end, " starred=\"") != NULL;
}

/* reads the list while it comes in, a playlist with 19000 songs is 16 MB of text */
static void do_list(const Account *a, const char *method, const char *extra, int kinds, ListResult *r) {
    enum { WINDOW = 65536 };
    char path[1000], *end, *after;
    int n = 1, len = 0, room = 0, kind, ok = 0, last = 0;
    memset(r, 0, sizeof *r);
    if (!go_online()) { strcpy(r->err, "No network. Have you tried carrier pigeons?"); return; }
    make_path(path, sizeof path, a, method, extra);
    int sk = http_open(a, path);
    if (sk < 0) { complain(NULL, -1, r->err, sizeof r->err); return; }
    char *b = malloc(WINDOW), *p;
    while (b && !last && (n = net_read_wait(sk, b + len, WINDOW - len - 1 < CHUNK ? WINDOW - len - 1 : CHUNK, kinds == LYRIC ? 8000 : SLOW, &lquit)) > 0) {
        len += n;
        b[len] = 0;
        if (!ok && !(ok = strstr(b, "status=\"ok\"") != NULL)) {
            if (len == WINDOW - 1) break;
            continue;
        }
        char *stop = kinds == LYRIC ? strstr(b, "</structuredLyrics>") : NULL;
        if (stop) { *stop = 0; last = 1; }  /* some songs have lyrics in more languages, one is enough */
        for (after = b; (p = next_tag(after, kinds, &kind, &end, &after)); ) {
            if (r->count == room) {
                Item *t = realloc(r->items, (room += room / 2 + 100) * sizeof(Item));
                if (!t) { free(b); b = NULL; break; }
                r->items = t;
            }
            memset(&r->items[r->count], 0, sizeof(Item));
            fill_item(&r->items[r->count++], kind, p, end);
        }
        if (!b || last) break;
        if (after == b && len == WINDOW - 1) after = b + len;   /* one endless tag, give up on it */
        len -= after - b;
        memmove(b, after, len + 1);
    }
    net_close(sk);
    if (!b) complain(NULL, 0, r->err, sizeof r->err);
    else if (n < 0) complain(b, -1, r->err, sizeof r->err);
    else if (!ok) { b[len] = 0; complain(b, len, r->err, sizeof r->err); }
    else if (r->count && !last && !strstr(b, "</subsonic-response")) complain(b, -1, r->err, sizeof r->err);   /* cut off halfway */
    free(b);
    if (r->err[0]) { free(r->items); r->items = NULL; r->count = 0; }
}

static void online_lyrics(const Item *song, ListResult *r) {
    Account a;
    char q[200], path[700] = "/search.json?", isrc[4][16], *b, *body;
    int len, n;
    memset(&a, 0, sizeof a);
    strcpy(a.host, LYRICS_HOST);
    a.port = 80;
    lyrics_query(song, q, sizeof q);
    strcat(path, "q=");
    urlenc(path + strlen(path), q);
    if (!(b = fetch(&a, path, &len, TIMEOUT, &lquit))) return;
    n = lyrics_pick(b, song, isrc, 4);
    free(b);
    /* timed ones from any of them are better than plain ones from the best */
    for (int i = 0; i <= n && n && !r->count && !lquit; i++) {
        snprintf(path, sizeof path, "/s/%s.%s", isrc[i < n ? i : 0], i < n ? "lrc" : "ttml");
        if (!(b = fetch(&a, path, &len, TIMEOUT, &lquit))) continue;
        if (len > 12 && !memcmp(b + 9, "200", 3) && (body = strstr(b, "\r\n\r\n")))
            r->items = i < n ? lyrics_lrc(body + 4, &r->count) : lyrics_ttml(body + 4, &r->count);
        free(b);
    }
    if (r->count) { r->online = 1; r->err[0] = 0; }
}

static void do_stream(const Account *a, const char *id, int offset, StreamResult *r) {
    char path[1000], extra[260] = "", *body = NULL;
    int n;
    r->sock = -1;
    r->len = r->off = 0;
    r->err[0] = 0;
    net_arg(extra, sizeof extra, "id", id);
    sprintf(extra + strlen(extra), "&format=mp3&maxBitRate=128&timeOffset=%d", offset);
    make_path(path, sizeof path, a, "stream", extra);
    int sk = go_online() ? http_open(a, path) : -1;
    while (sk >= 0 && !body && r->len < (int)sizeof r->data - 1 &&
           (n = net_read_wait(sk, r->data + r->len, sizeof r->data - 1 - r->len, TIMEOUT, NULL)) > 0) {
        r->len += n;
        r->data[r->len] = 0;
        body = strstr(r->data, "\r\n\r\n");
    }
    if (!body || !strstr(r->data, "audio/")) {
        if (sk >= 0) net_close(sk);
        snprintf(r->err, sizeof r->err, "%s", silly(2));
        return;
    }
    r->off = body + 4 - r->data;
    r->sock = sk;
}

static int do_cover(const Account *a, const char *id, u16 *out) {
    char path[1000], extra[260] = "&size=144", *body;
    int len, ok = 0;
    net_arg(extra, sizeof extra, "id", id);
    make_path(path, sizeof path, a, "getCoverArt", extra);
    char *b = go_online() ? fetch(a, path, &len, TIMEOUT, NULL) : NULL;
    if (b && (body = strstr(b, "\r\n\r\n"))) ok = cover_decode((u8 *)body + 4, len - (body + 4 - b), out);
    free(b);
    if (ok) DCFlushRange(out, sizeof covers[0]);
    return ok;
}

/* called with the lock held, 1 = one less waiting, 0 = nothing to do or no luck */
static int send_tell(void) {
    if (!ntells) return 0;
    char path[1000], err[96] = "No network.", *x = NULL;
    Account a = tells[0].a;
    make_path(path, sizeof path, &a, tells[0].method, tells[0].extra);
    LWP_MutexUnlock(lock);
    if (go_online()) {
        int len;
        x = fetch(&a, path, &len, TIMEOUT, NULL);
        if (!x || !strstr(x, "status=\"ok\"")) { complain(x, len, err, sizeof err); free(x); x = NULL; }
    }
    free(x);
    LWP_MutexLock(lock);
    if (!x && ++tells[0].tries < tells[0].max) return 0;
    if (tells[0].said[0]) {
        snprintf(told_msg, sizeof told_msg, "%s", x ? tells[0].said : err);
        told = x ? 1 : -1;
    }
    ntells--;
    memmove(tells, tells + 1, ntells * sizeof tells[0]);
    return 1;
}

/* songs have their own thread, so a slow page never holds up the music */
static void *stream_worker(void *arg) {
    static StreamResult s;
    while (1) {
        LWP_SemWait(wake_stream);
        LWP_MutexLock(lock);
        if (sreq.want) {
            Account a = acct;
            char id[64];
            int seq = sreq.seq, off = sreq.offset;
            sreq.want = 0;
            strcpy(id, sreq.id);
            LWP_MutexUnlock(lock);
            do_stream(&a, id, off, &s);
            LWP_MutexLock(lock);
            if (seq == sreq.seq) { sres = s; sready = 1; }
            else if (s.sock >= 0) net_close(s.sock);   /* user already skipped on */
        }
        LWP_MutexUnlock(lock);
    }
    return NULL;
}

static void *list_worker(void *arg) {
    static ListResult l;
    static char method[24], extra[EXTRA];
    static Item song;
    while (1) {
        LWP_SemWait(wake_list);
        LWP_MutexLock(lock);
        if (lreq.want) {
            Account a = acct;
            int seq = lreq.seq, kinds = lreq.kinds;
            lreq.want = lquit = 0;
            strcpy(method, lreq.method);
            strcpy(extra, lreq.extra);
            song = lreq.song;
            LWP_MutexUnlock(lock);
            do_list(&a, method, extra, kinds, &l);
            if (kinds == LYRIC && !l.count && !lquit && go_online()) { free(l.items); l.items = NULL; online_lyrics(&song, &l); }
            LWP_MutexLock(lock);
            if (seq == lreq.seq) { lres = l; lready = 1; lbusy = 0; }
            else free(l.items);
            if (ntells) LWP_SemPost(wake_list);
        } else if (creq.want) {
            Account a = acct;
            char id[64];
            int seq = creq.seq, to = !cshown;
            creq.want = 0;
            strcpy(id, creq.id);
            LWP_MutexUnlock(lock);
            int ok = do_cover(&a, id, covers[to]);
            LWP_MutexLock(lock);
            if (seq == creq.seq) cready = ok;
        } else if (send_tell() && ntells) LWP_SemPost(wake_list);
        LWP_MutexUnlock(lock);
    }
    return NULL;
}

void net_begin(void) {
    static lwp_t t[2];
    LWP_MutexInit(&lock, false);
    LWP_MutexInit(&setup, false);
    LWP_SemInit(&wake_list, 0, 1000);
    LWP_SemInit(&wake_stream, 0, 1000);
    /* below the main thread (64) so a big list never makes the screen stutter */
    LWP_CreateThread(&t[0], list_worker, NULL, NULL, 65536, 50);
    LWP_CreateThread(&t[1], stream_worker, NULL, NULL, 32768, 55);
}

void net_cover(const char *id) {
    LWP_MutexLock(lock);
    creq.want = 1;
    creq.seq++;
    cready = 0;
    snprintf(creq.id, sizeof creq.id, "%s", id);
    LWP_MutexUnlock(lock);
    LWP_SemPost(wake_list);
}

const unsigned short *net_cover_done(void) {
    const u16 *c = NULL;
    LWP_MutexLock(lock);
    if (cready) { cready = 0; cshown ^= 1; c = covers[cshown]; }
    LWP_MutexUnlock(lock);
    return c;
}

static void tell(const char *method, const char *extra, const char *said, int max) {
    LWP_MutexLock(lock);
    if (ntells < TELLS) {
        tells[ntells].a = acct;
        tells[ntells].tries = 0;
        tells[ntells].max = max;
        snprintf(tells[ntells].method, sizeof tells[0].method, "%s", method);
        snprintf(tells[ntells].extra, sizeof tells[0].extra, "%s", extra);
        snprintf(tells[ntells].said, sizeof tells[0].said, "%s", said);
        ntells++;
    }
    LWP_MutexUnlock(lock);
    LWP_SemPost(wake_list);
}

void net_tell(const char *method, const char *extra, const char *said) { tell(method, extra, said, 1); }

int net_told(char *msg, int max) {
    LWP_MutexLock(lock);
    int t = told;
    told = 0;
    if (t) snprintf(msg, max, "%s", told_msg);
    LWP_MutexUnlock(lock);
    return t;
}

void net_scrobble(const char *id, int final) {
    char extra[260] = "";
    net_arg(extra, sizeof extra, "id", id);
    strcat(extra, final ? "&submission=true" : "&submission=false");
    /* "now playing" is old news after a failure, real plays get more tries */
    tell("scrobble", extra, "", final ? 10 : 1);
}

void net_account(const Account *a) {
    LWP_MutexLock(lock);
    acct = *a;
    LWP_MutexUnlock(lock);
}

static void drop_list(void) {
    if (lready) free(lres.items);
    lready = lbusy = lreq.want = 0;
    lquit = 1;                  /* no point in waiting for the rest of it */
    lreq.seq++;
}

void net_list(const char *method, const char *extra, int want) {
    LWP_MutexLock(lock);
    drop_list();
    lreq.want = lbusy = 1;
    lreq.kinds = want;
    snprintf(lreq.method, sizeof lreq.method, "%s", method);
    snprintf(lreq.extra, sizeof lreq.extra, "%s", extra);
    LWP_MutexUnlock(lock);
    LWP_SemPost(wake_list);
}

void net_lyrics(const Item *song) {
    char extra[260] = "";
    net_arg(extra, sizeof extra, "id", song->id);
    LWP_MutexLock(lock);
    lreq.song = *song;
    LWP_MutexUnlock(lock);
    net_list("getLyricsBySongId", extra, LYRIC);
}

void net_list_cancel(void) {
    LWP_MutexLock(lock);
    drop_list();
    LWP_MutexUnlock(lock);
}

int net_list_busy(void) { return lbusy; }

int net_list_done(ListResult *r) {
    LWP_MutexLock(lock);
    int ok = lready;
    if (ok) { *r = lres; lready = 0; }
    LWP_MutexUnlock(lock);
    return ok;
}

static void drop_stream(void) {
    if (sready && sres.sock >= 0) net_close(sres.sock);
    sready = sreq.want = 0;
    sreq.seq++;
}

void net_stream(const char *id, int offset) {
    LWP_MutexLock(lock);
    drop_stream();
    sreq.want = 1;
    sreq.offset = offset;
    snprintf(sreq.id, sizeof sreq.id, "%s", id);
    LWP_MutexUnlock(lock);
    LWP_SemPost(wake_stream);
}

void net_stream_cancel(void) {
    LWP_MutexLock(lock);
    drop_stream();
    LWP_MutexUnlock(lock);
}

int net_stream_done(StreamResult *r) {
    LWP_MutexLock(lock);
    int ok = sready;
    if (ok) { *r = sres; sready = 0; }
    LWP_MutexUnlock(lock);
    return ok;
}
