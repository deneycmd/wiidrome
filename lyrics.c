#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lyrics.h"

/* "Song (feat. Someone)" -> "Song", "One · Two" -> "One" */
static void shorten(const char *s, char *out, int max, int title) {
    static const char *ends[2][8] = {{" · ", " • ", ", ", "; ", " feat", " ft.", NULL}, {" (feat", " (ft", " (with", " (w/", " [", " feat.", " ft.", NULL}};
    snprintf(out, max, "%s", s);
    for (char *p = out + 1; out[0] && *p; p++)
        for (int i = 0; i < 8 && ends[title][i]; i++)
            if (!strncasecmp(p, ends[title][i], strlen(ends[title][i]))) { *p = 0; return; }
}

/* only letters and numbers, small, so "DON'T" is the same as "Don’t" */
static void plain(const char *s, char *out, int max) {
    int n = 0;
    for (; *s && n < max - 1; s++) {
        unsigned char c = *s;
        if (c == 0xE2 && (unsigned char)s[1] == 0x80 && s[2]) { s += 2; continue; }     /* curly quotes and long dashes */
        if (c >= 0x80 || isalnum(c)) out[n++] = tolower(c);
    }
    out[n] = 0;
}

void lyrics_query(const Item *song, char *out, int max) {
    char t[128], a[64];
    shorten(song->name, t, sizeof t, 1);
    shorten(song->by, a, sizeof a, 0);
    snprintf(out, max, "%s %s", a, t);
}

static int hex4(const char *p) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        if (!isxdigit((unsigned char)p[i])) return -1;
        v = v * 16 + (isdigit((unsigned char)p[i]) ? p[i] - '0' : tolower((unsigned char)p[i]) - 'a' + 10);
    }
    return v;
}

/* the text of "key": "..." between p and end */
static void json_text(const char *p, const char *end, const char *key, char *out, int max) {
    char k[24];
    int n = 0;
    out[0] = 0;
    snprintf(k, sizeof k, "\"%s\":", key);
    p = strstr(p, k);
    if (!p || p >= end || !(p = strchr(p + strlen(k), '"'))) return;
    for (p++; *p && *p != '"' && n < max - 4; p++) {
        if (*p != '\\') { out[n++] = *p; continue; }
        int c = *++p == 'u' ? hex4(p + 1) : -1;
        if (!*p) break;
        if (*p != 'u') out[n++] = *p;
        else if (c >= 0) {
            p += 4;
            if (c < 0x80) out[n++] = c;
            else if (c < 0x800) { out[n++] = 0xC0 | c >> 6; out[n++] = 0x80 | (c & 63); }
            else { out[n++] = 0xE0 | c >> 12; out[n++] = 0x80 | (c >> 6 & 63); out[n++] = 0x80 | (c & 63); }
        }
    }
    out[n] = 0;
}

static int starts(const char *a, const char *b) {
    int n = strlen(a), m = strlen(b);
    return n && m && !strncmp(a, b, n < m ? n : m);
}

/* another song's lyrics are worse than none, so title, artist and length all have to fit */
int lyrics_pick(const char *json, const Item *song, char isrc[][16], int max) {
    char t[128], a[64], x[160], y[160], title[160], artist[160];
    int n = 0, off[8];
    shorten(song->name, x, 128, 1);
    plain(x, t, sizeof t);
    shorten(song->by, x, 64, 0);
    plain(x, a, sizeof a);
    if (max > 8) max = 8;
    for (const char *p = json; (p = strstr(p, "\"isrc\":")); p++) {
        const char *end = strstr(p + 1, "\"isrc\":"), *d = strstr(p, "\"duration\":");
        char code[16];
        if (!end) end = p + strlen(p);
        json_text(p, end, "isrc", code, sizeof code);
        json_text(p, end, "title", x, sizeof x);
        shorten(x, y, sizeof y, 1);
        plain(y, title, sizeof title);
        json_text(p, end, "artist", x, sizeof x);
        plain(x, artist, sizeof artist);
        int diff = song->dur && d && d < end ? abs((int)((atof(d + 11) - song->dur) * 10)) : 0;
        if (!code[0] || diff > 40 || !starts(title, t) || !a[0] || !artist[0] || (!strstr(artist, a) && !strstr(a, artist))) continue;
        int at = n < max ? n++ : max - 1;
        if (at == max - 1 && n == max && at > 0 && off[at] <= diff && isrc[at][0]) continue;
        for (; at > 0 && off[at - 1] > diff; at--) { off[at] = off[at - 1]; strcpy(isrc[at], isrc[at - 1]); }
        off[at] = diff;
        strcpy(isrc[at], code);
    }
    return n;
}

static Item *add(Item **all, int *n, int *room) {
    if (*n == *room) {
        Item *t = realloc(*all, (*room += 100) * sizeof(Item));
        if (!t) return NULL;
        *all = t;
    }
    Item *it = &(*all)[(*n)++];
    memset(it, 0, sizeof *it);
    it->kind = LYRIC;
    it->dur = -1;
    return it;
}

/* the text without <tags> and without spaces around it */
static void clean(const char *p, const char *end, char *out, int max, int xml) {
    char t[600];
    int n = 0, tag = 0;
    for (; p < end && n < (int)sizeof t - 1; p++) {
        if (*p == '<') tag = 1;
        else if (*p == '>' && tag) tag = 0;
        else if (!tag && *p != '\r' && !((*p == ' ' || *p == '\n') && (!n || t[n - 1] == ' '))) t[n++] = *p == '\n' ? ' ' : *p;
    }
    while (n && t[n - 1] == ' ') n--;
    t[n] = 0;
    net_text(t, t + n, 0, xml, out, max);
}

/* [00:18.83]<00:18.83>We're <00:19.09>no ... */
Item *lyrics_lrc(const char *text, int *n) {
    Item *all = NULL;
    int room = 0;
    *n = 0;
    for (const char *p = text, *end; *p; p = *end ? end + 1 : end) {
        int m, at = 0;
        float s;
        end = p + strcspn(p, "\n");
        if (sscanf(p, "[%d:%f]%n", &m, &s, &at) < 2 || !at) continue;
        Item *it = add(&all, n, &room);
        if (!it) break;
        it->dur = m * 60000 + (int)(s * 1000 + 0.5f);
        clean(p + at, end, it->name, sizeof it->name, 0);
    }
    return all;
}

/* every line is a <p> */
Item *lyrics_ttml(const char *text, int *n) {
    Item *all = NULL;
    int room = 0;
    *n = 0;
    for (const char *p = text, *end; (p = strstr(p, "<p")); p = end) {
        end = p + 2;
        if (*end != ' ' && *end != '>') continue;
        const char *from = strchr(p, '>');
        if (!from || !(end = strstr(from, "</p>"))) break;
        Item *it = add(&all, n, &room);
        if (!it) break;
        clean(from + 1, end, it->name, sizeof it->name, 1);
    }
    return all;
}
