// Animation: always
/*
 * PoC 931 — "Cyberpunk Night Market" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Every frame is derived from now_ms and
 * the state snapshot; there is no persistent simulation state or allocation.
 * WPM and a recent key press accelerate the neon chase, drone and steam.
 *
 * Left:  layered building silhouettes with hashed lit windows, diagonal
 *        rain, alternating hollow/filled neon glyphs, and a tiny elevated
 *        train crossing a track. The street carries a WPM/energy readout.
 * Right: a noodle-stall storefront with a scrolling layer_name marquee,
 *        a four-rotor delivery drone bobbing on sin32, a steaming bowl,
 *        and a typing-driven sign chase. Last key and modifier pips report
 *        the live state.
 */
#include "oled_canvas.h"

/* Deterministic integer hash for windows, rain and street reflections. */
static uint32_t cyber_hash(uint32_t n) {
    n = n * 2654435761u + 97u;
    n ^= n >> 16;
    n *= 0x85ebca6bu;
    n ^= n >> 13;
    return n;
}

/* Typing energy is deliberately bounded so all animation divisors stay safe. */
static int cyber_energy(const kso_state_t *s) {
    int energy = (int)(s->wpm / 12u);
    if (s->now_ms - s->last_press_ms < 1800u) energy += 4;
    if (energy > 10) energy = 10;
    return energy;
}

/* A recent press and higher WPM make the chase clock run faster. */
static uint32_t cyber_chase_phase(const kso_state_t *s) {
    uint32_t wpm = s->wpm > 120u ? 120u : (uint32_t)s->wpm;
    uint32_t pace = 260u - wpm;
    if (s->now_ms - s->last_press_ms < 1200u) pace -= 80u;
    if (pace < 70u) pace = 70u;
    return s->now_ms / pace;
}

static uint32_t cyber_sign_phase(const kso_state_t *s) {
    uint32_t pace = 520u - (uint32_t)cyber_energy(s) * 25u;
    return s->now_ms / pace;
}

/* Unsigned decimal, no padding; the largest buffer is only eleven bytes. */
static void cyber_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Read one bit of the SDK's 5x7 font, including out-of-glyph neighbors. */
static bool cyber_glyph_bit(char ch, int col, int row) {
    unsigned char u = (unsigned char)ch;
    if (col < 0 || col >= 5 || row < 0 || row >= 7) return false;
    if (u < 32u || u > 126u) u = (unsigned char)'?';
    return (KSO_FONT_5X7[u - 32u][col] & (uint8_t)(1u << row)) != 0u;
}

/* Filled phases use the SDK glyph; hollow phases retain only its edge bits. */
static void cyber_neon_glyph(kso_canvas_t *c, int x, int y, char ch, bool filled) {
    if (filled) {
        kso_draw_char(c, x, y, ch, true);
        return;
    }
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (!cyber_glyph_bit(ch, col, row)) continue;
            if (!cyber_glyph_bit(ch, col - 1, row) ||
                !cyber_glyph_bit(ch, col + 1, row) ||
                !cyber_glyph_bit(ch, col, row - 1) ||
                !cyber_glyph_bit(ch, col, row + 1)) {
                kso_px(c, x + col, y + row, true);
            }
        }
    }
}

/* A dark sign plate keeps alternating hollow and filled glyphs legible. */
static void cyber_neon_sign(kso_canvas_t *c, int x, int y, const char *text,
                            int count, uint32_t phase) {
    if (count <= 0) return;
    int w = count * 6 + 3;
    kso_fill_rect(c, x - 2, y - 2, w, 11, false);
    kso_rect(c, x - 2, y - 2, w, 11, true);
    for (int i = 0; i < count; i++) {
        bool filled = ((phase + (uint32_t)i) & 1u) != 0u;
        cyber_neon_glyph(c, x + i * 6, y, text[i], filled);
    }
}

