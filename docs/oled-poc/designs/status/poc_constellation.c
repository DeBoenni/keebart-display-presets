// Animation: events
/*
 * PoC 930 — "Press Constellation" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: redraw only when a press, layer or key label changes. Every
 * pixel is derived from the state snapshot; there is no simulation state and
 * no clock-driven motion. Each half owns a 64-slot cyclic star map. The press
 * counter selects the next hash-placed slot, the newest five positions are
 * linked, and slots lit by earlier presses remain as a typing signature.
 * The layer selects one of four regions in the map.
 *
 * Left:  left-seeded stars, hairline links between recent stars, an L probe
 *        marker, and a clipped last-key label beside the newest star.
 * Right: a differently seeded map with its own recent constellation and a
 *        dotted L/R bridge whose length follows the relative press counts.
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

/* Draw text with an explicit rectangular clip, including partial glyphs. */
static void cs_draw_text_clipped(kso_canvas_t *c, int x, int y, const char *text,
                                 int clip_x, int clip_y, int clip_w, int clip_h) {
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
                    py >= clip_y && py < clip_y + clip_h) {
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

/* Draw the shared map and return the newest star (or the empty-map probe). */
static void cs_draw_map(kso_canvas_t *c, uint32_t presses, uint8_t layer,
                        bool right, int *newest_x, int *newest_y) {
    uint32_t region = (uint32_t)layer & 3u;
    int rx, ry;
    cs_region_origin(region, &rx, &ry);

    /* Chart frame and the four region boundaries. */
    kso_rect(c, CS_MAP_X, CS_MAP_Y, CS_MAP_W, CS_MAP_H, true);
    kso_vline(c, 32, CS_MAP_Y + 1, CS_MAP_H - 2, true);
    kso_hline(c, CS_MAP_X + 1, 53, CS_MAP_W - 2, true);

    /* Unlit chart stars keep all four regions visible before any typing. */
    for (uint32_t r = 0; r < 4u; r++) {
        for (uint32_t i = 0; i < 4u; i++) {
            uint32_t seed = 256u + r * 11u + i;
            int x, y;
            cs_region_star_xy(seed, r, right, &x, &y);
            kso_px(c, x, y, true);
            if ((cs_hash32(seed + (right ? 17u : 29u)) & 3u) == 0u) {
                kso_px(c, x + 1, y, true);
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

    /* Hairline constellation links join only the newest five presses. */
    uint32_t recent = presses < CS_RECENT ? presses : CS_RECENT;
    for (uint32_t age = 0; age + 1u < recent; age++) {
        uint32_t newer = presses - 1u - age;
        uint32_t older = newer - 1u;
        int x0, y0, x1, y1;
        cs_star_xy(newer, layer, right, &x0, &y0);
        cs_star_xy(older, layer, right, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }

    /* Recent stars are brighter than the persistent one-pixel archive. */
    for (uint32_t age = 0; age < recent; age++) {
        uint32_t press = presses - 1u - age;
        int x, y;
        cs_star_xy(press, layer, right, &x, &y);
        if (age == 0u) {
            kso_fill_circle(c, x, y, 1, true);
            kso_px(c, x - 2, y, true);
            kso_px(c, x + 2, y, true);
            kso_px(c, x, y - 2, true);
            kso_px(c, x, y + 2, true);
            *newest_x = x;
            *newest_y = y;
        } else {
            kso_fill_rect(c, x - 1, y - 1, 2, 2, true);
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int nx, ny;
    kso_draw_text_centered(c, 32, 2, "L MAP", true);
    kso_hline(c, 2, 11, 60, true);
    cs_draw_map(c, s->left_presses, s->layer, false, &nx, &ny);

    /* Put the key on the side with room, clipped before it reaches the star. */
    bool key_right = nx <= 30;
    int key_x = key_right ? nx + 4 : nx - 4 - CS_KEY_WIDTH;
    int key_clip_x = key_right ? nx + 4 : 3;
    int key_clip_w = key_right ? 62 - (nx + 4) : nx - 4 - 3;
    bool key_below = ny <= 78;
    int key_y = key_below ? ny + 4 : ny - 11;
    const char *key = s->last_key[0] ? s->last_key : "-";
    if (key_clip_w > 0) {
        cs_draw_text_clipped(c, key_x, key_y, key,
                             key_clip_x, CS_MAP_Y + 1, key_clip_w, CS_MAP_H - 2);
    }

    /* The L probe sits on the opposite vertical side of the newest star. */
    int probe_x = key_right ? nx - 8 : nx + 4;
    int probe_y = key_below ? ny - 9 : ny + 4;
    if (probe_x < 2) probe_x = 2;
    if (probe_x > 56) probe_x = 56;
    if (probe_y < 16) probe_y = 16;
    if (probe_y > 83) probe_y = 83;
    kso_line(c, nx, ny, probe_x + 2, probe_y + 3, true);
    kso_draw_text(c, probe_x, probe_y, "L", true);

    char region_label[2] = { (char)('0' + (s->layer & 3u)), '\0' };
    kso_draw_text(c, 2, 99, "REGION", true);
    kso_draw_text(c, 44, 99, region_label, true);
    kso_draw_text(c, 2, 109, "SIGNATURE", true);
    cs_draw_counts(c, s);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int nx, ny;
    kso_draw_text_centered(c, 32, 2, "R MAP", true);
    kso_hline(c, 2, 11, 60, true);
    cs_draw_map(c, s->right_presses, s->layer, true, &nx, &ny);

    /* A small R marker distinguishes the newest right-hand star. */
    int marker_x = nx > 40 ? nx - 8 : nx + 4;
    int marker_y = ny < 25 ? ny + 4 : ny - 9;
    if (marker_x < 2) marker_x = 2;
    if (marker_x > 56) marker_x = 56;
    if (marker_y < 16) marker_y = 16;
    if (marker_y > 83) marker_y = 83;
    kso_draw_text(c, marker_x, marker_y, "R", true);

    /* Right share of all presses sets the dotted bridge length (2..44 px). */
    int bridge = cs_bridge_length(s);
    kso_draw_text(c, 2, 98, "L", true);
    kso_draw_text(c, 56, 98, "R", true);
    kso_vline(c, 10, 102, 7, true);
    kso_vline(c, 10 + bridge, 102, 7, true);
    for (int i = 0; i <= bridge; i += 2) kso_px(c, 10 + i, 105, true);
    kso_px(c, 54, 105, true);

    kso_draw_text(c, 2, 113, "KEY", true);
    cs_draw_text_clipped(c, 26, 113, s->last_key[0] ? s->last_key : "-",
                         26, 111, 36, 9);
    cs_draw_counts(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
