// Animation: balanced
/*
 * PoC 50 — "Dino Runner" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, ~2 fps after 10 s idle, firmware
 * sleep after 60 s. The desert is a pure function of now_ms and the press
 * counters — zero persistent state — so a clock jump just re-seeds the world.
 *
 * Left:  SCORE (total presses mod 10000) over a desert strip: dashed ground
 *        scrolling at (now_ms/30) % 12, two cacti that slide left and wrap,
 *        re-hashing their positions from floor(now_ms/2400) every lap, and a
 *        10x12 blit-mask dino with a 2-frame run cycle ((now_ms/120) & 1)
 *        that jumps for 450 ms after each key press, peaking ~20 px up a
 *        parabola. Footer: layer name + last key.
 * Right: the same world re-seeded, HI score (total presses) + big WPM digits;
 *        after 5 s idle the runner gives way to a GAME OVER box blinking
 *        every 500 ms. Footer: lock flags + held modifier letters.
 */
#include "oled_canvas.h"

#define GROUND_Y 106
#define DINO_X    8
#define LAP_MS    2400u                  /* cactus lap; positions re-hash */
#define JUMP_MS   450u                   /* airborne window after a press  */

/* 10x12 dino, row-major MSB-first, 2 bytes per row. */
static const uint8_t DINO_A[24] = {      /* run frame A: legs wide */
    0x03,0xC0,  /* ......####  head  */
    0x02,0xC0,  /* ......#.##  eye   */
    0x03,0xC0,  /* ......####        */
    0x03,0x80,  /* ......###.  jaw   */
    0x0F,0x00,  /* ....####..  back  */
    0x1F,0x80,  /* ...######.  arm   */
    0x3F,0x00,  /* ..######..        */
    0x7E,0x00,  /* .######...  tail  */
    0x7C,0x00,  /* .#####....  hips  */
    0x22,0x00,  /* ..#...#...  legs  */
    0x22,0x00,  /* ..#...#...        */
    0x33,0x00,  /* ..##..##..  feet  */
};
static const uint8_t DINO_B[24] = {      /* run frame B: back leg tucked */
    0x03,0xC0,  /* ......####  */
    0x02,0xC0,  /* ......#.##  */
    0x03,0xC0,  /* ......####  */
    0x03,0x80,  /* ......###.  */
    0x0F,0x00,  /* ....####..  */
    0x1F,0x80,  /* ...######.  */
    0x3F,0x00,  /* ..######..  */
    0x7E,0x00,  /* .######...  */
    0x7C,0x00,  /* .#####....  */
    0x22,0x00,  /* ..#...#...  */
    0x02,0x00,  /* ......#...  */
    0x03,0x00,  /* ......##..  */
};

/* avalanche hash: lap index -> cactus position and height */
static uint32_t h32(uint32_t v) {
    v ^= v >> 16; v *= 0x7FEB352Du;
    v ^= v >> 13; v *= 0x846CA68Bu;
    v ^= v >> 16;
    return v;
}

/* fixed-width zero-padded decimal */
static void draw_num(kso_canvas_t *c, int x, int y, uint32_t v, int digits) {
    char buf[11];
    int i = digits;
    buf[i] = '\0';
    while (i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf, true);
}

static void draw_cloud(kso_canvas_t *c, int x, int y) {
    kso_hline(c, x + 2, y, 4, true);     /* puff */
    kso_hline(c, x, y + 1, 10, true);    /* base */
}

/* saguaro: trunk plus two up-turned arms, feet on the ground line */
static void draw_cactus(kso_canvas_t *c, int x, int ground_y, int h) {
    int top = ground_y - h;
    kso_fill_rect(c, x, top, 3, h, true);
    kso_hline(c, x - 2, top + 4, 2, true);
    kso_vline(c, x - 2, top + 1, 4, true);
    kso_hline(c, x + 3, top + 6, 2, true);
    kso_vline(c, x + 4, top + 4, 3, true);
}

/* 4t(1-t) over the 450 ms window after a press, ~20 px at the apex */
static int jump_height(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0;
    uint32_t t = s->now_ms - s->last_press_ms;      /* wrap-safe */
    if (t >= JUMP_MS) return 0;
    return (int)((80u * t * (JUMP_MS - t)) / (JUMP_MS * JUMP_MS));
}

