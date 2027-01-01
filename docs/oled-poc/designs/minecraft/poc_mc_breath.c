// Animation: balanced
/*
 * PoC 967 — "Underwater Air" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. A simulated 40 s dive cycle derived from now_ms keeps the
 * HUD underwater for 30 s: ten air bubbles pop one by one with a ring
 * animation, depth grows, and a keypress surfaces the player so the row
 * refills. Past 30 s the air is empty and the drowning vignette blinks.
 *
 * Left:  animated water surface, ten draining bubble icons with pop rings,
 *        depth readout, rising micro-bubbles and an O2 air bar.
 * Right: drifting caustic dots, a vertical depth gauge, digital DEPTH/O2
 *        readouts, remaining-air pips and the drowning warning vignette.
 *
 * Motion: each bubble dips for one 100 ms frame of anticipation before it
 * pops, the pop ring expands with ease-out while droplets fall with ease-in
 * gravity (follow-through), SURFACED slides up with an ease-out entrance, a
 * surface refill staggers the air pips in one per 100 ms, the post-dive sonar
 * ping eases out over a 1200 ms cycle, and all blinks are quantized to
 * 100 ms-multiple cycles. Surface, micro-bubbles and caustics keep their
 * slow sine drift (ambient layer). The drowning warnings are Bayer-dithered
 * density fades (kmo_dither_px / kmo_fade_*_level) instead of hard on/off
 * blinks: the vignette border pulses and the DROWNING text fades through
 * the 4x4 Bayer matrix so the alarm breathes rather than strobes.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define BR_CYCLE_MS 40000u
#define BR_UNDER_MS 30000u
#define BR_POP_MS   600u

/* Original 5x5 bubble mask, row-major, MSB = leftmost pixel. */
static const uint8_t BR_BUBBLE[5] = {0x70, 0x88, 0x88, 0x88, 0x70};

typedef struct {
    uint32_t phase;    /* position inside the 40 s dive cycle */
    uint32_t depth_m;  /* 0..39 m */
    uint32_t air;      /* remaining bubbles 0..10 */
    bool surfaced;      /* a recent keypress refilled the air */
} br_model_t;

static uint32_t br_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static br_model_t br_model_of(const kso_state_t *s) {
    br_model_t m;
    m.phase = s->now_ms % BR_CYCLE_MS;
    uint32_t recent = s->now_ms - s->last_press_ms; /* wrap-safe */
    m.surfaced = recent < 1500u;
    m.depth_m = m.phase / 1000u;
    if (m.depth_m > 39u) m.depth_m = 39u;
    if (m.surfaced) m.air = 10u;
    else if (m.phase >= BR_UNDER_MS) m.air = 0u;
    else m.air = 10u - m.phase / 3000u;
    return m;
}

static void br_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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

/* Text drawn through the Bayer matrix so it can fade (1-bit "opacity"). */
static void br_dither_text_centered(kso_canvas_t *c, int cx, int y, const char *text, int level) {
    int x = cx - kso_text_width(text) / 2;
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) kmo_dither_px(c, x + col, y + row, level);
            }
        }
    }
}

static void br_render_left(kso_canvas_t *c, const kso_state_t *s) {
    br_model_t m = br_model_of(s);

    /* Animated water surface. */
    for (int x = 0; x < 64; x++) {
        int y = 5 + kso_sin32(s->now_ms / 200u + (uint32_t)x / 2u) * 2 / 127;
        kso_px(c, x, y, true);
        if (m.surfaced) kso_px(c, x, y + 1, true);
    }

    kso_draw_text(c, 2, 12, "AIR", true);
    for (int i = 0; i < 10; i++) {
        int gx = 1 + i * 6;
        int cx = gx + 2, cy = 22;
        uint32_t pt = (10u - (uint32_t)i) * 3000u; /* this bubble's pop time */
        if (m.surfaced || m.phase < pt) {
            /* Anticipation: one-frame dip in the 100 ms before the pop. */
            int dip = (!m.surfaced && pt - m.phase <= 100u) ? 1 : 0;
            kso_blit_mask(c, gx, 20 + dip, 5, 5, BR_BUBBLE, true);
            kso_px(c, cx - 1, cy - 1 + dip, false); /* shine */
        } else if (m.phase < pt + BR_POP_MS) {
            /* Pop ring: ease-out expansion over BR_POP_MS, then vanishes. */
            uint32_t t = m.phase - pt;
            int r = 1 + kmo_ease_out(t, BR_POP_MS) * 3 / 1000;
            kso_fill_circle(c, cx, cy, r, true);
            if (r > 1) kso_fill_circle(c, cx, cy, r - 1, false);
            /* Follow-through: droplets fall with gravity (ease-in). */
            int fall = kmo_ease_in(t, BR_POP_MS) * 5 / 1000;
            kso_px(c, cx + r, cy - r + fall, true);
            kso_px(c, cx - r, cy + r + fall, true);
        }
    }

    kso_draw_text(c, 2, 32, "DEPTH", true);
    br_draw_u32(c, 44, 32, m.depth_m);
    kso_draw_text(c, 56, 32, "M", true);
    /* SURFACED slides up into place with an ease-out entrance. */
    if (m.surfaced) {
        int p = kmo_ease_out(s->now_ms - s->last_press_ms, 300u);
        int yo = (1000 - p) * 4 / 1000;
        kso_draw_text_centered(c, 32, 42 + yo, "SURFACED", true);
    }
    if (m.air == 0u) {
        /* DROWNING fades through the Bayer matrix (800 ms cycle) instead of
           a hard on/off blink. */
        uint32_t bt = s->now_ms % 800u;
        int lvl = bt < 400u ? kmo_fade_in_level(bt, 400u)
                            : kmo_fade_out_level(bt - 400u, 400u);
        br_dither_text_centered(c, 32, 52, "DROWNING", lvl);
    }

    /* Rising micro-bubbles in the water column. */
    for (int i = 0; i < 9; i++) {
        uint32_t ph = s->now_ms / 60u + (uint32_t)i * 31u;
        int y = 104 - (int)(ph % 56u);
        int x = 8 + (int)(((uint32_t)i * 17u) % 48u)
              + kso_sin32(s->now_ms / 260u + (uint32_t)i * 7u) * 3 / 127;
        kso_px(c, x, y, true);
        if ((i & 1) == 0) kso_px(c, x, y + 1, true);
    }

    kso_draw_text(c, 2, 108, "O2", true);
    kso_rect(c, 16, 108, 46, 9, true);
    kso_fill_rect(c, 17, 109, (int)(m.air * 4u), 7, true);
}

