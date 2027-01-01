// Animation: always
/*
 * PoC 7 — "DVD Screensaver" (OLED 64x128, Sofle Choc Pro).
 *
 * The classic bouncing DVD logo, fully deterministic from now_ms. Each axis
 * is an eased traverse with an integer millisecond interval chosen so wall
 * bounces land on whole milliseconds; the combined pattern repeats every
 * SUPER ms, so all position math is done modulo the super period (bounded,
 * no overflow). Every wall hit flips the logo between outline and inverted,
 * and corner hits (both axes bouncing in the same instant) are counted with
 * a closed-form division by lcm(bounce intervals) — no simulation loop needed.
 *
 * Left:  1x speed logo in a full-height arena, corner counter in the header.
 *        x bounce every 1300 ms, y every 1700 ms, super period 44200 ms,
 *        corner every 22100 ms.
 * Right: 2x speed logo with a short ghost trail; x bounce every 650 ms,
 *        y every 1150 ms, super period 29900 ms, corner every 14950 ms;
 *        bounce counter + WPM in the footer.
 *
 * Motion: HERO = the logo. Each wall-to-wall traverse runs on an ease-in-out
 *   curve (kso_sin32 S-curve), so the logo decelerates into the wall and
 *   accelerates away — no more constant-velocity triangle wave. Wall-hit
 *   times are unchanged, so the corner counter math still holds.
 *   Anticipation: 100 ms before impact the logo stretches 1 px toward the
 *   wall being approached. Impact + follow-through: 100 ms after contact it
 *   squashes 1 px against the wall, then recovers. SUPPORT = a Bayer-dithered
 *   impact flash on the contacted wall, fading over 200 ms. TEXTURE = the
 *   ghost trail (right half), lagging 100/200/300 ms and fading by Bayer
 *   density. One wow moment: the style flip on wall contact. All durations
 *   are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* ---------- motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------- */

/* t in [0,256] -> [0,256]. Half-sine S-curve: 128 - cos(pi*t/256), linearly
 * interpolated between kso_sin32 table entries. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    uint32_t ph = (uint32_t)t / 16u;
    uint32_t frac = (uint32_t)t % 16u;
    int a = kso_sin32(ph + 8u);
    int b = kso_sin32(ph + 9u);
    int s = a + ((b - a) * (int)frac) / 16;
    return 128 - (s * 128) / 127;
}

/* 4x4 Bayer ordered dither: simulates opacity levels 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return (int)BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < level;
}

#define LOGO_W 21
#define LOGO_H 12

/* left half (1x): arena rect (1,10,62,116) -> inner 60x114 px */
#define L_SPAN_X 39           /* (60-21) px */
#define L_SPAN_Y 102          /* (114-12) px */
#define L_IV_X 1300u          /* x bounce every 1300 ms */
#define L_IV_Y 1700u          /* y bounce every 1700 ms */
#define L_SUPER 44200u        /* lcm(2*1300, 2*1700) */
#define L_CORNER_IV 22100u    /* lcm(1300, 1700) */

/* right half (2x): arena rect (1,10,62,106) -> inner 60x104 px */
#define R_SPAN_X 39
#define R_SPAN_Y 92           /* (104-12) px */
#define R_IV_X 650u
#define R_IV_Y 1150u
#define R_SUPER 29900u        /* lcm(1300, 2300) */
#define R_CORNER_IV 14950u    /* lcm(650, 1150) */

/* Eased axis: position in px within [0, span]. Each traverse runs on an
 * ease-in-out curve — decelerate into the wall, accelerate away. Traverse
 * boundaries (wall hits) are unchanged versus the old triangle wave. */
static int eased_axis(uint32_t t, uint32_t iv_ms, int span_px) {
    uint32_t seg = t / iv_ms;
    uint32_t local = t % iv_ms;
    int eased = ease_in_out((int)(local * 256u / iv_ms));
    int pos = eased * span_px / 256;
    return (seg & 1u) != 0u ? span_px - pos : pos;
}

/* Squash & stretch around wall contact (1 px steps per the spec).
 *   last 100 ms of a traverse: anticipation — stretch 1 px toward the wall
 *   first 100 ms of a traverse: impact — squash 1 px against the wall hit
 *   otherwise: neutral. Sets the leading-edge offset and size delta. */
static void axis_shape(uint32_t t, uint32_t iv_ms, int *d_pos, int *d_size) {
    uint32_t seg = t / iv_ms;
    uint32_t local = t % iv_ms;
    bool forward = (seg & 1u) == 0u;   /* position increasing this traverse */
    if (local >= iv_ms - 100u) {
        *d_pos = forward ? 0 : -1;     /* stretch toward the approached wall */
        *d_size = 1;
    } else if (local < 100u) {
        *d_pos = forward ? 0 : 1;      /* squash against the wall just hit */
        *d_size = -1;
    } else {
        *d_pos = 0;
        *d_size = 0;
    }
}

/* SUPPORT layer: dithered impact flash along the wall the logo just hit,
 * fading over 200 ms by Bayer density. */
