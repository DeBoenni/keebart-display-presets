// Animation: events
/*
 * PoC 55 — "Drop Pod" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: redraws are driven by key/status snapshots; there is no timer,
 * sleep, or private animation loop. A small counter-edge latch detects three
 * presses inside a two-second burst window. The ABI has only the latest press
 * timestamp, so a cold snapshot uses WPM >= 18 (three presses / two seconds
 * at five presses per word) to prime the same effect for previews/restarts.
 * Once launched, the drop timestamp and now_ms determine every effect frame;
 * the crater and smoke remain until another burst launches a replacement.
 *
 * Motion: ease-in on the descent (gravitational anticipation: slow release,
 * accelerating fall); ease-out on the impact ring, debris throw and smoke
 * rise; ease-in on all fade-outs; Bayer dither for every fade. HERO: the
 * drop — descent, impact star, expanding ring. SUPPORT: debris and the
 * smoke column stagger 100 ms apart (500 ms cap) and outlive the flash
 * (follow-through); bay chevrons light in a 100 ms stagger. TEXTURE:
 * starfield twinkle and ground embers. A 3 px impact pip anticipates the
 * landing one frame early. Beat durations are multiples of 100 ms.
 *
 * Left:  an original finned, bullet-shaped pod with a recessed viewport slit
 *        streaks down through a hashed dither trail. Impact has a bright star,
 *        an expanding elliptical ring and ballistic debris; a jagged crater
 *        and a sine-swayed smoke column linger on the ground line.
 * Right: angled open launch-bay doors surround a three-pod rack. The center
 *        cradle is visibly empty while a pod is deployed. A DEPLOY marquee,
 *        bay status, WPM-independent TROOPS count and slot markers fill the
 *        half even when the keyboard is idle.
 *
 * All artwork is original geometric pixel work; no external sprite or logo is
 * reproduced. Only integer math and static const masks are used.
 */
#include "oled_canvas.h"

#define DP_BURST_WINDOW_MS  2000u
#define DP_COLD_BURST_WPM     18u
#define DP_DESCENT_MS        500u
#define DP_FLASH_MS          200u
#define DP_RING_MS           800u
#define DP_DEBRIS_MS        1100u
#define DP_GROUND_Y          103
#define DP_POD_W              16
#define DP_POD_H              30
#define DP_POD_START_Y       (-22)
#define DP_POD_END_Y         (DP_GROUND_Y - DP_POD_H)

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * All beat durations are multiples of 100 ms (one frame at 10 fps).
 * -------------------------------------------------------------------- */

