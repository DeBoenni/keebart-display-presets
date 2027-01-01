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
 *
 * Motion: easing family = ease-out for the tube fill (300 ms into each new
 *         combo level) and the base pulse; continuous loops (scan dash,
 *         chase pixel) stay linear per spec. HERO = combo tube fill;
 *         SUPPORT = burst flash, burst pips (staggered 100 ms, cap 500 ms);
 *         TEXTURE = scan dash and travelling spark (sine glide). 
 *         Anticipation: a fresh press dips the fill 1 px for 100 ms before
 *         it rises. Follow-through: burst flash and base pulse fade through
 *         4x4 Bayer dither. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the tube fill and base pulse; fades use 4x4 Bayer ordered
 * dithering. Continuous loops (scan dash, chase pixel) stay linear per spec.
 * All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define COMBO_MAX      60u   /* combo value that fills the whole tube */
#define COMBO_DECAY_MS 1800u /* silence before the combo starts draining */
#define COMBO_DRAIN_MS 200u  /* extra silence that costs one combo point */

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

/* Wrap-safe ms since the last press; huge when there has never been one. */
static uint32_t press_age(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0xFFFFFFFFu;
    uint32_t age = s->now_ms - s->last_press_ms;
    return age < 0x80000000u ? age : 0xFFFFFFFFu;
}

static int fill_disp;        /* eased tube fill, combo units */
static int fill_from;
static int fill_target;
static uint32_t fill_start;
static bool fill_primed;

/* Tube fill easing: 300 ms ease-out into each new combo level, so the
 * column rises with weight instead of jumping on every press. */
static int combo_fill_eased(const kso_state_t *s, int target) {
    if (!fill_primed) {
        fill_primed = true;
        fill_disp = target;
        fill_from = target;
        fill_target = target;
        fill_start = s->now_ms;
    }
    if (target != fill_target) {
        fill_from = fill_disp;
        fill_target = target;
        fill_start = s->now_ms;
    }
    uint32_t el = s->now_ms - fill_start;
    if (el >= 300u) fill_disp = fill_target;
    else fill_disp = fill_from + (fill_target - fill_from) *
                     ease_out((int)(el * 256u / 300u)) / 256;
    return fill_disp;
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "COMBO", true);
    if (((s->now_ms / 300u) & 1u) == 0u) kso_px(c, 60, 2, true);

    /* combo tube: outline x 22..41, y 16..115; fill x 24..39 from the bottom */
    kso_rect(c, 22, 16, 20, 100, true);
    for (int y = 30; y <= 100; y += 14) kso_hline(c, 18, y, 3, true);

    int target = (int)(combo > COMBO_MAX ? COMBO_MAX : combo);
    int fh = combo_fill_eased(s, target) * 98 / (int)COMBO_MAX;
    /* Anticipation: a fresh press dips the fill 1 px for 100 ms before it
     * rises to the new combo level. */
    if (press_age(s) < 100u && fh > 1) fh -= 1;
    if (fh > 0) kso_fill_rect(c, 24, 115 - fh, 16, fh, true);
    /* Burst flash above the fill: Bayer-dithered fade over 500 ms after
     * each press (follow-through) instead of a hard blink. */
    uint32_t page = press_age(s);
    if (page < 500u && fh > 0) {
        int op = (int)((500u - page) * 16u / 500u);
        for (int i = 0; i < 20; i++) {
            if (dither_on(22 + i, 115 - fh - 1, op)) kso_px(c, 22 + i, 115 - fh - 1, true);
        }
    }
    /* scan dash travelling inside the tube (continuous loop: linear per spec) */
    int ys = 17 + (int)((s->now_ms / 50u) % 98u);
    kso_hline(c, 24, ys, 4, true);
    /* Spark beside the tube: sine glide, eased at both ends, instead of a
     * linear sawtooth. */
    int spark_y = 16 + (kso_sin32(s->now_ms / 60u) + 127) * 100 / 254;
    kso_vline(c, 44, spark_y, 3, true);
    kso_px(c, 45, spark_y + 1, true);
    /* Base pulse while a burst is alive: the ring expands with ease-out and
     * fades through Bayer dither over a 400 ms cycle. */
    if (recency(s) > 0) {
        uint32_t cyc = s->now_ms % 400u;
        int r = 2 + ease_out((int)(cyc * 256u / 400u)) * 3 / 256;
        int op = (int)((400u - cyc) * 16u / 400u);
        for (int dy = -r; dy <= r; dy++) {
            for (int dx = -r; dx <= r; dx++) {
                int d2 = dx * dx + dy * dy;
                if (d2 <= r * r && d2 >= r * r - r && dither_on(32 + dx, 112 + dy, op)) {
                    kso_px(c, 32 + dx, 112 + dy, true);
                }
            }
        }
    }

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

    /* burst pips: wpm + recency drive how many are lit; each pip lights
     * 100 ms after the previous one (stagger capped at 500 ms). */
    int e = energy(s);
    uint32_t page = press_age(s);
    for (int i = 0; i < 8; i++) {
        int x = 2 + i * 7;
        kso_rect(c, x, 90, 5, 5, true);
        uint32_t delay = (uint32_t)(i < 5 ? i : 5) * 100u;
        if (i < e && page >= delay) kso_fill_rect(c, x + 1, 91, 3, 3, true);
    }
    kso_px(c, 2 + (int)((s->now_ms / 100u) % 56u), 99, true);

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
