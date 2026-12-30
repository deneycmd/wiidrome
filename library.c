#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "keyboard.h"
#include "library.h"
#include "net.h"
#include "player.h"
#include "theme.h"
#include "saver.h"
#include "options.h"

#define ROWS 16
#define STEP 500                /* albums and songs come in parts of this many */
#define DEEP 16
#define EXTRA 460

typedef struct {
    char title[80];
    Item *items;
    int count, sel;
    char method[24], extra[EXTRA];  /* how to get more of it */
    int want, more, got;
    char playlist[64];              /* set when these are the songs of a playlist */
    int queue, plain, picking, from_player;
    Item about;                     /* what a menu or lyrics page belongs to */
    int about_at;
} Page;

static Page pages[DEEP];
static int top;

/* what to do with the list we are waiting for */
enum { SHOW, MORE, SHOW_PLAY, PLAY, SHUFFLE, NEXT, ADD };
static struct { int what, at; Page page; } job;     /* at = which page wanted more */

enum { NOT, SEARCH, NEW_LIST };
static int typing;
static char typed[64];
static Item adding;             /* the song that goes into a new playlist */

/* ---- pages ---- */

static Item *items(Page *p) { return p->queue ? queue : p->items; }
static int count(Page *p) { return p->queue ? qlen : p->count; }
static Page *page(void) { return &pages[top]; }

static void pop(void) {
    free(pages[top].items);
    memset(&pages[top], 0, sizeof(Page));
    if (top) top--;
}

static void push(const Page *p) {
    if (top == DEEP - 1) {      /* very deep, forget the oldest one after the home menu */
        free(pages[1].items);
        memmove(&pages[1], &pages[2], (DEEP - 2) * sizeof(Page));
        top--;
    }
    pages[++top] = *p;
}

static void add_row(Page *p, const char *id, const char *name) {
    Item *t = realloc(p->items, (p->count + 1) * sizeof(Item));
    if (!t) return;
    p->items = t;
    t += p->count++;
    memset(t, 0, sizeof *t);
    snprintf(t->id, sizeof t->id, "%s", id);
    snprintf(t->name, sizeof t->name, "%s", name);
}

void lib_reset(void) {
    net_list_cancel();
    while (top) pop();
    pop();
    typing = NOT;
    Page *p = &pages[0];
    strcpy(p->title, "HOME");
    add_row(p, "random", "* Surprise me! (random mix) *");
    add_row(p, "search", "Search");
    add_row(p, "starred", "Favourites");
    add_row(p, "playlists", "Playlists");
    add_row(p, "newest", "Recently added");
    add_row(p, "recent", "Recently played");
    add_row(p, "frequent", "Most played");
    add_row(p, "artists", "Artists");
    add_row(p, "albums", "Albums");
    add_row(p, "songs", "Songs");
    add_row(p, "genres", "Genres");
    add_row(p, "decades", "Decades");
    add_row(p, "queue", "Queue");
    add_row(p, "settings", "Settings");
}

/* ---- asking the server ---- */

static Page new_page(const char *title, const char *method, int want) {
    Page p;
    memset(&p, 0, sizeof p);
    int n = 0;
    for (int i = 0; title[i] && i < (int)sizeof p.title - 4; ) {    /* never cut a letter in half */
        for (i++; (title[i] & 0xC0) == 0x80; i++);
        n = i;
    }
    memcpy(p.title, title, n);
    snprintf(p.method, sizeof p.method, "%s", method);
    p.want = want;
    return p;
}

static void ask(int what, const Page *p) {
    status[0] = 0;
    job.what = what;
    job.page = *p;
    net_list(p->method, p->extra, p->want);
}

/* lists that come in parts */
static void ask_part(int what, Page *p) {
    char extra[EXTRA + 60];
    int songs = !strcmp(p->method, "search3");
    status[0] = 0;
    job.what = what;
    job.at = top;
    job.page = *p;
    snprintf(extra, sizeof extra, songs ? "%s&songCount=%d&songOffset=%d" : !strcmp(p->method, "getSongsByGenre") ?
             "%s&count=%d&offset=%d" : "%s&size=%d&offset=%d", p->extra, STEP, p->got);
    net_list(p->method, extra, p->want);
}