/* 4x4 Bayer matrix: simulated opacity 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* True when pixel (x, y) lights at the given dither opacity (0..16). */
static bool bayer_lit(int x, int y, int opacity) {
    if (opacity <= 0) return false;
    if (opacity >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Ease-out (decelerate into rest): t in [0, 256] -> [0, 256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): for exits, fade-outs and gravity falls. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Original 16x30 downward-pointing pod, row-major MSB-first 1bpp.
 * The side steps are fins; the narrow lower rows form the bullet nose. */
static const uint8_t DP_POD_MASK[DP_POD_H][2] = {
    {0x03,0xC0}, /* 00 ......####...... */
    {0x07,0xE0}, /* 01 .....######..... */
    {0x0F,0xF0}, /* 02 ....########.... */
    {0x1F,0xF8}, /* 03 ...##########... */
    {0x3F,0xFC}, /* 04 ..############.. */
    {0x7F,0xFE}, /* 05 .##############. */
    {0xE7,0xE7}, /* 06 ###..######..### */
    {0xE7,0xE7}, /* 07 ###..######..### */
    {0xEF,0xF7}, /* 08 ###.########.### */
    {0x7F,0xFE}, /* 09 .##############. */
    {0x7F,0xFE}, /* 10 .##############. */
    {0x7F,0xFE}, /* 11 .##############. */
    {0x7F,0xFE}, /* 12 .##############. */
    {0x7F,0xFE}, /* 13 .##############. */
    {0x7F,0xFE}, /* 14 .##############. */
    {0x7F,0xFE}, /* 15 .##############. */
    {0x7F,0xFE}, /* 16 .##############. */
    {0x3F,0xFC}, /* 17 ..############.. */
    {0x3F,0xFC}, /* 18 ..############.. */
    {0x1F,0xF8}, /* 19 ...##########... */
    {0x1F,0xF8}, /* 20 ...##########... */
    {0x0F,0xF0}, /* 21 ....########.... */
    {0x0F,0xF0}, /* 22 ....########.... */
    {0x07,0xE0}, /* 23 .....######..... */
    {0x07,0xE0}, /* 24 .....######..... */
    {0x03,0xC0}, /* 25 ......####...... */
    {0x03,0xC0}, /* 26 ......####...... */
    {0x01,0x80}, /* 27 .......##....... */
    {0x01,0x80}, /* 28 .......##....... */
    {0x01,0x80}  /* 29 .......##....... */
};

/* Just a few bytes of writable state: the ABI cannot otherwise retain the
 * earlier press edges or remember that a crater should outlive the burst. */
static uint32_t dp_seen_presses;
static uint32_t dp_last_event_ms;
static uint32_t dp_drop_ms;
static uint8_t dp_burst_count;
static bool dp_primed;
static bool dp_burst_latched;
static bool dp_deployed;

static uint8_t dp_hash(uint32_t n) {
    return (uint8_t)((n * 2654435761u + 97u) >> 24);
}

static uint32_t dp_total_presses(const kso_state_t *s) {
    if (s->left_presses > 0xFFFFFFFFu - s->right_presses) return 0xFFFFFFFFu;
    return s->left_presses + s->right_presses;
}

static bool dp_recent_press(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed;
    if (s->last_press_ms == 0u) return false;
    elapsed = s->now_ms - s->last_press_ms;
    if (elapsed >= DP_BURST_WINDOW_MS) return false;
    *age = elapsed;
    return true;
}

static void dp_note_drop(uint32_t event_ms) {
    dp_deployed = true;
    dp_drop_ms = event_ms;
    dp_burst_latched = true;
}

/* Advance only from observed counter edges. Repeating an identical snapshot
 * is idempotent; a counter reset starts a fresh session without a stale pod. */
static void dp_sim_advance(const kso_state_t *s) {
    uint32_t total = dp_total_presses(s);

    if (!dp_primed) {
        uint32_t age = 0u;
        dp_primed = true;
        dp_seen_presses = total;
        dp_last_event_ms = s->last_press_ms;
        if (total >= 3u && s->wpm >= DP_COLD_BURST_WPM &&
            dp_recent_press(s, &age)) {
            dp_burst_count = 3u;
            dp_note_drop(s->last_press_ms);
        }
        return;
    }

    if (total < dp_seen_presses) {
        dp_seen_presses = total;
        dp_last_event_ms = s->last_press_ms;
        dp_drop_ms = 0u;
        dp_burst_count = 0u;
        dp_burst_latched = false;
        dp_deployed = false;
        return;
    }

    if (total > dp_seen_presses) {
        uint32_t event_ms = s->last_press_ms != 0u ? s->last_press_ms : s->now_ms;
        uint32_t gap = event_ms - dp_last_event_ms;
        uint32_t count;

        /* A long gap or a backwards timestamp starts a new burst. A batch of
         * counter edges is placed at the latest timestamp, the only time the
         * ABI exposes for that batch. */
        if (dp_burst_count == 0u || gap > DP_BURST_WINDOW_MS ||
            gap > 0x80000000u) {
            dp_burst_count = 0u;
            dp_burst_latched = false;
        }
        count = (uint32_t)dp_burst_count + (total - dp_seen_presses);
        dp_burst_count = count >= 3u ? 3u : (uint8_t)count;
        if (dp_burst_count >= 3u && !dp_burst_latched) dp_note_drop(event_ms);

        dp_last_event_ms = event_ms;
        dp_seen_presses = total;
    }

    /* Silence rearms the burst detector, but never clears the deployed
     * crater. Unsigned subtraction keeps the millisecond wrap well-defined. */
    {
        uint32_t silent = s->now_ms - dp_last_event_ms;
        if (dp_seen_presses != 0u && silent > DP_BURST_WINDOW_MS &&
            silent < 0x80000000u) {
            dp_burst_count = 0u;
            dp_burst_latched = false;
        }
    }
}

static const char *dp_fmt_u32(char *buf, uint32_t value) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0u && i > 0);
    return buf + i;
}

