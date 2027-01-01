// Animation: balanced
/*
 * PoC 6 — "Christmas" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a calm ambient loop — star twinkle on a 2000 ms eased
 * cycle, light chase at 300 ms, candle flicker at 100 ms — that leans in
 * while typing: the star sprouts extra diagonal twinkle rays right after a
 * keypress, and the TOYMAKER bar fills with wpm. Every pixel derives from
 * (state, now_ms); there is no persistent static state, so frames are
 * deterministic.
 *
 * Left:  "NOEL" title, twinkling diamond star with twinkle cross, tree built
 *        from four stacked triangles (per-row hlines widening downward),
 *        trunk, eight chasing lights, two gift boxes with ribbon crosses.
 * Right: the same tree shape shifted down, dotted tinsel strands, a candle
 *        whose flame flickers from a hash of now_ms/100, "JOY" title and a
 *        TOYMAKER bar driven by wpm.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the star — 2000 ms cycle: 400 ms ease_out fade-in, 800 ms hold,
 *            400 ms ease_in fade-out, 400 ms dark rest; on a fresh keypress
 *            it dims for 100 ms (anticipation), flares diagonal rays on
 *            ease_out over 300 ms, then settles them on ease_in_out over
 *            200 ms (follow-through). Replaces the binary 400 ms blink.
 *   SUPPORT: candle — 100 ms hash flicker plus a keypress flare (dip,
 *            ease_out tip growth, ease_in_out settle); lights chase with
 *            dithered brightness steps (16/12/8/4) rotating every 300 ms
 *            instead of binary on/off.
 *   TEXTURE: all fades are 4x4 Bayer dither (BAYER4).
 *   Anchor:  trees, gifts, tinsel, titles and the TOYMAKER bar hold still
 *            (restraint; telemetry gets no overshoot).
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer threshold matrix for 1-bit dithered fades (level 0..16). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    if (BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric, slow ends): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Half-width of the tree silhouette dy rows below its top (dy 0..55). */
static int tree_half_width(int dy) {
    int tier = dy / 14;                            /* four 14-row tiers */
    int j = dy % 14;
    int hw_top = 1 + 2 * tier;                     /* 1, 3, 5, 7 */
    int hw_bot = 8 + 6 * tier;                     /* 8, 14, 20, 26 */
    return hw_top + (hw_bot - hw_top) * j / 13;
}

/* Four stacked triangles as per-row hlines widening downward, plus trunk. */
static void tree_draw(kso_canvas_t *c, int cx, int top) {
    for (int dy = 0; dy < 56; dy++) {
        int hw = tree_half_width(dy);
        kso_hline(c, cx - hw, top + dy, 2 * hw + 1, true);
    }
    kso_fill_rect(c, cx - 2, top + 56, 4, 8, true);   /* trunk */
}

/* Diamond star with twinkle cross on a 2000 ms eased dithered cycle;
 * keypress adds anticipation dim, ease_out ray flare, ease_in_out settle. */
static void star_draw(kso_canvas_t *c, int cx, int cy, const kso_state_t *s) {
    uint32_t ph = s->now_ms % 2000u;
    int level;
    if (ph < 400u) level = (ease_out((int)(ph * 256u / 400u)) * 16) / 256;
    else if (ph < 1200u) level = 16;
    else if (ph < 1600u)
        level = 16 - (ease_in((int)((ph - 1200u) * 256u / 400u)) * 16) / 256;
    else level = 0;

    uint32_t age = s->now_ms - s->last_press_ms;
    int ray = 0;
    if (age < 100u) {
        level -= 6;                                   /* anticipation dim */
        if (level < 0) level = 0;
    } else if (age < 400u) {
        ray = (ease_out((int)((age - 100u) * 256u / 300u)) * 16) / 256;
    } else if (age < 600u) {
        ray = 16 - (ease_in_out((int)((age - 400u) * 256u / 200u)) * 16) / 256;
    }
    if (level <= 0 && ray <= 0) return;

    /* diamond + twinkle cross at the dithered level */
    dpx(c, cx, cy - 1, level);
    dpx(c, cx - 1, cy, level);
    dpx(c, cx + 1, cy, level);
    dpx(c, cx, cy + 1, level);
    for (int d = -4; d <= 4; d++) {
        dpx(c, cx + d, cy, level);
        dpx(c, cx, cy + d, level);
    }
    /* diagonal rays on the keypress flare */
    if (ray > 0) {
        dpx(c, cx - 3, cy - 3, ray); dpx(c, cx - 2, cy - 2, ray);
        dpx(c, cx + 2, cy - 2, ray); dpx(c, cx + 3, cy - 3, ray);
        dpx(c, cx - 3, cy + 3, ray); dpx(c, cx - 2, cy + 2, ray);
        dpx(c, cx + 2, cy + 2, ray); dpx(c, cx + 3, cy + 3, ray);
    }
}

/* Eight fixed light spots on the left tree (top = 20, cx = 32). */
static const int8_t LIGHT_SPOTS[8][2] = {
    {28, 30}, {36, 31}, {26, 40}, {40, 44},
    {24, 54}, {44, 57}, {21, 67}, {48, 71},
};

/* Lights chase with dithered brightness steps (16/12/8/4) rotating every
 * 300 ms. The tree body is solid, so a bright bulb is punched in as a dark
 * ring with a glowing core; dim bulbs blend into the tree. */
