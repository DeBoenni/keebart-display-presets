// Animation: balanced
/*
 * PoC 930 — "Press Constellation" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: one-shot eased beats on each press, then the map holds
 * still. Every pixel is derived from the state snapshot plus now_ms; the
 * only retained state is the eased bridge length. Each half owns a 64-slot
 * cyclic star map. The press counter selects the next hash-placed slot, the
 * newest five positions are linked, and slots lit by earlier presses remain
 * as a typing signature. The layer selects one of four regions in the map.
 *
 * Left:  left-seeded stars, hairline links between recent stars, an L probe
 *        marker, and a clipped last-key label beside the newest star.
 * Right: a differently seeded map with its own recent constellation and a
 *        dotted L/R bridge whose length follows the relative press counts.
 *
 * Motion: ease-out family for every entrance; ease-in-out for the bridge
 *         reposition; linear only inside the slow twinkle loop (texture).
 *         Hero:    the newest star — it ignites on each press: radius pops
 *                  0->2 on an ease-out over 200 ms while its cross rays
 *                  Bayer-fade in, and the hairline link to the previous
 *                  star grows toward it on the same curve.
 *         Support: the key label and probe marker fade in 100 ms after the
 *                  star lands (follow-through), the probe line growing from
 *                  the star on an ease-out; recent stars decay in brightness
 *                  on a per-age stagger; the L/R bridge eases to its new
 *                  length over 300 ms (ease-in-out).
 *         Texture: the unlit chart stars twinkle subliminally — a slow sine
 *                  modulates their Bayer dither density, never a hard blink.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define CS_SLOTS          64u
#define CS_RECENT         5u
#define CS_KEY_CHARS      5
#define CS_KEY_WIDTH      (CS_KEY_CHARS * 6 - 1)
#define CS_BRIDGE_MAX     44

#define CS_MAP_X          2
#define CS_MAP_Y          14
#define CS_MAP_W          60
#define CS_MAP_H          78
#define CS_REGION_W       26
#define CS_REGION_H       32

#define CS_IGNITE_MS      200u
#define CS_LABEL_DELAY_MS 100u
#define CS_LABEL_FADE_MS  200u
#define CS_BRIDGE_MS      300u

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

/* Symmetric ease-in-out built on the half-sine. Maps [0,256] to [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;
    return 128 - (kso_sin32((uint32_t)(phase + 8)) * 128) / 127;
}

/* Wrap-safe press age; false when the timestamp is unknown or future. */
static bool cs_press_age(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || elapsed > 0x7fffffffu) return false;
    *age = elapsed;
    return true;
}

/* Unsigned mixing is intentional: counter seeds wrap deterministically. */
static uint32_t cs_hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 2654435761u;
    x ^= x >> 13;
    x *= 2246822519u;
    x ^= x >> 16;
    return x;
}

/* Four quadrants: layer 0..3 selects the region containing new stars. */
static void cs_region_origin(uint32_t region, int *x, int *y) {
    *x = 4 + (int)(region & 1u) * 30;
    *y = 18 + (int)(region >> 1) * 38;
}

/* Hash-place a star inside one region, leaving a one-pixel margin. */
static void cs_region_star_xy(uint32_t seed, uint32_t region, bool right,
                              int *x, int *y) {
    uint32_t side_salt = right ? 0x9e3779b9u : 0x85ebca6bu;
    uint32_t h = cs_hash32(seed * 2654435761u + side_salt + region * 97u);
    int rx, ry;
    cs_region_origin(region, &rx, &ry);
    *x = rx + 1 + (int)(h % (uint32_t)(CS_REGION_W - 2));
    *y = ry + 1 + (int)((h >> 8) % (uint32_t)(CS_REGION_H - 2));
}

/* A press retains its slot position when the 64-slot signature wraps. */
static void cs_star_xy(uint32_t press, uint8_t layer, bool right, int *x, int *y) {
    uint32_t region = (uint32_t)layer & 3u;
    cs_region_star_xy(press % CS_SLOTS, region, right, x, y);
}

/* Draw text with an explicit rectangular clip, including partial glyphs.
 * level 0..16 gates every pixel through the Bayer dither for fades. */