/* Back buildings are open outlines; front buildings are solid with dark windows. */
static void cyber_building(kso_canvas_t *c, int x, int top, int w, int bottom,
                           uint32_t seed, bool solid) {
    int height = bottom - top;
    if (solid) kso_fill_rect(c, x, top, w, height, true);
    else kso_rect(c, x, top, w, height, true);

    for (int yy = top + 4; yy < bottom - 3; yy += 6) {
        for (int xx = x + 3; xx < x + w - 3; xx += 5) {
            uint32_t h = cyber_hash(seed ^ (uint32_t)(xx + 64) ^ ((uint32_t)yy << 8));
            if (solid) {
                kso_fill_rect(c, xx, yy, 2, 2, false);
                if ((h & 7u) < 3u) kso_fill_rect(c, xx, yy, 2, 2, true);
            } else if ((h & 3u) == 0u) {
                kso_fill_rect(c, xx, yy, 2, 2, true);
            }
        }
    }
    if (solid) kso_rect(c, x, top, w, height, true);
    if ((seed & 1u) != 0u) {
        int antenna_x = x + w / 2;
        kso_vline(c, antenna_x, top - 5, 5, true);
        kso_px(c, antenna_x, top - 6, true);
    }
}

/* Short diagonal drops use hashed x, phase, speed and length. */
static void cyber_rain(kso_canvas_t *c, uint32_t now_ms, uint32_t seed,
                       int count, int top, int bottom) {
    int span = bottom - top + 12;
    for (int i = 0; i < count; i++) {
        uint32_t h = cyber_hash(seed + (uint32_t)i * 17u);
        int x = (int)(h % 72u) - 4;
        uint32_t speed = 22u + ((h >> 8) % 24u);
        uint32_t offset = (h >> 16) % (uint32_t)span;
        int y = top - 6 + (int)((now_ms / speed + offset) % (uint32_t)span);
        int len = 3 + (int)((h >> 24) & 3u);
        kso_line(c, x, y, x - 2, y + len, true);
    }
}

/* The train is a clipped rect with a dark window band and two wheel dots. */
static void cyber_train(kso_canvas_t *c, uint32_t now_ms) {
    int x = -16 + (int)((now_ms / 55u + 7u) % 92u);
    kso_hline(c, x + 1, 23, 13, true);
    kso_fill_rect(c, x, 24, 15, 6, true);
    kso_fill_rect(c, x + 2, 26, 11, 2, false);
    for (int i = 0; i < 3; i++) {
        kso_fill_rect(c, x + 2 + i * 4, 26, 2, 2, true);
    }
    kso_px(c, x + 3, 31, true);
    kso_px(c, x + 11, 31, true);
}

/* A row of neon dots; SHIFT reverses it and CTRL adds a trailing dot. */
static void cyber_chase(kso_canvas_t *c, int x, int y, int count,
                        uint32_t phase, uint8_t mods) {
    if (count <= 0) return;
    uint32_t step = phase % (uint32_t)count;
    int active = (mods & KSO_MOD_SHIFT) ? count - 1 - (int)step : (int)step;
    int trail = (mods & KSO_MOD_SHIFT) ? (active + count - 1) % count
                                       : (active + 1) % count;
    for (int i = 0; i < count; i++) {
        bool lit = i == active || ((mods & KSO_MOD_CTRL) && i == trail);
        if (lit) kso_fill_rect(c, x + i * 5, y, 3, 2, true);
        else kso_px(c, x + i * 5, y, true);
    }
}

static void cyber_mod_pips(kso_canvas_t *c, int x, int y, uint8_t mods) {
    for (int i = 0; i < 4; i++) {
        bool on = (mods & (uint8_t)(1u << i)) != 0u;
        if (on) kso_fill_rect(c, x + i * 4, y, 3, 3, true);
        else kso_rect(c, x + i * 4, y, 3, 3, true);
    }
}

