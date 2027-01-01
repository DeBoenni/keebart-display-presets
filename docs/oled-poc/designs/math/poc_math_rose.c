// Animation: always
/*
 * PoC 905 — "Math Rose" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a rhodonea rose r = A*cos(k*theta) with rational k = p/q
 * cycling through 1/2, 3/2, 2/3, 5/4, 5/2 on now_ms. One full turn is 32
 * phase steps of kso_sin32, so sweeping theta over [0, 32q) closes the
 * curve exactly and k*theta reduces to p*t phase steps — no floats, no
 * lookup tables beyond kso_sin32. The whole rose slowly rotates and, in
 * the last quarter of each k slot, the next rose ghosts in as a dotted
 * trace (the "morph"). Amplitude A comes from wpm, clamped.
 *
 * Left:  polar plot on a ring grid (rings every 8 px) with 8 radial
 *        spokes, plus the live "K=p/q" label under the outer ring.
 * Right: the same rose inside a square frame, with "K=p/q", the petal
 *        count (p if p,q both odd, else 2p) and an A/W readout.
 *
 * Motion: this design already had a dotted morph ghost, so the upgrade is
 *   deliberately minimal (restraint). The morph window is widened to the
 *   last 600 ms of each slot and the ghost fades in through the Bayer
 *   matrix with ease-out instead of popping in. ANTICIPATION: during the
 *   last 100 ms of the slot the current rose contracts 1 px (amplitude
 *   minus one) before the morph. FOLLOW-THROUGH: the K=p/q label shows the
 *   previous k for the first 100 ms of the new slot. SUPPORT stagger: the
 *   right-half readouts re-reveal 100 ms apart at each slot start (petal
 *   count at +100 ms, A/W line at +200 ms). TEXTURE: the outer-ring
 *   circumference dots (left) and frame corners (right) breathe through
 *   Bayer on a 6.4 s loop; the rotation keeps its linear loop (one turn
 *   per 3200 ms, continuous ambient). All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define SLOT_MS    2400u   /* ms each k value holds before the morph */
#define MORPH_MS   600u    /* Bayer ghost fade-in window at slot end */
#define ROT_MS      100u   /* ms per phase step of the slow spin (3200 ms) */
#define PLOT_CX     32
#define PLOT_CY     58
#define GRID_R      32    /* outer ring radius on the left half */
#define FRAME_X      2
#define FRAME_Y     10
#define FRAME_S     60    /* square frame side on the right half */
#define AMP_BASE    10
#define AMP_MAX_L   30    /* keeps the curve inside the outer ring */
#define AMP_MAX_R   27    /* keeps the curve inside the square frame */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels.
 * Easing is interpolated between table entries (smooth at 10 fps). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* k = p/q candidates, in cycle order. */
static const uint8_t KPQ[5][2] = {
    {1, 2}, {3, 2}, {2, 3}, {5, 4}, {5, 2}
};

/* Amplitude from typing speed, clamped; wpm drives size only, never layout. */
static int amp_from_wpm(uint8_t wpm) {
    int a = AMP_BASE + (int)wpm / 5;
    if (a > AMP_MAX_L) a = AMP_MAX_L;
    if (a < AMP_BASE) a = AMP_BASE;
    return a;
}

/* Petal count of rhodonea k=p/q in lowest terms. */
static int petals_of(int p, int q) {
    if ((p % 2 == 1) && (q % 2 == 1)) return p;
    return 2 * p;
}

/*
 * Rhodonea rose r = A*cos(k*theta). t sweeps theta over [0, 32q) phase
 * steps; the display angle is rotated by rot steps. dotted draws the
 * incoming curve during the morph window; level (0..16) dithers the ghost
 * through Bayer while it fades in (16 = the original dotted trace).
 */