/* ground + scrolling dashes + cacti; seed shifts the whole world per half */
static void draw_world(kso_canvas_t *c, const kso_state_t *s, uint32_t seed) {
    kso_hline(c, 0, GROUND_Y, 64, true);
    int off = (int)((s->now_ms / 30u) % 12u);
    for (int x = 0; x < 64; x++) {
        if (((x + off) % 12) < 6) kso_px(c, x, GROUND_Y + 2, true);
    }

    uint32_t lap = s->now_ms / LAP_MS;
    uint32_t slide = ((s->now_ms % LAP_MS) * 64u) / LAP_MS;
    for (int i = 0; i < 2; i++) {
        uint32_t hsh = h32(lap * 3u + seed + (uint32_t)i * 517u + 0x9E37u);
        uint32_t pos = ((hsh & 63u) + 64u - slide) & 63u;
        draw_cactus(c, (int)pos, GROUND_Y, 9 + (int)((hsh >> 12) & 3u));
    }
}

static void draw_dino(kso_canvas_t *c, const kso_state_t *s) {
    const uint8_t *spr = ((s->now_ms / 120u) & 1u) ? DINO_B : DINO_A;
    kso_blit_mask(c, DINO_X, GROUND_Y - 12 - jump_height(s), 10, 12, spr, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 3, "SCORE", true);
    draw_num(c, 38, 3, (s->left_presses + s->right_presses) % 10000u, 4);

    draw_cloud(c, 62 - (int)((s->now_ms / 120u) % 76u), 24);
    draw_cloud(c, 62 - (int)(((s->now_ms / 120u) + 39u) % 76u), 40);

    draw_world(c, s, 0u);
    draw_dino(c, s);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 112, lname, true);
    if (s->last_key[0]) kso_draw_text_centered(c, 32, 121, s->last_key, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 3, "HI", true);
    draw_num(c, 16, 3, s->left_presses + s->right_presses, 5);

    /* big WPM digits: the 5x7 font scaled 3x */
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, 6 + (int)(p - n) * 18 + col * 3, 14 + row * 3, 3, 3, true);
                }
            }
        }
    }

    draw_cloud(c, 62 - (int)((s->now_ms / 120u) % 76u), 44);
    draw_cloud(c, 62 - (int)(((s->now_ms / 120u) + 39u) % 76u), 56);

    draw_world(c, s, 0x5BD1u);

    bool idle = s->last_press_ms != 0u && (s->now_ms - s->last_press_ms) > 5000u;
    if (idle) {
        if (((s->now_ms / 500u) & 1u) != 0u) {
            kso_fill_round_rect(c, 9, 60, 46, 26, 4, true);
            kso_draw_text_centered(c, 32, 65, "GAME", false);
            kso_draw_text_centered(c, 32, 76, "OVER", false);
        } else {
            kso_round_rect(c, 9, 60, 46, 26, 4, true);
            kso_draw_text_centered(c, 32, 65, "GAME", true);
            kso_draw_text_centered(c, 32, 76, "OVER", true);
        }
    } else {
        draw_dino(c, s);
    }

    int x = 2;
    if (s->locks & KSO_LOCK_NUM)     { kso_draw_text(c, x, 112, "NUM", true); x += 20; }
    if (s->locks & KSO_LOCK_CAPS)   { kso_draw_text(c, x, 112, "CAP", true); x += 20; }
    if (s->locks & KSO_LOCK_SCROLL) { kso_draw_text(c, x, 112, "SCR", true); }
    if (s->locks & KSO_LOCK_CAPS_WORD) kso_draw_text(c, 2, 121, "WORD", true);
    if (s->mods & KSO_MOD_CTRL)  kso_draw_text(c, 28, 121, "C", true);
    if (s->mods & KSO_MOD_SHIFT) kso_draw_text(c, 36, 121, "S", true);
    if (s->mods & KSO_MOD_ALT)   kso_draw_text(c, 44, 121, "A", true);
    if (s->mods & KSO_MOD_GUI)   kso_draw_text(c, 52, 121, "G", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
