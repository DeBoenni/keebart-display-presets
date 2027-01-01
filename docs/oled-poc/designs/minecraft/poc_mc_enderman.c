// Animation: balanced
/*
 * PoC 941 — "Enderman Teleport"
 *
 * Left: a tall thin figure with pale eyes stands on an end-stone line; on a
 *       slow cycle and again on each keypress it vanishes in a particle
 *       scatter and reappears at a hashed spot with a converging burst.
 * Right: jittered vertical teleport streaks fire during the jump and a
 *        floating carried block shakes while the teleport is in flight.
 *
 * Motion: the vanish scatter expands ease-out while the arrival motes
 *        accelerate inward (ease-in); the figure takes a one-frame crouch
 *        before each automatic teleport (anticipation) and settles down
 *        over two frames on arrival (follow-through); the carried block
 *        wobbles to rest after the jump and the burst ring eases out.
 *        The vanish scatter and the right-side streaks/burst ring dissolve
 *        through the 4x4 Bayer matrix (kmo_dither_px / kmo_fade_out_level)
 *        instead of cutting off in one frame.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define EN_PERIOD 5200u
#define EN_JUMP_MS 520u
#define EN_PRESS_MS 900u

static uint32_t en_hash(uint32_t i) {
    return (i * 2246822519u + 19u) >> 24;
}

typedef struct {
    uint32_t n; /* teleport index -> position seed */
    uint32_t q; /* phase inside the current cycle */
} en_tp_t;

static en_tp_t en_tp_of(const kso_state_t *s) {
    en_tp_t t;
    uint32_t age = s->now_ms - s->last_press_ms;
    t.n = s->now_ms / EN_PERIOD;
    t.q = s->now_ms % EN_PERIOD;
    if (age < EN_PRESS_MS) {
        /* a keypress forces an immediate jump to a fresh spot */
        t.q = age;
        t.n += 1u;
    }
    return t;
}

static int en_spot(uint32_t n) {
    return 8 + (int)(en_hash(n * 31u + 7u) % 37u);
}

static void en_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Tall thin figure: skull with pale eyes, ribcage, long arms, two legs. */
static void en_figure(kso_canvas_t *c, int x, int bob) {
    int top = 46 + bob;
    kso_rect(c, x, top, 12, 10, true);
    kso_px(c, x + 3, top + 4, true);
    kso_px(c, x + 4, top + 4, true);
    kso_px(c, x + 7, top + 4, true);
    kso_px(c, x + 8, top + 4, true);
    kso_rect(c, x + 2, top + 12, 8, 26, true);
    kso_hline(c, x + 2, top + 18, 8, true);
    kso_hline(c, x + 2, top + 24, 8, true);
    kso_hline(c, x + 2, top + 30, 8, true);
    kso_vline(c, x + 3, top + 38, 28, true);
    kso_vline(c, x + 8, top + 38, 28, true);
    kso_vline(c, x - 2, top + 12, 30, true);
    kso_vline(c, x + 13, top + 12, 30, true);
}

