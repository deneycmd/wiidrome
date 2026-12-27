#include <gccore.h>
#include <wiiuse/wpad.h>
#include <network.h>
#include <fat.h>
#include <asndlib.h>
#include <mp3player.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <ogc/lwp_watchdog.h>
#include "md5.h"

#define MAXI 3000
#define ROWS 16
typedef struct { char id[64], name[64]; int dur; } Item;
enum { STOPPED, PLAYING, PAUSED };
static char host[128], user[64], pass[64], auth[400], status[80];
static int port = 80;
/* one cached list per level, so going back needs no network */
static Item lists[3][MAXI], queue[MAXI], now;
static int count[3], sel[3], level, mix, screen;
static int qlen, qpos, last, state, shuffle, repeat, volume = 200, stream = -1;
static int base;          /* song position (s) when the stream started */
static u64 t0;
static char pre[4096];
static int pre_len, pre_off;
static u32 ip_cache;

static const char *silly(int kind) {
    static const char *m[4][3] = {
        {"The internet tubes are clogged.", "Server is hiding under the bed.", "Yelled at the router. No reply."},
        {"Navidrome said 'new phone, who dis?'", "The server gave us the side-eye.", "Computer says no. Very rudely."},
        {"This song ran away from home.", "The band refused to come out.", "A goose ate that track."},
        {"The song tripped over the Wi-Fi.", "Stream fell off a cliff. Wheee!", "Someone unplugged the DJ."}};
    return m[kind][rand() % 3];
}
static void oops(int kind) { snprintf(status, sizeof status, "%s", silly(kind)); }
static void urlenc(char *o, const char *s) {
    for (; *s; s++) o += sprintf(o, "%%%02X", (unsigned char)*s);
    *o = 0;
}

static void make_auth(void) {
    char u[200], salt[13], buf[80], token[33];
    for (int i = 0; i < 12; i++) salt[i] = "0123456789abcdef"[rand() & 15];
    salt[12] = 0;
    snprintf(buf, sizeof buf, "%s%s", pass, salt);
    md5hex(buf, token);
    urlenc(u, user);
    snprintf(auth, sizeof auth, "u=%s&t=%s&s=%s&v=1.16.1&c=wii", u, token, salt);
}

static int http_open(const char *path) {
    if (!ip_cache) {
        struct hostent *h = net_gethostbyname(host);
        if (!h || !h->h_addr_list[0]) return -1;
        memcpy(&ip_cache, h->h_addr_list[0], 4);
    }
    int sk = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sk < 0) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    memcpy(&a.sin_addr, &ip_cache, 4);
    char req[1200];
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Wiidrome/0.2\r\n\r\n", path, host);
    if (net_connect(sk, (struct sockaddr *)&a, sizeof a) < 0 || net_send(sk, req, n, 0) != n) {
        net_close(sk);
        ip_cache = 0;
        return -1;
    }
    return sk;
}

static char *api(const char *method, const char *extra) {
    char path[900];
    make_auth();
    snprintf(path, sizeof path, "/rest/%s.view?%s%s", method, auth, extra);
    int sk = http_open(path);
    if (sk < 0) { oops(0); return NULL; }
    int cap = 65536, len = 0, n;
    char *b = malloc(cap);
    while (b && (n = net_recv(sk, b + len, cap - len - 1, 0)) > 0) {
        len += n;
        if (cap - len < 4096) {
            char *t = realloc(b, cap *= 2);
            if (!t) free(b);
            b = t;
        }
    }
    net_close(sk);
    if (!b) { strcpy(status, "Out of memory. Too much music!"); return NULL; }
    b[len] = 0;
    if (!strstr(b, "status=\"ok\"")) {
        /* silly message plus the HTTP code, so it can still be debugged */
        snprintf(status, sizeof status, "%s [%.12s]", silly(1), len > 12 ? b + 9 : "no reply");
        free(b);
        return NULL;
    }
    return b;
}
/* Read an XML attribute; the Wii console is ASCII only */
static void attr(const char *tag, const char *end, const char *key, char *out, int max) {
    static const char *ent[] = {"&amp;", "&lt;", "&gt;", "&quot;", "&apos;", "&#34;", "&#39;"};
    static const char rep[] = "&<>\"'\"'";
    char k[16];
    int i = 0, j;
    snprintf(k, sizeof k, " %s=\"", key);
    const char *p = strstr(tag, k);
    out[0] = 0;
    if (!p || p > end) return;
    for (p += strlen(k); *p && *p != '"' && i < max - 1; ) {
        unsigned char c = *p;
        for (j = 0; j < 7; j++)
            if (!strncmp(p, ent[j], strlen(ent[j]))) break;
        if (j < 7) { out[i++] = rep[j]; p += strlen(ent[j]); continue; }
        p++;
        if (c >= 0x80) {
            while ((*p & 0xC0) == 0x80) p++;
            c = '?';
        }
        out[i++] = c;
    }
    out[i] = 0;
}

