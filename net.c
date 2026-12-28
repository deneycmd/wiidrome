#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "net.h"

#define NONBLOCK 4          /* what the wii's IOS calls O_NONBLOCK */
#define CHUNK 8192          /* libogc copies through a small heap, keep reads small */
#define TIMEOUT 15000

static mutex_t lock;
static sem_t wake;
static Account acct;

/* one waiting request of each kind, a newer one replaces the older one */
static struct { int want, seq, level; char method[24], id[64]; } lreq;
static struct { int want, seq, offset; char id[64]; } sreq;
static ListResult lres;
static StreamResult sres;
static int lready, lbusy, sready;

/* plays wait here until the server has them, so bad wi-fi doesn't lose any */
#define PLAYS 32
static struct { Account a; char id[64]; int final, tries; } plays[PLAYS];
static int nplays;

static u32 ip_cache;
static char ip_host[128];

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
    if (!online) online = if_config(ip, mask, gw, true, 20) >= 0;
    return online;
}

static int http_open(const Account *a, const char *path) {
    if (!ip_cache || strcmp(ip_host, a->host)) {
        struct hostent *h = net_gethostbyname(a->host);
        ip_cache = 0;
        if (!h || !h->h_addr_list[0]) return -1;
        memcpy(&ip_cache, h->h_addr_list[0], 4);
        strcpy(ip_host, a->host);
    }
    int sk = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sk < 0) return -1;
    net_fcntl(sk, F_SETFL, net_fcntl(sk, F_GETFL, 0) | NONBLOCK);
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(a->port);
    memcpy(&to.sin_addr, &ip_cache, 4);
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
    ip_cache = 0;
    return -1;
}

static int make_path(char *o, int max, const Account *a, const char *method, const char *id, const char *extra) {
    char u[200], i[200] = "";
    urlenc(u, a->user);
    if (id && id[0]) { strcpy(i, "&id="); urlenc(i + 4, id); }
    return snprintf(o, max, "/rest/%s.view?u=%s&t=%s&s=%s&v=1.16.1&c=wii%s%s", method, u, a->token, a->salt, i, extra);
}

/* look for a string but never past the end of the tag */
static const char *find(const char *p, const char *end, const char *s) {
    int n = strlen(s);
    for (; p + n <= end; p++)
        if (*p == *s && !memcmp(p, s, n)) return p + n;
    return NULL;
}

/* Read an XML attribute, stays utf-8 */
static void attr(const char *tag, const char *end, const char *key, char *out, int max) {
    static const char *ent[] = {"&amp;", "&lt;", "&gt;", "&quot;", "&apos;", "&#34;", "&#39;"};
    static const char rep[] = "&<>\"'\"'";
    char k[16];
    int i = 0, j;
    snprintf(k, sizeof k, " %s=\"", key);
    const char *p = find(tag, end, k);
    out[0] = 0;
    if (!p) return;
    while (p < end && *p != '"' && i < max - 1) {
        unsigned char c = *p;
        for (j = 0; c == '&' && j < 7; j++)
            if (!strncmp(p, ent[j], strlen(ent[j]))) break;
        if (c == '&' && j < 7) { out[i++] = rep[j]; p += strlen(ent[j]); continue; }
        int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (i + n >= max || p + n > end) break;     /* never cut a letter in half */
        while (n--) out[i++] = *p++;
    }
    out[i] = 0;
}

static char *download(const Account *a, const char *path, char *err, int errmax) {
    int sk = http_open(a, path);
    if (sk < 0) { snprintf(err, errmax, "%s", silly(0)); return NULL; }
    int cap = 65536, len = 0, n = 0;
    char *b = malloc(cap);
    while (b && (n = net_read_wait(sk, b + len, cap - len - 1, TIMEOUT, NULL)) > 0) {
        len += n;
        if (cap - len < CHUNK) {
            char *t = realloc(b, cap *= 2);
            if (!t) free(b);
            b = t;
        }
    }
    net_close(sk);
    if (!b) { snprintf(err, errmax, "Out of memory. Too much music!"); return NULL; }
    b[len] = 0;
    if (n >= 0 && strstr(b, "status=\"ok\"")) return b;
    if (n < 0) snprintf(err, errmax, "%s", silly(0));
    else if (strstr(b, "code=\"40\"")) snprintf(err, errmax, "Wrong username or password.");
    else if (len > 12 && b[9] == '3') snprintf(err, errmax, "Server wants https, the Wii can't do that yet.");
    else snprintf(err, errmax, "%s [%.12s]", silly(1), len > 12 ? b + 9 : "no reply");
    free(b);
    return NULL;
}

