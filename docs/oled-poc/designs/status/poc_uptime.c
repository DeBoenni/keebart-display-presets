// Animation: balanced
/*
 * PoC 30 — "Session Clock" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced-cadence session instrument: the clock ticks continuously, so the
 * panel redraws a few times per second. Pure function of now_ms + state —
 * the same now_ms renders the identical frame (no statics at all). The
 * blinking colon, the KPM sparkline phase and the scan dashes advance with
 * now_ms; wpm only scales the sparkline amplitude (intensity, never layout)
 * and typing recency comes from last_press_ms.
 *
 * Left:  big mm:ss session clock since power-on (colon blinks every 500 ms)
 *        and a 32-column KPM sparkline, plus last key and an "AGO x.xS"
 *        recency readout.
 * Right: layer pill, total / L / R key counters with mini split bars, big
 *        WPM digits, a moving scan-dash line and the same AGO readout with a
 *        blink dot.
 */
#include "oled_canvas.h"

/* Saturate press counters so products like v*100 stay inside int32. */
static uint32_t cap_p(uint32_t v) {
    return v > 99999u ? 99999u : v;
}

static int u32_into(char *buf, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) { buf[0] = '0'; return 1; }
    while (v > 0u) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    for (int k = 0; k < n; k++) buf[k] = tmp[n - 1 - k];
    return n;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int n = u32_into(buf, v);
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

static int big_width(const char *t, int scale) {
    int n = 0;
    while (t[n]) n++;
    return n > 0 ? n * 6 * scale - scale : 0;
}

static void draw_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned char)'?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void draw_big(kso_canvas_t *c, int x, int y, const char *t, int scale, bool on) {
    for (; *t; t++, x += 6 * scale) draw_big_char(c, x, y, *t, scale, on);
}

/* mm:ss since boot at 2x, minutes wrap at 100, colon blinks every 500 ms. */
static void draw_clock(kso_canvas_t *c, int cx, int y, uint32_t now_ms) {
    uint32_t total = now_ms / 1000u;
    uint32_t mm = total / 60u;
    uint32_t ss = total % 60u;
    if (mm > 99u) mm = 99u;
    char buf[6];
    buf[0] = (char)('0' + (mm / 10u) % 10u);
    buf[1] = (char)('0' + mm % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + (ss / 10u) % 10u);
    buf[4] = (char)('0' + ss % 10u);
    buf[5] = '\0';
    bool colon_on = ((now_ms / 500u) & 1u) == 0u;
    int x = cx - big_width(buf, 2) / 2;
    for (int i = 0; buf[i]; i++, x += 12) {
        if (buf[i] == ':' && !colon_on) continue;
        draw_big_char(c, x, y, buf[i], 2, true);
    }
}

/* 32-column KPM sparkline; wpm scales the amplitude only, never the layout. */
static void sparkline(kso_canvas_t *c, uint32_t now_ms, uint8_t wpm) {
    int amp = 4 + (int)wpm / 10;                /* 4..29 */
    kso_hline(c, 2, 78, 60, true);
    for (int i = 0; i < 32; i++) {
        int x = 2 + i * 2;
        int v = 18 + (kso_sin32(now_ms / 160u + (uint32_t)i * 5u) * amp) / 127;
        if (v < 2) v = 2;
        if (v > 34) v = 34;
        kso_vline(c, x, 78 - v, v, true);
    }
}

/* "AGO x.xS" from last_press_ms (wrap-safe; "--" when unknown/stale). */
static void draw_ago(kso_canvas_t *c, int x, int y, const kso_state_t *s) {
    char buf[10];
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        buf[0] = 'A'; buf[1] = 'G'; buf[2] = 'O'; buf[3] = ' ';
        buf[4] = (char)('0' + (since / 1000u) % 10u);
        buf[5] = '.';
        buf[6] = (char)('0' + (since / 100u) % 10u);
        buf[7] = 'S';
        buf[8] = '\0';
    } else {
        buf[0] = 'A'; buf[1] = 'G'; buf[2] = 'O'; buf[3] = ' ';
        buf[4] = '-'; buf[5] = '-'; buf[6] = '\0';
    }
    kso_draw_text(c, x, y, buf, true);
}

/* Short moving dash line — a scan marker that proves the panel is alive. */
static void scan_dashes(kso_canvas_t *c, int y, uint32_t now_ms) {
    for (int k = 0; k < 7; k++) {
        int x = (int)((now_ms / 90u + (uint32_t)k * 9u) % 64u);
        kso_px(c, x, y, true);
        kso_px(c, x, y + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "SESSION", true);
    draw_clock(c, 32, 12, s->now_ms);
    kso_hline(c, 2, 34, 60, true);

    sparkline(c, s->now_ms, s->wpm);
    kso_draw_text(c, 2, 84, "KPM", true);
    draw_u32(c, 40, 84, (uint32_t)s->wpm * 5u);

    kso_hline(c, 2, 94, 60, true);
    kso_draw_text(c, 2, 100, "KEY", true);
    if (s->last_key[0]) {
        char kb[11];
        int k = 0;
        while (s->last_key[k] && k < 10) { kb[k] = s->last_key[k]; k++; }
        kb[k] = '\0';
        kso_draw_text(c, 26, 100, kb, true);
    } else {
        kso_draw_text(c, 26, 100, "-", true);
    }
    draw_ago(c, 2, 114, s);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "STATS", true);
    scan_dashes(c, 10, s->now_ms);

    /* layer pill */
    kso_fill_round_rect(c, 2, 16, 60, 14, 4, true);
    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    char lb[10];
    int k = 0;
    while (nm[k] && k < 9) { lb[k] = nm[k]; k++; }
    lb[k] = '\0';
    kso_draw_text_centered(c, 32, 19, lb, false);

    kso_hline(c, 2, 36, 60, true);

    uint32_t l = cap_p(s->left_presses);
    uint32_t r = cap_p(s->right_presses);
    uint32_t total = l + r;

    kso_draw_text(c, 2, 44, "KEYS", true);
    draw_u32(c, 30, 44, total);

    kso_draw_text(c, 2, 58, "L", true);
    draw_u32(c, 12, 58, l);
    kso_draw_text(c, 2, 72, "R", true);
    draw_u32(c, 12, 72, r);

    /* mini split bars next to the L/R counters */
    kso_rect(c, 28, 59, 34, 6, true);
    kso_rect(c, 28, 73, 34, 6, true);
    if (total > 0u) {
        int fl = (int)((l * 32u) / total);
        int fr = (int)((r * 32u) / total);
        if (fl > 32) fl = 32;
        if (fr > 32) fr = 32;
        if (fl > 0) kso_fill_rect(c, 29, 60, fl, 4, true);
        if (fr > 0) kso_fill_rect(c, 29, 74, fr, 4, true);
    }

    kso_hline(c, 2, 86, 60, true);
    kso_draw_text(c, 2, 94, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    draw_big(c, 32 - big_width(n, 2) / 2, 102, n, 2, true);

    /* blink dot + recency readout */
    if (((s->now_ms / 500u) & 1u) == 0u) kso_fill_rect(c, 2, 118, 4, 7, true);
    draw_ago(c, 12, 118, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
