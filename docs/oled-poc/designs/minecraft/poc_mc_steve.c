// Animation: balanced
/*
 * PoC 944 — "Steve's Stride" (OLED 64x128, Sofle Choc Pro).
 *
 * Left:  blocky Steve walks in place with a two-frame leg cycle and arm swing
 *        whose tempo follows wpm, plus a soft body bob and kicked-up dust.
 * Right: a pickaxe arcs through a swing on each keypress and strikes a stone
 *        block; crack lines appear on impact and fade as the press ages.
 *
 * Motion pass (kso_motion.h): the pickaxe swing is eased end to end — an
 * ease-in-out wind-up from the rest pose with a sine arc, a 100 ms
 * anticipation beat at the top, an ease-in chop that accelerates into the
 * block, and an ease-in-out follow-through back to rest. Impact sparks fly
 * out on ease-out curves staggered 100 ms apart, and the crack lines now
 * appear at the moment of impact instead of at the keypress. Walk tempo and
 * dust periods are quantized to 100 ms frames. The dust puffs, crack lines
 * and impact sparks all fade through the 4x4 Bayer matrix (kmo_dither_px /
 * kmo_fade_out_level) instead of popping on and off.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define ST_GROUND_Y 96

/* Spark fly-out offsets from the strike point, one per particle. */
static const int8_t ST_SPARK_X[4] = { 9, -8, 11, -6 };
static const int8_t ST_SPARK_Y[4] = { -10, -7, -4, -12 };

/* Half-cycle length in ms from wpm: 900 ms idle down to 300 ms at 80+ wpm,
 * quantized to 100 ms frames. */
static uint32_t st_step_ms(const kso_state_t *s) {
    uint32_t w = s->wpm;
    if (w > 80u) w = 80u;
    uint32_t step = 900u - w * 8u;
    step = (step / 100u) * 100u;
    if (step < 300u) step = 300u;
    return step;
}

static void st_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void st_panel_top(kso_canvas_t *c, const kso_state_t *s, const char *label) {
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, s->layer_name[0] ? s->layer_name : "BASE",
                              s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, label, true);
}

static void st_panel_bottom(kso_canvas_t *c, const kso_state_t *s) {
    kso_fill_rect(c, 0, 108, 64, 20, false);
    kso_hline(c, 0, 108, 64, true);
    kso_draw_text(c, 2, 112, "WPM", true);
    st_draw_u32(c, 26, 112, s->wpm);
    kso_draw_text(c, 2, 121, "HITS", true);
    st_draw_u32(c, 30, 121, s->left_presses + s->right_presses);
}

static void st_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t step = st_step_ms(s);
    uint32_t cyc = step * 2u;
    uint32_t phase = (s->now_ms % cyc) * 32u / cyc;
    int frame = phase >= 16u ? 1 : 0;
    int bob = kso_sin32(phase) * 2 / 127;
    int swing = kso_sin32(phase) * 3 / 127;
    int cx = 32;
    int hy = 44 + bob;

    kso_hline(c, 0, ST_GROUND_Y, 64, true);
    for (int x = 0; x < 64; x += 4) {
        kso_px(c, x, ST_GROUND_Y - 1, ((x / 4) & 1) == 0);
    }
    /* dust puffs kicked by the stepping feet; each puff dissolves through
       the Bayer matrix as it rises (was a hard on/off pixel) */
    for (int i = 0; i < 3; i++) {
        uint32_t t = s->now_ms / 100u + (uint32_t)i * 7u;
        int side = frame != 0 ? 1 : -1;
        int lvl = (int)((7u - (t % 7u)) * 16u / 7u);
        kmo_dither_px(c, cx + side * 6 + (int)(t % 7u) - 3,
                      ST_GROUND_Y - 1 - (int)(t % 3u), lvl);
    }

    /* two-frame leg cycle, feet planted on the ground line */
    int hip_y = hy + 23;
    int off_l = frame != 0 ? -4 : 4;
    int off_r = -off_l;
    kso_line(c, cx - 3, hip_y, cx - 3 + off_l, ST_GROUND_Y, true);
    kso_line(c, cx + 3, hip_y, cx + 3 + off_r, ST_GROUND_Y, true);
    kso_hline(c, cx - 4 + off_l, ST_GROUND_Y, 3, true);
    kso_hline(c, cx + 2 + off_r, ST_GROUND_Y, 3, true);

    /* torso */
    kso_fill_rect(c, cx - 7, hy + 11, 14, 12, true);
    kso_hline(c, cx - 7, hy + 17, 14, false);

    /* arms swing against the leg phase */
    int sy = hy + 12;
    kso_line(c, cx - 8, sy, cx - 8 + swing, sy + 11, true);
    kso_line(c, cx + 8, sy, cx + 8 - swing, sy + 11, true);
    kso_px(c, cx - 8 + swing, sy + 12, true);
    kso_px(c, cx + 8 - swing, sy + 12, true);

    /* head with cleared eyes and mouth */
    kso_fill_rect(c, cx - 7, hy, 14, 11, true);
    kso_fill_rect(c, cx - 4, hy + 5, 2, 2, false);
    kso_fill_rect(c, cx + 2, hy + 5, 2, 2, false);
    kso_hline(c, cx - 2, hy + 8, 5, false);

    st_panel_top(c, s, "STEVE");
    st_panel_bottom(c, s);
}

