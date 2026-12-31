// Animation: balanced
/*
 * PoC 49 — "Key Echo Stack" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. A bounded static ring remembers the last ECHO_MAX keys:
 * every new press drops a tile that falls from above its slot and eases down
 * over FALL_MS, while an incoming tile loops down the chute while typing is
 * recent. The sim only advances when now_ms moves forward (wrap-safe), so the
 * same timestamp renders the identical frame.
 *
 * Left:  drop chute with the stacked key tiles, a looping incoming tile while
 *        the last key is recent, landing plate, ECHO title.
 * Right: big stack-depth number, WPM lane (sine wave whose amplitude follows
 *        wpm, plus a marker), last key, layer pill, L/R press split.
 */
#include "oled_canvas.h"

#define ECHO_MAX 6
#define TILE_W   40
#define TILE_H   14
#define TILE_X   12
#define PLATE_Y  118
#define FALL_MS  400u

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
    kso_hline(c, 6, PLATE_Y, 52, true);

    /* stacked tiles, oldest at the bottom; fresh ones still falling */
    for (int i = 0; i < (int)echo_n; i++) {
        int idx = (echo_head + ECHO_MAX - (int)echo_n + i) % ECHO_MAX;
        int slot_y = PLATE_Y - TILE_H - i * (TILE_H + 3);
        uint32_t age = s->now_ms - echo_ms[idx];
        if (age > FALL_MS) age = FALL_MS;
        int p = (int)(age * 100u / FALL_MS);
        int y = slot_y - (100 - p) * 30 / 100;
        draw_tile(c, TILE_X, y, echo_key[idx], 0);
    }

    /* incoming tile loops down the chute while typing is recent */
    if (s->last_key[0] != '\0' && s->last_press_ms != 0u &&
        s->now_ms - s->last_press_ms < 2500u) {
        char k[6];
        int i = 0;
        for (; s->last_key[i] != '\0' && i < 5; i++) k[i] = s->last_key[i];
        k[i] = '\0';
        int y = 12 + (int)((s->now_ms / 25u) % 84u);
        draw_tile(c, TILE_X, y, k, 1);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "STACK", true);
    draw_big3(c, 12, echo_n);

    /* WPM lane: sine wave, amplitude from wpm, phase from now_ms */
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
    int mx = 2 + (int)((uint32_t)s->wpm * 58u / 100u);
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
