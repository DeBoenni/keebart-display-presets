// Animation: balanced
/*
 * PoC 6 — "Rain shower + digital rain" (OLED 64x128, Sofle Choc Pro).
 *
 * Ambient weather scene, fully deterministic from now_ms. Balanced mode:
 * ~10 fps while active, throttles to 2 fps when idle, sleeps after 60 s —
 * right for an ambient scene that also carries occasional lightning.
 *
 * Left:  puffy cloud + rain streaks with ground splashes + "RAIN" label.
 *        About one 1.6 s slot in eight carries a choreographed lightning
 *        strike: 100 ms charge (anticipation), double strobe, then a
 *        300 ms afterglow bolt (follow-through). Rain speed and wind slant
 *        follow wpm.
 * Right: matrix-style digital rain — 8 glyph columns with bright heads and
 *        Bayer-faded trails falling at per-column speeds (typing speeds
 *        them up), plus a "MATRIX" chip at the bottom.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_in for the afterglow bolt's reveal (strike traveling
 *   down), ease_out for the afterglow fade and the lead-head crossfade,
 *   ease_in_out for splash spread. Rain fall and matrix scroll stay linear
 *   (continuous loops per spec). Every duration is a multiple of 100 ms;
 *   motion is computed per frame from now_ms.
 *   Layers: HERO (left) = the lightning strike on its 1600 ms slot
 *   (anticipation charge 100 ms -> strobe 100 ms -> gap 100 ms -> strobe
 *   100 ms -> afterglow 300 ms with eased reveal and Bayer fade). HERO
 *   (right) = the rotating lead column's head (full bright, 200 ms ease_out
 *   crossfade every 4000 ms); other heads are dimmed. SUPPORT = rain
 *   streaks and matrix columns, staggered 100 ms (capped 500 ms), with
 *   1 px sine arc sway. TEXTURE = Bayer-faded splashes, trail glyphs and
 *   gather pixels. Anticipation: gather pixel 1 frame before each matrix
 *   head enters. Follow-through: splashes fade 100-200 ms after each drop
 *   lands / head exits. One wow moment per strike slot.
 */
#include "oled_canvas.h"

#define RAIN_DROPS 22
#define MX_COLS 8
#define MX_ROWS 16   /* 128 px / 8 px glyph cells */
#define MX_TRAIL 5

/* --- Motion language (MOTION_SPEC.md): fixed-point easing on kso_sin32 --- */
/* t in [0,256] maps to an eased value in [0,256]. */
static int ease_out(int t) {                 /* decelerate into rest */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {                  /* accelerate away (gravity) */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {              /* symmetric swell / settle */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256 - 8;          /* -8..8: rising half sine */
    return ((kso_sin32((uint32_t)(phase & 31)) + 127) * 128) / 127;
}

/* 4x4 Bayer threshold for 1-bit fades: a pixel is on when its threshold is
   below `level` (0..16), so level simulates opacity. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, true);
}

/* Bresenham line plotted through the Bayer dither at `level`. */
static void dline(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dpx(c, x0, y0, level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Glyph drawn through the Bayer dither at `level` (0..16). */
static void draw_char_d(kso_canvas_t *c, int x, int y, char ch, int level) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) dpx(c, x + col, y + row, level);
        }
    }
}

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
}

static uint8_t seed8(int i, uint32_t salt) {
    return (uint8_t)(hash32((uint32_t)i * 2654435761u + salt) >> 24);
}

/* Lightning schedule: ~1 slot in 8 of 1600 ms gets a strike, choreographed
   in 100 ms frames — 0..100 charge (anticipation), 100..200 strobe 1,
   200..300 gap, 300..400 strobe 2, 400..700 afterglow (follow-through).
   Returns 0 = calm, 1 = charge, 2/4 = strobe, 3 = gap, 5 = afterglow. */
static int flash_phase(uint32_t now_ms) {
    uint32_t slot = now_ms / 1600u;
    uint32_t h = hash32(slot ^ 0x9e3779b9u);
    if ((h & 7u) != 3u) return 0;
    uint32_t t = now_ms % 1600u;
    if (t < 100u) return 1;
    if (t < 200u) return 2;
    if (t < 300u) return 3;
    if (t < 400u) return 4;
    if (t < 700u) return 5;
    return 0;
}

