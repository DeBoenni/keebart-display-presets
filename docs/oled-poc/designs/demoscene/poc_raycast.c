// Animation: balanced
/*
 * PoC 222 — "Raycast Corridor" (OLED 64x128, Sofle Choc Pro).
 *
 * Wolfenstein-style raycaster: 64 wall columns cast by DDA over a 16x16
 * torus map, Bayer-dither shading on y-side walls and on far walls,
 * horizon line, dithered floor. A tiny sim (position + heading, fixed
 * point) advances only when now_ms is strictly greater than the stored
 * last-seen timestamp (wrap-safe). wpm is forward speed; the L/R press
 * imbalance steers, with a kick while a press is recent (< 1.5 s).
 *
 * Left:  first-person corridor view (64 raycast columns + horizon).
 * Right: 16x16 mini-map with player dot and heading ray, heading in
 *        degrees, steer hint, WPM readout, speed bar.
 *
 * Motion: the sim is physics-based; the craft is in how forces ease.
 * Steering kick decays on an ease-out curve over 1500ms (kmo_ease_out)
 * instead of cutting out. Organic arc: a head-bob (±2px sine tied to the
 * distance travelled) rocks the horizon and wall slices as the player
 * moves. Follow-through: the map drags Bayer-dithered ghosts one frame
 * behind — the heading ray (kmo_line_d level 8) and the player dot
 * (kmo_dither_px level 6). Texture: wall shading
 * uses the 4x4 Bayer matrix (y-side level 10, far walls level 6) instead
 * of ad-hoc checker parity. All UI timings are multiples of 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* 16x16 torus map, bit x set = wall. */
static const uint16_t MAP[16] = {
    0xFFFF,  /* 1111111111111111 */
    0x8001,  /* 1000000000000001 */
    0x8C61,  /* 1000110001100001 */
    0x8811,  /* 1000100000010001 */
    0x89D1,  /* 1000100111010001 */
    0x8811,  /* 1000100000010001 */
    0x8011,  /* 1000000000010001 */
    0x9E11,  /* 1001111000010001 */
    0x8101,  /* 1000000100000001 */
    0xB1F1,  /* 1011000111110001 */
    0x8101,  /* 1000000100000001 */
    0x8811,  /* 1000100000010001 */
    0x8BD1,  /* 1000101111010001 */
    0x8801,  /* 1000100000000001 */
    0x8001,  /* 1000000000000001 */
    0xFFFF,  /* 1111111111111111 */
};

/* sim state: pos in 1/1024 cells, ang in 1/32768 turn */
static uint8_t rc_init;
static int32_t rc_x, rc_y, rc_ang, rc_ang_prev;
static int32_t rc_px, rc_py;   /* previous player position (follow-through) */
static uint32_t rc_last;

static int32_t steer_of(const kso_state_t *s, uint32_t now, int *recent) {
    int32_t delta = (int32_t)s->left_presses - (int32_t)s->right_presses;
    if (delta > 100) delta = 100;
    if (delta < -100) delta = -100;
    *recent = (s->last_press_ms != 0u) && (now - s->last_press_ms < 1500u);
    return delta;
}