static void ask_albums(const char *title, const char *extra) {
    Page p = new_page(title, "getAlbumList2", ALBUM);
    snprintf(p.extra, sizeof p.extra, "%s", extra);
    p.more = 1;
    ask_part(SHOW, &p);
}

static void ask_id(int what, const char *title, const char *method, const char *id, int want) {
    Page p = new_page(title, method, want);
    net_arg(p.extra, sizeof p.extra, "id", id);
    p.plain = want == ALBUM || !strcmp(method, "getAlbum");
    if (!strcmp(method, "getPlaylist")) snprintf(p.playlist, sizeof p.playlist, "%s", id);
    /* only the first page after the player goes back to it */
    p.from_player = page()->about.kind && !page()->want && page()->from_player;
    ask(what, &p);
}

static void ask_random(int what, const char *title, const char *genre) {
    Page p = new_page(title, "getRandomSongs", SONG);
    strcpy(p.extra, "&size=50");
    if (genre) net_arg(p.extra, sizeof p.extra, "genre", genre);
    ask(what, &p);
}

static void mix_up(Item *t, int n) {
    for (int i = n - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        Item x = t[i];
        t[i] = t[j];
        t[j] = x;
    }
}

void lib_update(void) {
    ListResult r;
    char msg[96];
    int t = net_told(msg, sizeof msg);
    if (t) { strcpy(status, msg); status_good = t > 0; }

    /* get the next part before the user reaches the end */
    Page *p = page();
    if (p->more && !typing && p->sel > p->count - 100 && !net_list_busy() && !status[0]) ask_part(MORE, p);

    if (!net_list_done(&r)) return;
    if (r.err[0]) { snprintf(status, sizeof status, "%s", r.err); status_good = 0; return; }
    p = &job.page;
    if (job.what == MORE) {
        p = &pages[job.at];     /* a menu may be open on top of it by now */
        Item *all = realloc(p->items, (p->count + r.count + 1) * sizeof(Item));
        if (all) {
            memcpy(all + p->count, r.items, r.count * sizeof(Item));
            p->items = all;
            p->count += r.count;
            p->got += r.count;
        }
        p->more = all && r.count >= STEP;
        free(r.items);
        return;
    }
    if (!r.count && !p->picking) {
        free(r.items);
        strcpy(status, p->want == LYRIC ? "No lyrics for this one. Just hum along." : "Nothing here yet.");
        status_good = 0;
        return;
    }
    if (job.what == SHOW || job.what == SHOW_PLAY) {
        if (p->picking) {
            Item *all = realloc(r.items, (r.count + 1) * sizeof(Item));
            if (!all) { free(r.items); return; }
            memmove(all + 1, all, r.count * sizeof(Item));
            memset(all, 0, sizeof(Item));
            strcpy(all[0].id, "new");
            strcpy(all[0].name, "+ New playlist");
            r.items = all;
            r.count++;
        }
        p->items = r.items;
        p->count = p->got = r.count;
        p->more = p->more && r.count >= STEP;
        push(p);
        if (r.online) { strcpy(status, "Lyrics from lrc.red"); status_good = 1; }
        if (job.what == SHOW_PLAY) { player_queue(r.items, r.count, 0); screen = PLAYER; }
        else if (p->from_player && screen == PLAYER) screen = LIBRARY;
        return;
    }
    if (job.what == SHUFFLE) mix_up(r.items, r.count);
    if (job.what == PLAY || job.what == SHUFFLE) { player_queue(r.items, r.count, 0); screen = PLAYER; }
    else {
        player_add(r.items, r.count, job.what == NEXT);
        snprintf(status, sizeof status, "%d songs %s.", r.count, job.what == NEXT ? "play next" : "added to the queue");
        status_good = 1;
    }
    free(r.items);
}