static void rose(kso_canvas_t *c, int p, int q, int amp, uint32_t rot,
                 int cx, int cy, bool dotted, int level) {
    int n = 32 * q;
    int prev_x = cx, prev_y = cy;
    for (int t = 0; t < n; t++) {
        int ang = t + (int)(rot & 31u);
        int ca = kso_sin32((uint32_t)ang + 8u);              /* cos(theta) */
        int sa = kso_sin32((uint32_t)ang);                   /* sin(theta) */
        int r = amp * kso_sin32((uint32_t)(p * t) + 8u) / 127; /* A*cos(k*th) */
        int x = cx + (r * ca) / 127;
        int y = cy - (r * sa) / 127;
        if (t > 0) {
            if (!dotted) {
                kso_line(c, prev_x, prev_y, x, y, true);
            } else if (level >= 16) {
                if ((t & 1) == 0) kso_line(c, prev_x, prev_y, x, y, true);
                else kso_px(c, x, y, true);
            } else {
                px_fade(c, x, y, level);
            }
        }
        prev_x = x;
        prev_y = y;
    }
}

/* Ring of radius r: fill the disk, clear one pixel smaller, 1 px band left. */
static void ring(kso_canvas_t *c, int cx, int cy, int r) {
    kso_fill_circle(c, cx, cy, r, true);
    kso_fill_circle(c, cx, cy, r - 1, false);
}

/* 8 radial spokes, 45 degrees apart, out to radius r. */
static void spokes(kso_canvas_t *c, int cx, int cy, int r) {
    for (int i = 0; i < 8; i++) {
        uint32_t ph = (uint32_t)i * 4u;
        int dx = (r * kso_sin32(ph)) / 127;
        int dy = (r * kso_sin32(ph + 8u)) / 127;
        kso_line(c, cx, cy, cx + dx, cy - dy, true);
    }
}

/* "K=p/q" with single-digit p and q (all candidates are <= 5). */
static void k_label(char *out, int p, int q) {
    out[0] = 'K';
    out[1] = '=';
    out[2] = (char)('0' + p);
    out[3] = '/';
    out[4] = (char)('0' + q);
    out[5] = '\0';
}

/* Two-digit decimal, clamped to 0..99. */
static void dec2(char *out, int v) {
    if (v < 0) v = 0;
    if (v > 99) v = 99;
    out[0] = (char)('0' + v / 10);
    out[1] = (char)('0' + v % 10);
    out[2] = '\0';
}

/* Shared slot state: current/next index, time in slot, eased amplitude with
 * the anticipation contract, and the morph ghost level (0 = no ghost). */
struct slot_state {
    int idx;
    int nidx;
    uint32_t t_in;
    int amp;
    int ghost;
};

