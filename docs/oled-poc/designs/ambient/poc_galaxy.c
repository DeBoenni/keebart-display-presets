// Animation: always
/*
 * PoC 63 — "Galaxy" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a small deterministic galaxy. Each of the 48 stars has its
 * orbit (radius, angular period, phase, spiral arm) derived by hashing its
 * index, so every frame is a pure function of (state, now_ms) — positions
 * are analytic, no integrator statics. Inspired by TurtleAnimations
 * physics/galaxy.py (stars spawned on rings with tangential velocity and an
 * inward pull toward the center); the pull + tangential speed is
 * re-expressed here as radius + angular period plus a spiral twist.
 *
 * Left:  two-armed spiral galaxy with short trails and a breathing core.
 * Right: glowing core rings, star count and a big WPM readout.
 */
#include "oled_canvas.h"

#define GAL_STARS 48u
#define GAL_TRAIL 3

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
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

/* Star position in 1/256 px at time t; scale is a 1/256 radius multiplier. */
static void star_xy(uint32_t i, uint32_t t, uint32_t scale, int *x256, int *y256) {
    uint32_t h = hash32(i * 2654435761u + 0x9e3779b9u);
    uint32_t r256 = (8u * 256u + (h % (44u * 256u))) * scale / 256u;  /* 8..51 px */
    uint32_t period = 1600u + ((h >> 8) % 7400u);                     /* 1.6..9 s */
    uint32_t ph0 = (h >> 16) & 7u;   /* few phases so stars cluster on arms */
    uint32_t arm = (h >> 21) & 1u;
    uint32_t r_px = r256 >> 8;
    uint32_t twist = r_px + (r_px >> 1);      /* spiral: extra turns outward */
    uint32_t orb = ((t % period) * 32u) / period;
    uint32_t ph = ph0 + arm * 16u + twist + orb;
    *x256 = (int)(32u * 256u) + kso_sin32(ph) * (int)r256 / 127;
    *y256 = (int)(62u * 256u) + kso_sin32(ph + 8u) * (int)r256 / 127;
}

static void render_galaxy(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    /* slow global breathing: the galaxy "forms" as the disk swells/shrinks */
    uint32_t breathe = (uint32_t)(256 + kso_sin32(t / 300u) * 40 / 127);

    /* faint static background stars */
    for (uint32_t i = 0; i < 14u; i++) {
        uint32_t h = hash32(i * 97u + 13u);
        kso_px(c, (int)(h % 64u), (int)((h >> 8) % 128u), true);
    }

    for (uint32_t i = 0; i < GAL_STARS; i++) {
        for (int k = GAL_TRAIL; k >= 0; k--) {
            uint32_t past = t - (uint32_t)k * 50u;
            int x256, y256;
            star_xy(i, past, breathe, &x256, &y256);
            int x = x256 >> 8, y = y256 >> 8;
            kso_px(c, x, y, true);
            if (k == 0) { kso_px(c, x + 1, y, true); kso_px(c, x, y + 1, true); }
        }
    }

    kso_fill_circle(c, 32, 62, 4, true);
    kso_px(c, 31, 61, false);
    kso_px(c, 30, 62, false);
    kso_draw_text_centered(c, 32, 2, "GALAXY", true);
}

static void render_core(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 52;
    uint32_t t = s->now_ms;
    /* core breathes between r=5 and r=7 */
    int sv = kso_sin32(t / 100u);
    int cr = sv > 60 ? 7 : (sv < -60 ? 5 : 6);
    kso_fill_circle(c, cx, cy, cr, true);
    for (int r = 11; r <= 26; r += 5) {
        for (uint32_t a = 0u; a < 32u; a++) {
            kso_px(c, cx + kso_sin32(a) * r / 127, cy + kso_sin32(a + 8u) * r / 127, true);
        }
    }
    /* three dark glints travelling at different speeds around the rings */
    for (int g = 0; g < 3; g++) {
        uint32_t a = (t / (uint32_t)(90 + g * 70)) & 31u;
        int r = 11 + g * 5 + (g == 2 ? 5 : 0);
        kso_px(c, cx + kso_sin32(a) * r / 127, cy + kso_sin32(a + 8u) * r / 127, false);
    }

    kso_draw_text_centered(c, 32, 2, "CORE", true);
    kso_draw_text(c, 2, 88, "STARS", true);
    draw_u32(c, 42, 88, GAL_STARS);
    kso_draw_text_centered(c, 32, 102, "WPM", true);

    /* big WPM digits, 3x scale */
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, 32 - w / 2 + (int)(p - n) * 18 + col * 3, 112 + row * 2, 3, 2, true);
                }
            }
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_galaxy(c, s);
    else render_core(c, s);
}
