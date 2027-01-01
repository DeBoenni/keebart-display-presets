// Animation: always
/*
 * PoC 52 — "Doom Fire" (OLED 64x128, Sofle Choc Pro).
 *
 * Classic doom-fire heat spread: a 32x48 grid of heat cells (2x2 px each)
 * fills the lower 96 px of the display; the top 32 px are the header.
 * Always-on: the grid only ever advances from now_ms — at most 4 passes of
 * 100 ms per render — and a back-jump or a gap over 2 s reseeds the grid
 * from a now_ms hash, so the same now_ms always renders the same frame.
 *
 * Each pass, every cell becomes the average of the three cells below it
 * minus a small hash decay; the bottom row is a live ember line whose
 * temperature is stoked by wpm, so fast typing feeds visibly taller flames.
 * Cells above 14 heat render solid; 9..14 melt into a Bayer-dithered edge.
 *
 * Left:  "FIRE" title + layer name above the firebox.
 * Right: "WPM" + big 2x digits whose value feeds the flame height.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the press flare stokes the ember line with an ease_out decay
 *     (fast attack, gentle 700ms tail); press sparks rise on ease_out.
 *   Layers: HERO = the flame body + press flare; SUPPORT = three press
 *     sparks that leave the flame 100ms apart (stagger) and Bayer-fade as
 *     they rise — the follow-through trailing the flare; TEXTURE = the
 *     Bayer-dithered flame edge (pre-existing, kept).
 *   Timing: simulation step quantized 33->100ms (one pass per frame at
 *     10fps), catch-up cap 400ms, reseed gap 2000ms, flare 700ms, spark
 *     life 600ms — all multiples of 100ms.
 */
#include "oled_canvas.h"

#define FIRE_COLS 32
#define FIRE_ROWS 48
#define FIRE_STEP_MS 100u     /* one propagation pass per 100 ms of now_ms */
#define FIRE_MAX_PASSES 4u     /* catch-up cap per render (400 ms) */
#define FIRE_RESEED_MS 2000u   /* bigger gap (or any back-jump) => reseed */
#define FIRE_TOP_PX 32         /* firebox starts right below the header */
#define FIRE_SOLID 14          /* heat above this is always lit */

/* Writable statics: 1536 + 4 bytes — the entire simulation state. */
static uint8_t fire_heat[FIRE_ROWS][FIRE_COLS];
static uint32_t fire_last_step; /* now_ms of the newest simulated step */

/* 4x4 Bayer matrix for the soft dithered flame edge. */
static const uint8_t FIRE_BAYER[16] = {
    0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5
};

