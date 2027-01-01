// Animation: balanced
/* VIBE LOGO (OLED 64x128). Left: the Mistral Vibe "M" mark bounces around
 * the arena like the DVD screensaver — integer triangle-wave motion derived
 * from now_ms, flipping between outline and inverted on every wall hit, with
 * corner hits counted in the header. Right: typing statistics — WPM with a
 * one-second history graph, key counts, modifiers and lock flags.
 * Blank after 59 s idle.
 */
#include "oled_canvas.h"

/* Mistral "M" mark: 5x5 cells, one bit per cell, MSB-first (bit 4 = leftmost):
 *   X...X
 *   XX.XX
 *   X.X.X
 *   X...X
 *   X...X
 */
static const uint8_t M_MARK[5] = {0x11, 0x1B, 0x15, 0x11, 0x11};

#define CELL 8          /* px per mark cell */
#define LOGO_W 40       /* 5 * CELL */
#define LOGO_H 40

/* Left arena: border rect (1,10,62,108); the logo travels inside it. */
#define ARENA_X 2
#define ARENA_Y 11
#define SPAN_X_MP 20000u    /* (60 - 40) px * 1000 */
#define SPAN_Y_MP 66000u    /* (106 - 40) px * 1000 */
#define VX 20u              /* milli-px per ms -> wall hit every 1000 ms */
#define VY 30u              /* milli-px per ms -> wall hit every 2200 ms */
#define IV_X 1000u
#define IV_Y 2200u
#define SUPER 22000u        /* lcm(2*IV_X, 2*IV_Y); keeps t*v_mp far from 2^32 */
#define CORNER_IV 11000u    /* lcm(IV_X, IV_Y) */

/* Triangle wave: position in px within [0, span], from time t (ms). */
static int tri_pos(uint32_t t, uint32_t v_mp, uint32_t span_mp) {
    uint32_t m = (t * v_mp) % (2u * span_mp);
    uint32_t p = (m <= span_mp) ? m : 2u * span_mp - m;
    return (int)(p / 1000u);
}

static void clip(kso_canvas_t *c, int x, int y, const char *s, int max) {
    for (int i = 0; i < max && s[i]; i++) kso_draw_char(c, x + i * 6, y, s[i], true);
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void draw_mark(kso_canvas_t *c, int x, int y, bool inverted) {
    if (inverted) kso_fill_rect(c, x, y, LOGO_W, LOGO_H, true);
    for (int cy = 0; cy < 5; cy++) {
        for (int cx = 0; cx < 5; cx++) {
            if (M_MARK[cy] & (uint8_t)(0x10u >> cx)) {
                kso_fill_rect(c, x + cx * CELL, y + cy * CELL, CELL, CELL, !inverted);
            }
        }
    }
}

static void logo_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % SUPER;
    int x = ARENA_X + tri_pos(t, VX, SPAN_X_MP);
    int y = ARENA_Y + tri_pos(t, VY, SPAN_Y_MP);
    /* wall hits per super period: SUPER/IV_X + SUPER/IV_Y = 22 + 10 (even),
       so the flip parity stays consistent across periods */
    bool inverted = (((s->now_ms / IV_X) + (s->now_ms / IV_Y)) & 1u) != 0u;

    kso_draw_text(c, 2, 1, "VIBE", true);
    kso_draw_text(c, 28, 1, "C", true);
    draw_u32(c, 34, 1, (s->now_ms / CORNER_IV) % 10000u);

    kso_rect(c, 1, 10, 62, 108, true);
    draw_mark(c, x, y, inverted);

    clip(c, 0, 120, s->layer_name[0] ? s->layer_name : "BASE", 10);
}

static void stats_right(kso_canvas_t *c, const kso_state_t *s) {
    static uint8_t history[8];
    static uint32_t sampled;
    if (s->now_ms - sampled >= 1000u) {
        sampled = s->now_ms;
        for (int i = 0; i < 7; i++) history[i] = history[i + 1];
        history[7] = s->wpm;
    }
    char n[4] = {(char)('0' + s->wpm / 100), (char)('0' + s->wpm / 10 % 10), (char)('0' + s->wpm % 10), 0};
    kso_draw_text(c, 2, 1, "WPM", true);
    kso_draw_text(c, 46, 1, n, true);
    kso_hline(c, 0, 9, 64, true);
    for (int i = 0; i < 8; i++) {
        int y = 13 + i * 7;
        int w = history[i] > 150 ? 150 : history[i];
        kso_vline(c, 0, y, 5, true);
        kso_vline(c, 63, y, 5, true);
        for (int x = 0; x < w * 58 / 150; x += 3) kso_fill_rect(c, 3 + x, y, 2, 5, true);
    }
    kso_hline(c, 0, 70, 64, true);
    kso_draw_text(c, 0, 74, "L", true);
    draw_u32(c, 10, 74, s->left_presses % 1000000u);
    kso_draw_text(c, 0, 85, "R", true);
    draw_u32(c, 10, 85, s->right_presses % 1000000u);
    kso_draw_text(c, 0, 96, "MODS", true);
    static const char MOD_LETTER[4] = {'C', 'S', 'A', 'G'};  /* CTRL SHIFT ALT GUI */
    for (int i = 0; i < 4; i++) {
        char m = (s->mods & (1u << i)) ? MOD_LETTER[i] : '.';
        kso_draw_char(c, 30 + i * 6, 96, m, true);
    }
    kso_hline(c, 0, 104, 64, true);
    if (s->locks & KSO_LOCK_CAPS) kso_draw_text(c, 0, 107, "[CAPS]", true);
    if (s->locks & KSO_LOCK_CAPS_WORD) kso_draw_text(c, 40, 107, "[CW]", true);
    if (s->locks & KSO_LOCK_NUM) kso_draw_text(c, 0, 118, "[NUM]", true);
    if (s->locks & KSO_LOCK_SCROLL) kso_draw_text(c, 34, 118, "[SCR]", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->now_ms - s->last_press_ms > 59000u) return;  /* burn-in guard */

    if (s->is_left) logo_left(c, s);
    else stats_right(c, s);
}
