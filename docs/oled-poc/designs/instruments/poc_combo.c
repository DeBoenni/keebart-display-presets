// Animation: always
/*
 * PoC 47 — "Combo Meter" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated typing gauge. A small static simulation watches the press
 * counters: every new press while the burst is alive adds to the combo, and
 * once typing stops for COMBO_DECAY_MS the combo drains at one point per
 * COMBO_DRAIN_MS of silence. The sim only advances when now_ms moves forward
 * (wrap-safe delta), so repeated renders at the same timestamp give the
 * identical frame.
 *
 * Left:  vertical combo tube filled from the bottom by the combo count,
 *        segment ticks, a scan dash, a travelling spark, a base pulse and a
 *        burst flash while keys keep landing.
 * Right: big combo number, session best, a decay bar that empties as the
 *        burst fades, wpm-driven burst pips with a chase pixel, WPM + keys.
 */
#include "oled_canvas.h"

#define COMBO_MAX      60u   /* combo value that fills the whole tube */
#define COMBO_DECAY_MS 1800u /* silence before the combo starts draining */
#define COMBO_DRAIN_MS 220u  /* extra silence that costs one combo point */

static uint32_t last_seen_ms;  /* last now_ms the sim advanced at */
static uint32_t seen_presses;  /* press total when the sim last ran */
static uint8_t  primed;        /* seen_presses has a baseline */
static uint16_t combo;         /* current combo count */
static uint16_t best;          /* best combo this session */

/* Advance the sim only when now_ms strictly moves forward (wrap-safe), so the
   same now_ms always renders the identical frame. */
static void sim_advance(const kso_state_t *s) {
    uint32_t d = s->now_ms - last_seen_ms;
    if (d == 0u || d > 0x80000000u) return;
    uint32_t total = s->left_presses + s->right_presses;
    if (primed == 0u) {
        primed = 1u;
        seen_presses = total;
    } else if (total > seen_presses) {
        uint32_t c = (uint32_t)combo + (total - seen_presses);
        combo = c > 999u ? 999u : (uint16_t)c;
        seen_presses = total;
        if (combo > best) best = combo;
    } else if (s->last_press_ms != 0u) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since > COMBO_DECAY_MS) {
            uint32_t drain = (since - COMBO_DECAY_MS) / COMBO_DRAIN_MS;
            combo = drain >= (uint32_t)combo ? 0u : (uint16_t)(combo - drain);
        }
    }
    last_seen_ms = s->now_ms;
}

/* 0..6: how fresh the last key press still is. */
static int recency(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0;
    uint32_t since = s->now_ms - s->last_press_ms;
    if (since >= 2500u) return 0;
    return (int)((2500u - since) / 400u);
}

/* 0..8: typing energy from wpm + recency (drives pips/flash, never layout). */
static int energy(const kso_state_t *s) {
    int e = (int)s->wpm / 12 + recency(s);
    return e > 8 ? 8 : e;
}

static int put_ch(char *dst, int cap, int at, char ch) {
    if (at < cap - 1) dst[at++] = ch;
    dst[at] = '\0';
    return at;
}

static int put_str(char *dst, int cap, int at, const char *src) {
    while (*src != '\0') at = put_ch(dst, cap, at, *src++);
    return at;
}

static int put_u32(char *dst, int cap, int at, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) return put_ch(dst, cap, at, '0');
    while (v > 0u && n < 10) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    while (n > 0) at = put_ch(dst, cap, at, tmp[--n]);
    return at;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    put_u32(buf, 11, 0, v);
    kso_draw_text(c, x, y, buf, true);
}

/* 3-digit number in 3x-scaled 5x7 font, centered on x=32. */
static void draw_big3(kso_canvas_t *c, int y, uint16_t v) {
    char n[4] = {
        (char)('0' + (v / 100u) % 10u),
        (char)('0' + (v / 10u) % 10u),
        (char)('0' + v % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    int x0 = 32 - (w * 3) / 2;
    for (const char *p = n; *p != '\0'; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + (int)(p - n) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

/* Thin ring: r=1 is a plus shape, r>=2 an outline circle. */
static void ring(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "COMBO", true);
    if (((s->now_ms / 300u) & 1u) == 0u) kso_px(c, 60, 2, true);

    /* combo tube: outline x 22..41, y 16..115; fill x 24..39 from the bottom */
    kso_rect(c, 22, 16, 20, 100, true);
    for (int y = 30; y <= 100; y += 14) kso_hline(c, 18, y, 3, true);

    uint32_t fill = combo;
    if (fill > COMBO_MAX) fill = COMBO_MAX;
    int fh = (int)(fill * 98u / COMBO_MAX);
    if (fh > 0) kso_fill_rect(c, 24, 115 - fh, 16, fh, true);
    /* burst flash just above the fill while keys are landing */
    if (recency(s) > 0 && fh > 0 && ((s->now_ms / 300u) & 1u) == 0u) {
        kso_hline(c, 22, 115 - fh - 1, 20, true);
    }
    /* scan dash travelling inside the tube */
    int ys = 17 + (int)((s->now_ms / 50u) % 98u);
    kso_hline(c, 24, ys, 4, true);
    /* spark travelling beside the tube */
    int spark_y = 16 + (int)((s->now_ms / 40u) % 100u);
    kso_vline(c, 44, spark_y, 3, true);
    kso_px(c, 45, spark_y + 1, true);
    /* base pulse while a burst is alive */
    if (recency(s) > 0) ring(c, 32, 112, 2 + (int)((s->now_ms / 100u) % 4u));

    /* footer */
    char f[16];
    int at = 0;
    at = put_str(f, 16, at, recency(s) > 0 ? "BURST" : "IDLE");
    at = put_ch(f, 16, at, ' ');
    at = put_u32(f, 16, at, (s->left_presses + s->right_presses) % 1000u);
    kso_draw_text_centered(c, 32, 120, f, true);
    if (((s->now_ms / 300u) & 1u) == 0u) kso_hline(c, 0, 127, 64, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "COMBO", true);
    draw_big3(c, 14, combo);

    kso_draw_text(c, 2, 44, "BEST", true);
    draw_u32(c, 30, 44, best);

    /* decay bar: full right after a press, empty after COMBO_DECAY_MS */
    kso_draw_text(c, 2, 60, "DECAY", true);
    kso_rect(c, 2, 70, 60, 10, true);
    uint32_t w = 0u;
    if (s->last_press_ms != 0u) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < COMBO_DECAY_MS) w = (COMBO_DECAY_MS - since) * 58u / COMBO_DECAY_MS;
    }
    if (w > 58u) w = 58u;
    if (w > 0u) kso_fill_rect(c, 3, 71, (int)w, 8, true);

    /* burst pips: wpm + recency drive how many are lit */
    int e = energy(s);
    for (int i = 0; i < 8; i++) {
        int x = 2 + i * 7;
        kso_rect(c, x, 90, 5, 5, true);
        if (i < e) kso_fill_rect(c, x + 1, 91, 3, 3, true);
    }
    kso_px(c, 2 + (int)((s->now_ms / 120u) % 56u), 99, true);

    kso_draw_text(c, 2, 108, "WPM", true);
    draw_u32(c, 26, 108, s->wpm);
    kso_draw_text(c, 2, 120, "KEYS", true);
    draw_u32(c, 30, 120, (s->left_presses + s->right_presses) % 100000u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    sim_advance(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
