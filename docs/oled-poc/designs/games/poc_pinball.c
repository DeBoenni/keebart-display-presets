// Animation: always
/*
 * PoC 221 — "Pinball" (OLED 64x128, Sofle Choc Pro).
 *
 * A self-playing pinball table. Fixed-point physics (1/256 px sub-units,
 * sub-stepped so the ball never tunnels through a bumper): gravity,
 * wall bounces, three pop bumpers, two flippers, a plunger lane on the
 * right and a drain gap between the flippers. Sim state is a few static
 * words and only advances when now_ms is strictly greater than the
 * stored last-seen timestamp (wrap-safe); same now_ms + state = same
 * frame.
 *
 * Left-half presses (left_presses counter) swing the left flipper,
 * right-half presses the right one, each for a 150 ms window measured
 * from last_press_ms; wpm nudges the plunger power. Six flipper swings
 * inside 1.5 s trip TILT for 3 s (flippers dead, warning shown).
 *
 * Left:  full-height portrait table: walls, plunger lane, 3 bumper
 *        circles, two flippers, ball.
 * Right: big SCORE, BALL x3 icons, multiplier, TILT warning / attract
 *        marquee, WPM.
 *
 * Motion: real physics already provides arcs and gravity; the upgrade is
 *   the flippers — they now swing with ease_out (fast launch, decelerate
 *   at the top) and return with ease_in over a 100 ms follow-through,
 *   instead of snapping between two angles. Bumper hits decay over 200 ms
 *   as a Bayer-dithered flash. Hero = ball, support = flippers/bumpers,
 *   texture = table. Flipper window quantized to 200 ms; physics constants
 *   (gravity, restitution) are not durations.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (flipper swing up). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]; accelerate away (flipper return). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define SUB 256                     /* fixed-point sub-pixels per px */
#define BALL_R (2 * SUB)
#define GRAV 3                      /* sub-px per ms^2 */
#define MAXV 1500                   /* sub-px per ms */
#define REST_WALL 55                /* restitution x/100 */

/* table geometry in px */
#define WALL_L 1
#define WALL_R 63
#define WALL_T 1
#define SEP_X 56                    /* plunger lane separator */
#define SEP_Y0 24                   /* lane open above this (orbit) */
#define SEP_Y1 118
#define LANE_FLOOR 119
#define DRAIN_Y 126
#define FLIP_Y 112
#define FLIP_LEN (13 * SUB)
#define FLIP_WIN 200u               /* ms a flipper stays swung (quantized) */

static const int16_t BUM_X[3] = {26, 12, 46};
static const int16_t BUM_Y[3] = {30, 55, 8};
static const int16_t BUM_R[3] = {6, 6, 5};

/* --- sim state (well under 2 KiB) --- */
static uint8_t pb_init;
static uint32_t pb_last;                /* last-seen now_ms */
static int32_t bx, by, bvx, bvy;        /* ball pos/vel, sub-px */
static uint32_t score;
static uint8_t balls, mult;
static uint32_t seen_lp, seen_rp;      /* press counters seen */
static uint32_t flip_l_ms, flip_r_ms;   /* last flip time per side */
static uint8_t flip_l_n, flip_r_n;
static uint32_t tilt_start;            /* 0 = not tilted */
static uint32_t bump_at[3];             /* bumper flash start */
static uint32_t flips[8];               /* recent flip times ring */
static uint8_t flip_i;

static uint32_t isqrt32(uint32_t n) {
    uint32_t x = n, y = (x + 1u) / 2u;
    while (y < x) { x = y; y = (x + n / x) / 2u; }
    return x;
}

static void clamp_v(void) {
    if (bvx > MAXV) bvx = MAXV;
    if (bvx < -MAXV) bvx = -MAXV;
    if (bvy > MAXV) bvy = MAXV;
    if (bvy < -MAXV) bvy = -MAXV;
}

static bool tilted_now(uint32_t now) {
    if (tilt_start == 0u) return false;
    if (now < tilt_start || now - tilt_start >= 3000u) {
        tilt_start = 0u;
        return false;
    }
    return true;
}

/* flipper rest/swing angle in 32-step units; *swing set while moving */
static int flip_angle(int which, uint32_t now, int *swing) {
    uint32_t ft = which == 0 ? flip_l_ms : flip_r_ms;
    uint8_t fn = which == 0 ? flip_l_n : flip_r_n;
    int a = 3;                              /* rest: down-toward-centre */
    *swing = 0;
    if (fn != 0u && now >= ft) {
        uint32_t ph = now - ft;
        if (ph < FLIP_WIN) {
            /* eased swing: fast launch, decelerate at the top (ease_out) */
            a = 3 + 26 * ease_out((int)(ph * 256u / FLIP_WIN)) / 256;
            *swing = 1;
        } else if (ph < FLIP_WIN + 100u) {
            /* follow-through: 100 ms eased return to rest (ease_in) */
            a = 29 - 26 * ease_in((int)((ph - FLIP_WIN) * 256u / 100u)) / 256;
        }
    }
    return a;
}