static s32 reader(void *cb, void *out, s32 size) {
    int got = 0;
    if (pre_off < pre_len) {
        got = pre_len - pre_off < size ? pre_len - pre_off : size;
        memcpy(out, pre + pre_off, got);
        pre_off += got;
    }
    while (got < size) {
        int n = net_recv(stream, (char *)out + got, size - got, 0);
        if (n <= 0) break;
        got += n;
    }
    return got;
}

static int load(int lv, const char *method, const char *id, const char *tag, const char *key) {
    char extra[256] = "", enc[200], num[12];
    if (id) { urlenc(enc, id); snprintf(extra, sizeof extra, "&id=%s", enc); }
    else if (!strcmp(method, "getRandomSongs")) strcpy(extra, "&size=50");
    printf("\x1b[26;3H\x1b[33mRummaging through the crates...\x1b[K\x1b[37m");
    char *x = api(method, extra);
    if (!x) return 0;
    int n = 0;
    if (lv == 0) {
        strcpy(lists[0][0].name, "* Surprise me! (random mix) *");
        n = 1;
    }
    for (char *p = x; n < MAXI && (p = strstr(p, tag)); p++) {
        char *end = strchr(p, '>');
        if (!end) break;
        Item *it = &lists[lv][n++];
        attr(p, end, "id", it->id, 64);
        attr(p, end, key, it->name, 64);
        attr(p, end, "duration", num, sizeof num);
        it->dur = atoi(num);
    }
    free(x);
    count[lv] = n;
    sel[lv] = 0;
    status[0] = 0;
    return 1;
}

static int elapsed(void) {
    return state == PLAYING ? base + (int)(ticks_to_millisecs(gettime() - t0) / 1000) : base;
}

static void halt(void) {
    MP3Player_Stop();
    if (stream >= 0) net_close(stream);
    stream = -1;
}

static void stop(void) { halt(); state = STOPPED; base = 0; }

static void start(int i, int off) {
    halt();
    state = STOPPED;
    base = 0;
    if (i < 0 || i >= qlen) return;
    qpos = i;
    now = queue[i];
    char path[900], enc[200], *body = NULL;
    make_auth();
    urlenc(enc, now.id);
    snprintf(path, sizeof path, "/rest/stream.view?%s&id=%s&format=mp3&maxBitRate=128&timeOffset=%d", auth, enc, off);
    stream = http_open(path);
    int len = 0, n;
    while (stream >= 0 && !body && len < (int)sizeof pre - 1 &&
           (n = net_recv(stream, pre + len, sizeof pre - 1 - len, 0)) > 0) {
        len += n;
        pre[len] = 0;
        body = strstr(pre, "\r\n\r\n");
    }
    if (!body || !strstr(pre, "audio/")) { halt(); oops(2); return; }
    pre_off = body + 4 - pre;
    pre_len = len;
    status[0] = 0;
    MP3Player_PlayFile(NULL, reader, NULL);
    MP3Player_Volume(volume);
    base = off;
    t0 = gettime();
    state = PLAYING;
}

static void toggle(void) {
    if (state == PLAYING) { base = elapsed(); halt(); state = PAUSED; }
    else if (state == PAUSED) start(qpos, base);
    else if (qlen) start(qpos, 0);
}

static void seek(int d) {
    if (state == STOPPED) return;
    int p = elapsed() + d;
    if (now.dur && p > now.dur - 5) p = now.dur - 5;
    if (p < 0) p = 0;
    if (state == PAUSED) base = p;
    else start(qpos, p);
}