/* Puffy cloud centered at (cx, cy). */
static void cloud(kso_canvas_t *c, int cx, int cy) {
    kso_fill_circle(c, cx - 10, cy + 3, 7, true);
    kso_fill_circle(c, cx, cy, 9, true);
    kso_fill_circle(c, cx + 10, cy + 3, 7, true);
    kso_fill_rect(c, cx - 15, cy + 2, 30, 7, true);
}

/* Same silhouette as cloud(), plotted through the Bayer dither — used for
   the 100 ms charge (anticipation) before a strike. */
static void cloud_d(kso_canvas_t *c, int cx, int cy, int level) {
    for (int dy = -9; dy <= 10; dy++) {
        for (int dx = -17; dx <= 17; dx++) {
            bool in = (dx + 10) * (dx + 10) + (dy - 3) * (dy - 3) <= 49 ||
                      dx * dx + dy * dy <= 81 ||
                      (dx - 10) * (dx - 10) + (dy - 3) * (dy - 3) <= 49 ||
                      (dy >= 2 && dy <= 8 && dx >= -15 && dx <= 14);
            if (in) dpx(c, cx + dx, cy + dy, level);
        }
    }
}

/* Jagged 5-segment bolt from the cloud to the ground, hashed per slot.
   `reveal` (0..256) draws the strike progressively top-down; `level` is
   the Bayer dither level. */
static void bolt(kso_canvas_t *c, uint32_t seed, int level, int reveal) {
    int px = 24 + (int)(seed % 17u);
    int py = 27;
    int x1 = px + (int)((seed >> 5) % 13u) - 6;
    for (int i = 1; i <= 5; i++) {
        if (i * 256 / 5 > reveal) break;
        int ny = 27 + (110 - 27) * i / 5;
        int nx = (i == 5) ? x1
                          : px + ((int)(hash32(seed + (uint32_t)i * 31u) % 13u) - 6);
        dline(c, px, py, nx, ny, level);
        px = nx;
        py = ny;
    }
}

/* Rain streaks falling through y0..y1 with splashes on the ground line y1.
   Speed (px per 100 ms frame) and slant (wind) grow with wpm; drops are
   staggered 100 ms (capped 500 ms) and sway 1 px on a 400 ms sine arc.
   Splashes Bayer-fade over their last frames (follow-through). */
static void rain_streaks(kso_canvas_t *c, const kso_state_t *s,
                         int y0, int y1, int count) {
    int span = y1 - y0;
    if (span <= 4) return;
    int wind = (int)s->wpm / 24;
    for (int i = 0; i < count; i++) {
        uint8_t sd = seed8(i, 97u);
        int v = 10 + (int)(sd % 4u) * 4 + (int)(s->wpm / 10u);
        uint32_t t = s->now_ms - (uint32_t)(i % 5) * 100u;
        uint32_t ph = ((t / 100u) * (uint32_t)v + (uint32_t)sd * 61u) %
                      (uint32_t)span;
        int x0 = (int)(sd % 64u) +
                 kso_sin32(t / 400u + (uint32_t)i * 7u) / 127;   /* arc */
        if (ph >= (uint32_t)(span - 4)) {
            /* splash: 3 px dash on the ground line, fading out */
            int sx = x0 + wind;
            int level = (int)((span - 1u - ph) * 4u) + 4;
            dpx(c, sx, y1, level);
            dpx(c, sx - 1, y1, level);
            dpx(c, sx + 1, y1, level);
        } else {
            int y = y0 + (int)ph;
            kso_line(c, x0, y, x0 + wind, y + 3, true);
        }
    }
}

/* Head dither level: the lead column is the single hero (16), the others
   are dimmed (12); the handoff crossfades with ease_out over 200 ms. */
