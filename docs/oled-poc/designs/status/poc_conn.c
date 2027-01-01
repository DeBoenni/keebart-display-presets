// Animation: balanced
/*
 * PoC 75 — "Link Panel" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the panel performs one-shot eased beats on presses and
 * state changes, then holds still. The chain glyph is two interlocking
 * rounded rects — the same arc/link weaving idiom as TurtleAnimations
 * legacy/arc_weave.py.
 *
 * Left:  big chain-link glyph, WPM-derived signal bars, USB/BLE pill.
 * Right: link uptime mm:ss, last key + age in seconds, layer-name marquee,
 *        link state dot.
 *
 * Motion: ease-in-out for the pulse travel (a move that stays on screen),
 *         ease-out for every entrance; no stray linear motion.
 *         Hero:    the link pulse — on each press a dot travels from the
 *                  left link to the right link along an arc (perpendicular
 *                  sine offset, 4 px) on an ease-in-out curve over 300 ms,
 *                  after a 100 ms anticipation slide backward along the
 *                  path; a Bayer-dithered ghost trail follows it.
 *         Support: the signal bars — newly-lit bars grow upward on an
 *                  ease-out over 200 ms, staggered 100 ms each, starting
 *                  100 ms after the pulse lands (follow-through); the link
 *                  state dot Bayer-fades on toggles.
 *         Texture: none — the panel holds still between beats (restraint).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define CONN_PULSE_ANTIC_MS 100u
#define CONN_PULSE_MOVE_MS  300u
#define CONN_BAR_DELAY_MS   500u   /* follow-through: 100 ms after the pulse
                                      lands (100 + 300 + 100) */
#define CONN_BAR_STAGGER_MS 100u
#define CONN_BAR_GROW_MS    200u
#define CONN_DOT_FADE_MS    200u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Symmetric ease-in-out built on the half-sine: slow start, fast middle,
   slow settle. Maps t in [0,256] to [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;
    return 128 - (kso_sin32((uint32_t)(phase + 8)) * 128) / 127;
}

/* Decimal text for v without leading zeros; returns the length. */
static int fmt_u32(char *buf, uint32_t v) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = rev[n - 1 - i];
    buf[n] = '\0';
    return n;
}

/* mm:ss for a second count, always two digits per field. */
static void fmt_mmss(char *buf, uint32_t sec) {
    uint32_t mm = sec / 60u;
    uint32_t ss = sec % 60u;
    buf[0] = (char)('0' + (mm / 10u) % 10u);
    buf[1] = (char)('0' + mm % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + (ss / 10u) % 10u);
    buf[4] = (char)('0' + ss % 10u);
    buf[5] = '\0';
}

/* One 5x7 glyph at 2x: ten pixels wide, fourteen tall. */
static void big_glyph(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

/* 2x text centered on cx; the 2x width is exactly 2 * kso_text_width(text). */
static void big_text(kso_canvas_t *c, int cx, int y, const char *text) {
    int x = cx - kso_text_width(text);
    for (int i = 0; text[i] != '\0'; i++) big_glyph(c, x + i * 12, y, text[i]);
}

/* Wrap-safe press age; false when the timestamp is unknown or future. */
static bool press_age(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || elapsed > 0x7fffffffu) return false;
    *age = elapsed;
    return true;
}

/* Pulse position along the chain path at path parameter u (can be negative
 * during the anticipation slide). The path arcs 4 px perpendicular via the
 * sine table, so the dot curves instead of sliding straight. */
static void pulse_xy(int u, int *x, int *y) {
    int uu = u < 0 ? 0 : (u > 256 ? 256 : u);
    *x = 21 + (22 * u) / 256;
    *y = 44 + (8 * u) / 256 + (kso_sin32((uint32_t)((uu * 16) / 256)) * 4) / 127;
}

/* Hero: the link pulse with anticipation, arc, and dithered ghost trail. */
static void draw_pulse(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = 0u;
    if (!press_age(s, &age) || age >= 500u) return;
    int u;
    if (age < CONN_PULSE_ANTIC_MS) {
        u = -24;                    /* anticipation: slide back along path */
    } else {
        uint32_t t = age - CONN_PULSE_ANTIC_MS;
        if (t > CONN_PULSE_MOVE_MS) t = CONN_PULSE_MOVE_MS;
        u = ease_in_out((int)(t * 256u / CONN_PULSE_MOVE_MS));
    }
    /* Ghost trail: three trailing samples at decaying Bayer densities. */
    for (int g = 3; g >= 1; g--) {
        int ug = u - g * 40;
        if (ug <= 0) continue;
        int gx, gy;
        pulse_xy(ug, &gx, &gy);
        if (fade_hit(gx, gy, 12 - g * 4)) kso_px(c, gx, gy, true);
    }
    int x, y;
    pulse_xy(u, &x, &y);
    kso_fill_circle(c, x, y, 1, true);
}

/* Signal-bar clock: newly-lit bars grow on a stagger after the pulse lands. */
static struct {
    int lit;
    int prev;
    uint32_t ms;
    uint8_t primed;
} bars;

