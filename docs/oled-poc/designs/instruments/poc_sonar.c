// Animation: balanced
/*
 * PoC 50 — "Sonar" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttling once idle, so the sweep
 * coasts with the user. Every pixel derives from now_ms and the press
 * counters alone — no persistent statics, one state paints one frame.
 *
 * Left:  SONAR title, a 26 px-radius scope with two range rings and four
 *        bearing ticks. The sweep rotates once per 2400 ms (angle =
 *        (now_ms % 2400) * 360 / 2400) carrying a wedge plus a dotted
 *        trailing arc. Five contacts are hashed from the total press count
 *        (so they relocate whenever keys are pressed): each lights when the
 *        beam crosses it, then decays through Bayer dither over the next
 *        1.5 s.
 *        Below: CONTACTS count (total presses % 10) and a matching pip row.
 * Right: a bigger 30 px-radius scope with the same sweep and one tracked
 *        contact, boxed and labeled with the last key, filling briefly when
 *        the beam crosses it. Readouts: DEPTH (total keys), KTS (wpm), BRG
 *        (the contact's bearing) and the layer name.
 *
 * Motion: the beam rotation is a continuous loop and stays linear per spec
 *         (sonar_sin_deg already interpolates for smooth arcs). HERO = beam
 *         + fresh contact ping; SUPPORT = contact decay (Bayer-dithered
 *         density falloff over 1500 ms) and the tracked-contact label
 *         (settles 100 ms after the ping); TEXTURE = trailing arc dots.
 *         Follow-through: an ease-out ping ripple expands and fades over
 *         300 ms after each beam crossing. All durations are multiples of
 *         100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Contact decay and ping ripples fade via 4x4 Bayer ordered dithering; the
 * ripple radius eases out. The beam rotation is a continuous loop and stays
 * linear per spec. All durations are multiples of 100 ms.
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

#define SONAR_PERIOD_MS 2400u   /* one full sweep rotation */
#define SONAR_FADE_MS   1500u    /* contacts stay lit this long behind the beam */
#define SONAR_CONTACTS  5u       /* contacts on the left scope */

/* Avalanche-mixed integer hash: spreads the small press-count seeds wide. */
static uint32_t sonar_hash(uint32_t x) {
    x += 0x9E3779B9u;
    x ^= x >> 16; x *= 0x85EBCA6Bu;
    x ^= x >> 13; x *= 0xC2B2AE35u;
    x ^= x >> 16;
    return x;
}

/* Whole-degree sine, blended between the 32 kso_sin32 steps so the beam
   glides continuously instead of hopping 11.25 degrees per step. */
static int sonar_sin_deg(int deg) {
    int d = deg % 360;
    if (d < 0) d += 360;
    int idx = d * 32 / 360;
    int rem = d * 32 - idx * 360;
    int a = kso_sin32((uint32_t)idx);
    int b = kso_sin32((uint32_t)((idx + 1) & 31));
    return a + (b - a) * rem / 360;
}

/* Point at bearing deg (0 = up, clockwise), radius r, relative to (cx, cy). */
static void sonar_polar(int cx, int cy, int deg, int r, int *x, int *y) {
    *x = cx + sonar_sin_deg(deg) * r / 127;
    *y = cy - sonar_sin_deg(deg + 90) * r / 127;
}

/* Hash a press seed into a contact: returns where in the rotation the sweep
   crosses it (ms into the turn), with its radius in [r_min, r_min + r_span). */
static uint32_t sonar_contact(uint32_t seed, int r_min, int r_span, int *radius) {
    uint32_t h = sonar_hash(seed);
    *radius = r_min + (int)((h / SONAR_PERIOD_MS) % (uint32_t)r_span);
    return h % SONAR_PERIOD_MS;
}

/* Midpoint circle outline, eight mirrored pixels per step. */
static void sonar_ring(kso_canvas_t *c, int cx, int cy, int r) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        kso_px(c, cx + x, cy + y, true);
        kso_px(c, cx + y, cy + x, true);
        kso_px(c, cx - y, cy + x, true);
        kso_px(c, cx - x, cy + y, true);
        kso_px(c, cx - x, cy - y, true);
        kso_px(c, cx - y, cy - x, true);
        kso_px(c, cx + y, cy - x, true);
        kso_px(c, cx + x, cy - y, true);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* Scope rim, two inner range rings, four bearing ticks just outside. */
static void sonar_scope(kso_canvas_t *c, int cx, int cy, int r) {
    sonar_ring(c, cx, cy, r);
    sonar_ring(c, cx, cy, r * 2 / 3);
    sonar_ring(c, cx, cy, r / 3);
    for (int a = 0; a < 360; a += 90) {
        int x, y;
        sonar_polar(cx, cy, a, r + 1, &x, &y);
        kso_px(c, x, y, true);
    }
}

/* Beam to the rim plus a two-spoke wedge and a dotted trailing arc. */
static void sonar_sweep(kso_canvas_t *c, int cx, int cy, int r, int beam_deg) {
    int x, y;
    kso_px(c, cx, cy, true);
    sonar_polar(cx, cy, beam_deg, r, &x, &y);
    kso_line(c, cx, cy, x, y, true);
    for (int back = 1; back <= 2; back++) {
        sonar_polar(cx, cy, beam_deg - back * 14, r - back * 9, &x, &y);
        kso_line(c, cx, cy, x, y, true);
    }
    for (int back = 4; back <= 40; back += 4) {
        sonar_polar(cx, cy, beam_deg - back, r - 2, &x, &y);
        kso_px(c, x, y, true);
    }
}

