#include <gccore.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "gfx.h"
#include "login.h"
#include "md5.h"

#define COLS 12
#define KW 40                   /* one key is 5 letters wide and 2 rows high */
#define KH 32
#define KX COL_X(8)
#define KY ROW_Y(11)
#define FIELD_ROW(i) (6 + (i))

static const char *keys[2][4] = {
    {"1234567890-=", "qwertyuiop[]", "asdfghjkl;'\\", "zxcvbnm,./`:"},
    {"!@#$%^&*()_+", "QWERTYUIOP{}", "ASDFGHJKL:\"|", "ZXCVBNM<>?~/"}};
static const char *drives[] = {"sd:", "usb:"};

static char field[3][120];
static const int limit[3] = {119, 63, 63};
static int fld, row, col, shift, peek;
static float px = -1, py;       /* where the pointer is, -1 = not seen yet */
static int pointing;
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
    row = a->host[0] ? 4 : 1;
    col = a->host[0] ? COLS - 1 : 0;
    shift = peek = 0;
    px = -1;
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

static void type(char c) {
    int n = strlen(field[fld]);
    if (n < limit[fld]) { field[fld][n] = c; field[fld][n + 1] = 0; peek = 60; }
}

static void erase(void) {
    int n = strlen(field[fld]);
    if (n) field[fld][n - 1] = 0;
    peek = 0;
}

int login_input(u32 down, u32 nav, ir_t *ir, Account *out) {
    int on_field = -1;
    pointing = ir && ir->valid;
    if (pointing) {
        float x = ir->x, y = ir->y;
        int moved = px >= 0 && fabsf(x - px) + fabsf(y - py) > 2;
        px = x;
        py = y;
        for (int i = 0; i < 3; i++)
            if (x > COL_X(3) && x < COL_X(73) && y > ROW_Y(FIELD_ROW(i)) && y < ROW_Y(FIELD_ROW(i) + 1)) on_field = i;
        /* the pointer only takes over when it moves, so the d-pad still works */
        if (moved && x >= KX && x < KX + COLS * KW && y >= KY && y < KY + 5 * KH) {
            col = (x - KX) / KW;
            row = (y - KY) / KH;
        }
    }
    if (nav & WPAD_BUTTON_UP) row = (row + 4) % 5;
    if (nav & WPAD_BUTTON_DOWN) row = (row + 1) % 5;
    int step = row == 4 ? 3 : 1;
    if (row == 4) col = col / 3 * 3;
    if (nav & WPAD_BUTTON_LEFT) col = (col + COLS - step) % COLS;
    if (nav & WPAD_BUTTON_RIGHT) col = (col + step) % COLS;

    if (nav & WPAD_BUTTON_B) erase();
    if (down & WPAD_BUTTON_1) shift ^= 1;
    if (down & WPAD_BUTTON_PLUS) { fld = (fld + 1) % 3; peek = 0; }
    if (down & WPAD_BUTTON_MINUS) { fld = (fld + 2) % 3; peek = 0; }
    if (!(down & WPAD_BUTTON_A)) return 0;
    if (on_field >= 0) { fld = on_field; peek = 0; return 0; }
    if (row < 4) { type(keys[shift][row][col]); return 0; }
    if (col < 3) shift ^= 1;
    else if (col < 6) type(' ');
    else if (col < 9) erase();
    else if (fld < 2) { fld++; peek = 0; }
    else return submit(out);
    return 0;
}

static void key(int r, int c, int wide, const char *s) {
    float x = KX + c * KW, y = KY + r * KH;
    int on = r == row && (r < 4 ? c == col : c == col / 3 * 3);
    if (on) rect(x, y, wide * KW, 16, YELLOW);
    text(x + (wide * KW - strlen(s) * 8) / 2, y, on ? BLACK : WHITE, s, 14);
}

void login_draw(const char *msg, int busy, int can_go_back) {
    static const char *label[] = {"Server", "Username", "Password"};
    static int tick;
    char t[128], k[2] = "";
    tick++;
    rule(2);
    line(3, YELLOW, "~*~  W I I D R O M E  ~*~     LOG IN");
    rule(4);
    for (int r = 5; r < 21; r++) line(r, WHITE, "");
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
        else line(FIELD_ROW(i), WHITE, t);
    }
    if (peek) peek--;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < COLS; c++) { k[0] = keys[shift][r][c]; key(r, c, 1, k); }
    key(4, 0, 3, shift ? "[SHIFT]" : "SHIFT");
    key(4, 3, 3, "SPACE");
    key(4, 6, 3, "DELETE");
    key(4, 9, 3, fld < 2 ? "NEXT" : "CONNECT");
    rule(21);
    line(22, GREEN, busy ? "Knocking on the door...   B cancel" :
         fld == 2 && old.token[0] ? "Leave the password empty to keep the saved one" : "Server looks like 192.168.1.10:4533");
    line(23, WHITE, "A type   B delete   1 shift   +/- next/previous line");
    line(24, WHITE, can_go_back ? "2 back to the library   HOME quit" : "HOME quit");
    line(25, RED, busy ? "" : err[0] ? err : msg);
    rule(26);
    if (pointing) text(px - 4, py - 8, YELLOW, "+", 1);
}
