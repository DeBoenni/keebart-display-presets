// Animation: always
/*
 * PoC 80 — "Asteroids" (OLED 64x128, Sofle Choc Pro).
 *
 * Self-playing Asteroids, closed-form in s->now_ms. Three big rocks
 * drift and slowly rotate (8-gon outlines with hash wobble); each big
 * rock splits at a hash-derived time into two smaller, faster rocks.
 * The ship auto-rotates toward the nearest live rock (integer arg-min
 * over the 32-step sine table) and thrusts with a flickering flame.
 * Bullets fire from hash-timed buckets and travel along the ship's aim
 * at fire time. Everything wraps at the edges. No statics.
 *
 * Left:  field — border, rocks, ship with thrust flicker, bullets.
 * Right: SCORE in big digits, WAVE, ROCKS remaining, WPM, mini radar sweep.
 *
 * Inspired by physics/galaxy.py (drifting bodies in an open field) from
 * the TurtleAnimations reference repo.
 */
#include "oled_canvas.h"

#define N_BIG 3

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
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

/* Up to 3 digits, 5x7 font scaled 3x, centered at cx, leading zeros hidden. */
static void draw_big(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4];
    n[0] = (char)('0' + (v / 100u) % 10u);
    n[1] = (char)('0' + (v / 10u) % 10u);
    n[2] = (char)('0' + v % 10u);
    n[3] = '\0';
    const char *start = n;
    if (n[0] == '0') start++;
    if (start[0] == '0' && start[1] != '\0') start++;
    int w = kso_text_width(start);
    for (const char *p = start; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - start) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static uint32_t rock_h(int i) {
    return hash32(0xA57u + (uint32_t)i * 0x85EBCA6Bu);
}

static uint32_t rock_die(int i) {
    return 3000u + rock_h(i) % 5000u + (uint32_t)i * 9000u;
}

static uint32_t child_die(int i) {
    return rock_die(i) + 4000u + (rock_h(i) >> 11u) % 6000u;
}

/* child: 0 = big rock, 1..2 = split rocks. For children, t must be >= rock_die(i). */
static void rock_pos(int i, int child, uint32_t t, int *x, int *y) {
    uint32_t h = rock_h(i) ^ ((uint32_t)child * 0x27D4EB2Fu);
    if (child == 0) {
        *x = (int)((h % 64u + t / (50u + (uint32_t)i * 13u)) % 64u);
        *y = (int)(((h >> 8u) % 128u + t / (70u + (uint32_t)i * 17u)) % 128u);
    } else {
        uint32_t ti = rock_die(i);
        int px, py;
        rock_pos(i, 0, ti, &px, &py);
        uint32_t dt = t - ti;
        int dx = (int)(dt / 30u) * (1 + (int)((h >> 20u) & 1u));
        int dy = (int)(dt / 41u) * (1 + (int)((h >> 24u) & 1u));
        *x = (int)((uint32_t)(px + dx) % 64u);
        *y = (int)((uint32_t)(py + dy) % 128u);
    }
}

static int rock_alive(int i, int child, uint32_t t) {
    if (child == 0) return t < rock_die(i);
    return t >= rock_die(i) && t < child_die(i);
}

static void ship_pos(uint32_t t, int *x, int *y) {
    *x = 32 + kso_sin32(t / 90u) * 10 / 127;
    *y = 92 + kso_sin32(t / 70u + 16u) * 8 / 127;
}

/* Aim angle (0..31) toward the nearest live rock at time t; idle spin if none. */
static uint32_t aim_at(uint32_t t) {
    int sx, sy;
    ship_pos(t, &sx, &sy);
    int best_d = 0x7fffffff;
    int bdx = 1, bdy = 0;
    for (int i = 0; i < N_BIG; i++) {
        for (int ch = 0; ch < 3; ch++) {
            if (!rock_alive(i, ch, t)) continue;
            int rx, ry;
            rock_pos(i, ch, t, &rx, &ry);
            int dx = rx - sx, dy = ry - sy;
            int d = dx * dx + dy * dy;
            if (d < best_d) { best_d = d; bdx = dx; bdy = dy; }
        }
    }
    if (best_d == 0x7fffffff) return t / 50u;
    uint32_t best_a = 0;
    int best_e = 0x7fffffff;
    for (uint32_t a = 0; a < 32u; a++) {
        int e = kso_sin32(a) * bdy - kso_sin32(a + 8u) * bdx;
        if (e < 0) e = -e;
        if (e < best_e) { best_e = e; best_a = a; }
    }
    return best_a;
}

