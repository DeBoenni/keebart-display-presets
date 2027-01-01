// Animation: always
/*
 * PoC 50 — "Hyperspace Tunnel" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated, fully stateless: every pixel is a pure function of
 * (state, now_ms), so the same inputs always render the same frame.
 *
 * Full-screen polar field around the centre (32, 64): concentric ring
 * bands ((r2 >> 5) - phase, lit 4 of 8) expand outward like a zooming
 * tunnel, while 16 angular spokes (5 of 16 lit, one sector per 800 ms)
 * rotate through them. A pixel is lit when ring XOR spoke, weaving the
 * warp grid. Angles come from an octant split of |dx| vs |dy|, no atan.
 * Beyond the tunnel mouth (r2 > 4096) space stays dark, and the centre
 * 8x8 is a dark cockpit window with a small ship.
 *
 * Left:  tunnel + "HYPERSPACE // <layer>" marquee at the top.
 * Right: tunnel + flight HUD: WPM digits, total keys, crosshair ticks.
 *
 * Motion: ring phase quantized to 100ms frames. Hero event: every 6000ms
 * the tunnel surges — a 100ms pull-in of the bands (anticipation) then an
 * ease-out burst of +8 ring steps over 400ms (kmo_ease_out), held until
 * the next cycle; cumulative surges keep the wrap seamless. Texture: the
 * far throat of the tunnel (r2 < 512) fades via Bayer dither (level 10)
 * for depth haze. Follow-through: the ship's engine glow decays over
 * 300ms (kmo_fade_out_level) after typing stops instead of cutting out.
 * All timings are multiples of 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define TUNNEL_CX 32
#define TUNNEL_CY 64
#define TUNNEL_R2_MAX 4096

/* Eased warp surge every 6000ms. Profile sampled at 100ms frames:
 * 0 -> -1 (anticipation pull-in) -> +8 eased (burst) -> hold. Cumulative
 * surges keep the cycle wrap seamless; the return may wrap negative and
 * callers rely on mod-8 arithmetic (& 7) which stays exact. */
static uint32_t tunnel_surge(uint32_t now) {
    uint32_t cycle = now % 6000u;
    uint32_t surges = now / 6000u;
    int extra;
    if (cycle < 100u) {
        extra = -(int)(kmo_ease_out(cycle, 100u) / 1000u);
    } else if (cycle < 500u) {
        extra = -1 + (int)(kmo_ease_out(cycle - 100u, 400u) * 9u / 1000u);
    } else {
        extra = 8;
    }
    return (uint32_t)((int)(surges * 8u) + extra);
}

/* Ring band: subtracting the quantized phase (plus surge) makes the bands
 * travel outward. */
static bool ring_lit(int r2, uint32_t now_ms) {
    uint32_t phase = (uint32_t)(r2 >> 5) - (now_ms / 100u + tunnel_surge(now_ms));
    return (phase & 7u) < 4u;
}

/* 16 angular sectors without atan: octant from the signs of (dx, dy) and
 * which absolute value dominates, then halved by comparing min*24 with
 * maj*10 (an integer stand-in for tan(22.5) ~ 0.414). */
static unsigned sector_of(int dx, int dy) {
    int ax = dx < 0 ? -dx : dx;
    int ay = dy < 0 ? -dy : dy;
    bool swapped = ay > ax;
    int maj = swapped ? ay : ax;
    int min = swapped ? ax : ay;
    int oct;
    if (dy >= 0) {
        oct = dx >= 0 ? (swapped ? 1 : 0) : (swapped ? 2 : 3);
    } else {
        oct = dx < 0 ? (swapped ? 5 : 4) : (swapped ? 6 : 7);
    }
    int sub = min * 24 > maj * 10 ? 1 : 0;
    return (unsigned)(2 * oct + ((oct & 1) != 0 ? 1 - sub : sub));
}

/* Spoke: 5 of 16 sectors lit, rotating one sector per 800 ms. */
static bool spoke_lit(unsigned sector, uint32_t now_ms) {
    return ((sector + now_ms / 800u) & 15u) < 5u;
}

/* Full-screen tunnel field, then the dark 8x8 cockpit window.
 * Texture: the far throat (r2 < 512) is Bayer-dithered for depth haze. */
