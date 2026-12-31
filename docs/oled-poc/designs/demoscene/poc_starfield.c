// Animation: always
/*
 * PoC 7 — "Warp Starfield" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated at ~10 fps while awake: 40 hashed stars fall through a
 * bounded z range and project outward from the centre with integer math.
 * Streak length follows cruise speed (wpm); a keypress adds a 600 ms
 * hyperspace burst that decays from last_press_ms. Fully stateless.
 *
 * Left:  gentle sine drift, low cruise speed, lazy streaks, VEL readout.
 * Right: the same star field at double speed, hyperspace jumps, a centre
 *        reticle, and WPM/jump status.
 */
#include "oled_canvas.h"

#define STAR_COUNT 40u
#define STAR_Z_SPAN 256u
#define STAR_Z_MASK (STAR_Z_SPAN - 1u)
#define JUMP_MS 600u

enum {
    STAR_CLIP_LEFT = 1,
    STAR_CLIP_RIGHT = 2,
    STAR_CLIP_TOP = 4,
    STAR_CLIP_BOTTOM = 8
};

static unsigned hash_byte(unsigned i, uint32_t salt) {
    return (unsigned)(((uint32_t)i * 2654435761u + salt) >> 24);
}

static int clip_code(int x, int y) {
    int code = 0;
    if (x < 0) code |= STAR_CLIP_LEFT;
    else if (x >= (int)KSO_WIDTH) code |= STAR_CLIP_RIGHT;
    if (y < 0) code |= STAR_CLIP_TOP;
    else if (y >= (int)KSO_HEIGHT) code |= STAR_CLIP_BOTTOM;
    return code;
}

/* Cohen-Sutherland clipping keeps huge near-z projections off kso_line. */
static void clipped_line(kso_canvas_t *c, int x0, int y0, int x1, int y1) {
    int code0 = clip_code(x0, y0);
    int code1 = clip_code(x1, y1);

    for (int guard = 0; guard < 8; guard++) {
        if ((code0 | code1) == 0) {
            kso_line(c, x0, y0, x1, y1, true);
            return;
        }
        if ((code0 & code1) != 0) return;

        bool first = code0 != 0;
        int code = first ? code0 : code1;
        int x = x0;
        int y = y0;

        if ((code & STAR_CLIP_TOP) != 0) {
            int dy = y1 - y0;
            if (dy == 0) return;
            x = x0 + (x1 - x0) * (0 - y0) / dy;
            y = 0;
        } else if ((code & STAR_CLIP_BOTTOM) != 0) {
            int dy = y1 - y0;
            if (dy == 0) return;
            y = (int)KSO_HEIGHT - 1;
            x = x0 + (x1 - x0) * (y - y0) / dy;
        } else if ((code & STAR_CLIP_LEFT) != 0) {
            int dx = x1 - x0;
            if (dx == 0) return;
            y = y0 + (y1 - y0) * (0 - x0) / dx;
            x = 0;
        } else {
            int dx = x1 - x0;
            if (dx == 0) return;
            x = (int)KSO_WIDTH - 1;
            y = y0 + (y1 - y0) * (x - x0) / dx;
        }

        if (first) {
            x0 = x;
            y0 = y;
            code0 = clip_code(x0, y0);
        } else {
            x1 = x;
            y1 = y;
            code1 = clip_code(x1, y1);
        }
    }
}

static uint32_t jump_strength(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0u;
    uint32_t age = s->now_ms - s->last_press_ms;
    return age < JUMP_MS ? JUMP_MS - age : 0u;
}

/* z runs 1..256; the tail uses z + delta and therefore needs no wrap. */
static void draw_starfield(kso_canvas_t *c, const kso_state_t *s, int speed,
                           int cx, int cy, uint32_t jump) {
    uint32_t travel = (s->now_ms / 50u) * (uint32_t)speed;
    int delta = 4 + speed + (int)(jump / 12u);

    for (unsigned i = 0; i < STAR_COUNT; i++) {
        int x = (int)hash_byte(i, 97u) - 128;
        int y = (int)hash_byte(i, 7919u) - 128;
        unsigned zseed = hash_byte(i, 104729u);
        unsigned z = 1u + ((zseed + STAR_Z_SPAN - (travel & STAR_Z_MASK)) &
                           STAR_Z_MASK);
        int tail_z = (int)z + delta;

        int sx = cx + x * 64 / (int)z;
        int sy = cy + y * 64 / (int)z;
        int tx = cx + x * 64 / tail_z;
        int ty = cy + y * 64 / tail_z;
        clipped_line(c, sx, sy, tx, ty);
    }
}

static void draw_reticle(kso_canvas_t *c, uint32_t jump) {
    /* Sixteen sine/cosine plots make a dotted r=11 targeting ring. */
    for (unsigned a = 0; a < 32u; a += 2u) {
        int dx = kso_sin32(a) * 11 / 127;
        int dy = kso_sin32(a + 8u) * 11 / 127;
        kso_px(c, 32 + dx, 64 + dy, true);
    }

    int ext = (int)(jump / 200u);
    kso_hline(c, 20 - ext, 64, 7 + ext, true);
    kso_hline(c, 38, 64, 7 + ext, true);
    kso_vline(c, 32, 52 - ext, 7 + ext, true);
    kso_vline(c, 32, 71, 7 + ext, true);
    kso_px(c, 32, 64, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int speed = 1 + (int)s->wpm / 32;
    uint32_t jump = jump_strength(s);
    int cx = 32 + kso_sin32(s->now_ms / 420u) * 3 / 127;
    int cy = 64 + kso_sin32(s->now_ms / 570u + 8u) * 5 / 127;

    draw_starfield(c, s, speed, cx, cy, jump);

    kso_fill_rect(c, 0, 0, 64, 11, false);
    kso_draw_text(c, 2, 2, "VEL", true);
    char velocity[3] = {
        (char)('0' + (speed / 10) % 10),
        (char)('0' + speed % 10),
        '\0'
    };
    kso_draw_text(c, 22, 2, velocity, true);
    for (int i = 0; i < 8; i++) kso_px(c, 42 + i * 2, 5, i < speed);

    kso_fill_rect(c, 0, 117, 64, 11, false);
    kso_draw_text_centered(c, 32, 120, jump != 0u ? "JUMP" : "DRIFT", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int speed = 1 + (int)s->wpm / 32;
    uint32_t jump = jump_strength(s);

    draw_starfield(c, s, speed * 2, 32, 64, jump);
    draw_reticle(c, jump);

    kso_fill_rect(c, 0, 0, 64, 11, false);
    kso_draw_text_centered(c, 32, 2, "WARP DRIVE", true);

    kso_fill_rect(c, 0, 117, 64, 11, false);
    kso_draw_text(c, 2, 120, "WPM", true);
    char wpm[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 24, 120, wpm, true);
    kso_draw_text(c, 46, 120, jump != 0u ? "JMP" : "CRZ", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
