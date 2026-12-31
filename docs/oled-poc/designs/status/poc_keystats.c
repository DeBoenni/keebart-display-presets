// Animation: events
/*
 * PoC 26 — "Stat Sheet" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven: a frame is only painted when a counter, a lock, the layer or
 * the last key changes, so the panel stays blank-and-asleep while nothing
 * happens. No part of this layout reads now_ms.
 *
 * Left:  total press block, proportional L/R split bar, big last-key chip.
 * Right: WPM digits, per-half counters, lock chips, layer pill.
 */
#include "oled_canvas.h"

#define EDGE_X 3
#define EDGE_W 58

/* Keep absurd counters from overflowing the proportional split math. */
static uint32_t clamp_keys(uint32_t v) {
    return v > 99999u ? 99999u : v;
}

/* Decimal into buf (>= 11 bytes); returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    return buf + i;
}

/* Share label such as "L58%" (buf >= 7 bytes); returns the first character. */
static const char *fmt_pct(char *buf, char lead, uint32_t pct) {
    int i = 6;
    buf[i] = '\0';
    buf[--i] = '%';
    do {
        buf[--i] = (char)('0' + (pct % 10u));
        pct /= 10u;
    } while (pct > 0u && i > 1);
    buf[--i] = lead;
    return buf + i;
}

/* Integer-scaled 5x7 text: every font pixel becomes a scale x scale block. */
static void draw_scaled(kso_canvas_t *c, int x, int y, const char *text, int scale) {
    for (int n = 0; text[n]; n++) {
        unsigned char u = (unsigned char)text[n];
        if (u < 32u || u > 126u) u = '?';
        for (int col = 0; col < 5; col++) {
            uint8_t bits = KSO_FONT_5X7[u - 32u][col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + n * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, true);
                }
            }
        }
    }
}

static void draw_scaled_centered(kso_canvas_t *c, int cx, int y, const char *text, int scale) {
    draw_scaled(c, cx - kso_text_width(text) * scale / 2, y, text, scale);
}

/* Counter row: label on the left, digits right-aligned to the content edge. */
static void counter_row(kso_canvas_t *c, int y, const char *label, uint32_t v) {
    char buf[11];
    const char *num = fmt_u32(buf, v);
    int tw = kso_text_width(num);
    int scale = tw <= 2 ? 2 : 1;          /* 3+ digits need the room the label uses */
    kso_draw_text(c, EDGE_X, y + (scale == 2 ? 4 : 0), label, true);
    int dx = EDGE_X + EDGE_W - tw * scale;
    if (scale == 2) draw_scaled(c, dx, y, num, 2);
    else kso_draw_text(c, dx, y, num, true);
}

/* Small square chip: letter on a filled tile when the flag is set. */
static void lock_chip(kso_canvas_t *c, int x, const char *label, bool on) {
    if (on) {
        kso_fill_round_rect(c, x, 88, 13, 11, 3, true);
        kso_draw_text_centered(c, x + 6, 90, label, false);
    } else {
        kso_round_rect(c, x, 88, 13, 11, 3, true);
        kso_draw_text_centered(c, x + 6, 90, label, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t l = clamp_keys(s->left_presses);
    uint32_t r = clamp_keys(s->right_presses);
    uint32_t total = l + r;               /* <= 199998: the share below cannot overflow */
    char tbuf[11];

    kso_draw_text_centered(c, 32, 5, "TOTAL", true);
    draw_scaled_centered(c, 32, 14, fmt_u32(tbuf, total), 2);
    kso_hline(c, EDGE_X, 32, EDGE_W, true);

    /* Bar labels: rounded shares, which always fit one row at both ends. */
    if (total > 0u) {
        char lb[8], rb[8];
        uint32_t pl = (l * 100u + total / 2u) / total;
        const char *ls = fmt_pct(lb, 'L', pl);
        const char *rs = fmt_pct(rb, 'R', 100u - pl);
        kso_draw_text(c, EDGE_X, 38, ls, true);
        kso_draw_text(c, EDGE_X + EDGE_W - kso_text_width(rs), 38, rs, true);
    } else {
        kso_draw_text_centered(c, 32, 38, "NO KEYS", true);
    }

    /* Split bar: the left share fills from the left, the right share stays off. */
    kso_rect(c, EDGE_X, 46, EDGE_W, 10, true);
    int inner = EDGE_W - 2;
    if (total > 0u) {
        int wl = (int)((l * (uint32_t)inner + total / 2u) / total);   /* rounded share */
        if (wl == 0 && l > 0u) wl = 1;                               /* a live half always shows */
        if (wl > 0) kso_fill_rect(c, EDGE_X + 1, 47, wl, 8, true);
        if (wl > 0 && wl < inner) kso_vline(c, EDGE_X + 1 + wl, 46, 10, true);  /* split edge */
    }

    /* Last-key chip: shrink the type until the key fits the frame. */
    kso_round_rect(c, EDGE_X, 60, EDGE_W, 42, 6, true);
    const char *key = s->last_key[0] ? s->last_key : "READY";
    int kw = kso_text_width(key);
    int scale = 3;
    while (scale > 1 && kw * scale > EDGE_W - 8) scale--;
    int ky = 60 + (42 - 7 * scale) / 2;
    if (scale > 1) draw_scaled_centered(c, 32, ky, key, scale);
    else kso_draw_marquee_centered(c, EDGE_X + 3, EDGE_W - 6, ky, key, 0u, true);
    kso_draw_text_centered(c, 32, 110, "LAST KEY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[11];

    kso_draw_text_centered(c, 32, 4, "WPM", true);
    draw_scaled_centered(c, 32, 16, fmt_u32(buf, s->wpm), 3);
    kso_hline(c, EDGE_X, 40, EDGE_W, true);

    counter_row(c, 46, "LEFT", clamp_keys(s->left_presses));
    counter_row(c, 68, "RIGHT", clamp_keys(s->right_presses));

    /* Lock flags: N = num, C = caps, S = scroll, W = caps word. */
    lock_chip(c, EDGE_X, "N", (s->locks & KSO_LOCK_NUM) != 0);
    lock_chip(c, EDGE_X + 15, "C", (s->locks & KSO_LOCK_CAPS) != 0);
    lock_chip(c, EDGE_X + 30, "S", (s->locks & KSO_LOCK_SCROLL) != 0);
    lock_chip(c, EDGE_X + 45, "W", (s->locks & KSO_LOCK_CAPS_WORD) != 0);

    /* Layer pill. */
    kso_round_rect(c, EDGE_X, 104, EDGE_W, 16, 5, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, EDGE_X + 2, EDGE_W - 4, 108, lname, 0u, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