static void draw_tunnel(kso_canvas_t *c, uint32_t now_ms) {
    for (int y = 0; y < (int)KSO_HEIGHT; y++) {
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int dx = x - TUNNEL_CX;
            int dy = y - TUNNEL_CY;
            int r2 = dx * dx + dy * dy;
            if (r2 > TUNNEL_R2_MAX) continue; /* beyond the tunnel mouth */
            bool ring = ring_lit(r2, now_ms);
            bool spoke = spoke_lit(sector_of(dx, dy), now_ms);
            bool lit = ring != spoke;
            if (lit && r2 < 512) kmo_dither_px(c, x, y, 10);
            else kso_px(c, x, y, lit);
        }
    }
    kso_fill_rect(c, TUNNEL_CX - 4, TUNNEL_CY - 4, 8, 8, false);
}

/* Small ship in the cockpit window: chevron + spine, engine glows while
 * typing and decays over 300ms after the last press (follow-through). */
static void draw_ship(kso_canvas_t *c, const kso_state_t *s) {
    kso_line(c, TUNNEL_CX, TUNNEL_CY - 4, TUNNEL_CX - 3, TUNNEL_CY + 1, true);
    kso_line(c, TUNNEL_CX, TUNNEL_CY - 4, TUNNEL_CX + 3, TUNNEL_CY + 1, true);
    kso_vline(c, TUNNEL_CX, TUNNEL_CY - 3, 6, true);
    if (s->wpm > 0u) {
        kso_px(c, TUNNEL_CX, TUNNEL_CY + 3, (s->now_ms / 100u & 1u) != 0u);
    } else if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 300u) {
            kmo_dither_px(c, TUNNEL_CX, TUNNEL_CY + 3,
                          kmo_fade_out_level(since, 300u));
        }
    }
}

/* Left half: zooming tunnel behind a top marquee band. */
static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_tunnel(c, s->now_ms);
    draw_ship(c, s);

    /* "HYPERSPACE // <layer>" is always wider than the panel, so it scrolls. */
    const char *prefix = "HYPERSPACE // ";
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    char msg[48];
    int n = 0;
    while (prefix[n] != '\0') { msg[n] = prefix[n]; n++; }
    for (int i = 0; lname[i] != '\0' && n < 47; i++) msg[n++] = lname[i];
    msg[n] = '\0';

    kso_fill_rect(c, 0, 0, (int)KSO_WIDTH, 12, false);
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 2, msg, s->now_ms, true);
    kso_hline(c, 0, 12, (int)KSO_WIDTH, true);
}

/* 2x scaled 5x7 digits, drawn as 2x2 blocks. */
static void draw_digits_2x(kso_canvas_t *c, int x, int y, const char *digits) {
    for (const char *p = digits; *p != '\0'; p++, x += 12) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

/* HUD tick with a 1 px dark halo so it reads over the moving tunnel. */
static void tick_v(kso_canvas_t *c, int x, int y, int h) {
    kso_fill_rect(c, x - 2, y - 1, 5, h + 2, false);
    kso_vline(c, x, y, h, true);
}

static void tick_h(kso_canvas_t *c, int x, int y, int w) {
    kso_fill_rect(c, x - 1, y - 2, w + 2, 5, false);
    kso_hline(c, x, y, w, true);
}

/* Right half: zooming tunnel behind a flight HUD. */
static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_tunnel(c, s->now_ms);
    draw_ship(c, s);

    /* crosshair ticks framing the cockpit */
    tick_v(c, TUNNEL_CX, TUNNEL_CY - 14, 6);
    tick_v(c, TUNNEL_CX, TUNNEL_CY + 8, 6);
    tick_h(c, TUNNEL_CX - 14, TUNNEL_CY, 6);
    tick_h(c, TUNNEL_CX + 8, TUNNEL_CY, 6);

    /* WPM panel */
    char w[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_fill_rect(c, 0, 0, (int)KSO_WIDTH, 24, false);
    kso_rect(c, 0, 0, (int)KSO_WIDTH, 24, true);
    kso_draw_text(c, 4, 1, "WPM", true);
    draw_digits_2x(c, 4, 9, w);

    /* total keys panel (left + right presses, capped to 5 digits) */
    uint32_t total = s->left_presses + s->right_presses;
    if (total > 99999u) total = 99999u;
    char k[6];
    k[5] = '\0';
    for (int i = 4; i >= 0; i--) { k[i] = (char)('0' + total % 10u); total /= 10u; }
    kso_fill_rect(c, 0, 104, (int)KSO_WIDTH, 24, false);
    kso_rect(c, 0, 104, (int)KSO_WIDTH, 24, true);
    kso_draw_text(c, 4, 105, "KEYS", true);
    draw_digits_2x(c, 4, 113, k);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
