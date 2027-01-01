// Animation: always
/*
 * PoC 305 — "Grid Snake" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the snake takes one 8 px cell every 140 ms. The step index owns the
 * game, so the same now_ms paints the same body: the hash of the step only orders
 * the four candidate moves, the rules (no fold back, no cell twice, three cells of
 * straight run at most) decide which one survives. The path lives in a 24-cell ring
 * that advances only when the step index does; a cold ring replays the last 24
 * steps from a fixed anchor, so the first frame is a full snake, not a single cell.
 *
 * Left:  dotted 8x16 lattice, body cells with an eye at the head, blinking food.
 * Right: score from the body length, wpm speed bars, level pips, SELF PLAY.
 *
 * Motion: the head eases from the previous ring cell into the new one
 *   (ease_out) with a 1 px sine arc; body cells keep their grid steps.
 *   Hero = head, support = body, texture = dotted lattice + food, which
 *   now breathes via Bayer dither instead of a binary blink. Step
 *   quantized to 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (head settles into cell). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define GRID_W 8
#define GRID_H 16
#define CELL_PX 8
#define RING 24
#define STEP_MS 100u   /* quantized to the 100 ms frame */
#define BODY_MIN 6
#define BODY_MAX 14
#define ANCHOR_X 3
#define ANCHOR_Y 12

static uint8_t ring_cell[RING];   /* packed x | y << 4, oldest to newest */
static uint8_t ring_next;         /* slot the next cell lands in */
static uint8_t snake_x, snake_y;
static uint8_t snake_dir;         /* 0 up, 1 right, 2 down, 3 left */
static uint8_t snake_run;         /* cells already taken in that direction */
static uint32_t snake_step;       /* newest simulated step index */
static bool snake_cold = true;

static const int8_t STEP_DX[4] = { 0, 1, 0, -1 };
static const int8_t STEP_DY[4] = { -1, 0, 1, 0 };

static uint32_t mix32(uint32_t v) {
    v ^= v >> 16; v *= 0x7FEB352Du;
    v ^= v >> 15; v *= 0x846CA68Bu;
    return v ^ (v >> 16);
}

/* Body length follows typing speed: six cells idle, fourteen at full tilt. */
static int body_length(const kso_state_t *s) {
    int len = BODY_MIN + (int)s->wpm / 12;
    return len > BODY_MAX ? BODY_MAX : len;
}

/* A 2x scaled font glyph, ten by fourteen pixels. */
static void glyph2x(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned)(unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
        }
    }
}

/* Two decimal digits, clamped at 99 so the readouts stay symmetric. */
static void digits2(char *out, unsigned value) {
    if (value > 99u) value = 99u;
    out[0] = (char)('0' + value / 10u);
    out[1] = (char)('0' + value % 10u);
    out[2] = '\0';
}

/* True when the cell already belongs to the last 24 steps of the path. */
static bool on_body(int x, int y) {
    uint8_t packed = (uint8_t)(x | (y << 4));
    for (unsigned i = 0; i < RING; i++) {
        if (ring_cell[i] == packed) return true;
    }
    return false;
}

/* One cell of the loop: the hash orders the candidates, the rules cut them down. */
static void sim_step(uint32_t t) {
    uint32_t h = mix32(t);
    int x = (int)snake_x, y = (int)snake_y, dir = (int)snake_dir;
    int first = (int)(h & 3u);
    int next = -1;
    for (int pass = 0; pass < 2 && next < 0; pass++) {
        for (int i = 0; i < 4 && next < 0; i++) {
            int d = (first + i) & 3;
            if (d == (dir ^ 2)) continue;                  /* never fold back */
            if (d == dir && snake_run >= 3) continue;       /* cap the straight run */
            int nx = x + (int)STEP_DX[d], ny = y + (int)STEP_DY[d];
            if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H) continue;
            if (pass == 0 && on_body(nx, ny)) continue;     /* pass two ignores the body */
            next = d;
        }
    }
    if (next < 0) next = dir ^ 2;                          /* cornered: back out */
    snake_run = (uint8_t)(next == dir ? snake_run + 1u : 1u);
    snake_dir = (uint8_t)next;
    x += (int)STEP_DX[next]; y += (int)STEP_DY[next];
    snake_x = (uint8_t)x; snake_y = (uint8_t)y;
    ring_cell[ring_next] = (uint8_t)(x | (y << 4));
    ring_next = (uint8_t)((ring_next + 1u) % RING);
}