static void dp_draw_u32_centered(kso_canvas_t *c, int cx, int y, uint32_t value) {
    char buf[11];
    kso_draw_text_centered(c, cx, y, dp_fmt_u32(buf, value), true);
}

static void dp_draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t value) {
    char buf[11];
    const char *text = dp_fmt_u32(buf, value);
    kso_draw_text(c, right - kso_text_width(text), y, text, true);
}

/* The same original mask is used for the falling pod and the rack pods. */
static void dp_pod(kso_canvas_t *c, int x, int y) {
    kso_blit_mask(c, x, y, DP_POD_W, DP_POD_H, &DP_POD_MASK[0][0], true);

    /* A dark, rectangular viewport slit and two panel seams keep the filled
     * silhouette readable at OLED scale without copying any existing design. */
    kso_fill_rect(c, x + 4, y + 11, 8, 3, false);
    kso_rect(c, x + 4, y + 11, 8, 3, true);
    kso_hline(c, x + 4, y + 17, 8, false);
    kso_hline(c, x + 5, y + 21, 6, false);
    kso_px(c, x + 2, y + 9, false);
    kso_px(c, x + 13, y + 9, false);
}

/* Closed sine-plotted ellipse; all curved motion uses the SDK's integer sine. */
static void dp_ring(kso_canvas_t *c, int cx, int cy, int rx, int ry,
                    uint32_t phase) {
    int px;
    int py;
    if (rx <= 0 || ry <= 0) return;
    px = cx + kso_sin32(phase) * rx / 127;
    py = cy + kso_sin32(phase + 8u) * ry / 127;
    for (uint32_t i = 1u; i <= 32u; i++) {
        uint32_t p = phase + i;
        int x = cx + kso_sin32(p) * rx / 127;
        int y = cy + kso_sin32(p + 8u) * ry / 127;
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
}

static void dp_starfield(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 12u; i++) {
        uint8_t hx = dp_hash(i * 17u + 1u);
        uint8_t hy = dp_hash(i * 29u + 7u);
        int x = (int)(hx & 63u);
        int y = 25 + (int)(hy & 63u);
        int twinkle = kso_sin32(now_ms / 350u + i * 5u);
        if (twinkle > -110) {
            kso_px(c, x, y, true);
            if (twinkle > 110) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
            }
        }
    }
}

static void dp_ground(kso_canvas_t *c) {
    kso_hline(c, 0, DP_GROUND_Y, 64, true);
    for (uint32_t i = 0u; i < 10u; i++) {
        uint8_t h = dp_hash(i * 31u + 5u);
        int x = (int)(h & 63u);
        int y = DP_GROUND_Y - 1 - (int)(h >> 7);
        kso_px(c, x, y, true);
        if ((h & 3u) == 0u) kso_px(c, x + 1, y, true);
    }
}

/* A dark angular bowl with a broken rim, rather than a copied explosion
 * sprite. It is redrawn after every impact and remains on later snapshots. */
static void dp_crater(kso_canvas_t *c) {
    kso_fill_rect(c, 19, DP_GROUND_Y - 1, 27, 12, false);
    kso_line(c, 17, DP_GROUND_Y, 23, DP_GROUND_Y + 4, true);
    kso_line(c, 23, DP_GROUND_Y + 4, 29, DP_GROUND_Y + 9, true);
    kso_line(c, 29, DP_GROUND_Y + 9, 38, DP_GROUND_Y + 9, true);
    kso_line(c, 38, DP_GROUND_Y + 9, 44, DP_GROUND_Y + 4, true);
    kso_line(c, 44, DP_GROUND_Y + 4, 49, DP_GROUND_Y, true);
    kso_line(c, 22, DP_GROUND_Y + 2, 28, DP_GROUND_Y + 6, true);
    kso_line(c, 36, DP_GROUND_Y + 6, 43, DP_GROUND_Y + 2, true);
    kso_line(c, 28, DP_GROUND_Y + 6, 32, DP_GROUND_Y + 8, true);
    kso_line(c, 32, DP_GROUND_Y + 8, 36, DP_GROUND_Y + 6, true);
    kso_px(c, 16, DP_GROUND_Y - 1, true);
    kso_px(c, 50, DP_GROUND_Y - 1, true);
    kso_px(c, 25, DP_GROUND_Y + 10, true);
    kso_px(c, 40, DP_GROUND_Y + 10, true);
}