static void cs_draw_text_clipped(kso_canvas_t *c, int x, int y, const char *text,
                                 int clip_x, int clip_y, int clip_w, int clip_h,
                                 int level) {
    for (int i = 0; i < CS_KEY_CHARS && text[i] != '\0'; i++) {
        unsigned char u = (unsigned char)text[i];
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                int px = x + i * 6 + col;
                int py = y + row;
                if ((bits & (uint8_t)(1u << row)) != 0u &&
                    px >= clip_x && px < clip_x + clip_w &&
                    py >= clip_y && py < clip_y + clip_h &&
                    fade_hit(px, py, level)) {
                    kso_px(c, px, py, true);
                }
            }
        }
    }
}

/* Decimal readout for the small footer; the map uses the full counter. */
static void cs_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void cs_draw_counts(kso_canvas_t *c, const kso_state_t *s) {
    /* Three digits keep both live counters inside the 64-pixel footer. */
    kso_draw_text(c, 2, 121, "L", true);
    cs_draw_u32(c, 10, 121, s->left_presses % 1000u);
    kso_draw_text(c, 36, 121, "R", true);
    cs_draw_u32(c, 44, 121, s->right_presses % 1000u);
}

/* Follow-through fade level for annotations: hidden for the first 100 ms
 * after a press, then Bayer-fading in over 200 ms. */
static int cs_label_level(bool have_press, uint32_t page) {
    if (!have_press) return 16;
    if (page < CS_LABEL_DELAY_MS) return 0;
    if (page >= CS_LABEL_DELAY_MS + CS_LABEL_FADE_MS) return 16;
    return (int)((page - CS_LABEL_DELAY_MS) * 16u / CS_LABEL_FADE_MS);
}