/* Ordered-dither test: pixel (x,y) lights when its threshold < level (0..16). */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return FIRE_BAYER[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

/* Deterministic integer hash. */
static uint32_t fire_hash(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t n = a * 2654435761u + b * 40503u + c * 9747u + 0x9e3779b9u;
    n ^= n >> 15; n *= 2246822519u;
    n ^= n >> 13; n *= 3266489917u;
    n ^= n >> 16;
    return n;
}

/* Press flare: recent keypresses stoke the ember line with an ease_out
 * decay (fast attack, gentle 700ms tail). */
static uint32_t fire_stoke(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 0u;
    uint32_t idle = s->now_ms - s->last_press_ms;
    if (idle >= 700u) return 0u;
    int p = (int)(idle * 256u / 700u);
    return (uint32_t)(10 * (256 - ease_out(p)) / 256);   /* 10 -> 0 eased */
}

/* Live ember temperature of column x: 30 + flare + 0..(19 + wpm/4). */
static uint32_t fire_ig(const kso_state_t *s, int x, uint32_t tk) {
    return 30u + fire_stoke(s)
         + fire_hash((uint32_t)x, tk, 0x5bu) % (20u + (uint32_t)s->wpm / 4u);
}

/* One propagation pass: refresh the embers, then heat rises one row. */
static void fire_pass(const kso_state_t *s, uint32_t tk, uint32_t step) {
    for (int x = 0; x < FIRE_COLS; x++)
        fire_heat[FIRE_ROWS - 1][x] = (uint8_t)fire_ig(s, x, tk);
    for (int y = 0; y < FIRE_ROWS - 1; y++) {
        for (int x = 0; x < FIRE_COLS; x++) {
            int xl = x > 0 ? x - 1 : 0;
            int xr = x < FIRE_COLS - 1 ? x + 1 : FIRE_COLS - 1;
            uint32_t avg = ((uint32_t)fire_heat[y + 1][xl] +
                            (uint32_t)fire_heat[y + 1][x] +
                            (uint32_t)fire_heat[y + 1][xr]) / 3u;
            uint32_t decay = 1u + fire_hash((uint32_t)x, (uint32_t)y, step) % 2u;
            fire_heat[y][x] = avg > decay ? (uint8_t)(avg - decay) : 0u;
        }
    }
}

/* Rebuild a plausible fire from now_ms alone (first frame, back-jump, or a
 * 2 s+ gap): steady-state ramp + hash flicker + a slow traveling swell. */
static void fire_reseed(const kso_state_t *s, uint32_t now_ms) {
    uint32_t tk = now_ms / 100u;
    uint32_t tick = now_ms / FIRE_STEP_MS;
    uint8_t ig[FIRE_COLS];
    int wide[FIRE_COLS];
    for (int x = 0; x < FIRE_COLS; x++) ig[x] = (uint8_t)fire_ig(s, x, tk);
    for (int x = 0; x < FIRE_COLS; x++) {
        int sum = 0, n = 0;
        for (int d = -2; d <= 2; d++) {
            if (x + d >= 0 && x + d < FIRE_COLS) { sum += ig[x + d]; n++; }
        }
        wide[x] = sum / n + (kso_sin32(now_ms / 100u + (uint32_t)x * 3u) * 4) / 127;
    }
    for (int y = 0; y < FIRE_ROWS - 1; y++) {
        int rise = (FIRE_ROWS - 1 - y) * 11 / 5; /* ~2.2 heat lost per row */
        for (int x = 0; x < FIRE_COLS; x++) {
            int v = wide[x] - rise +
                    (int)(fire_hash((uint32_t)x * 7u, (uint32_t)y * 13u, tick) % 7u) - 3;
            fire_heat[y][x] = v > 0 ? (uint8_t)v : 0u;
        }
    }
    for (int x = 0; x < FIRE_COLS; x++) fire_heat[FIRE_ROWS - 1][x] = ig[x];
    fire_last_step = now_ms;
}

/* Time-step the simulation from the last step up to now_ms. */
static void fire_sim(const kso_state_t *s, uint32_t now_ms) {
    uint32_t delta = now_ms - fire_last_step; /* a back-jump wraps huge */
    if (delta > FIRE_RESEED_MS) { fire_reseed(s, now_ms); return; }
    uint32_t passes = delta / FIRE_STEP_MS;
    if (passes > FIRE_MAX_PASSES) passes = FIRE_MAX_PASSES;
    for (uint32_t i = 0; i < passes; i++) {
        fire_last_step += FIRE_STEP_MS;
        fire_pass(s, now_ms / 100u, fire_last_step / FIRE_STEP_MS);
    }
}

/* Stamp the heat grid as 2x2 px cells: solid core, Bayer-dithered edge. */
static void fire_draw(kso_canvas_t *c) {
    for (int cy = 0; cy < FIRE_ROWS; cy++) {
        for (int cx = 0; cx < FIRE_COLS; cx++) {
            int h = fire_heat[cy][cx];
            if (h < 9) continue; /* 8 and below can never pass the dither */
            int px = cx * 2, py = FIRE_TOP_PX + cy * 2;
            for (int dy = 0; dy < 2; dy++) {
                for (int dx = 0; dx < 2; dx++) {
                    int b = FIRE_BAYER[((py + dy) & 3) * 4 + ((px + dx) & 3)];
                    if (h > FIRE_SOLID || (h - 8) * 2 > b)
                        kso_px(c, px + dx, py + dy, true);
                }
            }
        }
    }
}

/* Press sparks (SUPPORT): three sparks leave the upper firebox 100ms apart
 * after a keypress, rise on an ease_out curve with a sine wobble and
 * Bayer-fade out — the follow-through that trails the flare. Pure function
 * of now_ms, no extra state. */
static void fire_sparks(kso_canvas_t *c, const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return;
    uint32_t since = s->now_ms - s->last_press_ms;
    for (int i = 0; i < 3; i++) {
        uint32_t t0 = (uint32_t)i * 100u;                 /* 100ms stagger */
        if (since < t0 || since >= t0 + 600u) continue;
        uint32_t local = since - t0;
        int p = (int)(local * 256u / 600u);
        int e = ease_out(p);
        int x = 20 + i * 12 + kso_sin32(local / 100u + (uint32_t)i * 7u) * 3 / 127;
        int y = FIRE_TOP_PX + 40 - 24 * e / 256;
        int level = 16 - (int)(local * 16u / 600u);
        if (bayer_on(x, y, level)) kso_px(c, x, y, true);
    }
}

/* 2x-scaled 5x7 digits for the right-half WPM readout. */
static void fire_big_num(kso_canvas_t *c, int x, int y, const char *digits) {
    for (; *digits; digits++, x += 12) {
        unsigned char u = (unsigned char)*digits;
        if (u < '0' || u > '9') continue;
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (cols[col] & (1u << row))
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 3, "FIRE", true);
    const char *ln = s->layer_name[0] != '\0' ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 1, 62, 14, ln, s->now_ms, true);
    kso_hline(c, 0, 30, 64, true); /* firebox rim */
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 3, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    fire_big_num(c, 15, 13, n); /* 3 x (10 px digit + 2 px gap), centered */
    kso_hline(c, 0, 30, 64, true); /* firebox rim */
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    fire_sim(s, s->now_ms);
    fire_draw(c);
    fire_sparks(c, s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
