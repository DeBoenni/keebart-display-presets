// Animation: balanced
/*
 * PoC 54 — "Saber Duel" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps active, 2 fps after 10 s idle, sleep after 60 s.
 * Every pixel is derived from the state snapshot and now_ms; there is no
 * persistent mutable state. A press less than 300 ms old drives the clash.
 *
 * Left:  an original 16x24 cloaked duelist at lower left, a solid three-pixel
 *        blade with dithered glow, the opposing blade entering from the inner
 *        edge, and eight score pips driven by left_presses.
 * Right: the mirrored opponent at lower right, with twelve radial gravity
 *        sparks and a brief flare at the blade intersection after
 *        last_press_ms; the win tally is driven by right_presses.
 * Both:  deterministic starfield, slow sine sway, horizon, and WPM readout.
 *
 * Motion: ease-out on clash sparks (burst fast, decelerate under gravity)
 * with 100ms follow-through — outer sparks linger one frame after the core
 * flare fades. Hero = blade clash on press (anticipation: both blades pull
 * back 1px for 100ms before impact). Support = blade sway (continuous sine
 * arcs). Texture = starfield twinkle (slow sine). Spark fade uses Bayer
 * dither over the final 100ms. All durations quantized to 100ms.
 *
 * The mask and all other artwork are original geometric pixel art.
 */
#include "oled_canvas.h"

#define CLASH_MS 300u
#define CLASH_ANTIC_MS 100u
#define CLASH_FOLLOW_MS 100u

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

/* Bayer-dithered pixel test: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

typedef struct {
    int x0;
    int y0;
    int x1;
    int y1;
} blade_t;

typedef struct {
    int x;
    int y;
} point_t;

/* Original faceless, hooded duelist: 16x24, row-major MSB-first 1bpp. */
static const uint8_t DUELIST_MASK[48] = {
    0x03, 0xC0, /* ......####...... */
    0x0F, 0xF0, /* ....########.... */
    0x1F, 0xF8, /* ...##########... */
    0x3F, 0xFC, /* ..############.. */
    0x38, 0x1C, /* ..###......###.. */
    0x30, 0x0C, /* ..##........##.. */
    0x30, 0x0C, /* ..##........##.. */
    0x38, 0x1C, /* ..###......###.. */
    0x1F, 0xF8, /* ...##########... */
    0x0F, 0xF0, /* ....########.... */
    0x1F, 0xF8, /* ...##########... */
    0x3F, 0xFC, /* ..############.. */
    0x7F, 0xFE, /* .##############. */
    0x79, 0x9E, /* .####..##..####. */
    0x71, 0x8E, /* .###...##...###. */
    0x71, 0x8E, /* .###...##...###. */
    0xF1, 0x8F, /* ####...##...#### */
    0xF1, 0x8F, /* ####...##...#### */
    0xE1, 0x87, /* ###....##....### */
    0xE1, 0x87, /* ###....##....### */
    0xC1, 0x83, /* ##.....##.....## */
    0xC1, 0x83, /* ##.....##.....## */
    0x81, 0x81, /* #......##......# */
    0xFF, 0xFF  /* ################ */
};

static int abs_int(int v) {
    return v < 0 ? -v : v;
}

static int mirror_x(int x, bool mirror) {
    return mirror ? (int)KSO_WIDTH - 1 - x : x;
}

