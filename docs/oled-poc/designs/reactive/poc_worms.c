// Animation: always
/*
 * PoC — "Sine Worms" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-mode screensaver: never throttles, never sleeps, it just keeps
 * swimming. Fully stateless — every frame is a pure function of
 * (state, now_ms), so the same inputs always produce the same bytes and a
 * now_ms jump simply teleports the scene instead of corrupting it.
 *
 * The trick: a worm's body is the head's own recent past. The head rides a
 * fixed two-sine path, and body segment i (i = 1..13) is the SAME path
 * evaluated at now_ms - i*70. The trail therefore needs no history buffer:
 * each segment is one re-evaluation of the head formula 70 ms further back.
 *
 * Worm j (j = 0..3), head at time t:
 *   x = 32 + sin32(t/90  + j*8)  * 26 / 127   ->  6..58
 *   y = 64 + sin32(t/130 + j*13) * 52 / 127   -> 12..116
 * Head: filled 3x3 circle. Body: circles whose radius shrinks 2 -> 1 along
 * the tail, alternating filled / hollow per segment for texture.
 *
 * Left:  worms at base speed + live layer name + "WORMS" label.
 * Right: the same worms with wpm-scaled path speed — above 60 wpm both
 *        phase denominators halve, so the whole path (head and body alike)
 *        swims twice as fast — framed by a 1 px border, plus WPM digits.
 */
#include "oled_canvas.h"

#define WORM_COUNT 4
#define SEG_COUNT  13
#define SEG_DT     70u   /* ms of head history per body segment */

/* Head position of worm j at time t on the shared sine path. */
static void worm_pos(int j, uint32_t t, uint32_t div_x, uint32_t div_y, int *x, int *y) {
    *x = 32 + kso_sin32(t / div_x + (uint32_t)j * 8u) * 26 / 127;
    *y = 64 + kso_sin32(t / div_y + (uint32_t)j * 13u) * 52 / 127;
}

/* One worm: filled 3x3 head, then SEG_COUNT trailing segments, each the
 * head path sampled another 70 ms into the past. Odd segments are filled
 * discs, even ones hollow rings; the radius steps 2 -> 1 mid-tail. */
static void draw_worm(kso_canvas_t *c, int j, uint32_t now_ms, uint32_t div_x, uint32_t div_y) {
    int hx, hy;
    worm_pos(j, now_ms, div_x, div_y, &hx, &hy);
    kso_fill_circle(c, hx, hy, 1, true); /* head: filled 3x3 circle */
    for (int i = 1; i <= SEG_COUNT; i++) {
        int sx, sy;
        worm_pos(j, now_ms - (uint32_t)i * SEG_DT, div_x, div_y, &sx, &sy);
        int r = (i * 2 <= SEG_COUNT) ? 2 : 1; /* radius shrinks 2 -> 1 */
        kso_fill_circle(c, sx, sy, r, true);
        if ((i & 1) == 0) kso_fill_circle(c, sx, sy, r - 1, false); /* hollow */
    }
}

/* All four worms share the path; each is offset in phase so they weave. */
static void draw_worms(kso_canvas_t *c, uint32_t now_ms, uint32_t div_x, uint32_t div_y) {
    for (int j = 0; j < WORM_COUNT; j++) draw_worm(c, j, now_ms, div_x, div_y);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_worms(c, s->now_ms, 90u, 130u);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 2, lname, true);
    kso_draw_text_centered(c, 32, 120, "WORMS", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Fast typing (wpm > 60) halves both phase denominators. */
    uint32_t div_x = s->wpm > 60u ? 45u : 90u;
    uint32_t div_y = s->wpm > 60u ? 65u : 130u;
    draw_worms(c, s->now_ms, div_x, div_y);

    /* 1 px frame border, drawn over the worms for a crisp window edge. */
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);

    char line[9];
    line[0] = 'W';
    line[1] = 'P';
    line[2] = 'M';
    line[3] = ' ';
    line[4] = (char)('0' + (s->wpm / 100u) % 10u);
    line[5] = (char)('0' + (s->wpm / 10u) % 10u);
    line[6] = (char)('0' + s->wpm % 10u);
    line[7] = '\0';
    kso_draw_text_centered(c, 32, 119, line, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