/* Draw the shared map and return the newest star (or the empty-map probe). */
static void cs_draw_map(kso_canvas_t *c, const kso_state_t *s, uint32_t presses,
                        bool right, int *newest_x, int *newest_y) {
    uint8_t layer = s->layer;
    uint32_t region = (uint32_t)layer & 3u;
    uint32_t page = 0u;
    bool have_press = cs_press_age(s, &page);
    int rx, ry;
    cs_region_origin(region, &rx, &ry);

    /* Chart frame and the four region boundaries. */
    kso_rect(c, CS_MAP_X, CS_MAP_Y, CS_MAP_W, CS_MAP_H, true);
    kso_vline(c, 32, CS_MAP_Y + 1, CS_MAP_H - 2, true);
    kso_hline(c, CS_MAP_X + 1, 53, CS_MAP_W - 2, true);

    /* Unlit chart stars twinkle subliminally (texture): a slow sine
     * modulates their Bayer density — never a hard on/off blink. */
    for (uint32_t r = 0; r < 4u; r++) {
        for (uint32_t i = 0; i < 4u; i++) {
            uint32_t seed = 256u + r * 11u + i;
            int x, y;
            cs_region_star_xy(seed, r, right, &x, &y);
            int level = 8 + (kso_sin32(s->now_ms / 500u + seed) * 6) / 127;
            if (fade_hit(x, y, level)) kso_px(c, x, y, true);
            if ((cs_hash32(seed + (right ? 17u : 29u)) & 3u) == 0u) {
                if (fade_hit(x + 1, y, level)) kso_px(c, x + 1, y, true);
            }
        }
    }

    /* Corner brackets identify the layer's active region without filling it. */
    kso_hline(c, rx - 2, ry - 2, 7, true);
    kso_vline(c, rx - 2, ry - 2, 7, true);
    kso_hline(c, rx + CS_REGION_W - 5, ry - 2, 7, true);
    kso_vline(c, rx + CS_REGION_W + 1, ry - 2, 7, true);
    kso_hline(c, rx - 2, ry + CS_REGION_H + 1, 7, true);
    kso_vline(c, rx - 2, ry + CS_REGION_H - 4, 7, true);
    kso_hline(c, rx + CS_REGION_W - 5, ry + CS_REGION_H + 1, 7, true);
    kso_vline(c, rx + CS_REGION_W + 1, ry + CS_REGION_H - 4, 7, true);

    /* Persistent signature: once lit, a slot stays lit as presses advance. */
    for (uint32_t slot = 0; slot < CS_SLOTS; slot++) {
        if (presses >= CS_SLOTS || slot < presses) {
            int x, y;
            cs_region_star_xy(slot, region, right, &x, &y);
            kso_px(c, x, y, true);
            if ((slot & 7u) == 0u) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y - 1, true);
                kso_px(c, x, y + 1, true);
            }
        }
    }

    /* Hairline constellation links join only the newest five presses. The
     * newest link grows from the older star toward the igniting star. */
    uint32_t recent = presses < CS_RECENT ? presses : CS_RECENT;
    for (uint32_t age = 0; age + 1u < recent; age++) {
        uint32_t newer = presses - 1u - age;
        uint32_t older = newer - 1u;
        int x0, y0, x1, y1;
        cs_star_xy(newer, layer, right, &x0, &y0);
        cs_star_xy(older, layer, right, &x1, &y1);
        if (age == 0u && have_press && page < CS_IGNITE_MS) {
            int p = ease_out((int)(page * 256u / CS_IGNITE_MS));
            int mx = x1 + (x0 - x1) * p / 256;
            int my = y1 + (y0 - y1) * p / 256;
            kso_line(c, x1, y1, mx, my, true);
        } else {
            kso_line(c, x0, y0, x1, y1, true);
        }
    }

    /* Recent stars: the newest ignites (radius pops on an ease-out, cross
     * rays Bayer-fade in); older ones decay on a per-age stagger. */
    for (uint32_t age = 0; age < recent; age++) {
        uint32_t press = presses - 1u - age;
        int x, y;
        cs_star_xy(press, layer, right, &x, &y);
        if (age == 0u) {
            int r = 2;
            int level = 16;
            if (have_press && page < CS_IGNITE_MS) {
                r = (ease_out((int)(page * 256u / CS_IGNITE_MS)) * 2) / 256;
                level = (int)(page * 16u / CS_IGNITE_MS);
            }
            if (r > 0) kso_fill_circle(c, x, y, r, true);
            if (fade_hit(x - 2, y, level)) kso_px(c, x - 2, y, true);
            if (fade_hit(x + 2, y, level)) kso_px(c, x + 2, y, true);
            if (fade_hit(x, y - 2, level)) kso_px(c, x, y - 2, true);
            if (fade_hit(x, y + 2, level)) kso_px(c, x, y + 2, true);
            *newest_x = x;
            *newest_y = y;
        } else {
            int level = 16 - (int)age * 3;
            for (int dx = -1; dx <= 0; dx++) {
                for (int dy = -1; dy <= 0; dy++) {
                    if (fade_hit(x + dx, y + dy, level)) kso_px(c, x + dx, y + dy, true);
                }
            }
        }
    }

    if (recent == 0u) {
        /* Empty maps still have a definite probe location for the annotations. */
        *newest_x = rx + CS_REGION_W / 2;
        *newest_y = ry + CS_REGION_H / 2;
        kso_rect(c, *newest_x - 2, *newest_y - 2, 5, 5, true);
    }
}

static int cs_bridge_length(const kso_state_t *s) {
    uint64_t total = (uint64_t)s->left_presses + (uint64_t)s->right_presses;
    if (total == 0u) return CS_BRIDGE_MAX / 2;
    int length = (int)((uint64_t)s->right_presses * (uint64_t)CS_BRIDGE_MAX / total);
    return length < 2 ? 2 : length;
}

/* The bridge repositions on an ease-in-out over 300 ms, starting from
 * wherever it currently is when the target changes. */
static struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} cs_bridge;

