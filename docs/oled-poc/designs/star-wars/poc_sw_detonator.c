// Animation: events
/*
 * PoC 54 — "Thermal Detonator" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: key/status-driven redraws; every fuse and blast frame is
 * derived from the state snapshot, so no animation state is retained.
 * Each keypress plants a fresh original geometric disk mine. Its pip
 * accelerates over a 3 s fuse, then the right half flashes for one 10 fps
 * frame (100 ms), expands a shockwave, and scatters debris under gravity.
 *
 * Left:  the mine on a wall-panel outline, an accelerating center pip,
 *        and fifteen countdown pips that go dark as the fuse burns down.
 * Right: a closing target reticle while armed, then the full-invert flash,
 *        sine-plotted shockwave rings, ten debris dots, and lingering smoke.
 *        DETONATOR and the cumulative blast count remain as a fixed UI.
 *
 * Motion: ease-out on the shockwave ring (fast expansion, gentle dissipate)
 * and on debris scatter (burst then decelerate under gravity — already
 * parabolic). Hero = detonation sequence: anticipation = mine shell shrinks
 * 1px for 100ms before the flash; follow-through = smoke and outer debris
 * linger 100ms after the ring fades, with Bayer-dithered smoke fade-out.
 * Support = target reticle closure (ease-in as fuse burns). Texture =
 * countdown pips (discrete drain, no tween — telemetry restraint).
 * All durations quantized to 100ms.
 */
#include "oled_canvas.h"

#define FUSE_MS       3000u
#define FLASH_MS       100u                 /* one frame at 10 fps */
#define RING_MS        900u
#define DEBRIS_MS     1400u
#define SMOKE_MS      3000u
#define SEQUENCE_MS   (FUSE_MS + FLASH_MS + SMOKE_MS)
#define COUNTDOWN_PIPS 15u
#define BLINK_COUNT    14u
#define ANTICIPATION_MS 100u
#define FOLLOW_THROUGH_MS 100u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]: gentle start, fast end (exits/closures). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Bayer-dithered pixel test: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Original 20x20 disk-shell mask: a thick rim with four cardinal tabs. */
static const uint8_t MINE_SHELL[60] = {
    0x00, 0x60, 0x00, /* 00000000011000000000 */
    0x03, 0xFC, 0x00, /* 00000011111111000000 */
    0x0F, 0x9F, 0x00, /* 00001111100111110000 */
    0x1C, 0x03, 0x80, /* 00011100000000111000 */
    0x38, 0x01, 0xC0, /* 00111000000000011100 */
    0x30, 0x00, 0xC0, /* 00110000000000001100 */
    0x60, 0x00, 0x60, /* 01100000000000000110 */
    0x60, 0x00, 0x60, /* 01100000000000000110 */
    0x60, 0x00, 0x60, /* 01100000000000000110 */
    0xC0, 0x00, 0x30, /* 11000000000000000011 */
    0xC0, 0x00, 0x30, /* 11000000000000000011 */
    0x60, 0x00, 0x60, /* 01100000000000000110 */
    0x60, 0x00, 0x60, /* 01100000000000000110 */
    0x60, 0x00, 0x60, /* 01100000000000000110 */
    0x30, 0x00, 0xC0, /* 00110000000000001100 */
    0x38, 0x01, 0xC0, /* 00111000000000011100 */
    0x1C, 0x03, 0x80, /* 00011100000000111000 */
    0x0F, 0x9F, 0x00, /* 00001111100111110000 */
    0x03, 0xFC, 0x00, /* 00000011111111000000 */
    0x00, 0x60, 0x00  /* 00000000011000000000 */
};

/* Pip toggle times for interval = 60 + (FUSE_MS-age)*440/FUSE_MS.
 * Each entry is reached by adding the current interval to the previous
 * entry; keeping the schedule const makes the accelerating blink stateless. */
static const uint16_t BLINK_TIMES[BLINK_COUNT] = {
    0u, 500u, 926u, 1290u, 1600u, 1865u, 2091u,
    2284u, 2449u, 2589u, 2709u, 2811u, 2898u, 2972u
};

static uint8_t hash8(uint32_t n) {
    return (uint8_t)((n * 2654435761u + 97u) >> 24);
}

static bool blink_pip(uint32_t age) {
    unsigned toggles = 0u;
    for (unsigned i = 1u; i < BLINK_COUNT; i++) {
        if (age < BLINK_TIMES[i]) break;
        toggles++;
    }
    return (toggles & 1u) == 0u;
}

