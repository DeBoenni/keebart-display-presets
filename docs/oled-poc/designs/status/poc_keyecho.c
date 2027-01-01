// Animation: balanced
/*
 * PoC 49 — "Key Echo Stack" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. A bounded static ring remembers the last ECHO_MAX keys:
 * every new press drops a tile that hangs for 100 ms (anticipation), then
 * falls from above its slot on an ease-in (gravity) over 400 ms, while an
 * incoming tile loops down the chute on an arc while typing is recent. The
 * sim only advances when now_ms moves forward (wrap-safe), so the same
 * timestamp renders the identical frame.
 *
 * Left:  drop chute with the stacked key tiles, a looping incoming tile while
 *        the last key is recent, landing plate, ECHO title.
 * Right: big stack-depth number, WPM lane (sine wave whose amplitude follows
 *        wpm, plus a marker), last key, layer pill, L/R press split.
 *
 * Motion: ease-in for the fall (accelerate like gravity), ease-out for every
 *         entrance; linear only inside the continuous chute loop and WPM
 *         sine (loops, per spec).
 *         Hero:    the falling tile — 100 ms anticipation hang 1 px high,
 *                  then a 400 ms ease-in fall; the landing plate Bayer-
 *                  flashes and decays over 200 ms after the landing
 *                  (follow-through).
 *         Support: the incoming tile loops down the chute on a sine arc
 *                  (2 px perpendicular offset); the WPM marker eases toward
 *                  its target over 300 ms; the stack-depth number holds the
 *                  previous count until 100 ms after the tile lands.
 *         Texture: the WPM sine lane (slow ambient wave).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define ECHO_MAX 6
#define TILE_W   40
#define TILE_H   14
#define TILE_X   12
#define PLATE_Y  118

#define FALL_ANTIC_MS  100u
#define FALL_MS        400u
#define LAND_MS        500u   /* antic + fall */
#define PLATE_FLASH_MS 200u
#define DEPTH_MS       600u   /* follow-through: 100 ms after landing */
#define MARKER_MS      300u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]: gentle start, fast end (spec ease-in). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Generic eased value track: 100 ms anticipation counter-move, then an
 * ease-out approach to the target over dur_ms. */
typedef struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} ease_track_t;

static int ease_track(ease_track_t *tr, int target, uint32_t now_ms, uint32_t dur_ms) {
    if (tr->primed == 0u || tr->target != target) {
        tr->from = tr->primed ? tr->shown : target;
        tr->target = target;
        tr->ms = now_ms;
        tr->primed = 1u;
    }
    uint32_t age = now_ms - tr->ms;
    int dir = (target > tr->from) ? 1 : (target < tr->from ? -1 : 0);
    int start = tr->from - dir;
    int shown;
    if (age < 100u) {
        shown = start;
    } else {
        uint32_t t = age - 100u;
        if (t > dur_ms) t = dur_ms;
        int p = ease_out((int)(t * 256u / dur_ms));
        shown = start + (target - start) * p / 256;
    }
    if (shown < 0) shown = 0;
    tr->shown = shown;
    return shown;
}

static char     echo_key[ECHO_MAX][6]; /* truncated label per stacked tile */
static uint32_t echo_ms[ECHO_MAX];     /* when each tile landed */
static uint8_t  echo_n;                /* tiles currently in the stack */
static uint8_t  echo_head;             /* ring write index */
static uint8_t  primed;                 /* seen_presses has a baseline */
static uint32_t seen_presses;
static uint32_t last_seen_ms;

/* Advance the sim only when now_ms strictly moves forward (wrap-safe), so the
   same now_ms always renders the identical frame. */
