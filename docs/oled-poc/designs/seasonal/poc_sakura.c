// Animation: balanced
/*
 * PoC 6 — "Cherry Blossom" (OLED 64x128, Sofle Choc Pro).
 *
 * Hanami scene, fully deterministic from now_ms: the renderer keeps no
 * persistent state at all, so the same (state, now_ms) always produces the
 * same frame. Balanced mode: a gentle continuous petal fall; typing wind
 * (wpm) widens the horizontal sway of every petal, and a fresh keypress
 * sends a gust through the scene.
 *
 * Left:  a dark branch entering from the top-right (thick 2px limbs with
 *        sub-twigs) carrying five blossom clusters — three full five-petal
 *        blooms and two tight buds — with sixteen falling sakura petals
 *        (notched-tip shape that alternates open/closed as they tumble),
 *        a crescent moon, a distant hill silhouette and a grass-tufted
 *        ground line above the "SAKURA" label.
 * Right: a torii gate silhouette with slender pillars and upturned eave
 *        caps rising from the ground line in front of a mountain ridge,
 *        a denser petal fall (20), a WIND gauge driven by wpm, and the
 *        layer name at the top.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the keypress gust — the whole scene freezes for 100 ms
 *            (anticipation), then petals sweep sideways up to 6px on
 *            ease_out over 500 ms and settle back on ease_in_out over
 *            300 ms (follow-through); gust direction alternates per press.
 *   SUPPORT: petal fall — per-petal durations 5000..8000 ms on an ease_in
 *            gravity curve, figure-eight flutter from two detuned sines,
 *            petal-shape alternation (open/closed) on a slow sine so each
 *            petal appears to tumble, and Bayer-dithered fades at both
 *            wrap edges.
 *   TEXTURE: blossom clusters bob 1px on slow sines with a 100 ms stagger
 *            (0/100/200/300/400 ms); the crescent moon breathes on a slow
 *            eased dither cycle; the layer marquee scrolls (continuous).
 *   Anchor:  branch, torii gate, SAKURA label, hill silhouettes, moon and
 *            WIND gauge hold still (restraint; telemetry gets no overshoot).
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

#define SAKURA_PETALS_LEFT 16
#define SAKURA_PETALS_RIGHT 20

/* Knuth-style hash with a per-half salt: the two halves get their own
 * petal fields, related but not mirrored. */
static uint32_t petal_hash(int i, uint32_t salt) {
    uint32_t h = (uint32_t)i * 2654435761u + 1103515245u + salt;
    h ^= h >> 13;
    return h;
}

/* Scene time with the anticipation freeze: for 100 ms after a keypress the
 * whole scene holds still, then resumes on a constant -100 ms offset. */
static uint32_t scene_time(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    return s->now_ms - (age < 100u ? age : 100u);
}

/* Draw a sakura petal at (x, y) with the given dither level.
 * Two shapes alternate so falling petals appear to tumble:
 *   shape 0 (open):   X.X    shape 1 (closed): .X.
 *                     XXX                  XXX
 *                     .X.                  XXX
 *                     .X.                  .X.
 * The notched tip is the sakura signature; the closed shape reads as the
 * petal seen edge-on mid-flutter. */
static void sakura_petal(kso_canvas_t *c, int x, int y, int level, int shape) {
    if (shape == 0) {
        dpx(c, x,     y,     level); dpx(c, x + 2, y,     level);
        dpx(c, x,     y + 1, level); dpx(c, x + 1, y + 1, level);
        dpx(c, x + 2, y + 1, level);
        dpx(c, x + 1, y + 2, level);
        dpx(c, x + 1, y + 3, level);
    } else {
        dpx(c, x + 1, y,     level);
        dpx(c, x,     y + 1, level); dpx(c, x + 1, y + 1, level);
        dpx(c, x + 2, y + 1, level);
        dpx(c, x,     y + 2, level); dpx(c, x + 1, y + 2, level);
        dpx(c, x + 2, y + 2, level);
        dpx(c, x + 1, y + 3, level);
    }
}

/* Falling petals. Per petal i, hashed from i:
 *   dur  = 5000..8000 ms per full fall (multiple of 1000 ms)
 *   y    = -6 + ease_in(progress) * 140        -> gravity-accelerated fall
 *   x    = seed + wpm-sized sway + flutter sine + keypress gust
 * The drawn shape alternates on a slow per-petal sine so each petal
 * appears to tumble as it falls; both ends of the fall fade out on a
 * Bayer dither so petals dissolve instead of popping. */