/* ---- the menu of an item ---- */

static void open_menu(const Item *it, int at, int from_player) {
    Page p = new_page(it->name, "", 0), *here = page();
    p.about = *it;
    p.about_at = at;
    p.from_player = from_player;
    if (!from_player) strcpy(p.playlist, here->playlist);
    if (it->kind & (ALBUM | PLAYLIST)) { add_row(&p, "play", "Play"); }
    if (it->kind & (ALBUM | PLAYLIST | GENRE)) add_row(&p, "shuffle", "Shuffle");
    if (it->kind == GENRE) add_row(&p, "songs", "All songs");
    if (it->kind == ARTIST) add_row(&p, "top", "Top songs");
    if (it->kind & (SONG | ALBUM | PLAYLIST) && !from_player) {
        add_row(&p, "next", "Play next");
        add_row(&p, "add", "Add to queue");
    }
    if (it->kind & (SONG | ALBUM | ARTIST)) add_row(&p, "star", it->starred ? "Remove from favourites" : "Add to favourites");
    if (it->kind == SONG) {
        add_row(&p, "pick", "Add to playlist");
        add_row(&p, "lyrics", "Lyrics");
        if (it->album_id[0]) add_row(&p, "album", "Go to album");
    }
    if (it->kind & (SONG | ALBUM) && it->artist_id[0]) add_row(&p, "artist", "Go to artist");
    if (it->kind & (SONG | ARTIST)) add_row(&p, "like", "More like this");
    if (from_player) add_row(&p, "queue", "Queue");
    else if (here->queue) add_row(&p, "unqueue", "Remove from queue");
    else if (it->kind == SONG && here->playlist[0]) add_row(&p, "unlist", "Remove from this playlist");
    push(&p);
}

void lib_more(void) {
    Page *p = page();
    if (p->sel < count(p) && !p->picking && items(p)[p->sel].kind != MENU && items(p)[p->sel].kind != LYRIC)
        open_menu(&items(p)[p->sel], p->sel, 0);
}

void lib_more_playing(void) {
    if (!qlen) return;
    open_menu(&now, qpos, 1);
    screen = LIBRARY;
}

static void set_star(const Item *it, int on) {
    for (int d = 0; d <= top; d++)
        for (int i = 0; i < pages[d].count; i++)
            if (pages[d].items[i].kind == it->kind && !strcmp(pages[d].items[i].id, it->id)) pages[d].items[i].starred = on;
    if (it->kind != SONG) return;
    for (int i = 0; i < qlen; i++) if (!strcmp(queue[i].id, it->id)) queue[i].starred = on;
    if (!strcmp(now.id, it->id)) now.starred = on;
}

static void show_queue(int from_player) {
    if (!qlen) { strcpy(status, "The queue is empty."); status_good = 0; return; }
    Page p = new_page("QUEUE", "", 0);
    p.queue = 1;
    p.sel = qpos;
    p.from_player = from_player;
    push(&p);
}

