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
 */
#include "oled_canvas.h"

#define SLOT_MS    2400u   /* ms each k value holds before the morph */
#define ROT_MS      90u   /* ms per phase step of the slow spin (32/turn) */
#define PLOT_CX     32
#define PLOT_CY     58
#define GRID_R      32    /* outer ring radius on the left half */
#define FRAME_X      2
#define FRAME_Y     10
#define FRAME_S     60    /* square frame side on the right half */
#define AMP_BASE    10
#define AMP_MAX_L   30    /* keeps the curve inside the outer ring */
#define AMP_MAX_R   27    /* keeps the curve inside the square frame */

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
 * steps; the display angle is rotated by rot steps. dotted draws a
 * dashed trace for the incoming curve during the morph window.
 */
static void rose(kso_canvas_t *c, int p, int q, int amp, uint32_t rot,
                 int cx, int cy, bool dotted) {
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
            if (!dotted || (t & 1) == 0) kso_line(c, prev_x, prev_y, x, y, true);
            else kso_px(c, x, y, true);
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t slot = s->now_ms / SLOT_MS;
    int idx = (int)(slot % 5u);
    int nidx = (int)((slot + 1u) % 5u);
    int p = KPQ[idx][0], q = KPQ[idx][1];
    int amp = amp_from_wpm(s->wpm);
    uint32_t rot = s->now_ms / ROT_MS;

    kso_draw_text_centered(c, 32, 2, "POLAR", true);
    for (int r = 8; r <= GRID_R; r += 8) ring(c, PLOT_CX, PLOT_CY, r);
    spokes(c, PLOT_CX, PLOT_CY, GRID_R);
    /* last quarter of the slot: the incoming k ghosts in as a dotted trace */
    if ((s->now_ms % SLOT_MS) > SLOT_MS - SLOT_MS / 4u)
        rose(c, KPQ[nidx][0], KPQ[nidx][1], amp, rot, PLOT_CX, PLOT_CY, true);
    rose(c, p, q, amp, rot, PLOT_CX, PLOT_CY, false);

    char lab[6];
    k_label(lab, p, q);
    kso_draw_text_centered(c, 32, 100, lab, true);
    kso_draw_text_centered(c, 32, 112, "RING 8PX", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t slot = s->now_ms / SLOT_MS;
    int idx = (int)(slot % 5u);
    int nidx = (int)((slot + 1u) % 5u);
    int p = KPQ[idx][0], q = KPQ[idx][1];
    int amp = amp_from_wpm(s->wpm);
    if (amp > AMP_MAX_R) amp = AMP_MAX_R;
    uint32_t rot = s->now_ms / ROT_MS;
    int cx = FRAME_X + FRAME_S / 2;
    int cy = FRAME_Y + FRAME_S / 2;

    kso_draw_text_centered(c, 32, 2, "ROSE", true);
    kso_rect(c, FRAME_X, FRAME_Y, FRAME_S, FRAME_S, true);
    if ((s->now_ms % SLOT_MS) > SLOT_MS - SLOT_MS / 4u)
        rose(c, KPQ[nidx][0], KPQ[nidx][1], amp, rot, cx, cy, true);
    rose(c, p, q, amp, rot, cx, cy, false);

    char lab[6], num[3], line[12];
    k_label(lab, p, q);
    kso_draw_text_centered(c, 32, 76, lab, true);
    kso_draw_text_centered(c, 32, 88, "PETALS", true);
    dec2(num, petals_of(p, q));
    kso_draw_text_centered(c, 32, 100, num, true);

    /* "A=nn W=www" readout along the bottom */
    int i = 0;
    line[i++] = 'A';
    line[i++] = '=';
    dec2(num, amp);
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

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