static void lights_draw(kso_canvas_t *c, const kso_state_t *s) {
    for (int i = 0; i < 8; i++) {
        int level = 16 - 4 * (int)(((s->now_ms / 300u) + (uint32_t)i) % 4u);
        int x = LIGHT_SPOTS[i][0];
        int y = LIGHT_SPOTS[i][1];
        if (level >= 8) {
            kso_px(c, x - 1, y, false);              /* dark bulb ring */
            kso_px(c, x + 1, y, false);
            kso_px(c, x, y - 1, false);
            kso_px(c, x, y + 1, false);
        }
        dpx(c, x, y, level);                         /* glowing core */
    }
}

/* Gift box: outline, ribbon cross through the middle, bow knot on top. */
static void gift_draw(kso_canvas_t *c, int x, int y, int w, int h) {
    kso_rect(c, x, y, w, h, true);
    kso_vline(c, x + w / 2, y, h, true);
    kso_hline(c, x, y + h / 2, w, true);
    kso_hline(c, x + w / 2 - 1, y - 2, 3, true);     /* bow */
    kso_px(c, x + w / 2, y - 1, true);
}

/* Dotted diagonal segment: every second step along the run is lit. */
static void dotted_line(kso_canvas_t *c, int x0, int y0, int x1, int y1, bool on) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int n = dx < 0 ? -dx : dx;
    int m = dy < 0 ? -dy : dy;
    if (m > n) n = m;
    if (n == 0) { kso_px(c, x0, y0, on); return; }
    for (int t = 0; t <= n; t++) {
        if ((t & 1) == 0) kso_px(c, x0 + dx * t / n, y0 + dy * t / n, on);
    }
}

/* Three dotted tinsel strands draped across the tree tiers. The tree body
 * is solid, so the strands are punched in as dark dots to stay visible. */
static void tinsel_draw(kso_canvas_t *c, int cx, int top) {
    for (int k = 0; k < 3; k++) {
        int yc = top + 10 + 14 * k;
        int hw = tree_half_width(yc - top);
        dotted_line(c, cx - hw, yc + 3, cx + hw, yc - 3, false);
    }
}

/* Deterministic flicker hash of the 100 ms flame tick. */
static uint32_t flame_hash(uint32_t t) {
    uint32_t h = t * 2654435761u;
    h ^= h >> 13;
    return h * 1274126177u;
}

/* Candle with a flame whose pixels flicker from a hash of now_ms/100, plus
 * a keypress flare: 100 ms dip (anticipation), ease_out tip growth over
 * 300 ms, ease_in_out settle over 200 ms (follow-through). */
static void candle_draw(kso_canvas_t *c, int cx, int body_top, const kso_state_t *s) {
    kso_rect(c, cx - 3, body_top, 7, 18, true);       /* wax body */
    kso_vline(c, cx, body_top - 3, 3, true);          /* wick */
    uint32_t h = flame_hash(s->now_ms / 100u);
    uint32_t age = s->now_ms - s->last_press_ms;
    int flare = 0;
    if (age >= 100u && age < 400u)
        flare = (ease_out((int)((age - 100u) * 256u / 300u)) * 3) / 256;
    else if (age >= 400u && age < 600u)
        flare = 3 - (ease_in_out((int)((age - 400u) * 256u / 200u)) * 3) / 256;
    int dip = age < 100u ? 1 : 0;                     /* anticipation */
    int fy = body_top - 4;                            /* flame bottom row */
    kso_px(c, cx, fy, true);                          /* flame core */
    if (!dip) kso_px(c, cx, fy - 1, true);
    if (h & 1u) kso_px(c, cx - 1, fy - 1, true);      /* side flare */
    if (h & 2u) kso_px(c, cx + 1, fy - 1, true);
    if (h & 4u) {                                    /* tall tip */
        kso_px(c, cx, fy - 2, true);
        if (h & 8u) kso_px(c, cx, fy - 3, true);     /* extra-tall flicker */
    }
    for (int k = 0; k < flare; k++)                   /* keypress tip growth */
        kso_px(c, cx, fy - 2 - k, true);
    if (h & 16u) kso_px(c, cx - 2, fy, true);         /* ember glow */
    else kso_px(c, cx + 2, fy, true);
}

/* TOYMAKER bar: label plus framed gauge filling with wpm (0..120). */
static void bar_draw(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 12, 103, "TOYMAKER", true);
    kso_rect(c, 12, 112, 50, 9, true);
    int fill = (int)s->wpm;
    if (fill > 120) fill = 120;
    fill = fill * 46 / 120;
    if (fill > 0) kso_fill_rect(c, 14, 114, fill, 5, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "NOEL", true);
    star_draw(c, 32, 15, s);
    tree_draw(c, 32, 20);
    lights_draw(c, s);
    gift_draw(c, 4, 96, 24, 22);                     /* big box, left */
    gift_draw(c, 36, 102, 23, 16);                   /* small box, right */
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "JOY", true);
    star_draw(c, 32, 23, s);                          /* tree shifted +8 */
    tree_draw(c, 32, 28);
    tinsel_draw(c, 32, 28);
    candle_draw(c, 6, 100, s);
    bar_draw(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