static void do_menu(const char *what) {
    Page menu = *page();        /* pop() only frees the rows */
    Item *it = &menu.about;
    int songs = it->kind == PLAYLIST ? 1 : 0;
    const char *method = songs ? "getPlaylist" : "getAlbum";
    char extra[EXTRA] = "";

    if (!strcmp(what, "play")) ask_id(PLAY, it->name, method, it->id, SONG);
    else if (!strcmp(what, "shuffle") && it->kind == GENRE) ask_random(SHUFFLE, it->name, it->name);
    else if (!strcmp(what, "shuffle")) ask_id(SHUFFLE, it->name, method, it->id, SONG);
    else if (!strcmp(what, "songs")) {
        Page p = new_page(it->name, "getSongsByGenre", SONG);
        net_arg(p.extra, sizeof p.extra, "genre", it->name);
        p.more = 1;
        ask_part(SHOW, &p);
    } else if (!strcmp(what, "top")) {
        Page p = new_page(it->name, "getTopSongs", SONG);
        strcpy(p.extra, "&count=50");
        net_arg(p.extra, sizeof p.extra, "artist", it->name);
        ask(SHOW, &p);
    } else if (!strcmp(what, "next") || !strcmp(what, "add")) {
        int next = what[0] == 'n';
        if (it->kind == SONG) {
            player_add(it, 1, next);
            strcpy(status, next ? "Plays next." : "Added to the queue.");
            status_good = 1;
        } else ask_id(next ? NEXT : ADD, it->name, method, it->id, SONG);
    } else if (!strcmp(what, "star")) {
        net_arg(extra, sizeof extra, it->kind == ALBUM ? "albumId" : it->kind == ARTIST ? "artistId" : "id", it->id);
        net_tell(it->starred ? "unstar" : "star", extra, it->starred ? "Removed from favourites." : "Added to favourites.");
        set_star(it, !it->starred);
    } else if (!strcmp(what, "pick")) {
        Page p = new_page("ADD TO PLAYLIST", "getPlaylists", PLAYLIST);
        p.picking = 1;
        p.about = *it;
        p.from_player = menu.from_player;
        ask(SHOW, &p);
    } else if (!strcmp(what, "lyrics")) {
        Page p = new_page(it->name, "", LYRIC);
        p.about = *it;
        p.from_player = menu.from_player;
        status[0] = 0;
        job.what = SHOW;
        job.page = p;
        net_lyrics(it);
    }
    else if (!strcmp(what, "album")) ask_id(SHOW, "ALBUM", "getAlbum", it->album_id, SONG);
    else if (!strcmp(what, "artist")) ask_id(SHOW, it->by, "getArtist", it->artist_id, ALBUM);
    else if (!strcmp(what, "like")) {
        Page p = new_page("MORE LIKE THIS", it->kind == ARTIST ? "getSimilarSongs2" : "getSimilarSongs", SONG);
        strcpy(p.extra, "&count=50");
        net_arg(p.extra, sizeof p.extra, "id", it->id);
        p.from_player = menu.from_player;
        ask(SHOW, &p);
    }
    pop();
    if (!strcmp(what, "queue")) show_queue(1);
    else if (!strcmp(what, "unqueue")) {
        player_remove(menu.about_at);
        if (!qlen) pop();
        else if (page()->sel >= qlen) page()->sel = qlen - 1;
    } else if (!strcmp(what, "unlist")) {
        Page *p = page();
        char num[12];
        snprintf(num, sizeof num, "%d", menu.about_at);
        net_arg(extra, sizeof extra, "playlistId", p->playlist);
        net_arg(extra, sizeof extra, "songIndexToRemove", num);
        net_tell("updatePlaylist", extra, "Removed from the playlist.");
        p->count--;
        memmove(p->items + menu.about_at, p->items + menu.about_at + 1, (p->count - menu.about_at) * sizeof(Item));
        if (p->sel >= p->count && p->sel) p->sel--;
    } else if (menu.from_player && strcmp(what, "album") && strcmp(what, "artist") && strcmp(what, "lyrics") &&
               strcmp(what, "like") && strcmp(what, "pick")) screen = PLAYER;
}

/* ---- buttons ---- */

/* a list of choices, the one in use gets the star */
static void choices(const char *title, const char *prefix, const char *const *names, int n, int current) {
    Page p = new_page(title, "", 0);
    for (int i = 0; i < n; i++) {
        char a[16];
        snprintf(a, sizeof a, "%s:%d", prefix, i);
        add_row(&p, a, names[i]);
    }
    p.sel = current;
    if (p.items) p.items[current].starred = 1;
    push(&p);
}

/* rows that change in place when A is pressed, their id is opt:<number> */
static void toggles(const char *title, int first, int last) {
    Page p = new_page(title, "", 0);
    for (int i = first; i <= last; i++) {
        char a[16], b[64];
        snprintf(a, sizeof a, "opt:%d", i);
        options_label(i, b, sizeof b);
        add_row(&p, a, b);
    }
    push(&p);
}

