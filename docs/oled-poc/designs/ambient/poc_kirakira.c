// Animation: balanced
/*
 * PoC 213 — "Kirakira Sparkles" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the sparkles twinkle continuously. A recent keypress flashes
 * every sparkle to full size; wpm scales how many sparkles are out.
 *
 * Left:  screentone-dot gradient sky (denser at the top) with up to 12
 *        four-point sparkles twinkling; a press flashes them all at once.
 * Right: one giant 3-frame sparkle pulsing over a small cat sprite, a few
 *        static stars, and a WPM strip along the bottom.
 */
#include "oled_canvas.h"

/* ms since the last press; saturates when no usable timestamp exists. */
static uint32_t since_press(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 60000u;
    return s->now_ms - s->last_press_ms;
}

/* Four-point sparkle: plus with diagonal tips, arm length s. */
static void sparkle(kso_canvas_t *c, int cx, int cy, int s) {
    kso_hline(c, cx - s, cy, 2 * s + 1, true);
    kso_vline(c, cx, cy - s, 2 * s + 1, true);
    int d = s / 2 + 1;
    kso_px(c, cx - d, cy - d, true);
    kso_px(c, cx + d, cy - d, true);
    kso_px(c, cx - d, cy + d, true);
    kso_px(c, cx + d, cy + d, true);
}

/* Screentone dot field, denser toward the top of the 96 px sky band. */
static void screentone(kso_canvas_t *c) {
    for (int y = 0; y < 96; y += 3) {
        int t = (96 - y) * 2;                        /* 2..192 */
        for (int x = 0; x < (int)KSO_WIDTH; x += 3) {
            unsigned h = (unsigned)x * 37u + (unsigned)y * 17u + 11u;
            if ((int)(h % 200u) < t) kso_px(c, x, y, true);
        }
    }
}

static void draw_wpm3(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    screentone(c);

    bool flash = since_press(s) < 600u;
    int count = 4 + (int)s->wpm / 16;               /* 4..12 */
    if (count > 12) count = 12;
    for (int i = 0; i < count; i++) {
        uint32_t h = (uint32_t)i * 2654435761u + 999u;
        int sx = 4 + (int)((h >> 20) % 56u);
        int sy = 6 + (int)((h >> 12) % 78u);
        int sz;
        if (flash) {
            sz = 3;                                 /* press flashes all */
        } else {
            int tw = kso_sin32(s->now_ms / 150u + (uint32_t)i * 7u);
            sz = 1 + (tw + 127) / 85;                /* 1..3 twinkle */
        }
        sparkle(c, sx, sy, sz);
    }

    kso_draw_text_centered(c, 32, 110, "KIRA KIRA", true);
    kso_draw_text(c, 4, 120, "WPM", true);
    draw_wpm3(c, 26, 120, s->wpm);
}

/* Small cat inside a 16x11 box at (x, y). */
static void cat(kso_canvas_t *c, int x, int y) {
    kso_round_rect(c, x + 2, y + 3, 12, 8, 3, true);            /* head */
    kso_line(c, x + 3, y + 4, x + 1, y, true);                  /* ears */
    kso_line(c, x + 4, y + 2, x + 3, y + 4, true);
    kso_line(c, x + 13, y + 4, x + 15, y, true);
    kso_line(c, x + 12, y + 2, x + 13, y + 4, true);
    kso_px(c, x + 5, y + 6, true);                              /* eyes */
    kso_px(c, x + 10, y + 6, true);
    kso_px(c, x + 7, y + 8, true);                              /* mouth */
    kso_px(c, x + 8, y + 8, true);
    kso_hline(c, x - 1, y + 6, 3, true);                       /* whiskers */
    kso_hline(c, x + 16, y + 6, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "KIRA", true);

    /* a few static stars */
    for (int i = 0; i < 8; i++) {
        uint32_t h = (uint32_t)i * 748796421u + 55u;
        kso_px(c, 3 + (int)((h >> 20) % 58u), 14 + (int)((h >> 12) % 18u), true);
    }

    /* one giant sparkle, 3-frame pulse */
    int f = (int)((s->now_ms / 220u) % 3u);
    int sz = f == 1 ? 11 : (f == 2 ? 7 : 4);
    sparkle(c, 32, 48, sz);
    if (f == 1) {                               /* big frame gets extra diagonals */
        for (int k = 2; k <= 5; k++) {
            kso_px(c, 32 - k, 48 - k, true);
            kso_px(c, 32 + k, 48 - k, true);
            kso_px(c, 32 - k, 48 + k, true);
            kso_px(c, 32 + k, 48 + k, true);
        }
    }

    cat(c, 24, 92);
    kso_hline(c, 0, 108, (int)KSO_WIDTH, true);
    kso_draw_text(c, 4, 116, "WPM", true);
    draw_wpm3(c, 26, 116, s->wpm);
    const char *key = s->last_key[0] ? s->last_key : "-";
    kso_draw_text(c, 46, 116, key, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