static void petals(kso_canvas_t *c, const kso_state_t *s, int count, uint32_t salt) {
    uint32_t t = scene_time(s);
    uint32_t age = s->now_ms - s->last_press_ms;
    int amp = 6 + (int)s->wpm / 8;
    /* gust envelope: 0 -> 6 px on ease_out (500 ms), back to 0 on
     * ease_in_out (300 ms); direction alternates per press */
    int gust = 0;
    if (age >= 100u && age < 600u)
        gust = (ease_out((int)((age - 100u) * 256u / 500u)) * 6) / 256;
    else if (age >= 600u && age < 900u)
        gust = 6 - (ease_in_out((int)((age - 600u) * 256u / 300u)) * 6) / 256;
    int gdir = ((s->last_press_ms / 100u) & 1u) != 0u ? 1 : -1;
    for (int i = 0; i < count; i++) {
        uint32_t h = petal_hash(i, salt);
        uint32_t dur = 5000u + (uint32_t)((h >> 11) & 3u) * 1000u;
        uint32_t ph = (t + (h >> 4) % dur) % dur;
        int prog = ease_in((int)(ph * 256u / dur));
        int y = -6 + (prog * 140) / 256;                  /* -6..134 */
        int x = 4 + (int)((h >> 19) % 54u)
              + kso_sin32(t / 700u + (uint32_t)i * 5u) * amp / 127
              + kso_sin32(t / 300u + (uint32_t)i * 7u) * 2 / 127
              + gust * gdir;
        if (x < 0) x = 0;
        if (x > 59) x = 59;                           /* keep petals inside */
        int level = 16;
        if (y < 6) level = (y + 6) * 16 / 12;
        else if (y > 122) level = (134 - y) * 16 / 12;
        if (level > 16) level = 16;
        if (level < 0) level = 0;
        /* tumble: shape flips on a slow per-petal sine */
        int shape = (kso_sin32(t / 900u + (uint32_t)i * 11u) > 0) ? 0 : 1;
        sakura_petal(c, x, y, level, shape);
    }
}

/* Thick line: draws a 2px-wide segment by plotting the Bresenham line
 * twice with a perpendicular offset. Used for organic branch limbs. */
static void thick_line(kso_canvas_t *c, int x0, int y0, int x1, int y1) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int ox = 0, oy = 0;
    if (dx * dx > dy * dy) oy = 1; else ox = 1;
    kso_line(c, x0, y0, x1, y1, true);
    kso_line(c, x0 + ox, y0 + oy, x1 + ox, y1 + oy, true);
}

/* Dark branch entering from the top-right: thick main limbs + sub-twigs.
 * The silhouette reads as an old, gnarled cherry limb reaching in from
 * the corner, with smaller twigs splitting off toward the blossoms. */
static void branch(kso_canvas_t *c) {
    /* main limb: three thick segments curving down-left from the corner */
    thick_line(c, 63,  1, 52, 12);
    thick_line(c, 52, 12, 40, 28);
    thick_line(c, 40, 28, 24, 48);
    /* upper sub-twig reaching left toward the first blossom cluster */
    thick_line(c, 52, 12, 40,  8);
    thick_line(c, 40,  8, 30, 12);
    /* lower sub-twig off the elbow */
    thick_line(c, 40, 28, 52, 36);
    thick_line(c, 52, 36, 58, 44);
    /* fine twigs (1px) at the tips */
    kso_line(c, 30, 12, 24,  8, true);
    kso_line(c, 24, 48, 16, 54, true);
    kso_line(c, 58, 44, 62, 52, true);
    kso_line(c, 24, 48, 28, 58, true);
}

/* One full blossom cluster: five petal circles (r=3) around a center,
 * with a dark ring punched around the center dot so the flower reads at
 * a glance on 1-bit. */
static void blossom(kso_canvas_t *c, int cx, int cy) {
    static const int8_t PETAL_OFF[5][2] = {
        {0, -5}, {5, -2}, {3, 4}, {-3, 4}, {-5, -2}
    };
    for (int p = 0; p < 5; p++)
        kso_fill_circle(c, cx + PETAL_OFF[p][0], cy + PETAL_OFF[p][1], 3, true);
    /* center: dark ring + lit core for contrast against the petals */
    kso_fill_circle(c, cx, cy, 2, false);
    kso_fill_circle(c, cx, cy, 1, true);
}

/* A tight bud: small teardrop, two px wide at the base tapering to a
 * point, with a hint of the sepals at the bottom. */
static void bud(kso_canvas_t *c, int cx, int cy) {
    kso_px(c, cx,     cy,     true);
    kso_px(c, cx - 1, cy + 1, true);
    kso_px(c, cx,     cy + 1, true);
    kso_px(c, cx + 1, cy + 1, true);
    kso_px(c, cx - 1, cy + 2, true);
    kso_px(c, cx + 1, cy + 2, true);
    kso_px(c, cx,     cy + 3, true);
}

/* Crescent moon with a soft Bayer-dithered halo that breathes on a slow
 * eased cycle (4000 ms): the halo density eases up and back down. */