static void bumper_hit(int i, uint32_t now) {
    int32_t cx = (int32_t)BUM_X[i] * SUB;
    int32_t cy = (int32_t)BUM_Y[i] * SUB;
    int32_t rr = (int32_t)BUM_R[i] * SUB + BALL_R;
    int32_t dx = bx - cx, dy = by - cy;
    int32_t d2 = dx * dx + dy * dy;
    if (d2 >= rr * rr || d2 <= 0) return;
    uint32_t d = isqrt32((uint32_t)d2);
    bx = cx + (int32_t)((uint32_t)dx * (uint32_t)rr / d);
    by = cy + (int32_t)((uint32_t)dy * (uint32_t)rr / d);
    int32_t dot = (bvx * dx + bvy * dy) / (int32_t)d;   /* v . n */
    bvx -= 2 * dot * dx / (int32_t)d;                   /* reflect */
    bvy -= 2 * dot * dy / (int32_t)d;
    bvx = bvx * 115 / 100;                              /* pop boost */
    bvy = bvy * 115 / 100;
    clamp_v();
    if (!tilted_now(now)) {
        score += 100u * (uint32_t)mult;
        if (mult < 5u) mult++;
    }
    bump_at[i] = now;
}

static void flipper_hit(int which, uint32_t now) {
    int swing;
    int a = flip_angle(which, now, &swing);
    if (tilted_now(now)) { a = 3; swing = 0; }
    int px = (which == 0 ? 20 : 44) * SUB;
    int py = FLIP_Y * SUB;
    int dirx = kso_sin32((uint32_t)a + 8u);
    int diry = kso_sin32((uint32_t)a);
    if (which == 1) dirx = -dirx;
    int32_t ex = px + FLIP_LEN * dirx / 127;
    int32_t ey = py + FLIP_LEN * diry / 127;
    int32_t ddx = ex - px, ddy = ey - py;
    int32_t len2 = ddx * ddx + ddy * ddy;
    if (len2 <= 0) return;
    uint32_t L = isqrt32((uint32_t)len2);
    if (L == 0u) return;
    int32_t talong = ((bx - px) * ddx + (by - py) * ddy) / (int32_t)L;
    if (talong < 0) talong = 0;
    if (talong > (int32_t)L) talong = (int32_t)L;
    int32_t cxp = px + (int32_t)((uint32_t)talong * (uint32_t)ddx / L);
    int32_t cyp = py + (int32_t)((uint32_t)talong * (uint32_t)ddy / L);
    int32_t ddx2 = bx - cxp, ddy2 = by - cyp;
    int32_t d2 = ddx2 * ddx2 + ddy2 * ddy2;
    if (d2 >= BALL_R * BALL_R || d2 <= 0) return;
    uint32_t d = isqrt32((uint32_t)d2);
    bx = cxp + (int32_t)((uint32_t)ddx2 * BALL_R / d);
    by = cyp + (int32_t)((uint32_t)ddy2 * BALL_R / d);
    int32_t dot = (bvx * ddx2 + bvy * ddy2) / (int32_t)d;
    bvx -= 2 * dot * ddx2 / (int32_t)d;
    bvy -= 2 * dot * ddy2 / (int32_t)d;
    bvx = bvx * 70 / 100;
    bvy = bvy * 70 / 100;
    if (swing) {
        bvy -= 420;                                     /* flip kick */
        if (which == 0) bvx += 60;
        else bvx -= 60;
    }
    clamp_v();
}

static void respawn(void) {
    if (balls == 0u) { balls = 3u; score = 0u; }
    else balls--;
    mult = 1u;
    bx = 59 * SUB + SUB / 2;
    by = (LANE_FLOOR - 2) * SUB;
    bvx = 0;
    bvy = 0;
}