static void st_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t delta = s->now_ms - s->last_press_ms;

    /* stone block with speckles */
    kso_rect(c, 38, 78, 22, 24, true);
    for (uint32_t i = 0; i < 10u; i++) {
        kso_px(c, 40 + (int)((i * 37u + 11u) % 18u),
               81 + (int)((i * 53u + 7u) % 19u), true);
    }
    kso_hline(c, 0, 104, 64, true);

    /* crack lines appear on impact (delta >= 1000) and each dissolves
       through the Bayer matrix over the last 100 ms of its 300 ms slot
       (was a binary per-stage cutoff) */
    for (int i = 0; i < 4; i++) {
        uint32_t t_end = 1000u + (uint32_t)(4 - i) * 300u;
        if (delta < 1000u || delta >= t_end) continue;
        int lvl = delta > t_end - 100u ? kmo_fade_out_level(delta - (t_end - 100u), 100u) : 16;
        int ex = 44 + (int)((uint32_t)(i * 29 + 5) % 12u);
        int sx0 = 46 + i;
        int sy0 = 79;
        int ddx = ex - sx0;
        int ddy = (86 + i * 3) - sy0;
        int adx = ddx < 0 ? -ddx : ddx;
        int ady = ddy < 0 ? -ddy : ddy;
        int steps = adx > ady ? adx : ady;
        if (steps < 1) steps = 1;
        for (int j = 0; j <= steps; j++) {
            kmo_dither_px(c, sx0 + ddx * j / steps, sy0 + ddy * j / steps, lvl);
        }
    }

    /* pickaxe: eased wind-up, anticipation beat, ease-in chop, follow-through */
    int hx;
    int hy;
    if (delta < 500u) {
        /* wind-up: ease-in-out sweep from rest up over the shoulder, sine arc */
        int p = kmo_ease_in_out(delta, 500u);
        hx = 52 + (12 - 52) * p / 1000;
        hy = 66 + (70 - 66) * p / 1000 - kso_sin32((uint32_t)p * 16u / 1000u) * 3 / 127;
    } else if (delta < 600u) {
        /* anticipation beat: hold at the top before the strike */
        hx = 12;
        hy = 70;
    } else if (delta < 1000u) {
        /* chop: ease-in acceleration into the block, arcing over the pivot */
        int p = kmo_ease_in(delta - 600u, 400u);
        hx = 12 + (46 - 12) * p / 1000;
        hy = 70 + (86 - 70) * p / 1000 - kso_sin32((uint32_t)p * 16u / 1000u) * 5 / 127;
    } else if (delta < 1400u) {
        /* follow-through: ease back to the raised rest pose */
        int p = kmo_ease_in_out(delta - 1000u, 400u);
        hx = 46 + (52 - 46) * p / 1000;
        hy = 86 + (66 - 86) * p / 1000;
    } else {
        hx = 52;
        hy = 66;
    }
    kso_line(c, 8, 106, hx, hy, true);
    kso_line(c, hx - 7, hy - 1, hx + 7, hy + 1, true);
    kso_line(c, hx - 7, hy - 1, hx - 4, hy - 5, true);
    kso_line(c, hx + 7, hy + 1, hx + 4, hy - 3, true);

    /* impact sparks: ease-out fly-out from the strike point, staggered 100 ms;
       each spark dissolves through the Bayer matrix over its final 100 ms */
    for (int i = 0; i < 4; i++) {
        uint32_t t0 = 1000u + (uint32_t)i * 100u;
        if (delta >= t0 && delta < t0 + 300u) {
            int r = kmo_ease_out(delta - t0, 300u);
            int lvl = delta - t0 > 200u ? kmo_fade_out_level(delta - t0 - 200u, 100u) : 16;
            kmo_dither_px(c, 46 + ST_SPARK_X[i] * r / 1000,
                          84 + ST_SPARK_Y[i] * r / 1000, lvl);
        }
    }

    st_panel_top(c, s, "MINE");
    kso_fill_rect(c, 0, 108, 64, 20, false);
    kso_hline(c, 0, 108, 64, true);
    kso_draw_text(c, 2, 112, "KEY", true);
    kso_draw_text(c, 20, 112, s->last_key[0] ? s->last_key : "-", true);
    kso_draw_text(c, 2, 121, "HITS", true);
    st_draw_u32(c, 30, 121, s->left_presses + s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) st_render_left(c, s);
    else st_render_right(c, s);
}