static void moon(kso_canvas_t *c, int cx, int cy, const kso_state_t *s) {
    uint32_t t = scene_time(s);
    /* halo breathing: 4000 ms cycle, ease_out up, ease_in_out down */
    uint32_t ph = t % 4000u;
    int halo;
    if (ph < 2000u)
        halo = 2 + (ease_out((int)(ph * 256u / 2000u)) * 6) / 256;
    else
        halo = 8 - (ease_in_out((int)((ph - 2000u) * 256u / 2000u)) * 6) / 256;
    /* dithered halo ring around the moon */
    for (int dy = -7; dy <= 7; dy++) {
        for (int dx = -7; dx <= 7; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= 25 && d2 <= 42)
                dpx(c, cx + dx, cy + dy, halo);
        }
    }
    /* crescent: fill r=5, erase offset r=4 */
    kso_fill_circle(c, cx, cy, 5, true);
    kso_fill_circle(c, cx + 3, cy - 2, 4, false);
}

/* Distant hill silhouette: a rolling ridge line with a short dithered
 * fade below it (3 rows, densest at the skyline). Reads as far-off
 * terrain without filling a heavy band. */
static void hills(kso_canvas_t *c, int base_y, int amp, int level) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int top = base_y
                + (kso_sin32((uint32_t)x * 2u) * amp) / 127
                + (kso_sin32((uint32_t)x * 5u + 8u) * (amp / 2)) / 127;
        kso_px(c, x, top, true);                    /* solid ridge line */
        for (int d = 1; d <= 3; d++)                /* dithered fade below */
            dpx(c, x, top + d, level - d * 2);
    }
}

/* Ground line with sparse grass tufts: a solid baseline with 2px vertical
 * blades at irregular intervals, hashed for a natural look. */
static void ground(kso_canvas_t *c, int y) {
    kso_hline(c, 0, y, (int)KSO_WIDTH, true);
    for (int x = 2; x < (int)KSO_WIDTH - 2; x += 5) {
        uint32_t h = petal_hash(x, 0xA5u);
        if ((h & 3u) != 0u) {
            int bh = 1 + (int)((h >> 4) & 1u);
            kso_vline(c, x, y - bh, bh, true);
        }
    }
}

/* Torii gate silhouette: slender pillars, upturned eave caps, stacked
 * crossbeams and a center strut. Drawn over the petals; all filled.
 * Proportions follow the classic myojin style: the kasagi (top lintel)
 * curves up at the ends, the nuki (second beam) sits below it, and the
 * gakuzuka (center strut) braces the gap between them. */
static void torii(kso_canvas_t *c) {
    /* kasagi: top lintel with upturned ends (3 rows: caps, beam, shimaki) */
    kso_fill_rect(c, 0, 50, 7, 2, true);           /* left eave cap */
    kso_fill_rect(c, 57, 50, 7, 2, true);          /* right eave cap */
    kso_px(c, 0, 49, true); kso_px(c, 63, 49, true); /* upturned tips */
    kso_fill_rect(c, 2, 52, 60, 3, true);          /* main lintel */
    kso_fill_rect(c, 4, 55, 56, 2, true);          /* shimaki (under-lintel) */
    /* gakuzuka: center strut between kasagi and nuki */
    kso_fill_rect(c, 30, 57, 4, 8, true);
    /* nuki: second crossbeam, slightly narrower */
    kso_fill_rect(c, 7, 65, 50, 3, true);
    /* pillars: slender (3px), rising from the ground */
    kso_fill_rect(c, 13, 57, 3, 58, true);
    kso_fill_rect(c, 48, 57, 3, 58, true);
    /* base stones (kamebara) */
    kso_fill_rect(c, 11, 113, 7, 2, true);
    kso_fill_rect(c, 46, 113, 7, 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = scene_time(s);
    moon(c, 12, 16, s);                                /* crescent moon */
    hills(c, 102, 5, 8);                               /* distant ridge */
    branch(c);
    /* blossom clusters bob 1px on slow sines, 100 ms stagger */
    static const int8_t BL[5][2] = {
        {30, 12}, {52, 36}, {24, 48}, {16, 54}, {58, 44}
    };
    for (int i = 0; i < 5; i++) {
        int bob = kso_sin32((t + (uint32_t)i * 100u) / 800u) / 127;
        if (i < 3)
            blossom(c, BL[i][0], BL[i][1] + bob);
        else
            bud(c, BL[i][0], BL[i][1] + bob);
    }
    petals(c, s, SAKURA_PETALS_LEFT, 0x51u);
    ground(c, 116);
    kso_draw_text_centered(c, 32, 120, "SAKURA", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    hills(c, 90, 7, 6);                                /* mountain ridge */
    petals(c, s, SAKURA_PETALS_RIGHT, 0xE7u);
    torii(c);
    ground(c, 115);
    /* WIND gauge: 100 wpm fills the bar (telemetry, no overshoot) */
    kso_draw_text(c, 2, 119, "WIND", true);
    kso_rect(c, 28, 118, 34, 8, true);
    int fill = ((int)s->wpm * 32) / 100;
    if (fill > 32) fill = 32;
    if (fill > 0) kso_fill_rect(c, 29, 119, fill, 6, true);
    kso_draw_marquee_centered(c, 0, 64, 2, s->layer_name, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