/* Bring the ring up to `step`, replaying 24 steps from the anchor when it is cold. */
static void sim_sync(uint32_t step) {
    if (snake_cold || step < snake_step || step - snake_step > (uint32_t)RING) {
        uint32_t base = step > (uint32_t)(RING - 1) ? step - (uint32_t)(RING - 1) : 0u;
        snake_cold = false;
        snake_x = (uint8_t)ANCHOR_X; snake_y = (uint8_t)ANCHOR_Y; snake_dir = 1u;
        snake_run = 0u; ring_next = 0u;
        for (uint32_t t = base; t <= step; t++) sim_step(t);
    } else {
        for (uint32_t t = snake_step + 1u; t <= step; t++) sim_step(t);
    }
    snake_step = step;
}
static void draw_food(kso_canvas_t *c, uint32_t step) {
    uint32_t h = mix32(step / 9u + 0x51ED270Bu);
    int fx = (int)(h & 7u) * CELL_PX + 4;
    int fy = (int)((h >> 8) & 15u) * CELL_PX + 4;
    /* Bayer-dithered breathing pulse instead of a binary blink (texture) */
    int lvl = 8 + kso_sin32(step) * 8 / 127;   /* 0..16, one step = 100 ms */
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++)
            dither_px(c, fx + i, fy + j, lvl);
    dither_px(c, fx - 2, fy, lvl / 2);
    dither_px(c, fx + 2, fy, lvl / 2);
    dither_px(c, fx, fy - 2, lvl / 2);
    dither_px(c, fx, fy + 2, lvl / 2);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t step = s->now_ms / STEP_MS;
    int len = body_length(s);
    sim_sync(step);
    for (int y = 0; y < GRID_H; y++) {                       /* dotted lattice */
        for (int x = 0; x < GRID_W; x++) kso_px(c, x * CELL_PX + 7, y * CELL_PX + 7, true);
    }
    for (int k = len - 1; k >= 0; k--) {
        int slot = (int)ring_next - 1 - k;
        uint8_t cell = ring_cell[slot < 0 ? slot + RING : slot];
        int cx = (int)(cell & 15u) * CELL_PX + 1;
        int cy = (int)(cell >> 4) * CELL_PX + 1;
        if (k == 0) {
            /* head eases from the previous ring cell (ease_out) + 1 px arc */
            int fr = (int)((s->now_ms % STEP_MS) * 256u / STEP_MS);
            int e = ease_out(fr);
            uint8_t pcell = ring_cell[(ring_next + RING - 2) % RING];
            int pcx = (int)(pcell & 15u) * CELL_PX + 1;
            int pcy = (int)(pcell >> 4) * CELL_PX + 1;
            int hx = pcx + (cx - pcx) * e / 256;
            int hy = pcy + (cy - pcy) * e / 256;
            int ddx = cx - pcx, ddy = cy - pcy;
            int bump = kso_sin32((uint32_t)(fr / 16)) / 127;   /* 0..1..0 px */
            if (ddx != 0) hy += bump;
            else if (ddy != 0) hx += bump;
            kso_fill_rect(c, hx, hy, 6, 6, true);
            kso_fill_rect(c, hx + 2, hy + 2, 2, 2, false);   /* eye socket */
        } else if ((k & 1) == 0) {
            kso_fill_rect(c, cx, cy, 6, 6, true);
        } else {
            kso_rect(c, cx, cy, 6, 6, true);                 /* tail fades to outlines */
        }
    }
    draw_food(c, step);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t step = s->now_ms / STEP_MS;
    int len = body_length(s);
    char num[4];
    kso_fill_round_rect(c, 2, 2, 60, 13, 4, true);
    kso_draw_text(c, 4, 5, "SELF PLAY", false);
    kso_draw_text(c, 2, 21, "SCORE", true);
    digits2(num, (unsigned)len);
    glyph2x(c, 3, 30, num[0]);
    glyph2x(c, 13, 30, num[1]);
    for (int i = 0; i < 8; i++) {                            /* one rung per grown cell */
        kso_fill_rect(c, 34, 30 + i * 3, 16, 2, (len - BODY_MIN) > i);
    }
    kso_draw_text(c, 2, 58, "SPEED", true);
    digits2(num, (unsigned)s->wpm);
    kso_draw_text(c, 44, 58, num, true);
    for (int i = 0; i < 8; i++) {
        int h = 3 + (int)s->wpm / 8 + (int)(mix32(step * 5u + (uint32_t)i * 17u) & 7u);
        if (h < 3) h = 3;
        if (h > 22) h = 22;
        kso_fill_rect(c, 4 + i * 7, 96 - h, 5, h, true);
    }
    kso_hline(c, 2, 97, 60, true);
    int level = 1 + len / 3;
    kso_draw_text(c, 2, 104, "LEVEL", true);
    num[0] = (char)('0' + level); num[1] = 0;
    kso_draw_text(c, 38, 104, num, true);
    for (int i = 0; i < 5; i++) kso_fill_rect(c, 3 + i * 8, 116, 5, 5, i < level);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
