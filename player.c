#include <gccore.h>
#include <network.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "player.h"

Item *queue, now;
int qlen, qpos, state, shuffle, repeat, volume = 200;
char status[96];
int status_good;

static int next_up;                         /* songs right after this one that go first, even on shuffle */
static int last, base, sock = -1, retried;  /* base = where in the song (ms) the stream starts */
static int heard, heard_at, told, counted;  /* for scrobbling, heard = ms really listened to */
static StreamResult in;                     /* headers plus the first bit of the song */
static volatile int quit;

static s32 reader(void *out, s32 size) {
    if (in.off < in.len) {
        int n = in.len - in.off < size ? in.len - in.off : size;
        memcpy(out, in.data + in.off, n);
        in.off += n;
        return n;
    }
    return net_read_wait(sock, out, size, 15000, &quit);
}

void player_bars(float *out) {
    if (state == PLAYING) audio_bars(out);
    else memset(out, 0, BARS * sizeof(float));
}

void player_begin(void) { audio_begin(); }

int player_ms(void) {
    return state == PLAYING || state == PAUSED ? base + audio_ms() : base;
}

static void halt(void) {
    net_stream_cancel();
    quit = 1;
    audio_stop();
    if (sock >= 0) net_close(sock);
    sock = -1;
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

/* a new listen, start() alone is also used to seek or to pick up a lost stream */
static void play(int i) {
    retried = heard = told = counted = 0;
    start(i, 0);
}

static void skip(int automatic) {
    if (!qlen) return;
    int i = qpos + 1;
    if (automatic && repeat == 2) i = qpos;
    else if (next_up > 0) next_up--;
    else if (shuffle && qlen > 1) i = (qpos + 1 + rand() % (qlen - 1)) % qlen;
    else if (i >= qlen && repeat) i = 0;
    last = qpos;
    if (i >= qlen) player_stop();
    else play(i);
}

void player_next(void) { skip(0); }

void player_prev(void) {
    if (!qlen) return;
    if (player_ms() > 3000) play(qpos);
    else play(shuffle ? last : qpos > 0 ? qpos - 1 : 0);
}

/* same rules as last.fm: a play counts after half the song or 4 minutes,
   and only time that was really listened to, seeking doesn't help */
static void scrobble(void) {
    int at = audio_ms(), need = now.dur * 500;
    heard += at - heard_at;
    heard_at = at;
    if (!told && at > 0) { net_scrobble(now.id, 0); told = 1; }
    if (need > 240000) need = 240000;
    if (!counted && now.dur > 30 && heard >= need) { net_scrobble(now.id, 1); counted = 1; }
}

void player_update(void) {
    if (state == LOADING && net_stream_done(&in)) {
        if (in.err[0]) {
            state = STOPPED;
            base = 0;
            snprintf(status, sizeof status, "%s", in.err);
            status_good = 0;
            return;
        }
        sock = in.sock;
        quit = 0;
        audio_volume(volume);
        audio_play(reader);
        heard_at = 0;
        state = PLAYING;
    }
    if (state == PLAYING) scrobble();
    if (state == PLAYING && audio_finished()) {
        int ms = player_ms();
        if (!now.dur || ms >= (now.dur - 10) * 1000) skip(1);
        else if (!retried) { retried = 1; start(qpos, ms); }    /* wi-fi hiccup, pick it up again */
        else { player_stop(); strcpy(status, "Stream fell off a cliff. Wheee!"); status_good = 0; }
    }
}

void player_queue(const Item *items, int n, int at) {
    Item *q = malloc(n * sizeof(Item));
    if (!q) { strcpy(status, "Out of memory. Too much music!"); status_good = 0; return; }
    memcpy(q, items, n * sizeof(Item));
    free(queue);
    queue = q;
    qlen = n;
    last = at;
    next_up = 0;
    play(at);
}

void player_add(const Item *items, int n, int next) {
    if (!n) return;
    Item *q = realloc(queue, (qlen + n) * sizeof(Item));
    if (!q) { strcpy(status, "Out of memory. Too much music!"); status_good = 0; return; }
    int at = next && qlen ? qpos + 1 : qlen, first = !qlen;
    queue = q;
    memmove(q + at + n, q + at, (qlen - at) * sizeof(Item));
    memcpy(q + at, items, n * sizeof(Item));
    qlen += n;
    if (last >= at && !first) last += n;
    if (next && !first) next_up += n;
    if (first) play(0);
}

void player_remove(int i) {
    if (i < 0 || i >= qlen) return;
    qlen--;
    memmove(queue + i, queue + i + 1, (qlen - i) * sizeof(Item));
    if (last > i) last--;
    if (last >= qlen) last = qlen ? qlen - 1 : 0;
    if (i > qpos && i <= qpos + next_up) next_up--;
    if (i < qpos) qpos--;
    else if (i == qpos) {
        int was = state;
        if (qpos >= qlen) { player_stop(); qpos = 0; if (qlen) now = queue[0]; }
        else if (was == STOPPED) now = queue[qpos];
        else play(qpos);
    }
}

void player_jump(int i) {
    if (i < 0 || i >= qlen) return;
    last = qpos;
    next_up = 0;
    play(i);
}

void player_toggle(void) {
    if (state == PLAYING) {
        state = PAUSED;
        audio_pause(1);
    } else if (state == PAUSED) {
        audio_pause(0);
        state = PLAYING;
        retried = 0;
    } else if (state == STOPPED && qlen) play(qpos);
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
    audio_volume(volume);
}