/* Format a uint32 into an 11-byte local buffer; no library or heap needed. */
static const char *u32_string(char buf[11], uint32_t v) {
    char *p = buf + 10;
    *p = '\0';
    do {
        *--p = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    return p;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    const char *text = u32_string(buf, v);
    kso_draw_text(c, x, y, text, true);
}

static void draw_u32_right(kso_canvas_t *c, int right_x, int y, uint32_t v) {
    char buf[11];
    const char *text = u32_string(buf, v);
    int width = kso_text_width(text);
    kso_draw_text(c, right_x - width + 1, y, text, true);
}

/* Hash-placed stars; sine phase controls twinkle without mutable state. */
static void starfield(kso_canvas_t *c, uint32_t now_ms, uint32_t seed) {
    for (uint32_t i = 0; i < 16u; i++) {
        uint32_t h = i * 2654435761u + 97u + seed;
        int x = (int)((h >> 24) & 63u);
        int y = 20 + (int)((h >> 16) & 63u);
        int light = kso_sin32(now_ms / 240u + i * 3u + seed);
        if (light < -80) continue;
        kso_px(c, x, y, true);
        if (light > 112) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

/* Sparse pixels along a blade edge make a monochrome glow. */
static void glow_line(kso_canvas_t *c, const blade_t *b, int offset,
                      uint32_t phase, uint32_t spacing) {
    int dx = b->x1 - b->x0;
    int dy = b->y1 - b->y0;
    int ax = abs_int(dx);
    int ay = abs_int(dy);
    int steps = ax > ay ? ax : ay;
    if (steps == 0) {
        kso_px(c, b->x0 + offset, b->y0, true);
        return;
    }
    for (int i = 0; i <= steps; i++) {
        if (((uint32_t)i + phase) % spacing != 0u) continue;
        int x = b->x0 + dx * i / steps + offset;
        int y = b->y0 + dy * i / steps;
        kso_px(c, x, y, true);
    }
}

/* A simple geometric grip and guard, deliberately not a franchise hilt. */
static void draw_hilt(kso_canvas_t *c, const blade_t *b) {
    int vx = b->x1 - b->x0;
    int vy = b->y1 - b->y0;
    int ax = abs_int(vx);
    int ay = abs_int(vy);
    int len = ax > ay ? ax : ay;
    if (len == 0) {
        kso_px(c, b->x0, b->y0, true);
        return;
    }
    int hx = b->x0 - vx * 7 / len;
    int hy = b->y0 - vy * 7 / len;
    int gx = -vy * 3 / len;
    int gy = vx * 3 / len;
    kso_line(c, b->x0, b->y0, hx, hy, true);
    kso_line(c, b->x0 + 1, b->y0, hx + 1, hy, true);
    kso_line(c, b->x0 - gx, b->y0 - gy, b->x0 + gx, b->y0 + gy, true);
}

static void draw_blade(kso_canvas_t *c, const blade_t *b, uint32_t phase) {
    glow_line(c, b, -3, phase + 1u, 4u);
    glow_line(c, b,  3, phase + 2u, 4u);
    glow_line(c, b, -2, phase, 2u);
    glow_line(c, b,  2, phase + 1u, 2u);
    for (int offset = -1; offset <= 1; offset++) {
        kso_line(c, b->x0 + offset, b->y0, b->x1 + offset, b->y1, true);
    }
    draw_hilt(c, b);
}

static void mirror_blade(blade_t *b) {
    b->x0 = mirror_x(b->x0, true);
    b->x1 = mirror_x(b->x1, true);
}

/* Integer line intersection keeps the spark origin on the crossing blades. */
static point_t blade_crossing(const blade_t *a, const blade_t *b) {
    point_t fallback = {32, 52};
    int adx = a->x0 - a->x1;
    int ady = a->y0 - a->y1;
    int bdx = b->x0 - b->x1;
    int bdy = b->y0 - b->y1;
    int den = adx * bdy - ady * bdx;
    if (den == 0) return fallback;
    int da = a->x0 * a->y1 - a->y0 * a->x1;
    int db = b->x0 * b->y1 - b->y0 * b->x1;
    int x = (da * bdx - adx * db) / den;
    int y = (da * bdy - ady * db) / den;
    if (x < 0 || x >= (int)KSO_WIDTH || y < 0 || y >= (int)KSO_HEIGHT) {
        return fallback;
    }
    point_t p = {x, y};
    return p;
}

/* Twelve deterministic radial dots, downward gravity, and a short flare.
 * Motion: sparks ease-out (fast burst, gentle dispersal) with Bayer-dithered
 * fade over the final 100ms; outer sparks follow through 100ms past the core. */
static void draw_clash(kso_canvas_t *c, const kso_state_t *s, point_t at) {
    uint32_t age = s->now_ms - s->last_press_ms;
    if (age >= CLASH_MS + CLASH_FOLLOW_MS) return;
    if (s->left_presses == 0u && s->right_presses == 0u) return;

    uint32_t seed = s->last_press_ms ^ (s->left_presses * 2654435761u) ^
                    (s->right_presses * 2246822519u);
    for (uint32_t i = 0; i < 12u; i++) {
        uint32_t h = (i + 1u) * 2654435761u + seed;
        uint32_t phase = (i * 32u / 12u + ((h >> 28) & 3u)) & 31u;
        int dx = kso_sin32(phase);
        int dy = kso_sin32(phase + 8u);
        int speed = 20 + (int)((h >> 24) % 18u);
        /* Ease-out on distance: fast burst, decelerating dispersal. */
        int p = age >= CLASH_MS ? 256 : (int)(age * 256u / CLASH_MS);
        int dist = (ease_out(p) * speed) / 256;
        int drop = (int)(age * age / 16000u);
        int x = at.x + dx * dist / 127;
        int y = at.y + dy * dist / 127 + drop;
        /* Bayer fade over the follow-through window; alternate sparks drop
         * first so the burst thins from the outside in. */
        int opacity = 16;
        if (age >= CLASH_MS) {
            opacity = 16 - (int)((age - CLASH_MS) * 16u / CLASH_FOLLOW_MS);
            if ((i & 1u) != 0u) opacity -= 4;
        }
        bool visible = age < 190u || (((age / 50u) + i) & 1u) == 0u;
        if (age >= CLASH_MS && (i & 1u) != 0u) visible = false;

        if (!visible) continue;
        if (dither_px(x, y, opacity)) kso_px(c, x, y, true);
        if (age < 120u) kso_px(c, x + 1, y, true);
    }

    if (age < 100u) {
        int radius = age < 45u ? 3 : 2;
        int ray = 8 - (int)(age / 20u);
        kso_fill_circle(c, at.x, at.y, radius, true);
        kso_line(c, at.x - ray, at.y, at.x + ray, at.y, true);
        kso_line(c, at.x, at.y - ray, at.x, at.y + ray, true);
    }
}

static void draw_duel(kso_canvas_t *c, const kso_state_t *s, bool mirror) {
    int local_sway = kso_sin32(s->now_ms / 140u) * 6 / 127;
    int local_lift = kso_sin32(s->now_ms / 160u + 7u) * 3 / 127;
    int remote_sway = kso_sin32(s->now_ms / 170u + 11u) * 5 / 127;
    int remote_lift = kso_sin32(s->now_ms / 200u + 3u) * 3 / 127;

    /* Anticipation: both blades pull back 1px during the 100ms pre-clash. */
    uint32_t age = s->now_ms - s->last_press_ms;
    int antic = (age < CLASH_ANTIC_MS && s->last_press_ms != 0u) ? 1 : 0;

    blade_t local = {22, 98 + antic, 50 + local_sway, 24 + local_lift + antic};
    blade_t remote = {60, 94 + antic, 28 + remote_sway, 22 + remote_lift + antic};
    if (mirror) {
        mirror_blade(&local);
        mirror_blade(&remote);
    }

    starfield(c, s->now_ms, mirror ? 0x9E3779B9u : 0u);
    draw_blade(c, &remote, 5u);
    draw_blade(c, &local, 0u);

    int mask_x = mirror ? 42 : 6;
    kso_blit_mask(c, mask_x, 86, 16, 24, DUELIST_MASK, true);
    kso_line(c, mirror_x(18, mirror), 99, mirror_x(22, mirror), 98, true);
    kso_line(c, mirror_x(18, mirror), 100, mirror_x(22, mirror), 99, true);

    kso_hline(c, 0, 111, 64, true);
    for (int x = 4; x < 64; x += 12) kso_vline(c, x, 113, 2, true);

    point_t crossing = blade_crossing(&local, &remote);
    draw_clash(c, s, crossing);

    kso_draw_text_centered(c, 32, 2, "SABER DUEL", true);
    kso_draw_text(c, 2, 12, "WPM", true);
    draw_u32(c, 26, 12, s->wpm);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_duel(c, s, false);
    kso_draw_text(c, 2, 118, "LEFT", true);
    uint32_t score = s->left_presses > 8u ? 8u : s->left_presses;
    for (int i = 0; i < 8; i++) {
        int x = 30 + i * 4;
        if ((uint32_t)i < score) kso_fill_rect(c, x, 118, 3, 6, true);
        else kso_rect(c, x, 118, 3, 6, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_duel(c, s, true);
    kso_draw_text(c, 2, 118, "WINS", true);
    uint32_t wins = s->right_presses > 9999u ? 9999u : s->right_presses;
    draw_u32_right(c, 63, 118, wins);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