/* Four armed rotor dots, a small body and a hanging delivery package. */
static void cyber_drone(kso_canvas_t *c, const kso_state_t *s, int energy) {
    uint32_t bob_pace = 240u - (uint32_t)energy * 12u;
    uint32_t rotor_pace = 160u - (uint32_t)energy * 8u;
    int cx = 32 + (kso_sin32(s->now_ms / 900u + 4u) * 6) / 127;
    int cy = 19 + (kso_sin32(s->now_ms / bob_pace) * 4) / 127;

    for (int i = 0; i < 4; i++) {
        int side = (i & 1) ? 1 : -1;
        int rx = cx + side * 11;
        int ry = cy + (i < 2 ? -5 : 3);
        kso_line(c, cx + side * 4, cy + (i < 2 ? -1 : 1), rx, ry, true);
    }
    kso_fill_rect(c, cx - 5, cy - 2, 11, 5, true);
    kso_fill_rect(c, cx - 2, cy - 1, 4, 2, false);
    kso_vline(c, cx, cy + 3, 1, true);
    kso_rect(c, cx - 2, cy + 4, 5, 4, true);
    kso_hline(c, cx - 1, cy + 5, 3, true);

    uint32_t rotor = s->now_ms / rotor_pace;
    for (int i = 0; i < 4; i++) {
        int side = (i & 1) ? 1 : -1;
        int rx = cx + side * 11;
        int ry = cy + (i < 2 ? -5 : 3);
        if (((rotor + (uint32_t)i) & 1u) == 0u) {
            kso_fill_circle(c, rx, ry, 1, true);
        } else {
            kso_px(c, rx, ry, true);
        }
    }
}

