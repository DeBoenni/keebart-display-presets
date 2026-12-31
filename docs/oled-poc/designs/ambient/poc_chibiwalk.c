// Animation: balanced
/*
 * PoC 216 — "Chibi Stroll" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: while wpm > 0 the chibi walks (wpm sets the walking speed);
 * when wpm == 0 it stands and breathes in place. Poles and marquees are
 * driven by now_ms.
 *
 * Left:  a 12x16 chibi walking L<->R on a ground line over two parallax pole
 *        layers (far poles scroll at half speed), 4-frame walk cycle, idle
 *        breathing when wpm == 0.
 * Right: a 3x-scaled font marquee scrolling the layer name (or "CHIBI WALK"),
 *        a second marquee with a mood phrase, and a WPM speed bar.
 */
#include "oled_canvas.h"

#define GROUND_Y 106

static int wrap_mod(int v, int m) {
    int r = v % m;
    if (r < 0) r += m;
    return r;
}

/* One pole: vertical line of height h on the ground with a tip dot. */
static void pole(kso_canvas_t *c, int x, int h) {
    kso_vline(c, x, GROUND_Y - h, h, true);
    kso_px(c, x, GROUND_Y - h - 1, true);
}

/* 12x16 chibi at (x, y); frame 0..3 walk cycle when walking. */
static void draw_chibi(kso_canvas_t *c, int x, int y, int frame, bool walking) {
    kso_round_rect(c, x, y, 12, 8, 3, true);               /* head */
    kso_px(c, x + 3, y + 3, true);                         /* eyes */
    kso_px(c, x + 8, y + 3, true);
    if (walking) {
        kso_px(c, x + 5, y + 5, true);                      /* open mouth */
    } else {
        kso_hline(c, x + 4, y + 5, 4, true);                /* idle smile */
    }
    kso_rect(c, x + 2, y + 8, 8, 4, true);                  /* body */
    switch (frame) {                                        /* legs */
    case 0:
        kso_vline(c, x + 3, y + 12, 4, true);
        kso_vline(c, x + 8, y + 12, 4, true);
        break;
    case 1:
        kso_line(c, x + 3, y + 12, x + 1, y + 15, true);
        kso_line(c, x + 8, y + 12, x + 10, y + 15, true);
        break;
    case 2:
        kso_vline(c, x + 4, y + 12, 4, true);
        kso_vline(c, x + 7, y + 12, 4, true);
        break;
    default:
        kso_line(c, x + 3, y + 12, x + 5, y + 15, true);
        kso_line(c, x + 8, y + 12, x + 6, y + 15, true);
        break;
    }
    if (walking) {                                          /* arm swing */
        if (frame == 1 || frame == 2) kso_px(c, x - 1, y + 9, true);
        else kso_px(c, x + 12, y + 9, true);
    }
}

/* One 5x7 glyph at 3x. */
static void draw_glyph3(kso_canvas_t *c, int x, int y, char ch) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 3, y + row * 3, 3, 3, true);
            }
        }
    }
}

/* 3x marquee: text scrolls leftwards through the full 64 px width. */
static void marquee3(kso_canvas_t *c, const char *t, int y, uint32_t ms) {
    int w = kso_text_width(t) * 3;
    int period = w + 30;
    if (period <= 0) return;
    int shift = (int)((ms / 70u) % (uint32_t)period);
    for (int pass = 0; pass < 2; pass++) {
        int base = -shift + pass * period;
        for (int i = 0; t[i]; i++) {
            int gx = base + i * 18;
            if (gx > (int)KSO_WIDTH - 1) break;
            if (gx < -15) continue;
            draw_glyph3(c, gx, y, t[i]);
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
    int wpm = s->wpm > 120 ? 120 : (int)s->wpm;
    /* world scroll in px; wpm == 0 freezes the world, chibi idles */
    uint32_t scroll = (s->now_ms / 100u) * (uint32_t)(wpm > 0 ? 1 + wpm / 40 : 0);

    /* far parallax poles: every 28 px, half scroll */
    for (int i = 0; i < 5; i++) {
        int x = wrap_mod(i * 28 - (int)((scroll / 2u) % 84u), 84) - 10;
        pole(c, x, 12);
    }
    /* near poles: every 44 px, full scroll, taller */
    for (int i = 0; i < 4; i++) {
        int x = wrap_mod(i * 44 - (int)(scroll % 108u), 108) - 22;
        pole(c, x, 24);
    }
    kso_hline(c, 0, GROUND_Y, (int)KSO_WIDTH, true);

    int cx, frame = 0, bob = 0;
    bool walking = wpm > 0;
    if (walking) {
        int v = 1 + wpm / 40;                               /* px per 60 ms tick */
        uint32_t ticks = s->now_ms / 60u;
        int total = (int)KSO_WIDTH - 12;                    /* 52 px of travel */
        int pos = (int)((ticks * (uint32_t)v) % (uint32_t)(2 * total));
        cx = pos < total ? pos : 2 * total - pos;           /* ping-pong L<->R */
        frame = (int)((ticks * 3u) % 4u);                    /* 4-frame walk */
    } else {
        cx = 26;
        bob = kso_sin32(s->now_ms / 400u) / 100;           /* -1..1 breathing */
    }
    draw_chibi(c, cx, GROUND_Y - 16 + bob, frame, walking);

    kso_draw_text(c, 4, 120, "WPM", true);
    draw_wpm3(c, 26, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *lname = s->layer_name[0] ? s->layer_name : "CHIBI WALK";
    marquee3(c, lname, 24, s->now_ms);
    const char *mood = s->wpm == 0u ? "STANDING BY"
                     : (s->wpm > 80u ? "ZOOM ZOOM!" : "ON THE MOVE");
    marquee3(c, mood, 56, s->now_ms + 500u);

    /* speed bar from wpm (intensity, not layout) */
    kso_draw_text(c, 4, 96, "SPD", true);
    kso_rect(c, 4, 106, 56, 9, true);
    int w = s->wpm > 120 ? 120 : (int)s->wpm;
    if (w > 0) kso_fill_rect(c, 5, 107, w * 54 / 120, 7, true);

    kso_draw_text(c, 4, 120, "WPM", true);
    draw_wpm3(c, 26, 120, s->wpm);
    const char *key = s->last_key[0] ? s->last_key : "-";
    kso_draw_text(c, 46, 120, key, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