/* Fixed-width decimal, space padded on the left; needs width + 1 bytes. */
static void sonar_fmt(char *out, uint32_t v, int width) {
    char tmp[10];
    int n = 0;
    do { tmp[n++] = (char)('0' + (int)(v % 10u)); v /= 10u; }
    while (v != 0u && n < 9);
    if (width > 9) width = 9;
    int pad = width - n;
    if (pad < 0) pad = 0;
    for (int i = 0; i < pad; i++) out[i] = ' ';
    for (int i = 0; i < n; i++) out[pad + i] = tmp[n - 1 - i];
    out[pad + n] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t sweep_ms = s->now_ms % SONAR_PERIOD_MS;
    int beam_deg = (int)(sweep_ms * 360u / SONAR_PERIOD_MS);

    kso_draw_text_centered(c, 32, 8, "SONAR", true);
    sonar_scope(c, 32, 60, 26);
    sonar_sweep(c, 32, 60, 26, beam_deg);

    for (uint32_t k = 0; k < SONAR_CONTACTS; k++) {
        int r, x, y;
        uint32_t cross_ms = sonar_contact(total + k * 31u, 7, 16, &r);
        sonar_polar(32, 60, (int)(cross_ms * 360u / SONAR_PERIOD_MS), r, &x, &y);
        uint32_t age = (sweep_ms + SONAR_PERIOD_MS - cross_ms) % SONAR_PERIOD_MS;
        if (age > SONAR_FADE_MS) continue;      /* the beam has not come back yet */
        /* Bayer-dithered decay: density falls smoothly over 1500 ms instead
         * of three binary tiers. */
        int op = (int)((SONAR_FADE_MS - age) * 16u / SONAR_FADE_MS);
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dither_on(x + dx, y + dy, op)) kso_px(c, x + dx, y + dy, true);
            }
        }
        if (age < 300u) {
            /* follow-through: a dithered ping ripple expands with ease-out
             * and fades over 300 ms after the beam crosses */
            int r = 1 + ease_out((int)(age * 256u / 300u)) * 3 / 256;
            int rop = (int)((300u - age) * 16u / 300u);
            for (int dy = -r; dy <= r; dy++) {
                for (int dx = -r; dx <= r; dx++) {
                    int d2 = dx * dx + dy * dy;
                    if (d2 <= r * r && d2 >= r * r - r && dither_on(x + dx, y + dy, rop)) {
                        kso_px(c, x + dx, y + dy, true);
                    }
                }
            }
        }
    }

    unsigned count = total % 10u;
    char line[12] = "CONTACTS 0";
    line[9] = (char)('0' + (int)count);
    kso_draw_text_centered(c, 32, 97, line, true);

    int pip_x = 32 - ((int)count * 5 - 1) / 2;
    for (unsigned i = 0; i < count; i++) {
        kso_fill_rect(c, pip_x + (int)i * 5, 110, 2, 2, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t sweep_ms = s->now_ms % SONAR_PERIOD_MS;
    int beam_deg = (int)(sweep_ms * 360u / SONAR_PERIOD_MS);
    char num[6];

    kso_draw_text(c, 2, 2, "DEPTH", true);
    sonar_fmt(num, total > 99999u ? 99999u : total, 5);
    kso_draw_text(c, 34, 2, num, true);
    kso_draw_text(c, 2, 12, "KTS", true);
    sonar_fmt(num, (uint32_t)s->wpm, 3);   /* uint8_t: always fits 3 digits */
    kso_draw_text(c, 22, 12, num, true);

    sonar_scope(c, 32, 70, 30);
    sonar_sweep(c, 32, 70, 30, beam_deg);

    /* the one tracked contact: boxed, labeled with the last key */
    int r, x, y;
    uint32_t cross_ms = sonar_contact(total + 7u * 31u, 8, 18, &r);
    int brg = (int)(cross_ms * 360u / SONAR_PERIOD_MS);
    sonar_polar(32, 70, brg, r, &x, &y);
    kso_rect(c, x - 2, y - 2, 5, 5, true);
    kso_px(c, x, y, true);
    uint32_t age = (sweep_ms + SONAR_PERIOD_MS - cross_ms) % SONAR_PERIOD_MS;
    if (age < 300u) {
        /* fresh ping: Bayer-dithered fill fading over 300 ms */
        int op = (int)((300u - age) * 16u / 300u);
        for (int j = -1; j <= 1; j++) {
            for (int i = -1; i <= 1; i++) {
                if (dither_on(x + i, y + j, op)) kso_px(c, x + i, y + j, true);
            }
        }
    }

    /* Follow-through: the key label settles 100 ms after the ping. */
    const char *label = s->last_key[0] ? s->last_key : "-";
    if (age < 100u) label = "";
    int lw = kso_text_width(label);
    int lx = x + 4;
    if (lx + lw > 63) lx = x - 4 - lw;
    if (lx < 0) lx = 0;
    int ly = y - 3;
    if (ly < 0) ly = 0;
    if (ly > 120) ly = 120;
    kso_draw_text(c, lx, ly, label, true);

    kso_draw_text(c, 2, 108, "BRG", true);
    sonar_fmt(num, (uint32_t)brg, 3);
    kso_draw_text(c, 22, 108, num, true);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 64, 119, lname, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