static void sim_advance(const kso_state_t *s) {
    uint32_t d = s->now_ms - last_seen_ms;
    if (d == 0u || d > 0x80000000u) return;
    uint32_t total = s->left_presses + s->right_presses;
    if (primed == 0u) {
        primed = 1u;
        seen_presses = total;
    } else if (total > seen_presses) {
        if (s->last_key[0] != '\0') {
            int i = echo_head;
            int k = 0;
            for (; s->last_key[k] != '\0' && k < 5; k++) echo_key[i][k] = s->last_key[k];
            echo_key[i][k] = '\0';
            echo_ms[i] = s->now_ms;
            echo_head = (uint8_t)((i + 1) % ECHO_MAX);
            if (echo_n < ECHO_MAX) echo_n++;
        }
        seen_presses = total;
    }
    last_seen_ms = s->now_ms;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* 3-digit number in 3x-scaled 5x7 font, centered on x=32. */
static void draw_big3(kso_canvas_t *c, int y, uint16_t v) {
    char n[4] = {
        (char)('0' + (v / 100u) % 10u),
        (char)('0' + (v / 10u) % 10u),
        (char)('0' + v % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    int x0 = 32 - (w * 3) / 2;
    for (const char *p = n; *p != '\0'; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + (int)(p - n) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

/* Key tile: 40x14, outline when landed, filled (inverted text) when falling. */
static void draw_tile(kso_canvas_t *c, int x, int y, const char *label, int filled) {
    if (filled) {
        kso_fill_rect(c, x, y, TILE_W, TILE_H, true);
        kso_draw_text_centered(c, x + TILE_W / 2, y + 4, label, false);
    } else {
        kso_rect(c, x, y, TILE_W, TILE_H, true);
        kso_draw_text_centered(c, x + TILE_W / 2, y + 4, label, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "ECHO", true);
    /* chute guides + landing plate */
    kso_vline(c, 9, 12, 106, true);
    kso_vline(c, 54, 12, 106, true);

    /* Landing plate: solid, but Bayer-flashes and decays over 200 ms after
     * the newest tile lands (follow-through). */
    int plate_level = 16;
    if (echo_n > 0u) {
        int newest = (echo_head + ECHO_MAX - 1) % ECHO_MAX;
        uint32_t land_age = s->now_ms - echo_ms[newest];
        if (land_age >= LAND_MS && land_age < LAND_MS + PLATE_FLASH_MS) {
            plate_level = 16 - (int)((land_age - LAND_MS) * 16u / PLATE_FLASH_MS);
        }
    }
    for (int x = 6; x < 58; x++) {
        if (fade_hit(x, PLATE_Y, plate_level)) kso_px(c, x, PLATE_Y, true);
    }

    /* stacked tiles, oldest at the bottom; fresh ones still falling */
    for (int i = 0; i < (int)echo_n; i++) {
        int idx = (echo_head + ECHO_MAX - (int)echo_n + i) % ECHO_MAX;
        int slot_y = PLATE_Y - TILE_H - i * (TILE_H + 3);
        uint32_t age = s->now_ms - echo_ms[idx];
        int y;
        if (age < FALL_ANTIC_MS) {
            y = slot_y - 31;             /* anticipation: hang 1 px high */
        } else {
            uint32_t t = age - FALL_ANTIC_MS;
            if (t > FALL_MS) t = FALL_MS;
            int p = ease_in((int)(t * 256u / FALL_MS));
            y = slot_y - 30 + (30 * p) / 256;  /* gravity: accelerate down */
        }
        draw_tile(c, TILE_X, y, echo_key[idx], 0);
    }

    /* incoming tile loops down the chute on a sine arc while typing is
     * recent (continuous loop: linear phase, per spec) */
    if (s->last_key[0] != '\0' && s->last_press_ms != 0u &&
        s->now_ms - s->last_press_ms < 2500u) {
        char k[6];
        int i = 0;
        for (; s->last_key[i] != '\0' && i < 5; i++) k[i] = s->last_key[i];
        k[i] = '\0';
        uint32_t step = (s->now_ms / 100u) % 84u;
        int y = 12 + (int)step;
        int dx = (kso_sin32(step * 32u / 84u) * 2) / 127;   /* arc offset */
        draw_tile(c, TILE_X + dx, y, k, 1);
    }
}

/* Stack-depth clock: the number holds the previous count until 100 ms after
 * the newest tile has landed (follow-through). */
static struct {
    uint8_t cur;
    uint8_t prev;
    uint32_t ms;
    uint8_t primed;
} depth;

static ease_track_t marker_trk;

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "STACK", true);
    if (depth.primed == 0u || depth.cur != echo_n) {
        depth.prev = depth.primed ? depth.cur : echo_n;
        depth.cur = echo_n;
        depth.ms = s->now_ms;
        depth.primed = 1u;
    }
    uint8_t shown_n = (s->now_ms - depth.ms) >= DEPTH_MS ? depth.cur : depth.prev;
    draw_big3(c, 12, shown_n);

    /* WPM lane: sine wave, amplitude from wpm, phase from now_ms (texture) */
    kso_draw_text(c, 2, 44, "WPM", true);
    draw_u32(c, 26, 44, s->wpm);
    kso_hline(c, 2, 66, 60, true);
    kso_vline(c, 2, 62, 8, true);
    kso_vline(c, 61, 62, 8, true);
    int amp = 1 + (int)s->wpm / 40;
    for (int x = 2; x <= 61; x++) {
        int y = 66 + (kso_sin32(s->now_ms / 100u + (uint32_t)x * 2u) * amp) / 127;
        kso_px(c, x, y, true);
    }
    int mx_target = 2 + (int)((uint32_t)s->wpm * 58u / 100u);
    if (mx_target > 59) mx_target = 59;
    int mx = ease_track(&marker_trk, mx_target, s->now_ms, MARKER_MS);
    if (mx > 59) mx = 59;
    kso_vline(c, mx, 62, 8, true);

    kso_draw_text(c, 2, 84, "KEY", true);
    kso_draw_text(c, 26, 84, s->last_key[0] ? s->last_key : "-", true);

    /* layer pill */
    char v[11];
    const char *ln = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; ln[i] != '\0' && i < 10; i++) v[i] = ln[i];
    v[i] = '\0';
    kso_draw_text(c, 2, 100, "LYR", true);
    kso_round_rect(c, 24, 96, 38, 12, 3, true);
    kso_draw_text_centered(c, 43, 99, v, true);

    kso_draw_text(c, 2, 118, "L", true);
    draw_u32(c, 10, 118, s->left_presses % 100000u);
    kso_draw_text(c, 36, 118, "R", true);
    draw_u32(c, 44, 118, s->right_presses % 100000u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    sim_advance(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
