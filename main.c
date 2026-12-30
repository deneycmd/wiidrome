#include <gccore.h>
#include <wiiuse/wpad.h>
#include <fat.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "cover.h"
#include "gfx.h"
#include "library.h"
#include "login.h"
#include "net.h"
#include "player.h"
#include "theme.h"
#include "saver.h"
#include "clock.h"
#include "options.h"

int screen;
static Account acct, trying;
static int logged_in, connecting;

static void connect(const Account *a) {
    trying = *a;
    connecting = 1;
    status[0] = 0;
    net_account(a);
    net_list("ping", "", 0);
}

static void got_login(void) {
    ListResult r;
    if (!net_list_done(&r)) return;
    free(r.items);
    connecting = 0;
    if (r.err[0]) {
        snprintf(status, sizeof status, "%s", r.err);
        status_good = 0;
        if (logged_in) net_account(&acct);
        if (screen != LOGIN) { login_open(&trying); screen = LOGIN; }
        return;
    }
    /* the old queue means nothing on another server */
    if (logged_in && (strcmp(acct.host, trying.host) || acct.port != trying.port)) { player_stop(); qlen = 0; }
    logged_in = 1;
    acct = trying;
    if (screen == LOGIN) lib_reset();
    screen = LIBRARY;
    if (!login_save(&acct)) { strcpy(status, "Couldn't save the login, is the SD card locked?"); status_good = 0; }
}

static void go_back(void) {
    if (connecting) { net_list_cancel(); connecting = 0; login_open(&trying); screen = LOGIN; }
    else if (!lib_back()) { status[0] = 0; login_open(&acct); screen = LOGIN; }
}

/* the art of the current song, NULL until it has arrived */
static int cover_new;       /* nobody has drawn these pixels yet */
static const void *get_cover(void) {
    static char cover_of[64];
    static const void *cover;
    const char *id = !qlen ? "" : now.album_id[0] ? now.album_id : now.id;
    if (strcmp(id, cover_of)) {
        strcpy(cover_of, id);
        cover = NULL;
        if (id[0]) net_cover(id);
    }
    const void *c2 = net_cover_done();
    if (c2) { cover = c2; cover_new = 1; }
    return cover;
}

static void draw_saver(void) {
    float bars[BARS];
    const void *cover = get_cover();
    player_bars(bars);
    saver_draw(cover, cover_new, bars, qlen ? now.name : "Silence. Deafening.", qlen ? now.by : "");
    if (cover && (saver_which == 0 || saver_which == 7)) cover_new = 0;
}

/* 1 while the screensaver is up, and eats the buttons that woke it */
static int screensaver(u32 *k, u32 *held) {
    static int idle, asleep, swallow;
    static float px, py;
    WPADData *d = WPAD_Data(0);
    int stirred = *k || *held;
    if (d && d->ir.valid && (fabsf(d->ir.x - px) > 30 || fabsf(d->ir.y - py) > 30)) px = d->ir.x, py = d->ir.y, stirred = 1;
    if (saver_preview) { saver_preview = 0; asleep = swallow = 1; idle = 0; }
    if (swallow) {          /* wait for the button that did it to be let go */
        if (!*held) swallow = 0;
        *k = *held = 0;
        return asleep;
    }
    if (stirred || connecting) {
        idle = 0;
        if (asleep) { asleep = 0; swallow = *held != 0; *k = *held = 0; }
    } else if (saver_frames() && ++idle >= saver_frames()) asleep = 1;
    return asleep;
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

    /* the cover sits top right, everything next to it gets a bit narrower */
    int wide = 40, name_max = 51;
    const void *cover = get_cover();
    if (cover) { wide = 32; name_max = 31; fill *= 0.8f; }

    /* the # columns slide up from behind the rule, so draw them first */
    player_bars(want);
    for (int c = 0; c < BARS; c++) {
        show[c] += (want[c] - show[c]) * (want[c] > show[c] ? 0.5f : 0.12f);
        float up = show[c] * 6 * 16;
        for (int i = 0; i * 16 < up; i++)
            text(COL_X(4 + c * 2), ROW_Y(21) - up + i * 16, theme->playing, "#", 1);
    }
    rect(0, ROW_Y(21), 640, 480 - ROW_Y(21), theme->bg);

    for (int i = 5; i < 21; i++) line(i, theme->text, "");
    const char *name = qlen ? now.name : "Silence. Deafening.";
    snprintf(t, sizeof t, "        ( %c )   %.*s", state == PLAYING ? "|/-\\"[ms / 150 & 3] : 'o', fits(name, name_max), name);
    line(7, theme->text, t);
    if (qlen && now.by[0]) {
        snprintf(t, sizeof t, "                %.*s", fits(now.by, name_max + 1), now.by);
        line(8, theme->text, t);
    }
    snprintf(t, sizeof t, "  %2d:%02d [%*s] %2d:%02d", e / 60, e % 60, wide, "", d / 60, d % 60);
    line(9, theme->text, t);
    float x = COL_X(4) + 9 * 8;
    float o = fill > wide - 1 ? wide - 1 : fill;
    for (int i = 0; i < wide; i++) text(x + i * 8, ROW_Y(9), theme->text, i < o ? "=" : "-", 1);
    rect(x + o * 8, ROW_Y(9), 8, 16, theme->bg);
    text(x + o * 8, ROW_Y(9), theme->text, "O", 1);
    snprintf(t, sizeof t, "  %s    Track %d of %d", st[state], qlen ? qpos + 1 : 0, qlen);
    line(11, theme->text, t);
    snprintf(t, sizeof t, "  Shuffle: %-3s   Repeat: %-3s", shuffle ? "on" : "off", rep[repeat]);
    line(12, theme->text, t);
    if (cover) { picture(COL_X(54), ROW_Y(5) + 4, COVER, cover, cover_new); cover_new = 0; }
}