static void dp_reticle(kso_canvas_t *c, uint32_t now_ms) {
    int cy = 65 + kso_sin32(now_ms / 400u) * 2 / 127;
    dp_ring(c, 32, cy, 13, 13, 0u);
    kso_hline(c, 14, cy, 8, true);
    kso_hline(c, 42, cy, 8, true);
    kso_vline(c, 32, cy - 19, 7, true);
    kso_vline(c, 32, cy + 13, 7, true);
    kso_fill_circle(c, 32, cy, 2, true);
    /* Three original chevrons mark the drop corridor. */
    for (int i = 0; i < 3; i++) {
        int y = 29 + i * 7;
        kso_line(c, 27, y, 32, y + 4, true);
        kso_line(c, 32, y + 4, 37, y, true);
    }
}

static void dp_burst_meter(kso_canvas_t *c) {
    kso_draw_text(c, 2, 21, "BURST", true);
    for (uint32_t i = 0u; i < 3u; i++) {
        int x = 44 + (int)i * 6;
        kso_rect(c, x, 21, 4, 6, true);
        if (i < dp_burst_count) kso_fill_rect(c, x + 1, 22, 2, 4, true);
    }
}

/* Hashed, checker-thinned particles above the falling pod. */
static void dp_trail(kso_canvas_t *c, int top, uint32_t age, uint32_t seed) {
    /* Bayer-dithered density: the trail thins as the pod accelerates. */
    int opacity = 12 - (int)(age * 10u / DP_DESCENT_MS);
    for (uint32_t i = 0u; i < 24u; i++) {
        uint8_t h = dp_hash(seed + i * 13u);
        int x = 32 + (int)(h % 5u) - 2;
        int y = top - 2 - (int)i * 3;
        if (bayer_lit(x, y, opacity)) {
            kso_px(c, x, y, true);
            if ((h & 0x80u) != 0u) kso_px(c, x + 1, y - 1, true);
        }
    }
    /* Short dashed speed rails make the descent read as fast, not floating. */
    for (int side = -1; side <= 1; side += 2) {
        for (int j = 0; j < 5; j++) {
            int x = 32 + side * 10;
            int y = top - 4 - j * 7;
            kso_line(c, x, y, x, y + 3, true);
        }
    }
}

static void dp_debris(kso_canvas_t *c, uint32_t age, uint32_t seed) {
    if (age >= DP_DEBRIS_MS) return;
    /* Ease-out throw against integer gravity; the last 300 ms Bayer-fade. */
    int opacity = 16;
    if (age >= 800u) {
        opacity = 16 - ease_in((int)((age - 800u) * 256u / 300u)) * 16 / 256;
    }
    for (uint32_t i = 0u; i < 12u; i++) {
        uint8_t h = dp_hash(seed + i * 37u);
        uint32_t phase = i * 2u + (h & 7u);
        int dx = kso_sin32(phase);
        int dy = kso_sin32(phase + 8u);
        uint32_t speed = 30u + (uint32_t)(h % 30u);
        int dist = ease_out((int)(age * 256u / DP_DEBRIS_MS)) * (int)speed / 256;
        int gravity = (int)(age * age / 22000u);
        int x = 32 + dx * dist / 127;
        int y = DP_GROUND_Y - 3 + dy * dist / 127 + gravity;
        int size = 1 + (h >> 7);
        if (bayer_lit(x, y, opacity)) {
            kso_fill_rect(c, x, y, size, size, true);
        }
    }
}