static void game_stats(uint32_t now, uint32_t *score, uint32_t *wave, uint32_t *rocks) {
    uint32_t dbig = 0, dch = 0, alive = 0;
    for (int i = 0; i < N_BIG; i++) {
        if (now >= rock_die(i)) dbig++;
        if (now >= child_die(i)) dch += 2u;
        for (int ch = 0; ch < 3; ch++) {
            if (rock_alive(i, ch, now)) alive++;
        }
    }
    *score = dbig * 100u + dch * 25u;
    *wave = 1u + (dbig > 3u ? 3u : dbig);
    *rocks = alive;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);

    /* rocks */
    for (int i = 0; i < N_BIG; i++) {
        for (int ch = 0; ch < 3; ch++) {
            if (!rock_alive(i, ch, now)) continue;
            int rx, ry;
            rock_pos(i, ch, now, &rx, &ry);
            uint32_t h = rock_h(i) ^ ((uint32_t)ch * 0x27D4EB2Fu);
            int r = ch == 0 ? 5 + (int)((h >> 5u) % 3u) : 3;
            uint32_t rot = now / (150u + (uint32_t)i * 60u + (uint32_t)ch * 30u);
            int pxx[8], pyy[8];
            for (int a = 0; a < 8; a++) {
                uint32_t ang = (uint32_t)a * 4u + rot;
                int rad = r + (int)(hash32(h ^ (uint32_t)a) % 3u) - 1;
                pxx[a] = rx + kso_sin32(ang) * rad / 127;
                pyy[a] = ry + kso_sin32(ang + 8u) * rad / 127;
            }
            for (int a = 0; a < 8; a++) {
                kso_line(c, pxx[a], pyy[a], pxx[(a + 1) & 7], pyy[(a + 1) & 7], true);
            }
        }
    }

    /* ship */
    int sx, sy;
    ship_pos(now, &sx, &sy);
    uint32_t a = aim_at(now);
    int dirx = kso_sin32(a), diry = kso_sin32(a + 8u);
    int nx = sx + dirx * 6 / 127, ny = sy + diry * 6 / 127;
    int bxp = sx - dirx * 4 / 127, byp = sy - diry * 4 / 127;
    int wx = diry * 4 / 127, wy = -dirx * 4 / 127;
    kso_line(c, nx, ny, bxp + wx, byp + wy, true);
    kso_line(c, nx, ny, bxp - wx, byp - wy, true);
    kso_line(c, bxp + wx, byp + wy, bxp - wx, byp - wy, true);
    if (((now / 120u) & 3u) != 3u) {
        kso_px(c, bxp, byp, true);
        kso_px(c, bxp - dirx * 2 / 127, byp - diry * 2 / 127, true);
    }

    /* bullets from hash-timed fire buckets */
    uint32_t bhi = now / 600u;
    uint32_t blo = bhi > 3u ? bhi - 3u : 0u;
    for (uint32_t b = blo; b <= bhi; b++) {
        uint32_t tb = b * 600u + hash32(b ^ 0xBE5u) % 400u;
        if (now < tb || now - tb >= 800u) continue;
        int sx2, sy2;
        ship_pos(tb, &sx2, &sy2);
        uint32_t a2 = aim_at(tb);
        int step = (int)((now - tb) / 18u);
        int blx = (int)((uint32_t)(sx2 + step * kso_sin32(a2) / 127) % 64u);
        int bly = (int)((uint32_t)(sy2 + step * kso_sin32(a2 + 8u) / 127) % 128u);
        kso_px(c, blx, bly, true);
        kso_px(c, blx + 1, bly, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t score, wave, rocks;
    game_stats(now, &score, &wave, &rocks);

    kso_draw_text_centered(c, 32, 4, "ASTEROIDS", true);
    kso_draw_text(c, 2, 20, "SCORE", true);
    draw_big(c, 32, 30, score);

    kso_hline(c, 4, 58, 56, true);
    kso_draw_text(c, 2, 66, "WAVE", true);
    draw_u32(c, 44, 66, wave);
    kso_draw_text(c, 2, 78, "ROCKS", true);
    draw_u32(c, 44, 78, rocks);
    kso_draw_text(c, 2, 90, "WPM", true);
    draw_u32(c, 44, 90, s->wpm);

    /* mini radar: ring, rotating sweep, one blip per live rock */
    kso_fill_circle(c, 32, 112, 14, true);
    kso_fill_circle(c, 32, 112, 13, false);
    kso_px(c, 32, 112, true);
    uint32_t a = now / 25u;
    kso_line(c, 32, 112, 32 + kso_sin32(a) * 12 / 127, 112 + kso_sin32(a + 8u) * 12 / 127, true);
    for (int i = 0; i < N_BIG; i++) {
        for (int ch = 0; ch < 3; ch++) {
            if (!rock_alive(i, ch, now)) continue;
            int rx, ry;
            rock_pos(i, ch, now, &rx, &ry);
            kso_px(c, 32 + (rx - 32) * 3 / 8, 112 + (ry - 64) / 10, true);
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