static void skip(int automatic) {
    if (!qlen) return;
    int i = qpos + 1;
    if (automatic && repeat == 2) i = qpos;
    else if (shuffle && qlen > 1) i = (qpos + 1 + rand() % (qlen - 1)) % qlen;
    else if (i >= qlen && repeat) i = 0;
    last = qpos;
    if (i >= qlen) stop();
    else start(i, 0);
}

static void prev(void) {
    if (elapsed() > 3) start(qpos, 0);
    else start(shuffle ? last : qpos > 0 ? qpos - 1 : 0, 0);
}

/* lines are padded and overwritten in place: no screen clear, no flicker */
static void line(int row, const char *color, const char *text) {
    printf("\x1b[%d;2H\x1b[36m|\x1b[%sm %-68.68s \x1b[40m\x1b[36m|\x1b[37m", row, color, text);
}
static void rule(int row) {
    char r[71];
    memset(r, '-', 70);
    r[70] = 0;
    printf("\x1b[%d;2H\x1b[36m+%s+\x1b[37m", row, r);
}

static void draw(void) {
    static const char *title[] = {"ARTISTS", "ALBUMS", "SONGS"};
    static const char *rep[] = {"off", "all", "one"};
    static const char *st[] = {"[] STOPPED", "|> PLAYING", "|| PAUSED"};
    char t[128], bar[41];
    int e = elapsed(), d = now.dur, fill = d ? (e < d ? e * 40 / d : 40) : 0;
    memset(bar, '-', 40);
    memset(bar, '=', fill);
    if (fill < 40) bar[fill] = 'O';
    bar[40] = 0;
    rule(2);
    snprintf(t, sizeof t, "~*~  W I I D R O M E  ~*~     %s", screen ? "NOW PLAYING" : title[level]);
    line(3, "33", t);
    rule(4);
    int n = count[level], at = sel[level], top = at - at % ROWS;
    for (int i = 0; i < ROWS; i++) {
        const char *color = "37";
        t[0] = 0;
        if (!screen && top + i < n) {
            snprintf(t, sizeof t, "%s %.62s", top + i == at ? ">>" : "  ", lists[level][top + i].name);
            if (top + i == at) color = "43m\x1b[30";
        } else if (screen) {
            /* spinning record and animated equalizer */
            if (i == 2) snprintf(t, sizeof t, "        ( %c )   %.48s", state == PLAYING ? "|/-\\"[e & 3] : 'o', qlen ? now.name : "Silence. Deafening.");
            if (i == 4) snprintf(t, sizeof t, "  %2d:%02d [%s] %2d:%02d", e / 60, e % 60, bar, d / 60, d % 60);
            if (i == 6) snprintf(t, sizeof t, "  %s    Track %d of %d", st[state], qlen ? qpos + 1 : 0, qlen);
            if (i == 7) snprintf(t, sizeof t, "  Shuffle: %-3s   Repeat: %-3s", shuffle ? "on" : "off", rep[repeat]);
            if (i >= 10 && state == PLAYING)
                for (int c = 0; c < 32; c++) {
                    static int h[32];
                    if (i == 10) h[c] = rand() % 6;
                    t[c * 2] = h[c] >= 15 - i ? '#' : ' ';
                    t[c * 2 + 1] = ' ';
                    t[c * 2 + 2] = 0;
                }
            if (i >= 10) color = "32";
        }
        line(5 + i, color, t);
    }
    rule(21);
    snprintf(t, sizeof t, "%s %.40s   vol %d%%", st[state], qlen ? now.name : "-", volume * 100 / 255);
    line(22, "32", t);
    line(23, "37", screen ? "A pause   < > prev/next   up/down seek 15s   1 shuffle   2 repeat"
                          : "A open/play   B back   < > page   1 pause   2 player");
    line(24, "37", "+/- volume   both +/- stop   B leaves player   HOME quit");
    line(25, "31", status);
    rule(26);
}

static void enqueue(int i) {
    memcpy(queue, lists[2], count[2] * sizeof(Item));
    qlen = count[2];
    last = i;
    screen = 1;
    start(i, 0);
}