/* A cup outline, wavy noodles and three rising sine-wobbled steam wisps. */
static void cyber_bowl(kso_canvas_t *c, uint32_t now_ms, int energy) {
    uint32_t steam_pace = 260u - (uint32_t)energy * 12u;
    uint32_t steam = now_ms / steam_pace;
    for (int i = 0; i < 3; i++) {
        uint32_t rise = (steam + (uint32_t)i * 2u) % 4u;
        for (int j = 0; j < 4; j++) {
            int x = 24 + i * 8 +
                    (kso_sin32(steam + (uint32_t)i * 5u + (uint32_t)j * 2u) * 3) / 127;
            int y = 81 - j * 3 - (int)rise;
            kso_px(c, x, y, true);
            if ((j & 1) == 0) kso_px(c, x + 1, y, true);
        }
    }
    for (int i = 0; i < 7; i++) {
        int x = 20 + i * 4;
        int y = 84 + (kso_sin32(now_ms / 240u + (uint32_t)i * 3u) * 2) / 127;
        kso_px(c, x, y, true);
    }

    kso_hline(c, 17, 86, 31, true);
    kso_line(c, 17, 87, 21, 96, true);
    kso_line(c, 47, 87, 43, 96, true);
    kso_hline(c, 21, 96, 23, true);
    kso_line(c, 21, 96, 25, 99, true);
    kso_line(c, 43, 96, 39, 99, true);
    kso_hline(c, 25, 99, 15, true);
    kso_line(c, 47, 89, 52, 89, true);
    kso_vline(c, 52, 89, 5, true);
    kso_line(c, 52, 93, 44, 93, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = cyber_energy(s);
    uint32_t sign_phase = cyber_sign_phase(s);

    /* Rear outlines first, then overlapping solid foreground silhouettes. */
    cyber_building(c, -6, 44, 22, 110, 11u, false);
    cyber_building(c, 10, 35, 20, 110, 23u, false);
    cyber_building(c, 28, 48, 22, 110, 37u, false);
    cyber_building(c, 46, 32, 22, 110, 51u, false);
    cyber_building(c, -2, 73, 23, 110, 67u, true);
    cyber_building(c, 18, 61, 23, 110, 83u, true);
    cyber_building(c, 38, 78, 28, 110, 97u, true);

    cyber_rain(c, s->now_ms, 0x12u, 24 + energy, 14, 108);

    /* Elevated track, supports and the moving train. */
    kso_hline(c, 0, 32, 64, true);
    for (int x = 5; x < 64; x += 19) {
        kso_vline(c, x, 33, 7, true);
        kso_line(c, x, 40, x - 4, 44, true);
        kso_line(c, x, 40, x + 4, 44, true);
    }
    cyber_train(c, s->now_ms);

    cyber_neon_sign(c, 22, 65, "OPEN", 4, sign_phase);
    cyber_neon_sign(c, 3, 82, "24H", 3, sign_phase + 1u);
    cyber_neon_sign(c, 43, 88, "BAR", 3, sign_phase + 2u);
    cyber_chase(c, 2, 104, 12, cyber_chase_phase(s), s->mods);

    /* Wet street reflections shimmer on a sine phase. */
    kso_hline(c, 0, 112, 64, true);
    for (int i = 0; i < 7; i++) {
        uint32_t h = cyber_hash(0x700u + (uint32_t)i);
        int x = (int)(h % 61u);
        int y = 114 + (int)((h >> 8) % 3u);
        int w = 2 + (int)((h >> 16) % 5u);
        if (kso_sin32(s->now_ms / 180u + (uint32_t)i * 5u) >= -64) {
            kso_hline(c, x, y, w, true);
        }
    }

    kso_draw_text_centered(c, 32, 2, "NIGHT", true);
    kso_draw_text_centered(c, 32, 10, "MARKET", true);
    kso_draw_text(c, 2, 118, "WPM", true);
    cyber_draw_u32(c, 26, 118, s->wpm);
    for (int i = 0; i < 5; i++) {
        int x = 47 + i * 3;
        if (i < energy / 2) kso_fill_rect(c, x, 120, 2, 3, true);
        else kso_rect(c, x, 120, 2, 3, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = cyber_energy(s);
    const char *layer_name = s->layer_name[0] ? s->layer_name : "BASE";
    const char *last_key = s->last_key[0] ? s->last_key : "-";

    kso_draw_text_centered(c, 32, 2, "STALL 24", true);
    cyber_rain(c, s->now_ms + 313u, 0x51u, 12 + energy / 2, 11, 36);
    cyber_drone(c, s, energy);
    cyber_chase(c, 4, 35, 12, cyber_chase_phase(s) + 3u, s->mods);

    /* Marquee sign and a striped noodle-stall awning. */
    kso_round_rect(c, 2, 39, 60, 19, 3, true);
    kso_draw_marquee_centered(c, 5, 54, 42, layer_name, s->now_ms, true);
    kso_draw_text_centered(c, 32, 50, "NOODLES", true);
    kso_hline(c, 1, 60, 62, true);
    for (int i = 0; i < 8; i++) {
        if ((i & 1) == 0) kso_fill_rect(c, 2 + i * 8, 61, 4, 4, true);
    }
    kso_hline(c, 1, 65, 62, true);

    /* Open storefront, two small lamps and the steaming bowl. */
    kso_vline(c, 4, 66, 45, true);
    kso_vline(c, 59, 66, 45, true);
    kso_rect(c, 8, 67, 48, 34, true);
    kso_hline(c, 11, 72, 8, true);
    kso_hline(c, 45, 72, 8, true);
    kso_vline(c, 15, 72, 4, true);
    kso_vline(c, 49, 72, 4, true);
    cyber_bowl(c, s->now_ms, energy);

    kso_fill_rect(c, 3, 103, 58, 5, true);
    kso_hline(c, 7, 110, 50, true);
    kso_vline(c, 12, 108, 3, true);
    kso_vline(c, 52, 108, 3, true);

    kso_draw_text(c, 2, 118, "K", true);
    kso_draw_marquee_centered(c, 10, 36, 118, last_key, s->now_ms, true);
    cyber_mod_pips(c, 48, 119, s->mods);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