static void wall_flash_x(kso_canvas_t *c, uint32_t t, uint32_t iv_ms, int span_px,
                         int wall_min_x, int logo_y) {
    uint32_t local = t % iv_ms;
    if (local >= 200u) return;
    uint32_t seg = t / iv_ms;
    int level = (int)((200u - local) * 16u / 200u);
    int wall_x = (seg & 1u) != 0u ? wall_min_x + span_px + LOGO_W - 1 : wall_min_x;
    for (int y = logo_y; y < logo_y + LOGO_H; y++) {
        if (dither_on(wall_x, y, level)) kso_px(c, wall_x, y, true);
    }
}

static void wall_flash_y(kso_canvas_t *c, uint32_t t, uint32_t iv_ms, int span_px,
                         int wall_min_y, int logo_x) {
    uint32_t local = t % iv_ms;
    if (local >= 200u) return;
    uint32_t seg = t / iv_ms;
    int level = (int)((200u - local) * 16u / 200u);
    int wall_y = (seg & 1u) != 0u ? wall_min_y + span_px + LOGO_H - 1 : wall_min_y;
    for (int x = logo_x; x < logo_x + LOGO_W; x++) {
        if (dither_on(x, wall_y, level)) kso_px(c, x, wall_y, true);
    }
}

static void draw_logo(kso_canvas_t *c, int x, int y, int w, int h, bool inverted) {
    kso_rect(c, x, y, w, h, true);
    if (inverted) {
        kso_fill_rect(c, x + 1, y + 1, w - 2, h - 2, true);
        kso_draw_text(c, x + 2, y + 3, "DVD", false);
    } else {
        kso_draw_text(c, x + 2, y + 3, "DVD", true);
    }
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % L_SUPER;
    int dx, dw, dy, dh;
    axis_shape(t, L_IV_X, &dx, &dw);
    axis_shape(t, L_IV_Y, &dy, &dh);
    int x = 2 + eased_axis(t, L_IV_X, L_SPAN_X) + dx;
    int y = 11 + eased_axis(t, L_IV_Y, L_SPAN_Y) + dy;
    /* flip style on every wall hit; per super period the hit count is even,
       so the parity stays consistent across periods */
    bool inv = (((s->now_ms / L_IV_X) + (s->now_ms / L_IV_Y)) & 1u) != 0u;

    kso_draw_text(c, 2, 1, "DVD", true);
    kso_draw_text(c, 32, 1, "C", true);
    draw_u32(c, 38, 1, (s->now_ms / L_CORNER_IV) % 10000u);

    kso_rect(c, 1, 10, 62, 116, true);
    wall_flash_x(c, t, L_IV_X, L_SPAN_X, 2, y);
    wall_flash_y(c, t, L_IV_Y, L_SPAN_Y, 11, x);
    draw_logo(c, x, y, LOGO_W + dw, LOGO_H + dh, inv);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % R_SUPER;
    int dx, dw, dy, dh;
    axis_shape(t, R_IV_X, &dx, &dw);
    axis_shape(t, R_IV_Y, &dy, &dh);
    int x = 2 + eased_axis(t, R_IV_X, R_SPAN_X) + dx;
    int y = 11 + eased_axis(t, R_IV_Y, R_SPAN_Y) + dy;
    bool inv = (((s->now_ms / R_IV_X) + (s->now_ms / R_IV_Y)) & 1u) != 0u;

    /* TEXTURE / follow-through: ghost trail lagging 100/200/300 ms behind
     * the hero, fading by Bayer density instead of binary on/off. */
    for (int k = 3; k >= 1; k--) {
        uint32_t past = (t + R_SUPER - (uint32_t)k * 100u) % R_SUPER;
        int gx = 2 + eased_axis(past, R_IV_X, R_SPAN_X);
        int gy = 11 + eased_axis(past, R_IV_Y, R_SPAN_Y);
        int level = 12 - k * 3;                  /* 9, 6, 3 */
        for (int j = 0; j < 3; j++) {
            for (int i = 0; i < 3; i++) {
                if (dither_on(gx + i, gy + j, level)) kso_px(c, gx + i, gy + j, true);
            }
        }
    }

    kso_draw_text(c, 2, 1, "2X", true);
    kso_draw_text(c, 32, 1, "C", true);
    draw_u32(c, 38, 1, (s->now_ms / R_CORNER_IV) % 10000u);

    kso_rect(c, 1, 10, 62, 106, true);
    wall_flash_x(c, t, R_IV_X, R_SPAN_X, 2, y);
    wall_flash_y(c, t, R_IV_Y, R_SPAN_Y, 11, x);
    draw_logo(c, x, y, LOGO_W + dw, LOGO_H + dh, inv);

    /* footer: total wall bounces + WPM */
    kso_draw_text(c, 2, 119, "B", true);
    draw_u32(c, 8, 119, ((s->now_ms / R_IV_X) + (s->now_ms / R_IV_Y)) % 10000u);
    kso_draw_text(c, 34, 119, "W", true);
    draw_u32(c, 40, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
