// Animation: balanced
/*
 * PoC 953 — "Piston Push" (OLED 64x128, Sofle Choc Pro).
 * Left:  a piston base drives a rod that extends and retracts on a slow cycle,
 *        shoving a block back and forth along the ground; a chevron marks the
 *        stroke direction and EXT prints the current throw.
 * Right: side view of the same stroke on a rail: the STONE block rides with the
 *        rod and a bottom gauge tracks the extension.
 *
 * Motion: 100ms anticipation dip before each push (counter-move), ease-out
 * extension (fast shove, gentle settle at full throw), ease-in-out retraction.
 * Uses kso_motion.h _long variants (half-cycle > 2000ms, overflow-safe).
 * The stroke-direction chevron crossfades through the 4x4 Bayer matrix
 * (kmo_dither_px / kmo_fade_in_level) over the first 100 ms of each
 * half-cycle instead of flipping binary.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define PS_CYCLE    4800u
#define PS_HALF     (PS_CYCLE / 2u)
#define PS_ANTIC    100u
#define PS_MAX_EXT  28
#define PS_GROUND_Y 108

/* Rod extension in px. First half: 100ms anticipation dip to -2px, then
 * ease-out push to PS_MAX_EXT. Second half: ease-in-out retract to 0. */
static int ps_ext(const kso_state_t *s) {
    uint32_t t = s->now_ms % PS_CYCLE;
    if (t < PS_HALF) {
        if (t < PS_ANTIC)
            return -2 * (int)kmo_ease_out(t, PS_ANTIC) / 1000;
        uint32_t te = t - PS_ANTIC;
        int prog = kmo_ease_out_long(te, PS_HALF - PS_ANTIC);
        return -2 + (PS_MAX_EXT + 2) * prog / 1000;
    }
    int prog = kmo_ease_in_out_long(t - PS_HALF, PS_HALF);
    return PS_MAX_EXT - PS_MAX_EXT * prog / 1000;
}

static bool ps_extending(const kso_state_t *s) {
    return (s->now_ms % PS_CYCLE) < PS_HALF;
}

static void ps_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Blocky stone cube: outline plus a few fixed flecks and a crack. */
static void ps_block(kso_canvas_t *c, int bx, int by, int w, int h) {
    kso_rect(c, bx, by, w, h, true);
    kso_px(c, bx + 3, by + 4, true);
    kso_px(c, bx + w - 4, by + 7, true);
    kso_px(c, bx + 5, by + h - 5, true);
    kso_px(c, bx + w - 6, by + h - 3, true);
    kso_line(c, bx + 2, by + h - 2, bx + 6, by + h - 6, true);
}

static void ps_left(kso_canvas_t *c, const kso_state_t *s) {
    int ext = ps_ext(s);
    int bx = 18 + ext;

    kso_hline(c, 0, PS_GROUND_Y, 64, true);
    for (int x = 0; x < 64; x += 8) kso_vline(c, x, PS_GROUND_Y + 1, 3, true);

    /* Fixed piston base with face plate and corner bolts. */
    kso_rect(c, 2, 76, 14, PS_GROUND_Y - 76, true);
    kso_rect(c, 5, 82, 8, 20, true);
    kso_px(c, 3, 78, true);
    kso_px(c, 13, 78, true);
    kso_px(c, 3, PS_GROUND_Y - 3, true);
    kso_px(c, 13, PS_GROUND_Y - 3, true);

    /* Rod plus end plate reaches the pushed block. */
    kso_fill_rect(c, 16, 90, ext + 2, 5, true);
    kso_vline(c, 17 + ext, 88, 9, true);
    ps_block(c, bx, 92, 16, PS_GROUND_Y - 92);

    /* Stroke direction chevron above the block; the new direction fades in
       through the Bayer matrix over the first 100 ms of each half-cycle
       while the old one fades out (was a binary flip). */
    uint32_t ht = (s->now_ms % PS_CYCLE) % PS_HALF;
    int lvl = ht < 100u ? kmo_fade_in_level(ht, 100u) : 16;
    bool ext_dir = ps_extending(s);
    int lvl_ext = ext_dir ? lvl : 16 - lvl;
    int lvl_ret = ext_dir ? 16 - lvl : lvl;
    kmo_dither_px(c, 58, 82, lvl_ext); kmo_dither_px(c, 59, 83, lvl_ext);
    kmo_dither_px(c, 60, 84, lvl_ext); kmo_dither_px(c, 59, 85, lvl_ext);
    kmo_dither_px(c, 58, 86, lvl_ext);
    kmo_dither_px(c, 60, 82, lvl_ret); kmo_dither_px(c, 59, 83, lvl_ret);
    kmo_dither_px(c, 58, 84, lvl_ret); kmo_dither_px(c, 59, 85, lvl_ret);
    kmo_dither_px(c, 60, 86, lvl_ret);

    kso_fill_rect(c, 0, 0, 64, 14, false);
    kso_hline(c, 0, 13, 64, true);
    kso_draw_text_centered(c, 32, 3, "PISTON", true);

    kso_fill_rect(c, 0, 112, 64, 16, false);
    kso_hline(c, 0, 112, 64, true);
    kso_draw_text(c, 2, 116, "EXT", true);
    ps_draw_u32(c, 24, 116, (uint32_t)(ext < 0 ? 0 : ext));
}

static void ps_right(kso_canvas_t *c, const kso_state_t *s) {
    int ext = ps_ext(s);
    int bx = 14 + ext;

    /* Rail with ties. */
    kso_hline(c, 0, 100, 64, true);
    for (int x = 2; x < 63; x += 6) kso_vline(c, x, 101, 4, true);

    /* Side-view piston: low base box, rod, riding block. */
    kso_rect(c, 2, 84, 10, 16, true);
    kso_fill_rect(c, 2, 84, 10, 3, true);
    kso_fill_rect(c, 12, 90, ext + 2, 5, true);
    ps_block(c, bx, 84, 16, 16);

    /* STONE caption under the block, clamped inside the half. */
    int lx = bx + 8 - 14;
    if (lx < 1) lx = 1;
    if (lx > 33) lx = 33;
    kso_draw_text(c, lx, 105, "STONE", true);

    /* Extension gauge along the bottom. */
    kso_hline(c, 0, 112, 64, true);
    kso_draw_text(c, 2, 115, "EXT", true);
    ps_draw_u32(c, 24, 115, (uint32_t)(ext < 0 ? 0 : ext));
    kso_rect(c, 2, 122, 60, 5, true);
    int fw = ext * 56 / PS_MAX_EXT;
    if (fw > 0) kso_fill_rect(c, 3, 123, fw, 3, true);
    for (int k = 1; k < 4; k++) kso_vline(c, 2 + 58 * k / 4, 122, 5, true);

    kso_fill_rect(c, 0, 0, 64, 14, false);
    kso_hline(c, 0, 13, 64, true);
    kso_draw_text_centered(c, 32, 3, "SIDE", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) ps_left(c, s);
    else ps_right(c, s);
}