/* one physics sub-step of `step` ms (<= ~2 px of travel) */
static void phys_substep(uint32_t now, int step) {
    bvy += GRAV * step;
    clamp_v();
    int32_t prevx = bx;
    bx += bvx * step;
    by += bvy * step;

    /* lane top curve: guide the ball left into the playfield */
    if (bx > SEP_X * SUB && by < 30 * SUB) {
        bvx -= 60 * step;
        if (bvx < -400) bvx = -400;
    }

    /* outer walls (clamp-after-move: no tunnelling) */
    if (bx < WALL_L * SUB + BALL_R) {
        bx = WALL_L * SUB + BALL_R;
        if (bvx < 0) bvx = -bvx * REST_WALL / 100;
    }
    if (bx > WALL_R * SUB - BALL_R) {
        bx = WALL_R * SUB - BALL_R;
        if (bvx > 0) bvx = -bvx * REST_WALL / 100;
    }
    if (by < WALL_T * SUB + BALL_R) {
        by = WALL_T * SUB + BALL_R;
        if (bvy < 0) bvy = -bvy * REST_WALL / 100;
    }

    /* plunger lane separator (thin wall, open above SEP_Y0) */
    int32_t sep = SEP_X * SUB;
    if (by >= SEP_Y0 * SUB && by <= (SEP_Y1 + 1) * SUB) {
        int32_t rel = bx - sep;
        int32_t prel = prevx - sep;
        if (prel < 0 && rel >= 0) {
            bx = sep - BALL_R;
            if (bvx > 0) bvx = -bvx * REST_WALL / 100;
        } else if (prel >= 0 && rel < 0) {
            bx = sep + BALL_R;
            if (bvx < 0) bvx = -bvx * REST_WALL / 100;
        } else if (rel > -BALL_R && rel < BALL_R) {
            if (rel < 0) {
                bx = sep - BALL_R;
                if (bvx > 0) bvx = -bvx * REST_WALL / 100;
            } else {
                bx = sep + BALL_R;
                if (bvx < 0) bvx = -bvx * REST_WALL / 100;
            }
        }
    }

    /* lane floor */
    if (bx > sep && by > LANE_FLOOR * SUB - BALL_R) {
        by = LANE_FLOOR * SUB - BALL_R;
        if (bvy > 0) bvy = -bvy * 25 / 100;
        if (bvy > -40 && bvy < 40) bvy = 0;
        if (bvx > -40 && bvx < 40) bvx = 0;
    }

    for (int i = 0; i < 3; i++) bumper_hit(i, now);
    flipper_hit(0, now);
    flipper_hit(1, now);

    /* drain */
    if (by > DRAIN_Y * SUB && bx < sep) respawn();
}

static void pb_advance(const kso_state_t *s) {
    uint32_t now = s->now_ms;
    if (!pb_init) {
        pb_init = 1u;
        pb_last = 0u;
        bx = 59 * SUB + SUB / 2;
        by = (LANE_FLOOR - 2) * SUB;
        bvx = 0;
        bvy = 0;
        balls = 3u;
        mult = 1u;
        score = 0u;
    }
    if (now <= pb_last) { pb_last = now; return; }   /* wrap-safe skip */
    uint32_t dt = now - pb_last;
    pb_last = now;

    /* flipper presses from the per-half counters */
    if (s->left_presses > seen_lp) {
        seen_lp = s->left_presses;
        flip_l_ms = s->last_press_ms ? s->last_press_ms : now;
        flip_l_n++;
        flips[flip_i & 7u] = flip_l_ms;
        flip_i++;
    }
    if (s->right_presses > seen_rp) {
        seen_rp = s->right_presses;
        flip_r_ms = s->last_press_ms ? s->last_press_ms : now;
        flip_r_n++;
        flips[flip_i & 7u] = flip_r_ms;
        flip_i++;
    }
    /* tilt: 6+ swings inside 1.5 s */
    {
        int cnt = 0;
        for (int i = 0; i < 8; i++) {
            if (flips[i] != 0u && now >= flips[i] && now - flips[i] < 1500u) cnt++;
        }
        if (cnt >= 6 && !tilted_now(now)) tilt_start = now;
    }

    /* plunger power nudged by wpm */
    int32_t plunge = 480 + (int32_t)s->wpm * 4;
    if (plunge > MAXV) plunge = MAXV;

    uint32_t guard = 0u;
    while (dt > 0u && guard < 30000u) {
        int32_t sp = bvx > 0 ? bvx : -bvx;
        int32_t sp2 = bvy > 0 ? bvy : -bvy;
        if (sp2 > sp) sp = sp2;
        uint32_t step = 8u;
        if (sp > 0) {
            uint32_t smax = 512u / (uint32_t)sp + 1u;   /* <= 2 px travel */
            if (smax < step) step = smax;
        }
        if (step > dt) step = dt;
        /* fire the plunger inside the loop so the ball is mid-flight */
        if (!tilted_now(now) && bx > SEP_X * SUB &&
            by >= LANE_FLOOR * SUB - BALL_R - 1 && bvy == 0) {
            bvy = -plunge;
            bvx = -120;
        }
        phys_substep(now, (int)step);
        dt -= step;
        guard++;
    }
}