static void slot_at(uint32_t now_ms, uint8_t wpm, int amp_max,
                    struct slot_state *ss) {
    uint32_t slot = now_ms / SLOT_MS;
    ss->idx = (int)(slot % 5u);
    ss->nidx = (int)((slot + 1u) % 5u);
    ss->t_in = now_ms % SLOT_MS;
    ss->amp = amp_from_wpm(wpm);
    if (ss->amp > amp_max) ss->amp = amp_max;
    /* anticipation: contract 1 px during the last 100 ms before the morph */
    if (ss->t_in >= SLOT_MS - 100u) ss->amp -= 1;
    ss->ghost = 0;
    if (ss->t_in >= SLOT_MS - MORPH_MS) {
        uint32_t d = ss->t_in - (SLOT_MS - MORPH_MS);
        ss->ghost = (ease_out((int)(d * 256u / MORPH_MS)) * 16) / 256;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    struct slot_state ss;
    slot_at(s->now_ms, s->wpm, AMP_MAX_L, &ss);
    int p = KPQ[ss.idx][0], q = KPQ[ss.idx][1];
    uint32_t rot = s->now_ms / ROT_MS;

    kso_draw_text_centered(c, 32, 2, "POLAR", true);
    for (int r = 8; r <= GRID_R; r += 8) ring(c, PLOT_CX, PLOT_CY, r);
    spokes(c, PLOT_CX, PLOT_CY, GRID_R);
    /* TEXTURE: outer-ring circumference dots breathing through Bayer */
    int rlevel = 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127;
    for (int i = 0; i < 32; i++) {
        px_fade(c, PLOT_CX + GRID_R * kso_sin32((uint32_t)i + 8u) / 127,
                   PLOT_CY - GRID_R * kso_sin32((uint32_t)i) / 127, rlevel);
    }
    /* morph window: the incoming k ghosts in through Bayer with ease-out */
    if (ss.ghost > 0) {
        rose(c, KPQ[ss.nidx][0], KPQ[ss.nidx][1], ss.amp, rot,
             PLOT_CX, PLOT_CY, true, ss.ghost);
    }
    rose(c, p, q, ss.amp, rot, PLOT_CX, PLOT_CY, false, 16);

    /* follow-through: the K label shows the previous k for the first
     * 100 ms of the new slot */
    int li = (ss.t_in < 100u) ? (ss.idx + 4) % 5 : ss.idx;
    char lab[6];
    k_label(lab, KPQ[li][0], KPQ[li][1]);
    kso_draw_text_centered(c, 32, 100, lab, true);
    kso_draw_text_centered(c, 32, 112, "RING 8PX", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    struct slot_state ss;
    slot_at(s->now_ms, s->wpm, AMP_MAX_R, &ss);
    int p = KPQ[ss.idx][0], q = KPQ[ss.idx][1];
    uint32_t rot = s->now_ms / ROT_MS;
    int cx = FRAME_X + FRAME_S / 2;
    int cy = FRAME_Y + FRAME_S / 2;

    kso_draw_text_centered(c, 32, 2, "ROSE", true);
    kso_rect(c, FRAME_X, FRAME_Y, FRAME_S, FRAME_S, true);
    /* TEXTURE: frame corners breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(s->now_ms / 200u + 8u) * 4) / 127;
    px_fade(c, FRAME_X, FRAME_Y, clevel);
    px_fade(c, FRAME_X + FRAME_S - 1, FRAME_Y, clevel);
    px_fade(c, FRAME_X, FRAME_Y + FRAME_S - 1, clevel);
    px_fade(c, FRAME_X + FRAME_S - 1, FRAME_Y + FRAME_S - 1, clevel);
    if (ss.ghost > 0) {
        rose(c, KPQ[ss.nidx][0], KPQ[ss.nidx][1], ss.amp, rot,
             cx, cy, true, ss.ghost);
    }
    rose(c, p, q, ss.amp, rot, cx, cy, false, 16);

    int li = (ss.t_in < 100u) ? (ss.idx + 4) % 5 : ss.idx;
    char lab[6], num[3], line[12];
    k_label(lab, KPQ[li][0], KPQ[li][1]);
    kso_draw_text_centered(c, 32, 76, lab, true);

    /* SUPPORT stagger: readouts re-reveal 100 ms apart at each slot start */
    if (ss.t_in >= 100u) {
        kso_draw_text_centered(c, 32, 88, "PETALS", true);
        dec2(num, petals_of(p, q));
        kso_draw_text_centered(c, 32, 100, num, true);
    }
    if (ss.t_in >= 200u) {
        /* "A=nn W=www" readout along the bottom */
        int i = 0;
        line[i++] = 'A';
        line[i++] = '=';
        dec2(num, ss.amp);
        line[i++] = num[0];
        line[i++] = num[1];
        line[i++] = ' ';
        line[i++] = 'W';
        line[i++] = '=';
        if (s->wpm >= 100) line[i++] = (char)('0' + (int)s->wpm / 100);
        if (s->wpm >= 10) line[i++] = (char)('0' + ((int)s->wpm / 10) % 10);
        line[i++] = (char)('0' + (int)s->wpm % 10);
        line[i] = '\0';
        kso_draw_text_centered(c, 32, 114, line, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