static void rc_advance(const kso_state_t *s) {
    uint32_t now = s->now_ms;
    if (!rc_init) {
        rc_init = 1u;
        rc_x = 8 * 1024 + 512;
        rc_y = 8 * 1024 + 512;
        rc_ang = 0;
        rc_ang_prev = 0;
        rc_px = rc_x;
        rc_py = rc_y;
        rc_last = 0u;
    }
    if (now <= rc_last) { rc_last = now; return; }   /* wrap-safe skip */
    uint32_t dt = now - rc_last;
    rc_ang_prev = rc_ang;                            /* one frame behind */
    rc_px = rc_x;
    rc_py = rc_y;
    rc_last = now;

    int recent;
    int32_t delta = steer_of(s, now, &recent);
    int32_t omega = delta;                            /* sub-turn per ms */
    if (recent) {
        /* Eased steering kick: full on the press, decaying over 1500ms
         * on an ease-out curve instead of cutting out. */
        uint32_t since = now - s->last_press_ms;
        int32_t kick = 12 - (int32_t)kmo_ease_out(since, 1500u) * 12 / 1000;
        omega += (delta >= 0) ? kick : -kick;
    }
    int32_t v = (int32_t)s->wpm * 1024 / 12000;        /* 1/1024 cell per ms */

    uint32_t guard = 0u;
    while (dt > 0u && guard < 30000u) {
        uint32_t step = dt > 8u ? 8u : dt;
        rc_ang += omega * (int32_t)step;
        uint32_t ph = ((uint32_t)rc_ang >> 10) & 31u;
        int dx = (kso_sin32(ph + 8u) * 1024) / 127;
        int dy = (kso_sin32(ph) * 1024) / 127;
        rc_x += dx * v * (int32_t)step / 1024;
        rc_y += dy * v * (int32_t)step / 1024;
        rc_x = ((rc_x % 16384) + 16384) % 16384;       /* torus wrap */
        rc_y = ((rc_y % 16384) + 16384) % 16384;
        dt -= step;
        guard++;
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void render_view(kso_canvas_t *c, const kso_state_t *s) {
    (void)s;
    int px = rc_x, py = rc_y;                          /* 1/1024 cells */
    uint32_t ph = ((uint32_t)rc_ang >> 10) & 31u;
    int dirx = (kso_sin32(ph + 8u) * 1024) / 127;       /* cos, 1/1024 */
    int diry = (kso_sin32(ph) * 1024) / 127;           /* sin */
    int plx = (-diry * 66) / 100;                      /* camera plane 0.66 */
    int ply = (dirx * 66) / 100;
    /* Organic arc: head-bob tied to distance travelled (±2px). */
    int bob = kso_sin32(((uint32_t)(rc_x + rc_y) >> 6) & 31u) * 2 / 127;

    kso_hline(c, 0, 63 + bob, 64, true);               /* horizon */
    for (int y = 64 + bob; y < 128; y++) {             /* dithered floor */
        for (int x = 0; x < 64; x++) {
            if (((x + y) & 7) == 0) kso_px(c, x, y, true);
        }
    }

    for (int x = 0; x < 64; x++) {
        int cam = x * 32 - 1024;
        int rdx = dirx + (plx * cam) / 1024;
        int rdy = diry + (ply * cam) / 1024;
        int mapX = px >> 10;
        int mapY = py >> 10;
        int stepX = rdx < 0 ? -1 : 1;
        int stepY = rdy < 0 ? -1 : 1;
        int adx = rdx < 0 ? -rdx : rdx;
        int ady = rdy < 0 ? -rdy : rdy;
        int ddx256 = adx == 0 ? 0x20000000 : 262144 / adx;  /* 1/256 t per cell */
        int ddy256 = ady == 0 ? 0x20000000 : 262144 / ady;
        int numx = mapX * 1024 - px + 512 - stepX * 512;
        int numy = mapY * 1024 - py + 512 - stepY * 512;
        int sdx = adx == 0 ? 0x20000000 : numx * 256 / adx;
        int sdy = ady == 0 ? 0x20000000 : numy * 256 / ady;
        int side = 0;
        for (int it = 0; it < 24; it++) {
            if (sdx < sdy) { sdx += ddx256; mapX += stepX; side = 0; }
            else           { sdy += ddy256; mapY += stepY; side = 1; }
            int wx = ((mapX % 16) + 16) % 16;
            int wy = ((mapY % 16) + 16) % 16;
            if ((MAP[wy] >> wx) & 1) break;
        }
        int rdc = side == 0 ? rdx : rdy;
        int perp256 = (side == 0 ? (sdx - ddx256) : (sdy - ddy256)) * rdc / 1024;
        if (perp256 < 4) perp256 = 4;
        if (perp256 > 16384) perp256 = 16384;
        int lh = (128 * 256) / perp256;                /* wall slice height */
        if (lh > 512) lh = 512;
        int y0 = 64 + bob - lh / 2;
        int y1 = 64 + bob + lh / 2;
        /* Texture: Bayer-dither shading — y-side walls level 10, far
         * walls fade to level 6. */
        int level = 16;
        if (side == 1) level = 10;
        if (perp256 > 2048 && level > 6) level = 6;
        for (int y = y0; y < y1; y++) {
            if (y < 0 || y >= 128) continue;
            if (level >= 16) kso_px(c, x, y, true);
            else kmo_dither_px(c, x, y, level);
        }
    }
}

static void render_map(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int recent;
    int32_t delta = steer_of(s, now, &recent);

    kso_draw_text(c, 2, 2, "MAP", true);
    kso_rect(c, 2, 10, 34, 34, true);
    for (int my = 0; my < 16; my++) {
        for (int mx = 0; mx < 16; mx++) {
            if ((MAP[my] >> mx) & 1) {
                kso_fill_rect(c, 4 + mx * 2, 12 + my * 2, 2, 2, true);
            }
        }
    }
    int pxx = 4 + rc_x / 512;
    int pyy = 12 + rc_y / 512;
    /* Follow-through: dithered ghost of the previous player position. */
    kmo_dither_px(c, 4 + rc_px / 512, 12 + rc_py / 512, 6);
    uint32_t ph = ((uint32_t)rc_ang >> 10) & 31u;
    int dx = kso_sin32(ph + 8u);
    int dy = kso_sin32(ph);
    /* Follow-through: dithered ghost heading ray one frame behind. */
    uint32_t phl = ((uint32_t)rc_ang_prev >> 10) & 31u;
    kmo_line_d(c, pxx, pyy, pxx + kso_sin32(phl + 8u) * 5 / 127,
               pyy + kso_sin32(phl) * 5 / 127, 8);
    kso_line(c, pxx, pyy, pxx + dx * 5 / 127, pyy + dy * 5 / 127, true);
    kso_fill_circle(c, pxx, pyy, 1, true);

    int deg = (int)((((uint32_t)rc_ang) & 32767u) * 360u >> 15);
    kso_draw_text(c, 40, 12, "HDG", true);
    char db[4] = {
        (char)('0' + (deg / 100) % 10),
        (char)('0' + (deg / 10) % 10),
        (char)('0' + deg % 10),
        '\0'
    };
    kso_draw_text(c, 40, 20, db, true);

    const char *st = "GO";
    if (delta > 2) st = "LEFT";
    else if (delta < -2) st = "RIGHT";
    kso_draw_text(c, 40, 32, st, true);
    if (recent) {
        /* Eased Bayer pulse (400 ms cycle) instead of a binary blink. */
        uint32_t bp = now % 400u;
        int level = bp < 200u ? (int)(bp * 16u / 200u)
                              : (int)((400u - bp) * 16u / 200u);
        for (int dy = -3; dy <= 3; dy++)
            for (int dx = -3; dx <= 3; dx++)
                if (dx * dx + dy * dy <= 9) kmo_plot(c, 58 + dx, 36 + dy, level);
        kso_draw_text(c, 40, 44, "STEER", true);
    }

    kso_draw_text(c, 2, 50, "WPM", true);
    char wb[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    int wx = 20;
    for (const char *p = wb; *p; p++, wx += 12) big_char(c, wx, 58, *p, 2, true);

    kso_draw_text(c, 2, 84, "SPD", true);
    kso_rect(c, 2, 94, 60, 9, true);
    int fw = (int)s->wpm * 58 / 255;
    if (fw > 0) kso_fill_rect(c, 3, 95, fw, 7, true);

    kso_draw_text(c, 2, 118, "RAYCAST", true);
    draw_u32(c, 44, 118, s->left_presses + s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    rc_advance(s);
    if (s->is_left) render_view(c, s);
    else render_map(c, s);
}
