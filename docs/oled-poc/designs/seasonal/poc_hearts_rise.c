// Animation: balanced
/*
 * PoC 316 — "Rising Hearts" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. The hearts climb on now_ms and the monitor pulses on a rate
 * derived from wpm, so the panel is alive while typing and slows down after.
 * Every phase is hashed from the heart index, never from a random source.
 *
 * Left:  twelve hearts in three sprite sizes (5x4, 9x7, 13x10) rising and
 *        wrapping on hashed speeds and phases, swaying on a sine, and drawn
 *        every other row near the top so they fade out instead of popping.
 * Right: one large heart outline pulsing at a wpm-derived rate, the key
 *        count, a scrolling beat trace and the BPM that drives it.
 */
#include "oled_canvas.h"

#define HR_COUNT 12
#define HR_FADE  26           /* above this row a heart keeps every other row */

/* Three const sprites, MSB first, one row of stride (w + 7) / 8 bytes. */
static const uint8_t HEART_S[4] = {0x50, 0xF8, 0x70, 0x20};            /* 5x4 */
static const uint8_t HEART_M[14] = {                                    /* 9x7 */
    0x63, 0x00, 0xF7, 0x80, 0xFF, 0x80, 0xFF, 0x80,
    0x7F, 0x00, 0x3E, 0x00, 0x1C, 0x00
};
static const uint8_t HEART_L[20] = {                                    /* 13x10 */
    0x30, 0x60, 0x78, 0xF0, 0xFF, 0xF8, 0xFF, 0xF8, 0xFF, 0xF8,
    0x7F, 0xF0, 0x3F, 0xE0, 0x1F, 0xC0, 0x0F, 0x80, 0x07, 0x00
};

typedef struct {
    int w;
    int h;
    const uint8_t *rows;
} hr_sprite_t;

static const hr_sprite_t HR_SPR[3] = {
    {5, 4, HEART_S}, {9, 7, HEART_M}, {13, 10, HEART_L}
};

/* Sprite blit that thins itself out above the fade row, so a heart dissolves
   into the top edge over its last few rows of travel. */
static void blit_rising(kso_canvas_t *c, int x, int y, const hr_sprite_t *sp) {
    int stride = (sp->w + 7) / 8;
    for (int j = 0; j < sp->h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= (int)KSO_HEIGHT) continue;
        if (yy < HR_FADE && (yy & 1) != 0) continue;
        kso_blit_mask(c, x, yy, sp->w, 1, sp->rows + j * stride, true);
    }
}

/* Filled heart: two lobes and a taper down to a single pixel point. */
static void heart_fill(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    kso_fill_circle(c, cx - r, cy - r, r, on);
    kso_fill_circle(c, cx + r, cy - r, r, on);
    for (int j = 0; j <= 3 * r; j++) {
        int half = (3 * r - j) * 2 * r / (3 * r + 1);
        kso_hline(c, cx - half, cy - r + j, 2 * half + 1, on);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int lift = (int)s->wpm / 45;                    /* typing speeds the column */

    for (int i = 0; i < HR_COUNT; i++) {
        const hr_sprite_t *sp = &HR_SPR[i % 3];
        int step = 40 + (i * 13) % 22 - lift * 6;   /* ms per pixel, 14 or more */
        if (step < 14) step = 14;
        int span = (int)KSO_HEIGHT + sp->h + 8;
        int pos = (int)((t / (uint32_t)step + (uint32_t)(i * 29)) % (uint32_t)span);
        int y = (int)KSO_HEIGHT + 3 - pos;
        int sway = kso_sin32(t / 900u + (uint32_t)i * 5u) * 4 / 127;
        int x = 1 + (i * 17) % 50 + sway;
        if (x < 0) x = 0;
        if (x > (int)KSO_WIDTH - sp->w) x = (int)KSO_WIDTH - sp->w;
        blit_rising(c, x, y, sp);
    }
    /* floor dots: where the hearts leave the frame */
    for (int x = 1; x < 63; x += 4) kso_px(c, x, (int)KSO_HEIGHT - 1, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t bpm = 45u + s->wpm;                   /* 45..180 */
    if (bpm > 180u) bpm = 180u;
    uint32_t period = 60000u / bpm;                /* 333..1333 ms, never zero */
    uint32_t phase = ((s->now_ms % period) * 32u) / period;
    int r = 6 + kso_sin32(phase) / 85;             /* lobe radius 5..7 */

    kso_draw_text_centered(c, 32, 1, "PULSE", true);
    heart_fill(c, 32, 38, r, true);                /* outline: fill, then cut */
    heart_fill(c, 32, 38, r - 2, false);

    kso_draw_text(c, 4, 56, "BPM", true);
    char buf[5];
    buf[0] = (char)('0' + (int)((bpm / 100u) % 10u));
    buf[1] = (char)('0' + (int)((bpm / 10u) % 10u));
    buf[2] = (char)('0' + (int)(bpm % 10u));
    buf[3] = '\0';
    kso_draw_text(c, 30, 56, buf, true);

    /* four digits is all the row can hold, so a long session pins at 9999 */
    uint32_t total = s->left_presses + s->right_presses;
    if (total > 9999u) total = 9999u;
    buf[0] = (char)('0' + (int)(total / 1000u));
    buf[1] = (char)('0' + (int)((total / 100u) % 10u));
    buf[2] = (char)('0' + (int)((total / 10u) % 10u));
    buf[3] = (char)('0' + (int)(total % 10u));
    buf[4] = '\0';
    kso_draw_text(c, 4, 66, "KEYS", true);
    kso_draw_text(c, 32, 66, buf, true);

    for (int x = 3; x < 61; x += 3) kso_px(c, x, 76, true);
    kso_draw_text(c, 4, 82, "BEAT", true);

    /* Beat trace: every column stands for the beat phase 26 ms earlier than the
       one to its right, so the spike scrolls right to left on its own. */
    int base = 112, prev = base;
    for (int x = 2; x < 62; x++) {
        uint32_t stamp = s->now_ms - (uint32_t)(61 - x) * 26u;
        uint32_t ph = (stamp % period) * 32u / period;
        int h;
        if (ph < 3u) h = (int)(ph * 8u);                 /* the upstroke */
        else if (ph < 6u) h = (int)((6u - ph) * 6u);      /* the downstroke */
        else h = (int)(ph & 1u);                          /* a faint flat line */
        int y = base - h;
        kso_vline(c, x, y < prev ? y : prev, (y < prev ? prev - y : y - prev) + 1, true);
        prev = y;
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
