#include <gccore.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "gfx.h"
#include "keyboard.h"
#include "login.h"
#include "md5.h"
#include "theme.h"

#define FIELD_ROW(i) (6 + (i))

static const char *drives[] = {"sd:", "usb:"};

static char field[3][120];
static const int limit[3] = {119, 63, 63};
static int fld, peek;
static char err[80];
static Account old;             /* lets you leave the password empty if it's still valid */

/* only the login token is stored, never the password */
static void make_token(Account *a, const char *pass) {
    char buf[120];
    for (int i = 0; i < 16; i++) a->salt[i] = "0123456789abcdef"[rand() & 15];
    a->salt[16] = 0;
    snprintf(buf, sizeof buf, "%s%s", pass, a->salt);
    md5hex(buf, a->token);
}

static int read_lines(const char *name, char line[5][128], int want) {
    char path[64];
    int n = 0;
    for (int d = 0; d < 2; d++) {
        snprintf(path, sizeof path, "%s/apps/wiidrome/%s", drives[d], name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        while (n < want && fgets(line[n], 128, f)) {
            line[n][strcspn(line[n], "\r\n")] = 0;
            n++;
        }
        fclose(f);
        break;
    }
    return n == want;
}

int login_read(Account *a) {
    char l[5][128];
    int saved = read_lines("login.txt", l, 5);
    memset(a, 0, sizeof *a);
    if (!saved && !read_lines("config.txt", l, 4)) return 0;    /* config.txt is from older versions */
    snprintf(a->host, sizeof a->host, "%s", l[0]);
    a->port = atoi(l[1]);
    snprintf(a->user, sizeof a->user, "%.63s", l[2]);
    if (saved) {
        snprintf(a->token, sizeof a->token, "%.32s", l[3]);
        snprintf(a->salt, sizeof a->salt, "%.16s", l[4]);
    } else {
        l[3][63] = 0;
        make_token(a, l[3]);
    }
    return a->host[0] && a->port > 0 && a->user[0];
}

int login_save(const Account *a) {
    char path[64];
    for (int d = 0; d < 2; d++) {
        snprintf(path, sizeof path, "%s/apps", drives[d]);
        mkdir(path, 0777);
        strcat(path, "/wiidrome");
        mkdir(path, 0777);
        strcat(path, "/login.txt");
        FILE *f = fopen(path, "w");
        if (!f) continue;
        int ok = fprintf(f, "%s\n%d\n%s\n%s\n%s\n", a->host, a->port, a->user, a->token, a->salt) > 0;
        if (fclose(f) == 0 && ok) return 1;
    }
    return 0;
}

void login_open(const Account *a) {
    old = *a;
    memset(field, 0, sizeof field);
    if (a->host[0]) snprintf(field[0], sizeof field[0], "%.100s:%d", a->host, a->port);
    strcpy(field[1], a->user);
    fld = a->host[0] ? 2 : 0;
    kb_reset(a->host[0]);
    peek = 0;
    err[0] = 0;
}

/* takes 192.168.1.10:4533 and also http://192.168.1.10:4533/ */
static int parse_server(const char *s, Account *a) {
    if (!strncasecmp(s, "https://", 8)) { strcpy(err, "https doesn't work on the Wii yet, use http."); return 0; }
    if (!strncasecmp(s, "http://", 7)) s += 7;
    int n = strcspn(s, ":/ ");
    if (!n) { strcpy(err, "Type your server first, like 192.168.1.10:4533"); return 0; }
    memcpy(a->host, s, n);
    a->host[n] = 0;
    a->port = s[n] == ':' ? atoi(s + n + 1) : 80;
    if (a->port < 1 || a->port > 65535) { strcpy(err, "That port looks wrong."); return 0; }
    return 1;
}

static int submit(Account *out) {
    Account a;
    memset(&a, 0, sizeof a);
    err[0] = 0;
    if (!parse_server(field[0], &a)) return 0;
    if (!field[1][0]) { strcpy(err, "Who are you? Type your username."); return 0; }
    snprintf(a.user, sizeof a.user, "%.63s", field[1]);
    int same = !strcmp(a.host, old.host) && a.port == old.port && !strcmp(a.user, old.user);
    if (field[2][0]) make_token(&a, field[2]);
    else if (same && old.token[0]) a = old;
    else { strcpy(err, "You forgot the password."); return 0; }
    *out = a;
    return 1;
}

int login_input(u32 down, u32 nav, ir_t *ir, Account *out) {
    if (down & WPAD_BUTTON_PLUS) { fld = (fld + 1) % 3; peek = 0; }
    if (down & WPAD_BUTTON_MINUS) { fld = (fld + 2) % 3; peek = 0; }
    int did = kb_input(down, nav, ir, field[fld], limit[fld]), at = kb_row() - FIELD_ROW(0);
    if (did == KB_TYPED) peek = 60;
    else if (did == KB_ERASED) peek = 0;
    else if (did == KB_CLICK && at >= 0 && at < 3) { fld = at; peek = 0; }
    else if (did == KB_DONE && fld < 2) { fld++; peek = 0; }
    else if (did == KB_DONE) return submit(out);
    return 0;
}

void login_draw(const char *msg, int busy, int can_go_back) {
    static const char *label[] = {"Server", "Username", "Password"};
    static int tick;
    char t[128];
    tick++;
    rule(2);
    line(3, theme->accent, "~*~  W I I D R O M E  ~*~     LOG IN");
    rule(4);
    for (int r = 5; r < 21; r++) line(r, theme->text, "");
    for (int i = 0; i < 3; i++) {
        char v[120];
        int n = strlen(field[i]);
        strcpy(v, field[i]);
        if (i == 2)
            for (int c = 0; c < n; c++)
                if (c < n - 1 || !peek) v[c] = '*';
        if (!n && i == 2 && old.token[0] && i != fld) strcpy(v, "(saved)");
        snprintf(t, sizeof t, "%s %-9s %s%s", i == fld ? ">>" : "  ", label[i], v + (n > 50 ? n - 50 : 0),
                 i == fld && tick / 30 % 2 ? "_" : "");
        if (i == fld) picked(FIELD_ROW(i), t);
        else line(FIELD_ROW(i), theme->text, t);
    }
    if (peek) peek--;
    kb_draw(fld < 2 ? "NEXT" : "CONNECT");
    rule(21);
    line(22, theme->playing, busy ? "Knocking on the door...   B cancel" :
         fld == 2 && old.token[0] ? "Leave the password empty to keep the saved one" : "Server looks like 192.168.1.10:4533");
    line(23, theme->text, "A type   B delete   1 shift   +/- next/previous line");
    line(24, theme->text, can_go_back ? "2 back to the library   HOME quit" : "HOME quit");
    line(25, theme->error, busy ? "" : err[0] ? err : msg);
    rule(26);
}