static void en_render_left(kso_canvas_t *c, const kso_state_t *s) {
    en_tp_t t = en_tp_of(s);
    int bob = kso_sin32(s->now_ms / 300u) / 40;

    kso_hline(c, 0, 112, 64, true);
    kso_rect(c, 4, 96, 8, 16, true);
    kso_rect(c, 52, 92, 8, 20, true);

    if (t.q < 260u) {
        /* vanish: scatter burst flying out of the old spot */
        int x0 = en_spot(t.n - 1u) + 6;
        /* ease-out: the scatter bursts out fast, then decelerates;
           particles dissolve through the Bayer matrix as they fly */
        int r = kmo_ease_out(t.q, 260u) * 65 / 1000;
        int lvl = kmo_fade_out_level(t.q, 260u);
        for (int i = 0; i < 14; i++) {
            uint32_t h = en_hash((uint32_t)i * 5u + t.n * 17u + 1u);
            int px = x0 + kso_sin32(h & 31u) * r / 127;
            int py = 78 + kso_sin32((h & 31u) + 8u) * r / 127;
            kmo_dither_px(c, px, py, lvl);
            if ((h & 3u) == 0u) kmo_dither_px(c, px + 1, py, lvl);
        }
    } else if (t.q < EN_JUMP_MS) {
        /* arrive: ring and motes converging on the new spot */
        int x = en_spot(t.n) + 6;
        /* ease-in on the shrinking radius: motes hang wide, then
           accelerate inward toward the new spot */
        int r = 65 - kmo_ease_in(t.q - 260u, EN_JUMP_MS - 260u) * 65 / 1000;
        for (int a = 0; a < 16; a++) {
            int px = x + kso_sin32((uint32_t)a * 2u) * r / 127;
            int py = 78 + kso_sin32((uint32_t)a * 2u + 8u) * r / 127;
            kso_px(c, px, py, true);
        }
        for (int i = 0; i < 10; i++) {
            uint32_t h = en_hash((uint32_t)i * 9u + t.n * 13u + 5u);
            int px = x + kso_sin32(h & 31u) * r / 127;
            int py = 78 + kso_sin32((h & 31u) + 8u) * r / 127;
            kso_px(c, px, py, true);
        }
    } else {
        /* follow-through: settles down from 3 px up over two frames after
           the burst; anticipation: one-frame crouch before the auto jump */
        int dy = 0;
        if (t.q < EN_JUMP_MS + 200u) {
            dy = kmo_ease_out(t.q - EN_JUMP_MS, 200u) * 3 / 1000 - 3;
        }
        if (t.q >= EN_PERIOD - 100u) dy += 2;
        en_figure(c, en_spot(t.n), bob + dy);
    }
}

static void en_render_right(kso_canvas_t *c, const kso_state_t *s) {
    en_tp_t t = en_tp_of(s);
    int bob = kso_sin32(s->now_ms / 260u) / 30;

    /* backdrop pillars */
    kso_vline(c, 6, 40, 72, true);
    kso_vline(c, 57, 30, 82, true);

    if (t.q < EN_JUMP_MS) {
        /* streaks and burst ring dissolve through the Bayer matrix over
           the final 200 ms of the jump (was a hard one-frame cut) */
        int lvl = t.q > EN_JUMP_MS - 200u
            ? kmo_fade_out_level(t.q - (EN_JUMP_MS - 200u), 200u)
            : 16;
        /* teleport streaks: jittered dashed vertical lines */
        for (int i = 0; i < 12; i++) {
            uint32_t h = en_hash((uint32_t)i * 3u + t.n * 29u + 2u);
            int x = 20 + (int)(h % 25u);
            int y0 = 24 + (int)((h >> 5) % 20u);
            int len = 18 + (int)((h >> 10) % 22u);
            for (int y = y0; y < y0 + len; y += 2) kmo_dither_px(c, x, y, lvl);
        }
        /* burst ring around the carried block (ease-out expansion) */
        int r = kmo_ease_out(t.q, EN_JUMP_MS) * 32 / 1000;
        for (int a = 0; a < 16; a++) {
            int px = 40 + kso_sin32((uint32_t)a * 2u) * r / 127;
            int py = 59 + kso_sin32((uint32_t)a * 2u + 8u) * r / 127;
            kmo_dither_px(c, px, py, lvl);
        }
    }

    /* carried block: grass-top checker, shakes mid-teleport */
    int shake = 0;
    if (t.q < EN_JUMP_MS) {
        shake = (int)(en_hash(t.q / 60u + t.n) & 3u) - 1;
    } else if (t.q < EN_JUMP_MS + 200u) {
        /* follow-through: decaying wobble as the block settles */
        uint32_t st = t.q - EN_JUMP_MS;
        shake = kso_sin32(st / 30u + 8u) * (int)(200u - st) / 200 / 50;
    }
    int bx = 36 + shake;
    int by = 52 + bob;
    kso_fill_rect(c, bx, by, 14, 14, true);
    for (int i = 0; i < 14; i += 2) {
        kso_px(c, bx + i, by, false);
        kso_px(c, bx + i + 1, by + 1, false);
    }
    kso_hline(c, bx, by + 2, 14, false);

    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 121, "TP", true);
    en_draw_u32(c, 16, 121, t.n);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) en_render_left(c, s);
    else en_render_right(c, s);
}