static void do_list(const Account *a, int level, const char *method, const char *id, ListResult *r) {
    static const char *tags[] = {"<artist ", "<album ", "<song "};
    const char *tag = tags[level];
    char path[1000], num[12];
    memset(r, 0, sizeof *r);
    r->level = level;
    if (!go_online()) { strcpy(r->err, "No network. Have you tried carrier pigeons?"); return; }
    make_path(path, sizeof path, a, method, id, strcmp(method, "getRandomSongs") ? "" : "&size=50");
    char *x = download(a, path, r->err, sizeof r->err);
    if (!x) return;
    int n = level == 0;     /* first row of the artists is the random mix */
    for (char *p = x; (p = strstr(p, tag)); p++) n++;
    r->items = calloc(n ? n : 1, sizeof(Item));
    if (!r->items) { strcpy(r->err, "Out of memory. Too much music!"); free(x); return; }
    n = 0;
    if (level == 0) strcpy(r->items[n++].name, "* Surprise me! (random mix) *");
    for (char *p = x; (p = strstr(p, tag)); p++) {
        char *end = strchr(p, '>');
        if (!end) break;
        Item *it = &r->items[n++];
        attr(p, end, "id", it->id, sizeof it->id);
        attr(p, end, level == 2 ? "title" : "name", it->name, sizeof it->name);
        attr(p, end, "duration", num, sizeof num);
        it->dur = atoi(num);
    }
    r->count = n;
    free(x);
}

static void do_stream(const Account *a, const char *id, int offset, StreamResult *r) {
    char path[1000], extra[64], *body = NULL;
    int n;
    r->sock = -1;
    r->len = r->off = 0;
    r->err[0] = 0;
    snprintf(extra, sizeof extra, "&format=mp3&maxBitRate=128&timeOffset=%d", offset);
    make_path(path, sizeof path, a, "stream", id, extra);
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

/* called with the lock held, 1 = sent one, 0 = nothing to do or no luck */
static int send_play(void) {
    if (!nplays) return 0;
    char path[1000], err[96], id[64], *x = NULL;
    Account a = plays[0].a;
    int final = plays[0].final;
    strcpy(id, plays[0].id);
    LWP_MutexUnlock(lock);
    make_path(path, sizeof path, &a, "scrobble", id, final ? "&submission=true" : "&submission=false");
    if (go_online()) x = download(&a, path, err, sizeof err);
    free(x);
    LWP_MutexLock(lock);
    /* "now playing" is old news after a failure, real plays get more tries */
    if (x || !final || ++plays[0].tries >= 10) {
        nplays--;
        memmove(plays, plays + 1, nplays * sizeof plays[0]);
    }
    return x != NULL;
}

static void *worker(void *arg) {
    static ListResult l;
    static StreamResult s;
    char method[24], id[64];
    Account a;
    while (1) {
        LWP_SemWait(wake);
        LWP_MutexLock(lock);
        a = acct;
        if (sreq.want) {
            int seq = sreq.seq, off = sreq.offset;
            sreq.want = 0;
            strcpy(id, sreq.id);
            LWP_MutexUnlock(lock);
            do_stream(&a, id, off, &s);
            LWP_MutexLock(lock);
            if (seq == sreq.seq) { sres = s; sready = 1; }
            else if (s.sock >= 0) net_close(s.sock);   /* user already skipped on */
            /* the list request that may have come in meanwhile has its own wake */
        } else if (lreq.want) {
            int seq = lreq.seq, level = lreq.level;
            lreq.want = 0;
            strcpy(id, lreq.id);
            strcpy(method, lreq.method);
            LWP_MutexUnlock(lock);
            do_list(&a, level, method, id, &l);
            LWP_MutexLock(lock);
            if (seq == lreq.seq) { lres = l; lready = 1; lbusy = 0; }
            else free(l.items);
        } else if (send_play() && nplays) LWP_SemPost(wake);
        LWP_MutexUnlock(lock);
    }
    return NULL;
}

void net_begin(void) {
    static lwp_t t;
    LWP_MutexInit(&lock, false);
    LWP_SemInit(&wake, 0, 1000);
    /* below the main thread (64) so a big list never makes the screen stutter */
    LWP_CreateThread(&t, worker, NULL, NULL, 32768, 50);
}

void net_scrobble(const char *id, int final) {
    LWP_MutexLock(lock);
    if (nplays < PLAYS) {
        plays[nplays].a = acct;
        plays[nplays].final = final;
        plays[nplays].tries = 0;
        snprintf(plays[nplays].id, sizeof plays[0].id, "%s", id);
        nplays++;
    }
    LWP_MutexUnlock(lock);
    LWP_SemPost(wake);
}

void net_account(const Account *a) {
    LWP_MutexLock(lock);
    acct = *a;
    LWP_MutexUnlock(lock);
}

static void drop_list(void) {
    if (lready) free(lres.items);
    lready = lbusy = lreq.want = 0;
    lreq.seq++;
}

void net_list(int level, const char *method, const char *id) {
    LWP_MutexLock(lock);
    drop_list();
    lreq.want = lbusy = 1;
    lreq.level = level;
    snprintf(lreq.method, sizeof lreq.method, "%s", method);
    snprintf(lreq.id, sizeof lreq.id, "%s", id ? id : "");
    LWP_MutexUnlock(lock);
    LWP_SemPost(wake);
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
    LWP_SemPost(wake);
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