static void draw_signal_bars(kso_canvas_t *c, const kso_state_t *s, int lit) {
    if (bars.primed == 0u || bars.lit != lit) {
        bars.prev = bars.primed ? bars.lit : lit;
        bars.lit = lit;
        bars.ms = s->now_ms;
        bars.primed = 1u;
    }
    uint32_t age = s->now_ms - bars.ms;
    for (int i = 0; i < 5; i++) {
        int x = 6 + i * 11;
        int h_full = 5 + i * 4;
        if (i < lit) {
            bool is_new = i >= bars.prev;
            if (is_new && age < CONN_BAR_DELAY_MS + 500u) {
                uint32_t start = CONN_BAR_DELAY_MS +
                                 (uint32_t)(i - bars.prev) * CONN_BAR_STAGGER_MS;
                if (age < start) {
                    kso_rect(c, x, 102 - h_full, 8, h_full, true);
                    continue;
                }
                uint32_t t = age - start;
                if (t > CONN_BAR_GROW_MS) t = CONN_BAR_GROW_MS;
                int p = ease_out((int)(t * 256u / CONN_BAR_GROW_MS));
                int h = (h_full * p) / 256;
                if (h < 1) h = 1;
                kso_fill_rect(c, x, 102 - h, 8, h, true);
                continue;
            }
            kso_fill_rect(c, x, 102 - h_full, 8, h_full, true);
        } else {
            kso_rect(c, x, 102 - h_full, 8, h_full, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "LINK", true);
    kso_hline(c, 2, 11, 60, true);

    /* chain glyph: two interlocking oval links with punched holes */
    kso_round_rect(c, 8, 36, 26, 16, 8, true);
    kso_round_rect(c, 30, 44, 26, 16, 8, true);
    kso_round_rect(c, 13, 40, 16, 8, 4, false);
    kso_round_rect(c, 35, 48, 16, 8, 4, false);

    draw_pulse(c, s);

    /* signal bars from WPM: 1..5 bars */
    kso_draw_text_centered(c, 32, 68, "SIGNAL", true);
    int lit = 1;
    if (s->wpm >= 25u) lit++;
    if (s->wpm >= 50u) lit++;
    if (s->wpm >= 75u) lit++;
    if (s->wpm >= 100u) lit++;
    draw_signal_bars(c, s, lit);
    kso_hline(c, 2, 103, 60, true);

    /* link medium pill, derived from press parity (deterministic) */
    const char *medium = ((s->left_presses + s->right_presses) & 1u) ? "BLE" : "USB";
    kso_round_rect(c, 12, 111, 40, 13, 6, true);
    kso_draw_text_centered(c, 32, 114, medium, true);
}

/* Link-dot clock for the Bayer fade on state toggles. */
static struct {
    uint8_t active;
    uint32_t ms;
    uint8_t primed;
} dot;

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "UPTIME", true);

    char t[6];
    fmt_mmss(t, s->now_ms / 1000u);
    big_text(c, 32, 14, t);
    kso_hline(c, 2, 32, 60, true);

    /* wrap-safe last-key age; the idle harness frame has last_press in the future */
    bool have = s->last_press_ms != 0u && s->now_ms >= s->last_press_ms;
    uint32_t age = have ? (s->now_ms - s->last_press_ms) / 1000u : 0u;

    kso_draw_text(c, 3, 40, "KEY", true);
    kso_draw_text(c, 30, 40, s->last_key[0] ? s->last_key : "-", true);
    kso_draw_text(c, 3, 52, "AGE", true);
    if (have) {
        char a[8];
        int n = fmt_u32(a, age);
        a[n] = 'S';
        a[n + 1] = '\0';
        kso_draw_text(c, 30, 52, a, true);
    } else {
        kso_draw_text(c, 30, 52, "--", true);
    }
    kso_hline(c, 2, 64, 60, true);

    kso_draw_text(c, 3, 72, "LAYER", true);
    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    kso_rect(c, 2, 82, 60, 13, true);
    kso_draw_marquee_centered(c, 3, 58, 85, nm, s->now_ms, true);

    bool active = s->wpm > 0u || (have && age < 5u);
    if (dot.primed == 0u || dot.active != (uint8_t)active) {
        dot.active = (uint8_t)active;
        dot.ms = s->now_ms;
        dot.primed = 1u;
    }
    uint32_t dage = s->now_ms - dot.ms;
    int level = 16;
    if (dage < CONN_DOT_FADE_MS) {
        level = (int)(dage * 16u / CONN_DOT_FADE_MS);
    }
    if (active) {
        /* filled dot Bayer-fades in on the toggle */
        for (int dy = -3; dy <= 3; dy++) {
            for (int dx = -3; dx <= 3; dx++) {
                if (dx * dx + dy * dy <= 9 && fade_hit(8 + dx, 115 + dy, level)) {
                    kso_px(c, 8 + dx, 115 + dy, true);
                }
            }
        }
    } else {
        kso_px(c, 5, 115, true);
        kso_px(c, 11, 115, true);
        kso_px(c, 8, 112, true);
        kso_px(c, 8, 118, true);
    }
    kso_draw_text(c, 16, 112, active ? "LINK OK" : "STANDBY", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