/* --- drawing helpers --- */

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

/* scaled number centered at cx */
static void big_num(kso_canvas_t *c, int cx, int cy, uint32_t v) {
    char buf[11];
    int n = 0;
    if (v == 0u) buf[n++] = '0';
    while (v > 0u && n < 10) {
        buf[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    int scale = (n <= 3) ? 3 : ((n <= 5) ? 2 : 1);
    int w = n * 6 * scale - scale;
    int x = cx - w / 2;
    for (int i = n - 1; i >= 0; i--) {
        big_char(c, x, cy, buf[i], scale, true);
        x += 6 * scale;
    }
}

static void ring_px(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, on);
        }
    }
}

static void draw_flipper(kso_canvas_t *c, int which, uint32_t now) {
    int swing;
    int a = flip_angle(which, now, &swing);
    int px = which == 0 ? 20 : 44;
    int dirx = kso_sin32((uint32_t)a + 8u);
    int diry = kso_sin32((uint32_t)a);
    if (which == 1) dirx = -dirx;
    int ex = px + 13 * dirx / 127;
    int ey = FLIP_Y + 13 * diry / 127;
    kso_line(c, px, FLIP_Y, ex, ey, true);
    kso_line(c, px, FLIP_Y + 1, ex, ey + 1, true);   /* 2 px thick */
}

static void render_table(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* walls: top, sides, bottom segments with drain gap */
    kso_hline(c, 0, 0, 64, true);
    kso_vline(c, 0, 0, 128, true);
    kso_vline(c, 63, 0, 128, true);
    kso_hline(c, 0, 127, 30, true);
    kso_hline(c, 37, 127, 27, true);

    /* plunger lane */
    kso_vline(c, SEP_X, SEP_Y0, SEP_Y1 - SEP_Y0 + 1, true);
    kso_hline(c, SEP_X + 1, LANE_FLOOR, 63 - SEP_X, true);
    for (int i = 0; i < 3; i++) {                   /* spring */
        kso_hline(c, 58 + (i & 1), 124 + i, 5 - (i & 1), true);
    }

    /* bumpers: ring always; hit flash decays over 200 ms as a Bayer dither */
    for (int i = 0; i < 3; i++) {
        int cx = BUM_X[i], cy = BUM_Y[i], r = BUM_R[i];
        uint32_t age = (bump_at[i] != 0u && now >= bump_at[i]) ? now - bump_at[i] : 1000u;
        ring_px(c, cx, cy, r, true);
        kso_px(c, cx, cy, true);
        if (age < 200u) {
            int lvl = 16 - (int)(age * 16u / 200u);
            for (int dy = -r + 1; dy <= r - 1; dy++)
                for (int dx = -r + 1; dx <= r - 1; dx++)
                    if (dx * dx + dy * dy <= (r - 1) * (r - 1))
                        dither_px(c, cx + dx, cy + dy, lvl);
        }
    }

    draw_flipper(c, 0, now);
    draw_flipper(c, 1, now);

    /* ball */
    kso_fill_circle(c, bx / SUB, by / SUB, 2, true);
}

static void render_panel(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    kso_draw_text_centered(c, 32, 2, "SCORE", true);
    big_num(c, 32, 14, score);

    kso_draw_text(c, 2, 40, "BALL", true);
    for (int i = 0; i < 3; i++) {
        int x = 36 + i * 10;
        if ((uint32_t)i < balls) kso_fill_circle(c, x, 43, 3, true);
        else ring_px(c, x, 43, 3, true);
    }

    kso_draw_text(c, 2, 58, "MULT", true);
    char mb[3] = {'x', (char)('0' + mult), '\0'};
    kso_draw_text(c, 40, 58, mb, true);

    if (tilted_now(now)) {
        bool block = ((now / 200u) & 1u) == 0u;
        if (block) kso_fill_round_rect(c, 6, 74, 52, 20, 4, true);
        kso_draw_text_centered(c, 32, 79, "TILT", !block);
    } else {
        kso_draw_marquee_centered(c, 0, 64, 78,
                                  "PINBALL * HIGH SCORE * ", now, true);
    }

    kso_hline(c, 2, 106, 60, true);
    kso_draw_text(c, 2, 118, "WPM", true);
    draw_u32(c, 26, 118, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    pb_advance(s);
    if (s->is_left) render_table(c, s);
    else render_panel(c, s);
}