static void dp_impact(kso_canvas_t *c, uint32_t age, uint32_t seed) {
    if (age < DP_FLASH_MS) {
        int radius = 3 + (int)(age / 50u);
        int opacity = 16;
        if (age >= 100u) {
            /* Exit fade accelerates away through the Bayer matrix. */
            opacity = 16 - ease_in((int)((age - 100u) * 256u / 100u)) * 16 / 256;
        }
        kso_fill_circle(c, 32, DP_GROUND_Y - 2, radius, true);
        for (uint32_t i = 0u; i < 8u; i++) {
            uint32_t phase = i * 4u + (seed & 3u);
            int dx = kso_sin32(phase);
            int dy = kso_sin32(phase + 8u);
            int inner = 4 + (int)(age / 100u);
            int outer = inner + 6;
            int x1 = 32 + dx * outer / 127;
            int y1 = DP_GROUND_Y - 2 + dy * outer / 127;
            if (bayer_lit(x1, y1, opacity)) {
                kso_line(c, 32 + dx * inner / 127, DP_GROUND_Y - 2 + dy * inner / 127,
                         x1, y1, true);
            }
        }
    }

    if (age < DP_RING_MS) {
        /* Ease-out expansion: the shock ring decelerates as it grows. */
        int p = ease_out((int)(age * 256u / DP_RING_MS));
        int rx = 5 + p * 28 / 256;
        int ry = 2 + p * 9 / 256;
        dp_ring(c, 32, DP_GROUND_Y - 1, rx, ry, age / 100u);
    }
    dp_debris(c, age, seed);
}

/* The column never times out after impact. Its rise is capped, while the
 * sine sway and sparse dither continue to be sampled on event redraws. */
static void dp_smoke(kso_canvas_t *c, uint32_t impact_age, uint32_t now_ms,
                     uint32_t seed) {
    for (uint32_t i = 0u; i < 8u; i++) {
        /* Support stagger: puffs are born 100 ms apart, capped at 500 ms. */
        uint32_t birth = i < 5u ? i * 100u : 500u;
        uint32_t local;
        uint8_t h;
        int rise;
        int sway;
        int x;
        int y;
        int opacity;
        if (impact_age < birth) continue;
        local = impact_age - birth;
        if (local > 1200u) local = 1200u;
        h = dp_hash(seed + i * 29u + 11u);
        /* Ease-out rise: the column decelerates as it climbs. */
        rise = ease_out((int)(local * 256u / 1200u)) * 18 / 256;
        sway = kso_sin32(now_ms / 160u + i * 3u) * (2 + (int)i / 2) / 127;
        x = 32 + (int)(h % 5u) - 2 + sway;
        y = DP_GROUND_Y - 7 - (int)i * 6 - rise;
        /* Bayer fade with a density floor: the column never fully winks out. */
        opacity = 16 - ease_in((int)(local * 256u / 1200u)) * 12 / 256;
        if (bayer_lit(x, y, opacity)) {
            kso_px(c, x, y, true);
            if ((h & 0x80u) == 0u) kso_px(c, x + 1, y - 1, true);
        }
    }
    /* A few fixed embers keep the column visible even between redraws. */
    for (int y = DP_GROUND_Y - 12; y > 38; y -= 7) {
        if ((y & 1) == 0) kso_px(c, 32, y, true);
    }
}

static void dp_bay_doors(kso_canvas_t *c) {
    kso_rect(c, 1, 23, 62, 70, true);

    /* Two angled leaves are open toward the outside edges. */
    kso_line(c, 2, 25, 14, 33, true);
    kso_line(c, 14, 33, 10, 82, true);
    kso_line(c, 10, 82, 2, 90, true);
    kso_line(c, 2, 25, 2, 90, true);
    kso_line(c, 62, 25, 50, 33, true);
    kso_line(c, 50, 33, 54, 82, true);
    kso_line(c, 54, 82, 62, 90, true);
    kso_line(c, 62, 25, 62, 90, true);

    /* Hinges and diagonal hazard cuts are geometric bay details. */
    for (int i = 0; i < 4; i++) {
        int y = 38 + i * 11;
        kso_line(c, 4, y, 9, y + 5, true);
        kso_line(c, 60, y, 55, y + 5, true);
        kso_px(c, 3, y + 7, true);
        kso_px(c, 61, y + 7, true);
    }
    kso_fill_rect(c, 5, 27, 4, 3, true);
    kso_fill_rect(c, 55, 27, 4, 3, true);
    kso_fill_rect(c, 5, 86, 4, 3, true);
    kso_fill_rect(c, 55, 86, 4, 3, true);
}