/* saver 8 is day and night, 9 is pipes, only the chosen one shows its options */
static void saver_rows(Page *p) {
    char a[16], b[64];
    p->count = 0;
    add_row(p, "set:which", "Which screensaver");
    add_row(p, "set:wait", "Start after inactivity");
    if (saver_which == 8) add_row(p, "set:sky", "Day and night options");
    if (saver_which == 9) add_row(p, "set:pipes", "Pipes options");
    snprintf(a, sizeof a, "opt:%d", SYNC_MUSIC);
    options_label(SYNC_MUSIC, b, sizeof b);
    add_row(p, a, b);
    add_row(p, "set:preview", "Preview it now");
}

static void open_settings(const char *id) {
    if (!strcmp(id, "settings")) {
        Page p = new_page("SETTINGS", "", 0);
        add_row(&p, "set:clock", "Clock");
        add_row(&p, "set:themes", "Themes");
        add_row(&p, "set:saver", "Screensaver");
        push(&p);
    } else if (!strcmp(id, "set:saver")) {
        Page p = new_page("SCREENSAVER", "", 0);
        saver_rows(&p);
        push(&p);
    } else if (!strcmp(id, "set:clock")) toggles("CLOCK", CLOCK_SHOW, CLOCK_BLINK);
    else if (!strcmp(id, "set:sky")) toggles("DAY AND NIGHT", SKY_TIME, SKY_SET);
    else if (!strcmp(id, "set:pipes")) toggles("PIPES", PIPE_STYLE, PIPE_RESET);
    else if (!strcmp(id, "set:themes")) {
        const char *names[32];
        for (int i = 0; i < theme_count; i++) names[i] = themes[i].name;
        choices("THEMES", "theme", names, theme_count, theme - themes);
    } else if (!strcmp(id, "set:which")) choices("WHICH SCREENSAVER", "sv", saver_names, saver_count, saver_which);
    else if (!strcmp(id, "set:wait")) choices("START AFTER", "min", wait_names, wait_count, saver_wait);
    else if (!strcmp(id, "set:preview")) saver_preview = 1;
}

static void open_home(const char *id) {
    Page p;
    if (!strcmp(id, "random")) ask_random(SHOW_PLAY, "RANDOM MIX", NULL);
    else if (!strcmp(id, "search")) { typing = SEARCH; typed[0] = status[0] = 0; kb_reset(0); }
    else if (!strcmp(id, "starred")) { p = new_page("FAVOURITES", "getStarred2", ARTIST | ALBUM | SONG); ask(SHOW, &p); }
    else if (!strcmp(id, "playlists")) { p = new_page("PLAYLISTS", "getPlaylists", PLAYLIST); ask(SHOW, &p); }
    else if (!strcmp(id, "newest")) ask_albums("RECENTLY ADDED", "&type=newest");
    else if (!strcmp(id, "recent")) ask_albums("RECENTLY PLAYED", "&type=recent");
    else if (!strcmp(id, "frequent")) ask_albums("MOST PLAYED", "&type=frequent");
    else if (!strcmp(id, "artists")) { p = new_page("ARTISTS", "getArtists", ARTIST); ask(SHOW, &p); }
    else if (!strcmp(id, "albums")) ask_albums("ALBUMS", "&type=alphabeticalByName");
    else if (!strcmp(id, "songs")) {
        p = new_page("SONGS", "search3", SONG);
        strcpy(p.extra, "&query=&artistCount=0&albumCount=0");
        p.more = 1;
        ask_part(SHOW, &p);
    } else if (!strcmp(id, "genres")) { p = new_page("GENRES", "getGenres", GENRE); ask(SHOW, &p); }
    else if (!strcmp(id, "decades")) {
        p = new_page("DECADES", "", 0);
        for (int y = 2020; y >= 1950; y -= 10) {
            char a[16], b[16];
            sprintf(a, "year%d", y);
            sprintf(b, "%ds", y);
            add_row(&p, a, b);
        }
        push(&p);
    } else if (!strcmp(id, "queue")) show_queue(0);
    else if (!strcmp(id, "settings")) open_settings("settings");
}

