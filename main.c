#include <gccore.h>
#include <wiiuse/wpad.h>
#include <fat.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "login.h"
#include "net.h"
#include "player.h"

#define ROWS 16
enum { LOGIN, LIBRARY, PLAYER };

/* one cached list per level, so going back needs no network */
static Item *lists[3];
static int count[3], sel[3], level, mix, screen;
static Account acct, trying;
static int logged_in, connecting;

static void ask(int lv, const char *method, const char *id) {
    status[0] = 0;
    net_list(lv, method, id);
}

static void connect(const Account *a) {
    trying = *a;
    connecting = 1;
    net_account(a);
    ask(0, "getArtists", NULL);
}

static void got_list(void) {
    ListResult r;
    if (!net_list_done(&r)) return;
    if (r.err[0]) {
        snprintf(status, sizeof status, "%s", r.err);
        if (connecting) {
            connecting = 0;
            if (logged_in) net_account(&acct);
            if (screen != LOGIN) { login_open(&trying); screen = LOGIN; }
        }
        return;
    }
    free(lists[r.level]);
    lists[r.level] = r.items;
    count[r.level] = r.count;
    sel[r.level] = 0;
    level = r.level;
    if (connecting) {
        connecting = 0;
        /* the old queue means nothing on another server */
        if (logged_in && (strcmp(acct.host, trying.host) || acct.port != trying.port)) { player_stop(); qlen = 0; }
        logged_in = 1;
        acct = trying;
        screen = LIBRARY;
        if (!login_save(&acct)) strcpy(status, "Couldn't save the login, is the SD card locked?");
    }
    if (level == 2 && mix && count[2]) { player_queue(lists[2], count[2], 0); screen = PLAYER; }
}

static void open_item(void) {
    int at = sel[level];
    if (!count[level]) return;
    if (level == 0 && at == 0) { mix = 1; ask(2, "getRandomSongs", NULL); }
    else if (level == 0) ask(1, "getArtist", lists[0][at].id);
    else if (level == 1) { mix = 0; ask(2, "getAlbum", lists[1][at].id); }
    else { player_queue(lists[2], count[2], at); screen = PLAYER; }
}

static void go_back(void) {
    if (net_list_busy()) {
        net_list_cancel();
        if (connecting) { connecting = 0; login_open(&trying); screen = LOGIN; }
        return;
    }
    if (level == 0) { status[0] = 0; login_open(&acct); screen = LOGIN; return; }
    level = level == 2 && !mix ? 1 : 0;
}

/* spinning record, gliding progress bar and an equalizer that follows the real sound */
static void draw_player(void) {
    static const char *rep[] = {"off", "all", "one"};
    static const char *st[] = {"[] STOPPED", ".. LOADING", "|> PLAYING", "|| PAUSED"};
    static float show[BARS];
    float want[BARS];
    char t[256];
    int ms = player_ms(), e = ms / 1000, d = now.dur;
    float fill = d ? ms / 1000.0f / d * 40 : 0;
    if (fill > 40) fill = 40;

    /* the # columns slide up from behind the rule, so draw them first */
    player_bars(want);
    for (int c = 0; c < BARS; c++) {
        show[c] += (want[c] - show[c]) * (want[c] > show[c] ? 0.5f : 0.12f);
        float up = show[c] * 6 * 16;
        for (int i = 0; i * 16 < up; i++)
            text(COL_X(4 + c * 2), ROW_Y(21) - up + i * 16, GREEN, "#", 1);
    }
    rect(0, ROW_Y(21), 640, 480 - ROW_Y(21), BLACK);

    for (int i = 0; i < ROWS; i++) line(5 + i, WHITE, "");
    snprintf(t, sizeof t, "        ( %c )   %s", state == PLAYING ? "|/-\\"[ms / 150 & 3] : 'o', qlen ? now.name : "Silence. Deafening.");
    line(7, WHITE, t);
    snprintf(t, sizeof t, "  %2d:%02d [%40s] %2d:%02d", e / 60, e % 60, "", d / 60, d % 60);
    line(9, WHITE, t);
    float x = COL_X(4) + 9 * 8;
    float o = fill > 39 ? 39 : fill;
    for (int i = 0; i < 40; i++) text(x + i * 8, ROW_Y(9), WHITE, i < o ? "=" : "-", 1);
    rect(x + o * 8, ROW_Y(9), 8, 16, BLACK);
    text(x + o * 8, ROW_Y(9), WHITE, "O", 1);
    snprintf(t, sizeof t, "  %s    Track %d of %d", st[state], qlen ? qpos + 1 : 0, qlen);
    line(11, WHITE, t);
    snprintf(t, sizeof t, "  Shuffle: %-3s   Repeat: %-3s", shuffle ? "on" : "off", rep[repeat]);
    line(12, WHITE, t);
}