/* Closed 32-gon circle: sine and phase-shifted sine provide x and y. */
static void draw_ring(kso_canvas_t *c, int cx, int cy, int r, uint32_t phase) {
    if (r <= 0) return;
    int px = cx + kso_sin32(phase) * r / 127;
    int py = cy + kso_sin32(phase + 8u) * r / 127;
    for (unsigned i = 1u; i <= 32u; i++) {
        uint32_t p = phase + i;
        int x = cx + kso_sin32(p) * r / 127;
        int y = cy + kso_sin32(p + 8u) * r / 127;
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
}

static void draw_u32_centered(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    kso_draw_text_centered(c, cx, y, buf + i, true);
}

static void draw_countdown(kso_canvas_t *c, uint32_t age, bool armed,
                           bool sequence) {
    unsigned remaining = COUNTDOWN_PIPS;
    if (armed) remaining = (FUSE_MS - age + 199u) / 200u;
    else if (sequence) remaining = 0u;

    for (unsigned i = 0u; i < COUNTDOWN_PIPS; i++) {
        int x = 2 + (int)i * 4;
        kso_rect(c, x, 106, 3, 6, true);
        if (i < remaining) kso_fill_rect(c, x + 1, 107, 1, 4, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    bool armed = age < FUSE_MS;
    bool sequence = age < SEQUENCE_MS;

    kso_draw_text_centered(c, 32, 2, "THERMAL", true);
    kso_round_rect(c, 3, 15, 58, 78, 4, true);
    kso_draw_text_centered(c, 32, 20, "DISK MINE", true);

    /* Panel fasteners and a pair of mounting rails. */
    kso_fill_rect(c, 6, 86, 3, 3, true);
    kso_fill_rect(c, 55, 86, 3, 3, true);
    kso_px(c, 7, 87, false);
    kso_px(c, 56, 87, false);
    kso_line(c, 17, 38, 24, 45, true);
    kso_line(c, 47, 38, 40, 45, true);

    if (armed || !sequence) {
        bool pip = armed ? blink_pip(age) : true;
        kso_blit_mask(c, 22, 46, 20, 20, MINE_SHELL, true);
        /* Anticipation: in the final 100ms of fuse, the core contracts by 1px
         * and the shell edge pixels clear — a visible "inhale" before blast. */
        bool antic = armed && age >= FUSE_MS - ANTICIPATION_MS;
        int core_r = antic ? 6 : 7;
        kso_fill_circle(c, 32, 56, core_r, true);
        if (antic) {
            /* Clear the outermost shell ring to simulate compression. */
            kso_px(c, 22, 56, false);
            kso_px(c, 41, 56, false);
            kso_px(c, 32, 46, false);
            kso_px(c, 32, 65, false);
        }
        kso_hline(c, 27, 51, 10, false);
        kso_hline(c, 27, 60, 10, false);
        kso_fill_circle(c, 32, 56, 2, pip);
    } else {
        /* The spent mounting ring and scorch marks replace the mine. */
        draw_ring(c, 32, 56, 11, 0u);
        kso_line(c, 25, 49, 38, 63, true);
        kso_line(c, 39, 49, 27, 62, true);
        kso_draw_text_centered(c, 32, 73, "SPENT", true);
    }

    kso_draw_text_centered(c, 32, 96, "FUSE", true);
    draw_countdown(c, age, armed, sequence);
    kso_draw_text_centered(c, 32, 118,
                           armed ? "ARMED" : (sequence ? "SPENT" : "READY"),
                           true);
}

static void draw_target(kso_canvas_t *c, uint32_t age, bool armed) {
    /* Reticle closure eases in: slow at first, accelerating as fuse ends. */
    int r;
    if (armed) {
        int p = (int)(age * 256u / FUSE_MS);
        r = 22 - (ease_in(p) * 10) / 256;
    } else {
        r = 18;
    }
    draw_ring(c, 32, 52, r, 0u);

    /* Four separated reticle ticks keep the center readable. */
    kso_hline(c, 32 - r - 5, 52, 4, true);
    kso_hline(c, 32 + r + 2, 52, 4, true);
    kso_vline(c, 32, 52 - r - 5, 4, true);
    kso_vline(c, 32, 52 + r + 2, 4, true);
    kso_fill_circle(c, 32, 52, 2, true);

    if (armed) {
        int fill = (int)(46u * age / FUSE_MS);
        kso_draw_text_centered(c, 32, 82, "FUSE", true);
        kso_rect(c, 8, 92, 48, 6, true);
        if (fill > 0) kso_fill_rect(c, 9, 93, fill, 4, true);
    } else {
        kso_draw_text_centered(c, 32, 82, "PRESS KEY", true);
        kso_draw_text_centered(c, 32, 92, "TO ARM", true);
    }
}

static void draw_debris(kso_canvas_t *c, uint32_t t, uint32_t seed) {
    if (t >= DEBRIS_MS + FOLLOW_THROUGH_MS) return;
    for (unsigned i = 0u; i < 10u; i++) {
        uint8_t h = hash8(seed + (uint32_t)i * 37u);
        uint8_t hs = hash8(seed + (uint32_t)i * 41u + 5u);
        uint32_t phase = (uint32_t)(h & 31u);
        uint32_t speed = 42u + (uint32_t)(hs % 24u);
        /* Ease-out on radial distance: burst fast, decelerate outward.
         * Gravity stays parabolic (t^2) for physical fall. */
        int p = t >= DEBRIS_MS ? 256 : (int)(t * 256u / DEBRIS_MS);
        int dist = (ease_out(p) * (int)speed) / 256;
        int gravity = (int)(t * t / 24000u);
        int x = 32 + kso_sin32(phase) * dist / 127;
        int y = 56 + kso_sin32(phase + 8u) * dist / 127 + gravity;
        int size = 1 + (int)(h >> 7);
        /* Follow-through: alternate debris Bayer-fades in the extra 100ms. */
        if (t >= DEBRIS_MS) {
            int opacity = 16 - (int)((t - DEBRIS_MS) * 16u / FOLLOW_THROUGH_MS);
            if ((i & 1u) != 0u || !dither_px(x, y, opacity)) continue;
        }
        kso_fill_rect(c, x, y, size, size, true);
    }
}

static void draw_smoke(kso_canvas_t *c, uint32_t t, uint32_t seed) {
    if (t >= SMOKE_MS) return;
    for (unsigned i = 0u; i < 8u; i++) {
        uint8_t h = hash8(seed + (uint32_t)i * 29u + 11u);
        uint32_t delay = (uint32_t)(h & 7u) * 60u;
        if (t <= delay) continue;
        uint32_t age = t - delay;
        int drift = 2 + (int)(age / 300u);
        int x = 32 + (int)(h & 15u) - 8
                + kso_sin32(age / 170u + (uint32_t)i * 3u) * drift / 127;
        int y = 64 + (int)((h >> 4) & 7u) - 3
                - (int)(age * 14u / 1000u);
        /* Bayer fade: smoke thins via ordered dither over its final 1000ms. */
        int opacity = 16;
        if (age > SMOKE_MS - 1000u) {
            opacity = 16 - (int)((age - (SMOKE_MS - 1000u)) * 16u / 1000u);
        }
        if (age < 1500u || (((age / 130u) + (uint32_t)i) & 1u) == 0u) {
            if (dither_px(x, y, opacity)) kso_px(c, x, y, true);
            if ((h & 0x80u) == 0u && dither_px(x + 1, y, opacity))
                kso_px(c, x + 1, y, true);
        }
    }
}

static void draw_blast(kso_canvas_t *c, uint32_t t, uint32_t seed) {
    draw_smoke(c, t, seed);

    if (t < RING_MS + FOLLOW_THROUGH_MS) {
        /* Ease-out on ring expansion: fast burst, gentle dissipate.
         * Follow-through: outer ring lingers 100ms past the main window. */
        int p = t >= RING_MS ? 256 : (int)(t * 256u / RING_MS);
        int r = 4 + (ease_out(p) * 38) / 256;
        uint32_t phase = t / 70u;
        draw_ring(c, 32, 56, r, phase);
        if (t < 450u) draw_ring(c, 32, 56, 2 + r / 2, phase + 1u);
    }

    draw_debris(c, t, seed);
    if (t < 120u) {
        int core_r = 2 + (int)((120u - t) * 6u / 120u);
        kso_fill_circle(c, 32, 56, core_r, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    bool armed = age < FUSE_MS;
    bool sequence = age < SEQUENCE_MS;
    uint32_t seed = s->last_press_ms ^ (s->left_presses * 17u)
                    ^ (s->right_presses * 31u);

    /* The detonation flash is exactly one 100 ms preview frame. */
    if (age >= FUSE_MS && age < FUSE_MS + FLASH_MS) {
        memset(c->fb, 0xFF, sizeof(c->fb));
        return;
    }

    if (armed || !sequence) draw_target(c, age, armed);
    else draw_blast(c, age - FUSE_MS - FLASH_MS, seed);

    /* Keep the fixed UI legible when the shockwave reaches the edges. */
    kso_fill_rect(c, 0, 0, 64, 25, false);
    kso_fill_rect(c, 0, 100, 64, 28, false);
    kso_draw_text_centered(c, 32, 2, "DETONATOR", true);
    kso_hline(c, 4, 12, 56, true);
    kso_draw_text_centered(c, 32, 17,
                           armed ? "ARMED" : (sequence ? "DETONATED" : "READY"),
                           true);

    kso_hline(c, 4, 100, 56, true);
    kso_draw_text_centered(c, 32, 104, "BLASTS", true);
    draw_u32_centered(c, 32, 115, s->left_presses + s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