static void br_render_right(kso_canvas_t *c, const kso_state_t *s) {
    br_model_t m = br_model_of(s);

    /* Drifting caustic light dots. */
    for (int i = 0; i < 14; i++) {
        uint32_t h = br_hash((uint32_t)i * 2u + 1u);
        int x = 4 + (int)(h % 48u)
              + kso_sin32(s->now_ms / 400u + (uint32_t)i * 3u) * 3 / 127;
        int y = 6 + (int)(((h >> 8) + s->now_ms / 90u) % 96u);
        kso_px(c, x, y, true);
    }

    /* Vertical depth gauge on the right edge. */
    int gh = (int)(m.depth_m * 3u);
    if (gh > 100) gh = 100;
    kso_rect(c, 56, 16, 6, 104, true);
    if (gh > 0) kso_fill_rect(c, 57, 119 - gh, 4, gh, true);

    kso_draw_text(c, 2, 14, "DEPTH", true);
    br_draw_u32(c, 44, 14, m.depth_m);
    kso_draw_text(c, 2, 26, "O2", true);
    br_draw_u32(c, 20, 26, m.air);
    kso_draw_text(c, 32, 26, "/10", true);

    /* Remaining-air pips; a surface refill staggers in one pip per 100 ms. */
    uint32_t recent = s->now_ms - s->last_press_ms; /* wrap-safe */
    for (int i = 0; i < 10; i++) {
        int x = 4 + i * 5;
        bool lit = (uint32_t)i < m.air;
        if (m.surfaced && recent < 1000u && (uint32_t)i * 100u > recent) lit = false;
        if (lit) kso_fill_rect(c, x, 40, 3, 3, true);
        else kso_rect(c, x, 40, 3, 3, true);
    }

    /* Drowning warning vignette: Bayer-dithered border pulse (1000 ms
     * cycle) instead of a hard blink; the text fades with the same level. */
    if (m.air <= 3u) {
        uint32_t bt = s->now_ms % 1000u;
        int lvl = bt < 500u ? kmo_fade_in_level(bt, 500u)
                            : kmo_fade_out_level(bt - 500u, 500u);
        kmo_dither_hline(c, 0, 0, 64, lvl);
        kmo_dither_hline(c, 0, 127, 64, lvl);
        kmo_dither_hline(c, 1, 1, 62, lvl / 2);
        kmo_dither_hline(c, 1, 126, 62, lvl / 2);
        for (int y = 0; y < 128; y++) {
            kmo_dither_px(c, 0, y, lvl);
            kmo_dither_px(c, 63, y, lvl);
            kmo_dither_px(c, 1, y, lvl / 2);
            kmo_dither_px(c, 62, y, lvl / 2);
        }
        br_dither_text_centered(c, 32, 60, "DROWNING", lvl);
    }

    /* Expanding sonar ping once the last bubble has popped (eased cycle). */
    if (m.air == 0u && m.phase >= BR_UNDER_MS) {
        uint32_t t = (m.phase - BR_UNDER_MS) % 1200u;
        int r = 4 + kmo_ease_out(t, 1200u) * 8 / 1000;
        kso_fill_circle(c, 28, 80, r, true);
        if (r > 2) kso_fill_circle(c, 28, 80, r - 2, false);
    }

    kso_draw_text_centered(c, 28, 108, "BREATH", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) br_render_left(c, s);
    else br_render_right(c, s);
}
