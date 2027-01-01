// Animation: balanced
/*
 * PoC 974 — "Chorus Teleport"
 * Left: a blocky player idles at one spot, bursts into poof particles and
 * reappears at a hashed offset every few seconds.
 * Right: a swaying chorus stalk with a blossom head and a cooldown ring that
 * fills around it as the next teleport approaches, plus a WPM readout.
 *
 * Motion: a 100 ms anticipation crouch (counter-move dip) before each
 * departure poof, the poof ring expands with ease-out (fast burst, gentle
 * settle) and its motes reveal staggered 40 ms apart, the player pops back
 * in with ease-out-back overshoot out of the arrival poof, and the blossom
 * head lags the stalk sway by 100 ms (follow-through). The cooldown ring
 * stays linear — it is a progress indicator (restraint). The poof ring and
 * its motes fade out through the 4x4 Bayer matrix (kmo_dither_px,
 * kmo_fade_out_level) over their final 200 ms instead of vanishing in one
 * frame.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define CH_PERIOD 6000u
#define CH_GROUND 112

static uint32_t ch_hash(uint32_t i) {
    return (i * 2654435761u + 1013904223u) >> 13;
}

static void ch_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

/* Original blocky humanoid: head with cleared eyes, torso, arms, legs. */
static void ch_player(kso_canvas_t *c, int px, int gy, uint32_t now) {
    int top = gy - 26 - (kso_sin32(now / 300u) + 127) / 254;
    kso_fill_rect(c, px, top, 8, 8, true);
    kso_px(c, px + 2, top + 3, false);
    kso_px(c, px + 5, top + 3, false);
    kso_fill_rect(c, px + 1, top + 8, 6, 9, true);
    kso_fill_rect(c, px - 2, top + 8, 3, 8, true);
    kso_fill_rect(c, px + 7, top + 8, 3, 8, true);
    kso_fill_rect(c, px + 1, top + 17, 3, 9, true);
    kso_fill_rect(c, px + 4, top + 17, 3, 9, true);
}

/* Expanding ring plus rotating scattered motes that drift upward.
 * Ring and drift ease out (fast burst, gentle settle); motes reveal staggered. */
static void ch_poof(kso_canvas_t *c, int cx, int cy, uint32_t age, uint32_t dur) {
    if (age > dur) return;
    int r = 1 + kmo_ease_out(age, dur) * 24 / 1000;
    /* Bayer-dithered fade-out over the final 200 ms of the poof (was a
       one-frame binary vanish). */
    int lvl = age > dur - 200u ? kmo_fade_out_level(age - (dur - 200u), 200u) : 16;
    if (r > 3) {
        for (int dy = -r; dy <= r; dy++) {
            for (int dx = -r; dx <= r; dx++) {
                int d2 = dx * dx + dy * dy;
                if (d2 <= r * r && d2 > (r - 2) * (r - 2)) {
                    kmo_dither_px(c, cx + dx, cy + dy, lvl);
                }
            }
        }
    }
    int drift = kmo_ease_out(age, dur) * 6 / 1000;
    for (int i = 0; i < 14; i++) {
        if (age < (uint32_t)i * 40u) continue; /* staggered mote reveal */
        uint32_t a = age / 50u * 2u + (uint32_t)i * 9u + (ch_hash((uint32_t)i) & 7u);
        int x = cx + kso_sin32(a) * r / 127;
        int y = cy + kso_sin32(a + 8u) * r / 127 - drift;
        kmo_dither_px(c, x, y, lvl);
        if ((i & 1) == 0) kmo_dither_px(c, x + 1, y, lvl);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % CH_PERIOD;
    uint32_t cyc = s->now_ms / CH_PERIOD;
    int p0 = 10 + (int)(ch_hash(cyc) % 44u);
    int p1 = 10 + (int)(ch_hash(cyc + 7919u) % 44u);
    if (p1 > p0 - 10 && p1 < p0 + 18) p1 = p0 + 18;
    if (p1 > 52) p1 = 52;

    kso_hline(c, 0, CH_GROUND, 64, true);
    for (int x = 1; x < 63; x += 7) kso_px(c, x, CH_GROUND - 1, true);
    kso_draw_text_centered(c, 32, 2, "TELEPORT", true);

    /* Anticipation: a 1-frame crouch (counter-move) before each departure poof. */
    int dip = 0;
    if ((t >= 2500u && t < 2600u) || (t >= 5100u && t < 5200u)) dip = 2;

    if (t < 2600u) {
        ch_player(c, p0, CH_GROUND + dip, s->now_ms);
    } else if (t < 3400u) {
        ch_poof(c, p0 + 4, CH_GROUND - 13, t - 2600u, 800u);
    } else if (t < 5200u) {
        if (t < 4200u) ch_poof(c, p1 + 4, CH_GROUND - 13, t - 3400u, 800u);
        /* Reappearance pops up out of the arrival poof, overshooting 1 px. */
        int pop = (1000 - kmo_ease_out_back(t - 3400u, 500u)) * 12 / 1000;
        ch_player(c, p1, CH_GROUND + dip + pop, s->now_ms);
    } else {
        ch_poof(c, p1 + 4, CH_GROUND - 13, t - 5200u, 800u);
    }
}

static int ch_sway(uint32_t now, int hgt) {
    return kso_sin32(now / 650u + (uint32_t)(hgt / 8) * 5u) * (hgt / 8 + 1) / 127;
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % CH_PERIOD;
    int base = 116;

    for (int seg = 0; seg < 6; seg++) {
        int y = base - (seg + 1) * 8;
        int hgt = base - y;
        int x = 32 + ch_sway(s->now_ms, hgt);
        kso_round_rect(c, x - 3, y, 7, 7, 2, true);
        kso_px(c, x, y + 3, true);
    }
    /* Blossom head trails the stalk sway by 100 ms (follow-through). */
    int tx = 32 + ch_sway(s->now_ms - 100u, 56);
    int ty = base - 48 - 5;
    kso_fill_circle(c, tx, ty, 4, true);
    kso_px(c, tx, ty, false);
    kso_px(c, tx - 6, ty, true);
    kso_px(c, tx + 6, ty, true);
    kso_px(c, tx, ty - 6, true);
    kso_px(c, tx, ty + 6, true);

    kso_hline(c, 0, base + 1, 64, true);

    /* cooldown ring: solid arc for elapsed fraction, dashed for the rest */
    int cx = 32, cy = 38, r = 17;
    uint32_t prog = t * 32u / CH_PERIOD;
    for (uint32_t a = 0; a < 32u; a++) {
        int x = cx + kso_sin32(a) * r / 127;
        int y = cy + kso_sin32(a + 8u) * r / 127;
        if (a <= prog || (a & 1u) == 0u) kso_px(c, x, y, true);
    }
    kso_draw_text_centered(c, 32, 35, "CD", true);
    kso_draw_text_centered(c, 32, 2, "CHORUS", true);
    kso_draw_text(c, 2, 120, "WPM", true);
    ch_draw_u32(c, 26, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
