// Animation: balanced
/*
 * PoC 54 — "Stillsuit Recycler" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, 2 fps after 10 s idle, sleep after 60 s.
 * A generic sealed desert suit reclaims water in a closed loop. Every frame is
 * derived from the state snapshot: presses advance the loop and alternate the
 * inlet, WPM sets reclaim intensity, and idle time drains the reserve to DRY.
 *
 * Left:  full-height suit outline, tubular helmet and round visor, filter pack,
 *        chest distiller, and a narrow transparent torso loop with droplets;
 *        the layer name is the bottom caption.
 * Right: large vertical distiller and reservoir with inlet/outlet droplets and
 *        reserve graduations. L/R presses alternate the inlet, WPM drives the
 *        reclaim bubbles, and modifier/lock cells act as seal warnings.
 */
#include "oled_canvas.h"

#define ST_DRY_LEVEL 18u

/* The left torso loop is a fixed rectangular path inside the transparent tube. */
#define ST_LOOP_X0 28
#define ST_LOOP_X1 35
#define ST_LOOP_Y0 58
#define ST_LOOP_Y1 89
#define ST_LOOP_W (ST_LOOP_X1 - ST_LOOP_X0)
#define ST_LOOP_H (ST_LOOP_Y1 - ST_LOOP_Y0)
#define ST_LOOP_PERIM (2 * (ST_LOOP_W + ST_LOOP_H))

#define ST_PIPE_TOP 24
#define ST_PIPE_BOTTOM 90
#define ST_PIPE_RANGE (ST_PIPE_BOTTOM - ST_PIPE_TOP)

/* Original 3x5 and 5x7 droplet masks, row-major and MSB-first. */
static const uint8_t ST_DROP_SMALL[5] = {
    0x40u, /* .#. */
    0xE0u, /* ### */
    0xE0u, /* ### */
    0xE0u, /* ### */
    0x40u  /* .#. */
};
static const uint8_t ST_DROP_BIG[7] = {
    0x20u, /* ..#.. */
    0x70u, /* .###. */
    0xF8u, /* ##### */
    0xF8u, /* ##### */
    0xF8u, /* ##### */
    0x70u, /* .###. */
    0x20u  /* ..#.. */
};

static uint32_t press_total(const kso_state_t *s) {
    return s->left_presses + s->right_presses;
}

/* Reserve is a demo water model: presses and WPM replenish it, idle drains it.
 * Unsigned subtraction deliberately handles now_ms wrapping past last_press_ms.
 */
static uint8_t reserve_level(const kso_state_t *s) {
    uint32_t total = press_total(s);
    uint32_t level = 8u + (total % 80u) + (uint32_t)(s->wpm / 16u);
    uint32_t idle = s->now_ms - s->last_press_ms;
    uint32_t decay;

    if (level > 100u) level = 100u;
    if (idle > 100000u) idle = 100000u;
    decay = idle / 800u;
    if (decay >= level) return 0u;
    return (uint8_t)(level - decay);
}

/* Reclaim intensity is bounded so all animation divisors stay nonzero. */
static int reclaim_intensity(const kso_state_t *s) {
    uint32_t idle = s->now_ms - s->last_press_ms;
    int intensity = (int)(s->wpm / 18u);
    if (idle < 1500u) intensity += 3;
    if (intensity > 8) intensity = 8;
    return intensity;
}

static uint32_t flow_step_ms(int intensity) {
    return 100u - (uint32_t)intensity * 8u;
}

/* Deterministic placement hash; no mutable random state is needed. */
static uint32_t drop_hash(uint32_t i, uint32_t salt) {
    return (i * 2654435761u + 97u + salt) >> 24;
}

static void draw_drop_small(kso_canvas_t *c, int x, int y) {
    kso_blit_mask(c, x - 1, y - 2, 3, 5, ST_DROP_SMALL, true);
}

static void draw_drop_big(kso_canvas_t *c, int x, int y) {
    kso_blit_mask(c, x - 2, y - 3, 5, 7, ST_DROP_BIG, true);
}

/* Locate a point on the fixed left loop, walking clockwise from its top left. */
static void loop_point(uint32_t pos, int *x, int *y) {
    uint32_t p = pos % (uint32_t)ST_LOOP_PERIM;
    if (p < (uint32_t)ST_LOOP_W) {
        *x = ST_LOOP_X0 + (int)p;
        *y = ST_LOOP_Y0;
    } else if (p < (uint32_t)(ST_LOOP_W + ST_LOOP_H)) {
        *x = ST_LOOP_X1;
        *y = ST_LOOP_Y0 + (int)(p - (uint32_t)ST_LOOP_W);
    } else if (p < (uint32_t)(2 * ST_LOOP_W + ST_LOOP_H)) {
        *x = ST_LOOP_X1 - (int)(p - (uint32_t)(ST_LOOP_W + ST_LOOP_H));
        *y = ST_LOOP_Y1;
    } else {
        *x = ST_LOOP_X0;
        *y = ST_LOOP_Y1 - (int)(p - (uint32_t)(2 * ST_LOOP_W + ST_LOOP_H));
    }
}