static int cs_bridge_eased(const kso_state_t *s, int target) {
    if (cs_bridge.primed == 0u || cs_bridge.target != target) {
        cs_bridge.from = cs_bridge.primed ? cs_bridge.shown : target;
        cs_bridge.target = target;
        cs_bridge.ms = s->now_ms;
        cs_bridge.primed = 1u;
    }
    uint32_t age = s->now_ms - cs_bridge.ms;
    uint32_t t = age > CS_BRIDGE_MS ? CS_BRIDGE_MS : age;
    int p = ease_in_out((int)(t * 256u / CS_BRIDGE_MS));
    cs_bridge.shown = cs_bridge.from + (target - cs_bridge.from) * p / 256;
    return cs_bridge.shown;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int nx, ny;
    uint32_t page = 0u;
    bool have_press = cs_press_age(s, &page);
    kso_draw_text_centered(c, 32, 2, "L MAP", true);
    kso_hline(c, 2, 11, 60, true);
    cs_draw_map(c, s, s->left_presses, false, &nx, &ny);

    /* Put the key on the side with room, clipped before it reaches the star.
     * Follow-through: the label fades in 100 ms after the star ignites. */
    bool key_right = nx <= 30;
    int key_x = key_right ? nx + 4 : nx - 4 - CS_KEY_WIDTH;
    int key_clip_x = key_right ? nx + 4 : 3;
    int key_clip_w = key_right ? 62 - (nx + 4) : nx - 4 - 3;
    bool key_below = ny <= 78;
    int key_y = key_below ? ny + 4 : ny - 11;
    const char *key = s->last_key[0] ? s->last_key : "-";
    int level = cs_label_level(have_press, page);
    if (key_clip_w > 0 && level > 0) {
        cs_draw_text_clipped(c, key_x, key_y, key,
                             key_clip_x, CS_MAP_Y + 1, key_clip_w, CS_MAP_H - 2,
                             level);
    }

    /* The L probe sits on the opposite vertical side of the newest star; its
     * line grows from the star on an ease-out, then the label lands. */
    int probe_x = key_right ? nx - 8 : nx + 4;
    int probe_y = key_below ? ny - 9 : ny + 4;
    if (probe_x < 2) probe_x = 2;
    if (probe_x > 56) probe_x = 56;
    if (probe_y < 16) probe_y = 16;
    if (probe_y > 83) probe_y = 83;
    if (!have_press || page >= CS_LABEL_DELAY_MS + CS_LABEL_FADE_MS) {
        kso_line(c, nx, ny, probe_x + 2, probe_y + 3, true);
        kso_draw_text(c, probe_x, probe_y, "L", true);
    } else if (page >= CS_LABEL_DELAY_MS) {
        int p = ease_out((int)((page - CS_LABEL_DELAY_MS) * 256u / CS_LABEL_FADE_MS));
        int ex = nx + (probe_x + 2 - nx) * p / 256;
        int ey = ny + (probe_y + 3 - ny) * p / 256;
        kso_line(c, nx, ny, ex, ey, true);
    }

    char region_label[2] = { (char)('0' + (s->layer & 3u)), '\0' };
    kso_draw_text(c, 2, 99, "REGION", true);
    kso_draw_text(c, 44, 99, region_label, true);
    kso_draw_text(c, 2, 109, "SIGNATURE", true);
    cs_draw_counts(c, s);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int nx, ny;
    uint32_t page = 0u;
    bool have_press = cs_press_age(s, &page);
    kso_draw_text_centered(c, 32, 2, "R MAP", true);
    kso_hline(c, 2, 11, 60, true);
    cs_draw_map(c, s, s->right_presses, true, &nx, &ny);

    /* A small R marker distinguishes the newest right-hand star; it fades in
     * 100 ms after the star ignites (follow-through). */
    int marker_x = nx > 40 ? nx - 8 : nx + 4;
    int marker_y = ny < 25 ? ny + 4 : ny - 9;
    if (marker_x < 2) marker_x = 2;
    if (marker_x > 56) marker_x = 56;
    if (marker_y < 16) marker_y = 16;
    if (marker_y > 83) marker_y = 83;
    int level = cs_label_level(have_press, page);
    if (level > 0) {
        cs_draw_text_clipped(c, marker_x, marker_y, "R", 0, 0, 64, 128, level);
    }

    /* Right share of all presses sets the dotted bridge length (2..44 px);
     * the bridge eases to its new length over 300 ms (ease-in-out). */
    int bridge = cs_bridge_eased(s, cs_bridge_length(s));
    kso_draw_text(c, 2, 98, "L", true);
    kso_draw_text(c, 56, 98, "R", true);
    kso_vline(c, 10, 102, 7, true);
    kso_vline(c, 10 + bridge, 102, 7, true);
    for (int i = 0; i <= bridge; i += 2) kso_px(c, 10 + i, 105, true);
    kso_px(c, 54, 105, true);

    kso_draw_text(c, 2, 113, "KEY", true);
    if (level > 0) {
        cs_draw_text_clipped(c, 26, 113, s->last_key[0] ? s->last_key : "-",
                             26, 111, 36, 9, level);
    }
    cs_draw_counts(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