static void draw_list(void) {
    int n = count[level], at = sel[level], top = at - at % ROWS;
    char t[160];
    for (int i = 0; i < ROWS; i++) {
        if (top + i >= n) { line(5 + i, WHITE, ""); continue; }
        snprintf(t, sizeof t, "%s %s", top + i == at ? ">>" : "  ", lists[level][top + i].name);
        if (top + i == at) picked(5 + i, t);
        else line(5 + i, WHITE, t);
    }
}

static void draw(void) {
    static const char *title[] = {"ARTISTS", "ALBUMS", "SONGS"};
    static const char *st[] = {"[] STOPPED", ".. LOADING", "|> PLAYING", "|| PAUSED"};
    char t[256];
    const char *song = qlen ? now.name : "-";
    if (screen == PLAYER) draw_player();
    else draw_list();
    rule(2);
    snprintf(t, sizeof t, "~*~  W I I D R O M E  ~*~     %s", screen == PLAYER ? "NOW PLAYING" : title[level]);
    line(3, YELLOW, t);
    rule(4);
    rule(21);
    snprintf(t, sizeof t, "%s %.*s   vol %d%%", st[state], fits(song, 40), song, volume * 100 / 255);
    line(22, GREEN, t);
    line(23, WHITE, screen == PLAYER ? "A pause   < > prev/next   up/down seek 15s   1 shuffle   2 repeat"
                    : level ? "A open/play   B back   < > page   1 pause   2 player"
                            : "A open/play   B account   < > page   1 pause   2 player");
    line(24, WHITE, "+/- volume   both +/- stop   B leaves player   HOME quit");
    if (net_list_busy()) line(25, YELLOW, "Rummaging through the crates...");
    else line(25, RED, status);
    rule(26);
}

static void input_player(u32 k) {
    if (k & WPAD_BUTTON_A) player_toggle();
    if (k & WPAD_BUTTON_B) screen = LIBRARY;
    if (k & WPAD_BUTTON_LEFT) player_prev();
    if (k & WPAD_BUTTON_RIGHT) player_next();
    if (k & WPAD_BUTTON_UP) player_seek(15);
    if (k & WPAD_BUTTON_DOWN) player_seek(-15);
    if (k & WPAD_BUTTON_1) shuffle = !shuffle;
    if (k & WPAD_BUTTON_2) repeat = (repeat + 1) % 3;
}

static void input_library(u32 k, u32 nav) {
    int n = count[level], *at = &sel[level];
    if (n) {
        if (nav & WPAD_BUTTON_UP) *at = (*at + n - 1) % n;
        if (nav & WPAD_BUTTON_DOWN) *at = (*at + 1) % n;
        if (nav & WPAD_BUTTON_LEFT) *at = *at > ROWS ? *at - ROWS : 0;
        if (nav & WPAD_BUTTON_RIGHT) *at = *at + ROWS < n ? *at + ROWS : n - 1;
    }
    if (k & WPAD_BUTTON_1) player_toggle();
    if (k & WPAD_BUTTON_2) screen = PLAYER;
    if (k & WPAD_BUTTON_B) go_back();
    else if (k & WPAD_BUTTON_A) open_item();
}

int main(void) {
    gfx_begin();
    WPAD_Init();
    WPAD_SetDataFormat(0, WPAD_FMT_BTNS_ACC_IR);
    WPAD_SetVRes(0, 640, 480);
    srand((unsigned)gettime());
    player_begin();
    net_begin();
    fatInitDefault();

    screen = LIBRARY;
    if (login_read(&acct)) connect(&acct);
    else { login_open(&acct); screen = LOGIN; }

    int hold = 0;
    while (1) {
        WPAD_ScanPads();
        u32 k = WPAD_ButtonsDown(0), held = WPAD_ButtonsHeld(0), nav = k;
        if (k & WPAD_BUTTON_HOME) break;
        /* holding a direction (or B while typing) repeats */
        u32 again = held & (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT | WPAD_BUTTON_B);
        hold = again ? hold + 1 : 0;
        if (hold > 22 && hold % 4 == 0) nav |= again;

        if (screen == LOGIN) {
            WPADData *d = WPAD_Data(0);
            Account a;
            if ((k & WPAD_BUTTON_2) && logged_in) {
                net_list_cancel();
                connecting = 0;
                net_account(&acct);
                screen = LIBRARY;
            } else if (connecting) {
                if (k & WPAD_BUTTON_B) { net_list_cancel(); connecting = 0; if (logged_in) net_account(&acct); }
            } else if (login_input(k, nav, d ? &d->ir : NULL, &a)) connect(&a);
        } else {
            u32 pm = WPAD_BUTTON_PLUS | WPAD_BUTTON_MINUS;
            if ((k & pm) && (held & pm) == pm) player_stop();
            else if (k & pm) player_volume(k & WPAD_BUTTON_PLUS ? 25 : -25);
            if (screen == PLAYER) input_player(k);
            else input_library(k, nav);
        }
        got_list();
        player_update();

        gfx_frame();
        if (screen == LOGIN) login_draw(status, connecting, logged_in);
        else draw();
        gfx_show();
    }
    player_stop();
    audio_end();
    return 0;
}