static void draw(void) {
    static const char *st[] = {"[] STOPPED", ".. LOADING", "|> PLAYING", "|| PAUSED"};
    char t[256];
    const char *song = qlen ? now.name : "-";
    if (screen == PLAYER) draw_player();
    else lib_draw();
    rule(2);
    line(3, theme->accent, "~*~  W I I D R O M E  ~*~");
    /* the title stops short of the clock */
    const char *title = screen == PLAYER ? "NOW PLAYING" : lib_title();
    int room = clock_left() - 32;
    snprintf(t, sizeof t, "%.*s", fits(title, room > 68 - 27 ? 68 - 27 : room), title);
    text(COL_X(31), ROW_Y(3), theme->accent, t, 41);
    rule(4);
    rule(21);
    snprintf(t, sizeof t, "%s %.*s   vol %d%%", st[state], fits(song, 40), song, volume * 100 / 255);
    line(22, theme->playing, t);
    line(23, theme->text, screen == PLAYER ? "A pause   < > prev/next   up/down seek 15s   1 shuffle   2 repeat"
                    : lib_typing() ? "A type   B delete   1 shift   2 cancel"
                    : !lib_home() ? "A open/play   B back   < > page   1 pause   2 player   hold A more"
                            : "A open/play   B account   < > page   1 pause   2 player");
    line(24, theme->text, lib_typing() && screen == LIBRARY ? "HOME quit" : screen == PLAYER ? "+/- volume   both +/- stop   B library   HOME quit   hold A more"
                                     : "+/- volume   both +/- stop   B leaves player   HOME quit");
    if (net_list_busy()) line(25, theme->accent, "Rummaging through the crates...");
    else line(25, status_good ? theme->accent : theme->error, status);
    rule(26);
}

static void input_player(u32 k) {
    if (k & WPAD_BUTTON_B) screen = LIBRARY;
    if (k & WPAD_BUTTON_LEFT) player_prev();
    if (k & WPAD_BUTTON_RIGHT) player_next();
    if (k & WPAD_BUTTON_UP) player_seek(15);
    if (k & WPAD_BUTTON_DOWN) player_seek(-15);
    if (k & WPAD_BUTTON_1) shuffle = !shuffle;
    if (k & WPAD_BUTTON_2) repeat = (repeat + 1) % 3;
}

static void input_library(u32 k, u32 nav) {
    lib_move(nav);
    if (k & WPAD_BUTTON_1) player_toggle();
    if (k & WPAD_BUTTON_2) screen = PLAYER;
    if (k & WPAD_BUTTON_B) go_back();
}

/* A does its thing when let go, holding it opens the menu instead */
static void input_a(u32 k, u32 held) {
    static int since = -1;
    if (k & WPAD_BUTTON_A) since = 0;
    if (since < 0) return;
    if (!(held & WPAD_BUTTON_A)) {
        since = -1;
        if (screen == PLAYER) player_toggle();
        else if (!connecting) lib_open();
    } else if (++since > 24) {
        since = -1;
        if (screen == PLAYER) lib_more_playing();
        else lib_more();
    }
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
    theme_load();
    saver_load();
    options_load();

    screen = LIBRARY;
    lib_reset();
    if (login_read(&acct)) connect(&acct);
    else { login_open(&acct); screen = LOGIN; }

    int hold = 0;
    while (1) {
        WPAD_ScanPads();
        u32 k = WPAD_ButtonsDown(0), held = WPAD_ButtonsHeld(0), nav = k;
        int asleep = screensaver(&k, &held);
        if (asleep) nav = 0;
        else nav = k;
        if (k & WPAD_BUTTON_HOME) break;
        /* holding a direction (or B while typing) repeats */
        u32 again = held & (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT | WPAD_BUTTON_B);
        hold = again ? hold + 1 : 0;
        if (hold > 22 && hold % 4 == 0) nav |= again;

        if (asleep) ;
        else if (screen == LOGIN) {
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
        } else if (screen == LIBRARY && lib_typing()) {
            WPADData *d = WPAD_Data(0);
            lib_type(k, nav, d ? &d->ir : NULL);
        } else {
            u32 pm = WPAD_BUTTON_PLUS | WPAD_BUTTON_MINUS;
            if ((k & pm) && (held & pm) == pm) player_stop();
            else if (k & pm) player_volume(k & WPAD_BUTTON_PLUS ? 25 : -25);
            if (screen == PLAYER) input_player(k);
            else input_library(k, nav);
            input_a(k, held);
        }
        if (connecting) got_login();
        else lib_update();
        player_update();

        gfx_frame();
        if (asleep) draw_saver();
        else if (screen == LOGIN) login_draw(status, connecting, logged_in);
        else draw();
        if (!asleep) clock_draw();
        gfx_show();
    }
    player_stop();
    audio_end();
    return 0;
}
