#include <gccore.h>
#include <math.h>
#include <string.h>
#include "gfx.h"
#include "keyboard.h"
#include "theme.h"

#define COLS 12
#define KW 40                   /* one key is 5 letters wide and 2 rows high */
#define KH 32
#define KX COL_X(8)
#define KY ROW_Y(11)

static const char *keys[2][4] = {
    {"1234567890-=", "qwertyuiop[]", "asdfghjkl;'\\", "zxcvbnm,./`:"},
    {"!@#$%^&*()_+", "QWERTYUIOP{}", "ASDFGHJKL:\"|", "ZXCVBNM<>?~/"}};
static int row, col, shift, pointing;
static float px = -1, py;       /* where the pointer is, -1 = not seen yet */

void kb_reset(int on_done) {
    row = on_done ? 4 : 1;
    col = on_done ? COLS - 1 : 0;
    shift = 0;
    px = -1;
}

int kb_row(void) { return (py - ROW_Y(0)) / 16; }

static int type(char *s, int max, char c) {
    int n = strlen(s);
    if (n < max) { s[n] = c; s[n + 1] = 0; }
    return KB_TYPED;
}

static int erase(char *s) {
    int n = strlen(s);
    if (n) s[n - 1] = 0;
    return KB_ERASED;
}

int kb_input(u32 down, u32 nav, ir_t *ir, char *s, int max) {
    pointing = ir && ir->valid;
    if (pointing) {
        float x = ir->x, y = ir->y;
        int moved = px >= 0 && fabsf(x - px) + fabsf(y - py) > 2;
        px = x;
        py = y;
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

    if (nav & WPAD_BUTTON_B) return erase(s);
    if (down & WPAD_BUTTON_1) shift ^= 1;
    if (!(down & WPAD_BUTTON_A)) return KB_NOTHING;
    if (pointing && py > ROW_Y(5) && py < KY - 16) return KB_CLICK;
    if (row < 4) return type(s, max, keys[shift][row][col]);
    if (col < 3) { shift ^= 1; return KB_NOTHING; }
    if (col < 6) return type(s, max, ' ');
    return col < 9 ? erase(s) : KB_DONE;
}

static void key(int r, int c, int wide, const char *s) {
    float x = KX + c * KW, y = KY + r * KH;
    int on = r == row && (r < 4 ? c == col : c == col / 3 * 3);
    if (on) rect(x, y, wide * KW, 16, theme->select);
    text(x + (wide * KW - strlen(s) * 8) / 2, y, on ? theme->on_select : theme->text, s, 14);
}

void kb_draw(const char *done) {
    char k[2] = "";
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < COLS; c++) { k[0] = keys[shift][r][c]; key(r, c, 1, k); }
    key(4, 0, 3, shift ? "[SHIFT]" : "SHIFT");
    key(4, 3, 3, "SPACE");
    key(4, 6, 3, "DELETE");
    key(4, 9, 3, done);
    if (pointing) text(px - 4, py - 8, theme->accent, "+", 1);
}
