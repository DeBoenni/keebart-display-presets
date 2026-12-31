// Animation: balanced
/*
 * PoC 315 — "Coffee Break" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. The steam and the pulse trace run on now_ms, so the panel
 * breathes while someone types and settles when the board goes quiet. Idle
 * time is now_ms minus last_press_ms as an unsigned difference, saturated at
 * one minute, so a wrap or a stale stamp cannot invent an age.
 *
 * Left:  a tapered cup with rim, brew line, handle and saucer; three steam
 *        squiggles that shorten to nothing over five idle seconds; four steam
 *        pips that go out one by one as the steam runs down.
 * Right: a state card that fills once the idle time passes 20 s ("TAKE A" /
 *        "BREAK") and stays a ruled "BACK TO IT" card while typing, above the
 *        idle seconds, the WPM and a pulse trace that flatlines when idle.
 */
#include "oled_canvas.h"

#define CB_IDLE_FULL 5000u     /* steam is gone after this much idle time */
#define CB_BREAK     20000u    /* the card flips to the break verdict here */
#define CB_TRACE_Y   96

static uint32_t idle_ms(const kso_state_t *s) {
    uint32_t d = s->now_ms - s->last_press_ms;   /* wrap-safe */
    return d > 60000u ? 60000u : d;
}

/* Circle outline by column: two points per column, no square roots. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dx = -r; dx <= r; dx++) {
        int dy = 0;
        while (dy < r && (dy + 1) * (dy + 1) + dx * dx <= r * r) dy++;
        kso_px(c, cx + dx, cy - dy, on);
        kso_px(c, cx + dx, cy + dy, on);
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[6];
    int n = 0;
    do {
        buf[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 5);
    for (int i = 0; i < n / 2; i++) {
        char t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

/* One squiggle: a sine strand that climbs from the rim, segment by segment so
   it stays a continuous wisp. `len` is the number of segments, which is what
   shrinks with the idle time: a quiet cup has no steam at all. */
static void steam(kso_canvas_t *c, uint32_t t, int sx, uint32_t seed, int len) {
    int px = sx, py = 66;
    for (int i = 1; i <= len; i++) {
        int x = sx + kso_sin32(t / 170u + (uint32_t)i * 3u + seed) * 2 / 127;
        int y = 66 - i * 2;
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
}

static void cup(kso_canvas_t *c) {
    kso_hline(c, 18, 70, 29, true);                    /* rim */
    kso_hline(c, 21, 71, 23, false);                   /* hollow mouth */
    for (int i = 0; i < 24; i++) {                     /* tapered walls */
        int w = 28 - i / 2;
        int x = 32 - w / 2;
        kso_px(c, x, 72 + i, true);
        kso_px(c, x + w - 1, 72 + i, true);
    }
    kso_hline(c, 24, 96, 16, true);                    /* base */
    kso_hline(c, 20, 74, 25, true);                    /* brew line */
    ring(c, 47, 83, 6, true);                          /* handle */
    kso_hline(c, 12, 99, 41, true);                    /* saucer, two rows */
    kso_hline(c, 19, 101, 27, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t idle = idle_ms(s);
    uint32_t span = idle > CB_IDLE_FULL ? CB_IDLE_FULL : idle;
    int len = 11 - (int)(span * 11u / CB_IDLE_FULL);    /* 11 .. 0 squiggle steps */

    cup(c);
    steam(c, s->now_ms, 25, 0u, len);
    steam(c, s->now_ms, 32, 11u, len);
    steam(c, s->now_ms, 39, 23u, len);

    /* four pips: how much steam is left, one pip per three steps */
    int lit = (len + 2) / 3;
    for (int i = 0; i < 4; i++) {
        if (i < lit) kso_fill_rect(c, 20 + i * 8, 33, 3, 3, true);
        else kso_rect(c, 20 + i * 8, 33, 3, 3, true);
    }

    kso_draw_text_centered(c, 32, 108, "COFFEE", true);
    kso_draw_text_centered(c, 32, 118, "BREAK", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t idle = idle_ms(s);
    uint32_t sec = idle / 1000u;
    bool brk = idle >= CB_BREAK;

    if (brk) {
        kso_fill_round_rect(c, 3, 4, 58, 34, 5, true);
        kso_draw_text_centered(c, 32, 9, "TAKE A", false);
        kso_draw_text_centered(c, 32, 21, "BREAK", false);
    } else {
        kso_round_rect(c, 3, 4, 58, 34, 5, true);
        kso_hline(c, 8, 9, 48, true);                   /* ruled card */
        kso_hline(c, 8, 33, 48, true);
        kso_draw_text_centered(c, 32, 13, "BACK TO", true);
        kso_draw_text_centered(c, 32, 25, "IT", true);
    }

    kso_draw_text(c, 4, 44, "IDLE", true);
    draw_u32(c, 46, 44, sec > 999u ? 999u : sec);
    kso_draw_text(c, 4, 54, "WPM", true);
    draw_u32(c, 46, 54, s->wpm);

    for (int x = 3; x < 61; x += 3) kso_px(c, x, 64, true);
    kso_draw_text(c, 4, 70, "PULSE", true);

    /* Trace: amplitude needs a key inside the last two seconds, the phase comes
       from now_ms. Without recent typing the amplitude is zero, so the line
       collapses onto the baseline instead of drifting off it. */
    int amp = (idle < 2000u && s->wpm > 0u) ? (int)s->wpm / 7 : 0;
    if (amp > 13) amp = 13;
    int prev = CB_TRACE_Y;
    for (int x = 2; x < 62; x++) {
        int v = kso_sin32(s->now_ms / 75u + (uint32_t)x * 3u) * amp / 127;
        if (v < 0) v /= 4;                              /* flatter trough */
        int y = CB_TRACE_Y - v;
        kso_vline(c, x, y < prev ? y : prev, (y < prev ? prev - y : y - prev) + 1, true);
        prev = y;
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