static void play_from(Page *p) {
    if (p->queue) { player_jump(p->sel); screen = PLAYER; return; }
    Item *songs = malloc(p->count * sizeof(Item));
    int n = 0, at = 0;
    if (!songs) { strcpy(status, "Out of memory. Too much music!"); status_good = 0; return; }
    for (int i = 0; i < p->count; i++) {        /* search and favourites also have artists and albums */
        if (i == p->sel) at = n;
        if (p->items[i].kind == SONG) songs[n++] = p->items[i];
    }
    player_queue(songs, n, at);
    free(songs);
    screen = PLAYER;
}

static void add_to(const Item *list) {
    char extra[EXTRA] = "", said[80];
    net_arg(extra, sizeof extra, "playlistId", list->id);
    net_arg(extra, sizeof extra, "songIdToAdd", page()->about.id);
    snprintf(said, sizeof said, "Added to %.*s.", fits(list->name, 30), list->name);
    net_tell("updatePlaylist", extra, said);
}

void lib_open(void) {
    Page *p = page();
    if (p->sel >= count(p)) return;
    Item it = items(p)[p->sel];
    if (p->picking) {
        int back = p->from_player;
        if (p->sel) add_to(&it);
        else { adding = p->about; typing = NEW_LIST; typed[0] = status[0] = 0; kb_reset(0); }
        pop();
        if (back && !typing) screen = PLAYER;
        return;
    }
    switch (it.kind) {
    case MENU:
        if (!strncmp(it.id, "year", 4)) {
            char extra[64];
            int y = atoi(it.id + 4);
            snprintf(extra, sizeof extra, "&type=byYear&fromYear=%d&toYear=%d", y, y + 9);
            ask_albums(it.name, extra);
        } else if (!strncmp(it.id, "theme:", 6)) {
            for (int i = 0; i < p->count; i++) p->items[i].starred = i == p->sel;
            status_good = theme_set(atoi(it.id + 6));
            strcpy(status, status_good ? "" : "Couldn't save the theme, is the SD card locked?");
        } else if (!strncmp(it.id, "opt:", 4)) {
            int o = atoi(it.id + 4);
            status_good = options_step(o);
            options_label(o, p->items[p->sel].name, sizeof p->items[p->sel].name);
            strcpy(status, status_good ? "" : "Couldn't save the setting, is the SD card locked?");
        } else if (!strncmp(it.id, "set:", 4)) open_settings(it.id);
        else if (!strncmp(it.id, "sv:", 3) || !strncmp(it.id, "min:", 4)) {
            for (int i = 0; i < p->count; i++) p->items[i].starred = i == p->sel;
            if (it.id[0] == 's') {
                saver_which = p->sel;
                saver_rows(&pages[top - 1]);     /* the menu we came from */
            }
            else saver_wait = p->sel;
            status_good = saver_save();
            strcpy(status, status_good ? "" : "Couldn't save the setting, is the SD card locked?");
        } else if (top) do_menu(it.id);
        else open_home(it.id);
        break;
    case ARTIST: ask_id(SHOW, it.name, "getArtist", it.id, ALBUM); break;
    case ALBUM: ask_id(SHOW, it.name, "getAlbum", it.id, SONG); break;
    case PLAYLIST: ask_id(SHOW, it.name, "getPlaylist", it.id, SONG); break;
    case GENRE: {
        char extra[EXTRA] = "&type=byGenre";
        net_arg(extra, sizeof extra, "genre", it.name);
        ask_albums(it.name, extra);
        break;
    }
    case SONG: play_from(p); break;
    }
}