static void dp_rack(kso_canvas_t *c, bool deployed) {
    for (uint32_t i = 0u; i < 3u; i++) {
        int x = 2 + (int)i * 21;
        kso_rect(c, x, 39, 18, 38, true);
        kso_hline(c, x + 3, 36, 12, true);
        kso_hline(c, x + 3, 78, 12, true);

        if (deployed && i == 1u) {
            /* The missing center pod leaves a dark, dotted empty cradle. */
            kso_fill_rect(c, x + 2, 42, 14, 32, false);
            for (int y = 44; y < 73; y += 4) {
                kso_px(c, x + 4, y, true);
                kso_px(c, x + 14, y, true);
            }
            kso_draw_text_centered(c, x + 9, 56, "OUT", true);
        } else {
            dp_pod(c, x + 1, 43);
        }
        kso_draw_text_centered(c, x + 9, 80,
                               i == 0u ? "1" : (i == 1u ? "2" : "3"), true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = dp_deployed ? s->now_ms - dp_drop_ms : 0xFFFFFFFFu;
    uint32_t seed = dp_drop_ms ^ (dp_seen_presses * 17u);

    dp_starfield(c, s->now_ms);
    dp_ground(c);

    if (!dp_deployed) {
        dp_reticle(c, s->now_ms);
    } else if (age < DP_DESCENT_MS) {
        /* Ease-in descent: slow release, then gravity accelerates the pod
         * (the ease-in curve is the anticipation beat). A 3 px pip on the
         * ground anticipates the impact one frame early. */
        int p = ease_in((int)(age * 256u / DP_DESCENT_MS));
        int top = DP_POD_START_Y + (DP_POD_END_Y - DP_POD_START_Y) * p / 256;
        if (age >= DP_DESCENT_MS - 100u) {
            kso_px(c, 31, DP_GROUND_Y - 1, true);
            kso_px(c, 32, DP_GROUND_Y - 1, true);
            kso_px(c, 33, DP_GROUND_Y - 1, true);
        }
        dp_trail(c, top, age, seed);
        dp_pod(c, 24, top);
    } else {
        uint32_t impact_age = age - DP_DESCENT_MS;
        dp_crater(c);
        dp_impact(c, impact_age, seed);
        dp_smoke(c, impact_age, s->now_ms, seed);
    }

    dp_burst_meter(c);

    /* Protect the fixed readouts from the inbound trail and impact debris. */
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_draw_text_centered(c, 32, 2, "DROP POD", true);
    if (!dp_deployed) {
        kso_draw_text_centered(c, 32, 11, "STANDBY", true);
    } else if (age < DP_DESCENT_MS) {
        kso_draw_text_centered(c, 32, 11, "INBOUND", true);
    } else if (age < DP_DESCENT_MS + DP_FLASH_MS) {
        kso_draw_text_centered(c, 32, 11, "IMPACT", true);
    } else {
        kso_draw_text_centered(c, 32, 11, "DEPLOYED", true);
    }

    kso_fill_rect(c, 0, 116, 64, 12, false);
    kso_hline(c, 2, 116, 60, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    dp_draw_u32_right(c, 62, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = dp_deployed ? s->now_ms - dp_drop_ms : 0xFFFFFFFFu;

    dp_bay_doors(c);
    dp_rack(c, dp_deployed);

    /* A small launch indicator sits above the rack while the pod is away. */
    if (dp_deployed && age < DP_DESCENT_MS) {
        /* Support stagger: launch chevrons light 100 ms apart (400 ms cap). */
        for (int i = 0; i < 4; i++) {
            int y = 25 + i * 3;
            if (age < (uint32_t)i * 100u) continue;
            kso_px(c, 30, y, true);
            kso_px(c, 34, y, true);
        }
        kso_line(c, 29, 36, 32, 39, true);
        kso_line(c, 32, 39, 35, 36, true);
    }

    kso_draw_marquee_centered(c, 4, 56, 96, "DEPLOY // DROP POD",
                              s->now_ms, true);
    kso_hline(c, 4, 106, 56, true);

    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_draw_text_centered(c, 32, 2, "LAUNCH BAY", true);
    if (!dp_deployed) {
        kso_draw_text_centered(c, 32, 11, "READY", true);
    } else if (age < DP_DESCENT_MS) {
        kso_draw_text_centered(c, 32, 11, "POD AWAY", true);
    } else {
        kso_draw_text_centered(c, 32, 11, "BAY OPEN", true);
    }

    kso_fill_rect(c, 0, 109, 64, 19, false);
    kso_draw_text_centered(c, 32, 110, "TROOPS", true);
    dp_draw_u32_centered(c, 32, 120, dp_total_presses(s));
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    dp_sim_advance(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
