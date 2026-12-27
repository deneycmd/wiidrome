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
#define ROWS 18
typedef struct { char id[64], name[64]; } Item;

static char host[128], user[64], pass[64], auth[400], status[80], playing[64];
static int port = 4533;
static Item items[MAXI], queue[MAXI];
static int count, sel, level, qlen, qpos = -1, volume = 200, stream = -1;
static int saved[3];
static char artist_id[64];
/* bytes of the song that arrived together with the HTTP headers */
static char pre[4096];
static int pre_len, pre_off;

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
    struct hostent *h = net_gethostbyname(host);
    if (!h || !h->h_addr_list[0]) return -1;
    int s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (s < 0) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    memcpy(&a.sin_addr, h->h_addr_list[0], 4);
    char req[1024];
    /* HTTP/1.0 so the server never uses chunked encoding */
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Wiidrome/0.1\r\n\r\n", path, host);
    if (net_connect(s, (struct sockaddr *)&a, sizeof a) < 0 || net_send(s, req, n, 0) != n) {
        net_close(s);
        return -1;
    }
    return s;
}

/* Fetch an API call into a malloc'd string (headers included) */
static char *api(const char *method, const char *extra) {
    char path[900];
    make_auth();
    snprintf(path, sizeof path, "/rest/%s.view?%s%s", method, auth, extra);
    int s = http_open(path);
    if (s < 0) { strcpy(status, "Cannot connect to server."); return NULL; }
    int cap = 32768, len = 0, n;
    char *b = malloc(cap);
    while (b && (n = net_recv(s, b + len, cap - len - 1, 0)) > 0) {
        len += n;
        if (cap - len < 4096) {
            char *t = realloc(b, cap *= 2);
            if (!t) free(b);
            b = t;
        }
    }
    net_close(s);
    if (b) b[len] = 0;
    if (b && !strstr(b, "status=\"ok\"")) {
        const char *msg = strstr(b, "message=\"");
        if (msg) snprintf(status, sizeof status, "Server: %.60s", msg + 9);
        else snprintf(status, sizeof status, "%.*s", (int)strcspn(b, "\r\n"), b);
        free(b);
        b = NULL;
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

static int load(const char *method, const char *id, const char *tag, const char *key) {
    char extra[256] = "", enc[200];
    if (id) { urlenc(enc, id); snprintf(extra, sizeof extra, "&id=%s", enc); }
    else if (!strcmp(method, "getRandomSongs")) strcpy(extra, "&size=50");
    printf("\n Loading...\n");
    char *x = api(method, extra);
    if (!x) return 0;
    count = sel = 0;
    for (char *p = x; count < MAXI && (p = strstr(p, tag)); p++) {
        char *end = strchr(p, '>');
        if (!end) break;
        attr(p, end, "id", items[count].id, 64);
        attr(p, end, key, items[count].name, 64);
        count++;
    }
    free(x);
    status[0] = 0;
    return 1;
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

static void stop(void) {
    MP3Player_Stop();
    if (stream >= 0) net_close(stream);
    stream = -1;
    qpos = -1;
}

static void play(int i) {
    stop();
    if (i >= qlen) return;
    char path[900], enc[200], *body = NULL;
    make_auth();
    urlenc(enc, queue[i].id);
    snprintf(path, sizeof path, "/rest/stream.view?%s&id=%s&format=mp3&maxBitRate=128", auth, enc);
    stream = http_open(path);
    int len = 0, n;
    while (stream >= 0 && !body && len < (int)sizeof pre - 1 &&
           (n = net_recv(stream, pre + len, sizeof pre - 1 - len, 0)) > 0) {
        len += n;
        pre[len] = 0;
        body = strstr(pre, "\r\n\r\n");
    }
    if (!body || !strstr(pre, "audio/")) { stop(); strcpy(status, "Could not stream song."); return; }
    pre_off = body + 4 - pre;
    pre_len = len;
    qpos = i;
    strcpy(playing, queue[i].name);
    MP3Player_PlayFile(NULL, reader, NULL);
    MP3Player_Volume(volume);
}

static void draw(void) {
    static const char *title[] = {"ARTISTS", "ALBUMS", "SONGS"};
    printf("\x1b[2J\x1b[2;0H");
    printf("  == WIIDROME ==  %s  (%d/%d)\n", title[level], count ? sel + 1 : 0, count);
    printf("  --------------------------------------------\n");
    int top = sel - sel % ROWS;
    for (int i = top; i < top + ROWS; i++)
        if (i < count) printf("  %c %.60s\n", i == sel ? '>' : ' ', items[i].name);
        else printf("\n");
    printf("  --------------------------------------------\n");
    printf("  Now: %.55s\n  Vol: %d%%   %s\n", qpos >= 0 ? playing : "-", volume * 100 / 255, status);
    printf("  A open/play  B back  1 stop  2 random mix\n");
    printf("  LEFT/RIGHT page  +/- volume  HOME quit\n");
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

    printf("\n\n  Starting network...\n");
    char ip[16], mask[16], gw[16];
    const char *err = NULL;
    if (!fatInitDefault() || !read_config()) err = "Missing or bad apps/wiidrome/config.txt";
    else if (if_config(ip, mask, gw, true, 20) < 0) err = "Network failed";
    else if (!load("getArtists", NULL, "<artist ", "name")) err = "Cannot reach Navidrome or login failed";
    if (err) printf("  %s\n  %s\n  Press HOME to quit.\n", err, status);
    else draw();

    int ticks = 0;
    while (1) {
        WPAD_ScanPads();
        u32 k = WPAD_ButtonsDown(0);
        if (k & WPAD_BUTTON_HOME) break;
        VIDEO_WaitVSync();
        if (err) continue;
        /* advance to the next song in the queue */
        if (qpos >= 0 && ++ticks > 60 && !MP3Player_IsPlaying()) {
            play(qpos + 1);
            ticks = 0;
            draw();
        }
        if (!k) continue;
        if ((k & WPAD_BUTTON_UP) && count) sel = (sel + count - 1) % count;
        if ((k & WPAD_BUTTON_DOWN) && count) sel = (sel + 1) % count;
        if (k & WPAD_BUTTON_LEFT) sel = sel > ROWS ? sel - ROWS : 0;
        if ((k & WPAD_BUTTON_RIGHT) && count) sel = sel + ROWS < count ? sel + ROWS : count - 1;
        if (k & WPAD_BUTTON_PLUS) volume = volume < 230 ? volume + 25 : 255;
        if (k & WPAD_BUTTON_MINUS) volume = volume > 25 ? volume - 25 : 0;
        if (k & (WPAD_BUTTON_PLUS | WPAD_BUTTON_MINUS)) MP3Player_Volume(volume);
        if (k & WPAD_BUTTON_1) stop();
        if ((k & WPAD_BUTTON_A) && count) {
            int at = sel;
            if (level == 0) {
                strcpy(artist_id, items[at].id);
                if (load("getArtist", artist_id, "<album ", "name")) { saved[0] = at; level = 1; }
            } else if (level == 1) {
                if (load("getAlbum", items[at].id, "<song ", "title")) { saved[1] = at; level = 2; }
            } else {
                memcpy(queue, items, count * sizeof(Item));
                qlen = count;
                play(at);
                ticks = 0;
            }
        }
        if ((k & WPAD_BUTTON_B) && level) {
            int ok = level == 2 && artist_id[0] ? load("getArtist", artist_id, "<album ", "name")
                                                : load("getArtists", NULL, "<artist ", "name");
            if (ok) {
                level = level == 2 && artist_id[0] ? 1 : 0;
                sel = saved[level] < count ? saved[level] : 0;
            }
        }
        if ((k & WPAD_BUTTON_2) && load("getRandomSongs", NULL, "<song ", "title")) {
            level = 2;
            artist_id[0] = 0;
            memcpy(queue, items, count * sizeof(Item));
            qlen = count;
            play(0);
            ticks = 0;
        }
        draw();
    }
    stop();
    return 0;
}