static int head_level(int col, int lead, int prev_lead, uint32_t lt) {
    int cur = col == lead ? 16 : 12;
    if (lt >= 200u || lead == prev_lead) return cur;
    int old = col == prev_lead ? 16 : 12;
    return old + (cur - old) * ease_out((int)(lt * 256u / 200u)) / 256;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int ph = flash_phase(now);
    kso_draw_text_centered(c, 32, 2, "RAIN", true);
    if (ph == 1) {
        /* ANTICIPATION: 100 ms charge — the cloud dims through the Bayer
           dither and a gather spark lights at the bolt origin */
        cloud_d(c, 32, 20, 10);
        uint32_t fseed = hash32((now / 1600u) ^ 0x9e3779b9u);
        dpx(c, 24 + (int)(fseed % 17u), 27, 8);
    } else {
        cloud(c, 32, 20);
    }
    rain_streaks(c, s, 34, 116, RAIN_DROPS);
    kso_hline(c, 0, 118, 64, true);
    if (ph == 2 || ph == 4) {
        /* strobe: full-screen flash, 100 ms each with a 100 ms gap */
        kso_fill_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    } else if (ph == 5) {
        /* FOLLOW-THROUGH: 300 ms afterglow — the bolt reveals top-down with
           ease_in (200 ms), then Bayer-fades with ease_out (100 ms) */
        uint32_t t = now % 1600u;
        uint32_t fseed = hash32((now / 1600u) ^ 0x51f15edu);
        if (t < 600u) {
            int p = (int)((t - 400u) * 256u / 200u);
            bolt(c, fseed, 12, ease_in(p));
        } else {
            int p = (int)((t - 600u) * 256u / 100u);
            bolt(c, fseed, 12 - ease_out(p) * 12 / 256, 256);
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    static const char HEAD[8] = {'@', '%', '#', '*', 'M', '0', 'W', 'X'};
    static const char DIM[4]  = {'.', ':', '\'', '|'};
    uint32_t now = s->now_ms;
    int lead = (int)((now / 4000u) % 8u);
    int prev_lead = (int)(((now / 4000u) + 7u) % 8u);
    uint32_t lt = now % 4000u;
    for (int col = 0; col < MX_COLS; col++) {
        uint8_t sd = seed8(100 + col, 555u);
        int step = 100 + (int)(sd % 5u) * 100 - (int)(s->wpm / 40u) * 100;
        if (step < 100) step = 100;                 /* typing speeds the rain */
        uint32_t t = now - (uint32_t)(col % 5) * 100u;   /* 100 ms stagger */
        uint32_t n = (t / (uint32_t)step) % (uint32_t)(MX_ROWS + MX_TRAIL + 2);
        int cell = (int)n + (int)(sd % 3u) - MX_TRAIL;
        int x = col * 8 + 1;
        /* ANTICIPATION: gather pixel 1 frame before the head enters */
        if (cell == -1) dpx(c, x, 0, 8);
        if (cell >= 0 && cell < MX_ROWS) {
            draw_char_d(c, x, cell * 8, HEAD[(sd + (unsigned)n) & 7u],
                        head_level(col, lead, prev_lead, lt));
        }
        /* FOLLOW-THROUGH: splash spreads (ease_in_out) and Bayer-fades for
           200 ms after the head wraps past the bottom */
        if (n <= 1u) {
            int since = (int)n + 1;
            int level = since == 1 ? 10 : 5;
            int spread = 1 + ease_in_out(since * 128) * 2 / 256;
            dpx(c, x - spread, 126, level);
            dpx(c, x + spread, 126, level);
        }
        /* trail behind (above) the head, Bayer-faded by distance */
        for (int tr = 1; tr <= MX_TRAIL; tr++) {
            int tc = cell - tr;
            if (tc < 0 || tc >= MX_ROWS) continue;
            draw_char_d(c, x, tc * 8, DIM[(sd + (unsigned)tr) & 3u], 16 - 3 * tr);
        }
    }
    /* bottom label chip, knocked out of the rain (anchor) */
    kso_fill_rect(c, 14, 117, 36, 10, false);
    kso_draw_text_centered(c, 32, 118, "MATRIX", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