static void open_item(void) {
    int at = sel[level];
    if (!count[level]) return;
    if (level == 0 && at == 0) {
        if (load(2, "getRandomSongs", NULL, "<song ", "title")) { level = 2; mix = 1; enqueue(0); }
    } else if (level == 0) {
        if (load(1, "getArtist", lists[0][at].id, "<album ", "name")) level = 1;
    } else if (level == 1) {
        if (load(2, "getAlbum", lists[1][at].id, "<song ", "title")) { level = 2; mix = 0; }
    } else enqueue(at);
}
static int read_config(void) {
    FILE *f = fopen("sd:/apps/wiidrome/config.txt", "r");
    if (!f) f = fopen("usb:/apps/wiidrome/config.txt", "r");
    if (!f) return 0;
    char line[4][128] = {{0}};
    for (int i = 0; i < 4; i++) {
        if (!fgets(line[i], 128, f)) break;
        line[i][strcspn(line[i], "\r\n")] = 0;
    }
    fclose(f);
    strcpy(host, line[0]);
    port = atoi(line[1]);
    snprintf(user, sizeof user, "%.63s", line[2]);
    snprintf(pass, sizeof pass, "%.63s", line[3]);
    return host[0] && port && user[0];
}

int main(void) {
    VIDEO_Init();
    WPAD_Init();
    GXRModeObj *m = VIDEO_GetPreferredMode(NULL);
    void *fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(m));
    console_init(fb, 20, 20, m->fbWidth, m->xfbHeight, m->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(m);
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    srand((unsigned)gettime());
    ASND_Init();
    ASND_Pause(0);
    MP3Player_Init();

    printf("\n\n  Waking up the hamsters that run the network...\n");
    char ip[16], mask[16], gw[16];
    const char *err = NULL;
    if (!fatInitDefault() || !read_config()) err = "config.txt is missing or weird. I can't read minds.";
    else if (if_config(ip, mask, gw, true, 20) < 0) err = "No network. Have you tried carrier pigeons?";
    else if (!load(0, "getArtists", NULL, "<artist ", "name")) err = "Couldn't get your music.";
    if (err) printf("  %s\n  %s\n  Press HOME to quit.\n", err, status);
    else { printf("\x1b[2J"); draw(); }

    int frames = 0;
    while (1) {
        WPAD_ScanPads();
        u32 k = WPAD_ButtonsDown(0), held = WPAD_ButtonsHeld(0);
        if (k & WPAD_BUTTON_HOME) break;
        VIDEO_WaitVSync();
        if (err) continue;
        int dirty = ++frames % 30 == 0 && state == PLAYING;
        if (state == PLAYING && ticks_to_millisecs(gettime() - t0) > 2000 && !MP3Player_IsPlaying()) {
            if (now.dur && elapsed() < now.dur - 10) { stop(); oops(3); }
            else skip(1);
            dirty = 1;
        }
        if (k) {
            dirty = 1;
            u32 pm = WPAD_BUTTON_PLUS | WPAD_BUTTON_MINUS;
            if ((k & pm) && (held & pm) == pm) stop();
            else if (k & pm) {
                volume += (k & WPAD_BUTTON_PLUS) ? 25 : -25;
                volume = volume > 255 ? 255 : volume < 0 ? 0 : volume;
                MP3Player_Volume(volume);
            }
            if (screen) {
                if (k & WPAD_BUTTON_A) toggle();
                if (k & WPAD_BUTTON_B) screen = 0;
                if (k & WPAD_BUTTON_LEFT) prev();
                if (k & WPAD_BUTTON_RIGHT) skip(0);
                if (k & WPAD_BUTTON_UP) seek(15);
                if (k & WPAD_BUTTON_DOWN) seek(-15);
                if (k & WPAD_BUTTON_1) shuffle = !shuffle;
                if (k & WPAD_BUTTON_2) repeat = (repeat + 1) % 3;
            } else {
                int n = count[level], *at = &sel[level];
                if (n) {
                    if (k & WPAD_BUTTON_UP) *at = (*at + n - 1) % n;
                    if (k & WPAD_BUTTON_DOWN) *at = (*at + 1) % n;
                    if (k & WPAD_BUTTON_LEFT) *at = *at > ROWS ? *at - ROWS : 0;
                    if (k & WPAD_BUTTON_RIGHT) *at = *at + ROWS < n ? *at + ROWS : n - 1;
                }
                if (k & WPAD_BUTTON_1) toggle();
                if (k & WPAD_BUTTON_2) screen = 1;
                if ((k & WPAD_BUTTON_B) && level) level = level == 2 && !mix ? 1 : 0;
                if (k & WPAD_BUTTON_A) open_item();
            }
        }
        if (dirty) draw();
    }
    stop();
    return 0;
}
