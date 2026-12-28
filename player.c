#include <gccore.h>
#include <network.h>
#include <asndlib.h>
#include <mad.h>
#include <mp3player.h>
#include <ogc/lwp_watchdog.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "player.h"

Item *queue, now;
int qlen, qpos, state, shuffle, repeat, volume = 200;
char status[96];

static int last, base, sock = -1, retried;  /* base = position in ms at t0 */
static u64 t0;
static StreamResult in;                     /* headers plus the first bit of the song */
static volatile int quit;
static volatile float level[BARS];

static s32 reader(void *cb, void *out, s32 size) {
    int got = 0;
    if (in.off < in.len) {
        got = in.len - in.off < size ? in.len - in.off : size;
        memcpy(out, in.data + in.off, got);
        in.off += got;
    }
    while (got < size) {
        int n = net_read_wait(sock, (char *)out + got, size - got, 15000, &quit);
        if (n <= 0) break;
        got += n;
    }
    return got;
}

/* The mp3 decoder already splits the sound into 32 bands, so the bars are
   nearly free. The lowest 4 bands get split again because that's where
   most of the music is. */
static void analyse(struct mad_stream *s, struct mad_frame *f) {
    static float cs[18][36], sn[18][36], line[576];
    static int edge[BARS + 1], ready;
    int n = MAD_NSBSAMPLES(&f->header);
    if (!ready) {
        for (int k = 0; k < 18; k++)
            for (int i = 0; i < 36; i++) {
                float w = (0.5f - 0.5f * cosf(2 * M_PI * (i + 0.5f) / 36)) / 9;
                cs[k][i] = w * cosf(2 * M_PI * (k + 0.5f) * i / 36);
                sn[k][i] = w * sinf(2 * M_PI * (k + 0.5f) * i / 36);
            }
        for (int b = 1; b <= BARS; b++) {
            edge[b] = (int)powf(420, (float)b / BARS);
            if (edge[b] <= edge[b - 1]) edge[b] = edge[b - 1] + 1;
        }
        ready = 1;
    }
    if (n > 36) n = 36;
    for (int sb = 0; sb < 32; sb++) {
        float x[36], sum = 0;
        for (int i = 0; i < n; i++) {
            x[i] = f->sbsample[0][i][sb] * (1.0f / MAD_F_ONE);
            sum += x[i] * x[i];
        }
        for (int k = 0; k < 18; k++) {
            float re = 0, im = 0;
            if (sb >= 4) { line[sb * 18 + k] = sum / n / 9; continue; }
            for (int i = 0; i < n; i++) { re += x[i] * cs[k][i]; im += x[i] * sn[k][i]; }
            line[sb * 18 + (sb & 1 ? 17 - k : k)] = re * re + im * im;   /* odd bands are mirrored */
        }
    }
    for (int b = 0; b < BARS; b++) {
        float p = 1e-9f;
        for (int i = edge[b]; i < edge[b + 1]; i++) p += line[i];
        /* treble is always quieter, lift it a bit so the right side moves too */
        float v = (10 * log10f(p) + 52 + b * 0.5f) / 50;
        level[b] = v < 0 ? 0 : v > 1 ? 1 : v;
    }
}

void player_bars(float *out) {
    for (int b = 0; b < BARS; b++) out[b] = state == PLAYING ? level[b] : 0;
}

void player_begin(void) {
    ASND_Init();
    ASND_Pause(0);
    MP3Player_Init();
}

int player_ms(void) {
    return state == PLAYING ? base + (int)ticks_to_millisecs(gettime() - t0) : base;
}

static void halt(void) {
    net_stream_cancel();
    quit = 1;
    if (state == PAUSED) { MP3Player_Volume(0); ASND_Pause(0); }
    MP3Player_Stop();
    if (sock >= 0) net_close(sock);
    sock = -1;
    for (int b = 0; b < BARS; b++) level[b] = 0;
}

void player_stop(void) { halt(); state = STOPPED; base = 0; }

static void start(int i, int ms) {
    halt();
    state = STOPPED;
    base = 0;
    if (i < 0 || i >= qlen) return;
    qpos = i;
    now = queue[i];
    base = ms / 1000 * 1000;
    status[0] = 0;
    state = LOADING;
    net_stream(now.id, ms / 1000);
}

static void skip(int automatic) {
    if (!qlen) return;
    int i = qpos + 1;
    if (automatic && repeat == 2) i = qpos;
    else if (shuffle && qlen > 1) i = (qpos + 1 + rand() % (qlen - 1)) % qlen;
    else if (i >= qlen && repeat) i = 0;
    last = qpos;
    retried = 0;
    if (i >= qlen) player_stop();
    else start(i, 0);
}

void player_next(void) { skip(0); }

void player_prev(void) {
    if (!qlen) return;
    retried = 0;
    if (player_ms() > 3000) start(qpos, 0);
    else start(shuffle ? last : qpos > 0 ? qpos - 1 : 0, 0);
}

void player_update(void) {
    if (state == LOADING && net_stream_done(&in)) {
        if (in.err[0]) {
            state = STOPPED;
            base = 0;
            snprintf(status, sizeof status, "%s", in.err);
            return;
        }
        sock = in.sock;
        quit = 0;
        MP3Player_PlayFile(NULL, reader, analyse);
        MP3Player_Volume(volume);
        t0 = gettime();
        state = PLAYING;
    }
    if (state == PLAYING && ticks_to_millisecs(gettime() - t0) > 2000 && !MP3Player_IsPlaying()) {
        int ms = player_ms();
        if (!now.dur || ms >= (now.dur - 10) * 1000) skip(1);
        else if (!retried) { retried = 1; start(qpos, ms); }    /* wi-fi hiccup, pick it up again */
        else { player_stop(); strcpy(status, "Stream fell off a cliff. Wheee!"); }
    }
}

void player_queue(const Item *items, int n, int at) {
    Item *q = malloc(n * sizeof(Item));
    if (!q) { strcpy(status, "Out of memory. Too much music!"); return; }
    memcpy(q, items, n * sizeof(Item));
    free(queue);
    queue = q;
    qlen = n;
    last = at;
    retried = 0;
    start(at, 0);
}

void player_toggle(void) {
    if (state == PLAYING) {
        base = player_ms();
        state = PAUSED;
        ASND_Pause(1);
    } else if (state == PAUSED) {
        ASND_Pause(0);
        t0 = gettime();
        state = PLAYING;
        retried = 0;
    } else if (state == STOPPED && qlen) start(qpos, 0);
}

void player_seek(int seconds) {
    if (state == STOPPED) return;
    int p = player_ms() + seconds * 1000;
    if (now.dur && p > (now.dur - 5) * 1000) p = (now.dur - 5) * 1000;
    start(qpos, p < 0 ? 0 : p);
}

void player_volume(int change) {
    volume += change;
    volume = volume > 255 ? 255 : volume < 0 ? 0 : volume;
    MP3Player_Volume(volume);
}