int lib_back(void) {
    int busy = net_list_busy() && job.what != MORE;
    net_list_cancel();
    if (busy) return 1;
    if (!top) return 0;
    if (page()->from_player) screen = PLAYER;
    status[0] = 0;
    pop();
    return 1;
}

void lib_move(u32 nav) {
    Page *p = page();
    int n = count(p), *at = &p->sel;
    if (!n) return;
    if (*at >= n) *at = n - 1;
    if (nav & WPAD_BUTTON_UP) *at = (*at + n - 1) % n;
    if (nav & WPAD_BUTTON_DOWN) *at = *at + 1 < n ? *at + 1 : p->more ? *at : 0;
    if (nav & WPAD_BUTTON_LEFT) *at = *at > ROWS ? *at - ROWS : 0;
    if (nav & WPAD_BUTTON_RIGHT) *at = *at + ROWS < n ? *at + ROWS : n - 1;
    if (nav & (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT)) status[0] = 0;
}

int lib_typing(void) { return typing; }

void lib_type(u32 down, u32 nav, ir_t *ir) {
    if (down & WPAD_BUTTON_2 || (down & WPAD_BUTTON_B && !typed[0])) { typing = NOT; return; }
    if (kb_input(down, nav, ir, typed, sizeof typed - 1) != KB_DONE || !typed[strspn(typed, " ")]) return;
    if (typing == SEARCH) {
        char title[80];
        snprintf(title, sizeof title, "SEARCH: %.60s", typed);
        Page p = new_page(title, "search3", ARTIST | ALBUM | SONG);
        strcpy(p.extra, "&artistCount=20&albumCount=40&songCount=100");
        net_arg(p.extra, sizeof p.extra, "query", typed);
        ask(SHOW, &p);
    } else {
        char extra[EXTRA] = "", said[80];
        net_arg(extra, sizeof extra, "name", typed);
        net_arg(extra, sizeof extra, "songId", adding.id);
        snprintf(said, sizeof said, "Made %.30s with this song in it.", typed);
        net_tell("createPlaylist", extra, said);
    }
    typing = NOT;
}

/* ---- drawing ---- */

int lib_home(void) { return !top; }

const char *lib_title(void) {
    return typing == SEARCH ? "SEARCH" : typing ? "NEW PLAYLIST" : page()->title;
}

static void draw_typing(void) {
    static int tick;
    char t[128];
    for (int r = 5; r < 21; r++) line(r, theme->text, "");
    snprintf(t, sizeof t, ">> %s  %s%s", typing == SEARCH ? "Find" : "Name", typed, ++tick / 30 % 2 ? "_" : "");
    picked(7, t);
    kb_draw(typing == SEARCH ? "SEARCH" : "CREATE");
}

void lib_draw(void) {
    if (typing) { draw_typing(); return; }
    Page *p = page();
    Item *list = items(p);
    int n = count(p);
    if (p->sel >= n) p->sel = n ? n - 1 : 0;
    /* timed lyrics follow the song */
    if (p->want == LYRIC && n && list[n - 1].dur > 0 && !strcmp(now.id, p->about.id) && state == PLAYING)
        for (int i = 0, ms = player_ms(); i < n && list[i].dur <= ms; i++) p->sel = i;
    int from = p->sel - p->sel % ROWS;
    for (int r = 0; r < ROWS; r++) {
        int i = from + r;
        char t[240];
        if (i >= n) { line(5 + r, theme->text, ""); continue; }
        Item *it = &list[i];
        const char *kind = p->want == (ARTIST | ALBUM | SONG) ? it->kind == ARTIST ? "[artist] " : it->kind == ALBUM ? "[album] " : "" : "";
        int by = it->by[0] && !p->plain && it->kind != ARTIST;
        snprintf(t, sizeof t, "%s %s%s%s%s", i == p->sel ? ">>" : p->queue && i == qpos ? "|>" : it->starred ? " *" : "  ",
                 kind, it->name, by ? " - " : "", by ? it->by : "");
        if (i == p->sel) picked(5 + r, t);
        else line(5 + r, theme->text, t);
    }
}