/* Unsigned decimal, right aligned, without stdio or a large format buffer. */
static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, right - 5, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, right - kso_text_width(buf + i), y, buf + i, true);
}

/* A filled cell means that modifier/lock is holding a seal warning open. */
static void seal_cell(kso_canvas_t *c, int x, int y, char label, bool active) {
    char text[2] = { label, '\0' };
    if (active) {
        kso_fill_rect(c, x, y, 7, 7, true);
        kso_draw_text_centered(c, x + 3, y, text, false);
    } else {
        kso_rect(c, x, y, 7, 7, true);
        kso_draw_text_centered(c, x + 3, y, text, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    uint32_t salt = (total % 251u) + (uint32_t)(unsigned char)s->last_key[0];
    int intensity = reclaim_intensity(s);
    uint32_t step = flow_step_ms(intensity);
    uint8_t reserve = reserve_level(s);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";

    kso_draw_text_centered(c, 32, 1, "STILL", true);

    /* Tubular helmet, circular visor, and a double neck seal. */
    kso_round_rect(c, 17, 10, 30, 30, 12, true);
    kso_fill_circle(c, 32, 24, 9, true);
    kso_fill_circle(c, 32, 24, 7, false);
    kso_hline(c, 28, 20, 7, true);
    kso_px(c, 35, 27, true);
    kso_hline(c, 23, 40, 18, true);
    kso_hline(c, 25, 43, 14, true);

    /* Full-height sealed suit with articulated arms and short leg outlines. */
    kso_round_rect(c, 13, 43, 38, 66, 8, true);
    kso_line(c, 14, 49, 7, 61, true);
    kso_line(c, 7, 61, 9, 91, true);
    kso_line(c, 9, 91, 15, 99, true);
    kso_line(c, 49, 49, 57, 61, true);
    kso_line(c, 57, 61, 55, 91, true);
    kso_line(c, 55, 91, 49, 99, true);
    kso_line(c, 22, 108, 18, 117, true);
    kso_line(c, 41, 108, 45, 117, true);
    kso_hline(c, 16, 117, 6, true);
    kso_hline(c, 42, 117, 6, true);

    /* Filter pack and a small chest distiller flank the central water tube. */
    kso_rect(c, 16, 51, 7, 15, true);
    for (int y = 54; y < 64; y += 3) kso_hline(c, 18, y, 3, true);
    kso_round_rect(c, 42, 50, 7, 17, 3, true);
    kso_fill_circle(c, 45, 55, 2, true);
    kso_vline(c, 45, 59, 5, true);

    /* Transparent torso tube: clear its interior before adding the water loop. */
    kso_round_rect(c, 24, 52, 16, 44, 6, true);
    kso_fill_rect(c, 27, 56, 10, 36, false);
    kso_vline(c, 27, 58, 32, true);
    kso_vline(c, 36, 58, 32, true);

    /* Each press advances the droplets; odd press counts reverse the loop. */
    for (uint32_t i = 0; i < 4u; i++) {
        uint32_t h = drop_hash(i, salt);
        uint32_t travel = s->now_ms / step + (total % 97u) * 7u +
                          i * 19u + (h & 7u);
        int x;
        int y;
        int wobble;
        if ((total & 1u) != 0u) {
            travel = (uint32_t)ST_LOOP_PERIM - (travel % (uint32_t)ST_LOOP_PERIM);
        }
        loop_point(travel, &x, &y);
        wobble = kso_sin32(s->now_ms / 170u + i * 5u) * 2 / 127;
        draw_drop_small(c, x + wobble, y);
    }

    /* A small direction marker and a reserve warning complete the suit readout. */
    kso_px(c, 30, 54, true);
    kso_px(c, 31, 53, true);
    kso_px(c, 32, 54, true);
    kso_draw_text_centered(c, 32, 100, reserve <= ST_DRY_LEVEL ? "DRY" : "H2O", true);
    kso_draw_marquee_centered(c, 1, 62, 120, lname, s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    uint32_t salt = (total % 251u) + (uint32_t)(unsigned char)s->last_key[0];
    int intensity = reclaim_intensity(s);
    uint32_t step = flow_step_ms(intensity);
    uint8_t reserve = reserve_level(s);
    bool left_inlet = (total & 1u) == 0u;
    int fill_h = (int)((28u * (uint32_t)reserve) / 100u);

    kso_draw_text_centered(c, 32, 1, "RECLAIM", true);

    /* External return pipes form the closed loop around the two chambers. */
    kso_vline(c, 5, 23, 70, true);
    kso_vline(c, 59, 23, 70, true);
    kso_hline(c, 5, 20, 16, true);
    kso_hline(c, 44, 20, 16, true);
    kso_hline(c, 5, 95, 9, true);
    kso_hline(c, 46, 95, 14, true);
    kso_vline(c, 32, 59, 8, true);

    /* Alternating L/R inlet ports; every press on either half flips the port. */
    kso_draw_text(c, 1, 11, "L", true);
    kso_draw_text(c, 57, 11, "R", true);
    kso_rect(c, 9, 15, 7, 6, true);
    kso_rect(c, 49, 15, 7, 6, true);
    if (left_inlet) kso_fill_rect(c, 10, 16, 5, 4, true);
    else kso_fill_rect(c, 50, 16, 5, 4, true);

    /* Large vertical distiller with a cap, coils, and WPM-driven reclaim bubbles. */
    kso_fill_rect(c, 29, 9, 6, 4, true);
    kso_round_rect(c, 20, 13, 24, 46, 6, true);
    kso_fill_rect(c, 23, 17, 18, 38, false);
    for (int y = 21; y <= 51; y += 6) kso_hline(c, 25, y, 14, true);
    kso_vline(c, 32, 18, 36, true);
    for (int i = 0; i < 2 + intensity / 3; i++) {
        uint32_t h = drop_hash((uint32_t)i + 11u, salt);
        int y = 52 - (int)((s->now_ms / (step + 20u) +
                           (uint32_t)i * 11u + (h & 7u)) % 30u);
        int x = 26 + i * 4 + kso_sin32(s->now_ms / 150u + (uint32_t)i * 7u) * 2 / 127;
        kso_fill_circle(c, x, y, 1, true);
    }
    kso_fill_rect(c, 25, 43, 14, 9, false);
    kso_draw_text_centered(c, 32, 44, "H2O", true);

    /* Reservoir fill is proportional to the decaying reserve, with a sine surface. */
    kso_round_rect(c, 13, 67, 34, 34, 5, true);
    kso_fill_rect(c, 16, 70, 28, 28, false);
    if (fill_h > 0) {
        int surface = 98 - fill_h;
        kso_fill_rect(c, 16, surface, 28, fill_h, true);
        for (int x = 16; x < 44; x++) {
            int wave = kso_sin32(s->now_ms / 180u + (uint32_t)x * 3u) / 127;
            kso_px(c, x, surface + wave, false);
            kso_px(c, x, surface + wave + 1, true);
        }
    }
    kso_fill_rect(c, 20, 72, 24, 9, false);
    kso_draw_text_centered(c, 32, 73, reserve <= ST_DRY_LEVEL ? "DRY" : "H2O", true);

    /* Four reserve graduations and empty/full markers sit outside the tank. */
    for (int i = 0; i < 4; i++) {
        int y = 72 + i * 7;
        kso_hline(c, 49, y, 3 + (i & 1) * 3, true);
    }
    kso_draw_text(c, 50, 64, "F", true);
    kso_draw_text(c, 50, 96, "E", true);

    /* Return-line droplets alternate sides and direction with the press count. */
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t h = drop_hash(i + 23u, salt);
        uint32_t travel = s->now_ms / step + (total % 89u) * 5u +
                          i * 13u + (h & 7u);
        int y = ST_PIPE_TOP + (int)(travel % (uint32_t)ST_PIPE_RANGE);
        int x = ((i + total) & 1u) == 0u ? 5 : 59;
        int wobble = kso_sin32(s->now_ms / 200u + i * 9u) / 127;
        if ((total & 1u) != 0u) y = ST_PIPE_BOTTOM - (int)(travel % (uint32_t)ST_PIPE_RANGE);
        draw_drop_small(c, x + wobble, y);
    }

    /* Large inlet and outlet droplets make the recycling direction explicit. */
    draw_drop_big(c, left_inlet ? 12 : 52,
                  16 + (int)((s->now_ms / step + (total % 31u) * 3u) % 6u));
    draw_drop_big(c, 32, 60 + (int)((s->now_ms / step + (total % 31u) * 3u) % 7u));

    /* WPM and two compact seal-warning rows stay readable at the bottom. */
    kso_draw_text(c, 2, 103, "WPM", true);
    draw_u32_right(c, 62, 103, s->wpm);
    kso_draw_text(c, 2, 112, "MOD", true);
    seal_cell(c, 28, 112, 'C', (s->mods & KSO_MOD_CTRL) != 0);
    seal_cell(c, 37, 112, 'S', (s->mods & KSO_MOD_SHIFT) != 0);
    seal_cell(c, 46, 112, 'A', (s->mods & KSO_MOD_ALT) != 0);
    seal_cell(c, 55, 112, 'G', (s->mods & KSO_MOD_GUI) != 0);
    kso_draw_text(c, 2, 121, "LCK", true);
    seal_cell(c, 28, 121, 'N', (s->locks & KSO_LOCK_NUM) != 0);
    seal_cell(c, 37, 121, 'C', (s->locks & KSO_LOCK_CAPS) != 0);
    seal_cell(c, 46, 121, 'S', (s->locks & KSO_LOCK_SCROLL) != 0);
    seal_cell(c, 55, 121, 'W', (s->locks & KSO_LOCK_CAPS_WORD) != 0);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
