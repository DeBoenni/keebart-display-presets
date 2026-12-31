// Animation: balanced
/*
 * PoC 944 — "Steve's Stride" (OLED 64x128, Sofle Choc Pro).
 *
 * Left:  blocky Steve walks in place with a two-frame leg cycle and arm swing
 *        whose tempo follows wpm, plus a soft body bob and kicked-up dust.
 * Right: a pickaxe arcs through a swing on each keypress and strikes a stone
 *        block; crack lines appear on impact and fade as the press ages.
 */
#include "oled_canvas.h"

#define ST_GROUND_Y 96

/* Half-cycle length in ms from wpm: 900 ms idle down to 260 ms at 80+ wpm. */
static uint32_t st_step_ms(const kso_state_t *s) {
    uint32_t w = s->wpm;
    if (w > 80u) w = 80u;
    uint32_t step = 900u - w * 8u;
    if (step < 260u) step = 260u;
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
    /* dust puffs kicked by the stepping feet */
    for (int i = 0; i < 3; i++) {
        uint32_t t = s->now_ms / 140u + (uint32_t)i * 7u;
        int side = frame != 0 ? 1 : -1;
        kso_px(c, cx + side * 6 + (int)(t % 7u) - 3,
               ST_GROUND_Y - 1 - (int)(t % 3u), true);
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

    /* crack stage 1..4 while the press is fresh, 0 when idle */
    int stage = 0;
    if (delta < 1800u) stage = 4 - (int)(delta / 450u);
    for (int i = 0; i < stage; i++) {
        int ex = 44 + (int)((uint32_t)(i * 29 + 5) % 12u);
        kso_line(c, 46 + i, 79, ex, 86 + i * 3, true);
    }

    /* pickaxe: wind up, then chop into the block, rest raised when idle */
    int hx;
    int hy;
    if (delta >= 900u) {
        hx = 52;
        hy = 66;
    } else {
        uint32_t p = delta * 100u / 900u;
        if (p < 50u) {
            uint32_t t = p * 2u;
            hx = 40 - (int)(28u * t / 100u);
            hy = 92 - (int)(22u * t / 100u);
        } else {
            uint32_t t = (p - 50u) * 2u;
            hx = 12 + (int)(34u * t / 100u);
            hy = 70 + (int)(16u * t / 100u);
        }
    }
    kso_line(c, 8, 106, hx, hy, true);
    kso_line(c, hx - 7, hy - 1, hx + 7, hy + 1, true);
    kso_line(c, hx - 7, hy - 1, hx - 4, hy - 5, true);
    kso_line(c, hx + 7, hy + 1, hx + 4, hy - 3, true);

    /* impact sparks during the chop */
    if (delta < 900u) {
        uint32_t p = delta * 100u / 900u;
        if (p >= 50u && p < 80u) {
            for (int i = 0; i < 4; i++) {
                kso_px(c, 44 + (int)((s->now_ms / 60u + (uint32_t)i * 5u) % 10u),
                       76 + (int)((s->now_ms / 90u + (uint32_t)i * 3u) % 6u), true);
            }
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
