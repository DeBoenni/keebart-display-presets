// Animation: always
/* MISTRAL MODEL SCENES (OLED 64x128, 1-bit). Left: ten Mistral brand-kit
 * scenes that auto-rotate every 30 s and advance manually on a Ctrl+Alt
 * keypress edge. The official pixel-cat emblem pounces at a pulsing yarn
 * ball, the Devstral code window hops across the arena with a typing
 * cursor, the Codestral retro computer does happy hops with a typing key
 * wave, the Pixtral camera bounces DVD-screensaver style and flips
 * inverted on wall hits, the Ministral flame creature jumps with a
 * flickering tip, the Magistral reading cat pulls a book from the shelf,
 * the Large 3 mountain sheds snowflakes from a drifting cloud, the
 * Medium 3 bird bobs on its branch over a shimmering rainbow, the Voxtral
 * microphone pulses sound waves, and the Timestral hourglass drains its
 * sand. Scene changes play a 300 ms top-down wipe reveal.
 * Right: typing statistics with spring-eased values — the WPM number and
 * history bars overshoot and settle, counters bounce when they change,
 * modifier and lock tags pop, the last key gets a pop box with a blinking
 * cursor, and a small ball bounces higher the faster you type. All motion
 * is procedural in now_ms, quantized to 100 ms frames (<=10 fps),
 * integer-only, no heap. Blank after 59 s idle.
 *
 * Sprites are 1-bit interpretations of the official Mistral brand assets
 * (mistral.ai/brand, Feb 2025 rebrand): the emblem is the exact 7x5
 * pixel-cat grid; the model icons are traced from the official model
 * illustrations (Devstral code window, Codestral retro computer, Pixtral
 * camera, Ministral flame creature, Magistral bookshelf cat, Large 3
 * mountain, Medium 3 bird, Voxtral microphone, Timestral hourglass).
 */
#include "oled_canvas.h"

#define FRAME_MS 100u
#define IDLE_BLANK_MS 59000u
#define SCENE_AUTO_MS 30000u
#define N_SCENES 10

/* Left arena: border rect at (1,18) 62x94 -> interior x 2..61, y 19..110.
 * Scenes draw in y 20..110 and rest on AR_FLOOR, the last interior row. */
#define AR_X 2
#define AR_Y 20
#define AR_W 60
#define AR_H 92
#define AR_FLOOR 110

/* ---- 1bpp sprites, row-major MSB-first ---- */

/* Official Mistral emblem (pixel cat), 7x5 cell grid at 3 px per cell.
 * Cell masks (bit 6 = leftmost column): 0x22, 0x36, 0x3E, 0x2A, 0x77. */
static const uint8_t EMB_BIG[15][3] = {
    {0x1C, 0x01, 0xC0}, {0x1C, 0x01, 0xC0}, {0x1C, 0x01, 0xC0},
    {0x1F, 0x8F, 0xC0}, {0x1F, 0x8F, 0xC0}, {0x1F, 0x8F, 0xC0},
    {0x1F, 0xFF, 0xC0}, {0x1F, 0xFF, 0xC0}, {0x1F, 0xFF, 0xC0},
    {0x1C, 0x71, 0xC0}, {0x1C, 0x71, 0xC0}, {0x1C, 0x71, 0xC0},
    {0xFF, 0x8F, 0xF8}, {0xFF, 0x8F, 0xF8}, {0xFF, 0x8F, 0xF8}
};

/* Same emblem at 2 px per cell (14x10), for the device screens. */
static const uint8_t EMB_MID[10][2] = {
    {0x30, 0x30}, {0x30, 0x30}, {0x3C, 0xF0}, {0x3C, 0xF0}, {0x3F, 0xF0},
    {0x3F, 0xF0}, {0x33, 0x30}, {0x33, 0x30}, {0xFC, 0xFC}, {0xFC, 0xFC}
};

/* Devstral: code editor window chrome (title bar with traffic-light dots,
 * side frames); the screen emblem and code line are drawn live. */
static const uint8_t SPR_DEVSTRAL[17][3] = {
    {0xFF, 0xFF, 0xFC}, {0xCC, 0xCF, 0xFC}, {0xFF, 0xFF, 0xFC},
    {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04},
    {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04},
    {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04},
    {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04}, {0x80, 0x00, 0x04},
    {0x80, 0x00, 0x04}, {0xFF, 0xFF, 0xFC}
};

/* Codestral: retro computer — monitor case with bezel indicator squares
 * and a keyboard base; the screen emblem and keys are drawn live. */
static const uint8_t SPR_CODESTRAL[20][3] = {
    {0x7F, 0xFF, 0xFE}, {0x40, 0x00, 0x02}, {0x40, 0x00, 0x02},
    {0x40, 0x00, 0x02}, {0x40, 0x00, 0x02}, {0x40, 0x00, 0x02},
    {0x40, 0x00, 0x02}, {0x40, 0x00, 0x02}, {0x40, 0x00, 0x02},
    {0x40, 0x00, 0x02}, {0x40, 0x00, 0x02}, {0x58, 0x00, 0x1A},
    {0x7F, 0xFF, 0xFE}, {0x3F, 0xFF, 0xFC}, {0x20, 0x00, 0x04},
    {0x20, 0x00, 0x04}, {0x20, 0x00, 0x04}, {0x20, 0x00, 0x04},
    {0x20, 0x00, 0x04}, {0x3F, 0xFF, 0xFC}
};

/* Pixtral: camera — banded top, big lens with glint cutouts, side mass. */
static const uint8_t SPR_PIXTRAL[16][3] = {
    {0x3F, 0xFF, 0xC0}, {0x3F, 0xFF, 0xC0}, {0x20, 0x00, 0x40},
    {0x20, 0x00, 0x40}, {0x21, 0x00, 0x40}, {0x27, 0xC0, 0x40},
    {0x29, 0xE0, 0x40}, {0x2F, 0xE0, 0x40}, {0x3F, 0xF0, 0x40},
    {0x2F, 0xE0, 0x40}, {0x2D, 0xE7, 0xC0}, {0x27, 0xC7, 0xC0},
    {0x21, 0x07, 0xC0}, {0x20, 0x07, 0xC0}, {0x3F, 0xFF, 0xC0},
    {0x3F, 0xFF, 0xC0}
};

/* Ministral 3B: flame creature with eye/mouth cutouts on a pedestal. */
static const uint8_t SPR_MINISTRAL[20][2] = {
    {0x01, 0x80}, {0x03, 0xC0}, {0x07, 0xE0}, {0x0F, 0xF0}, {0x1F, 0xF8},
    {0x3F, 0xFC}, {0x7F, 0xFE}, {0x7F, 0xFE}, {0x67, 0xE6}, {0x67, 0xE6},
    {0x7F, 0xFE}, {0x7A, 0x5E}, {0x78, 0x1E}, {0x3F, 0xFC}, {0x1F, 0xF8},
    {0x0F, 0xF0}, {0x0F, 0xF0}, {0x09, 0xF0}, {0x0F, 0x90}, {0x0F, 0xF0}
};

/* Magistral: bookshelf with two outer book spines, shelf line and the
 * reading cat (ear/head/body silhouette with eye+mouth cutouts); the
 * middle spine is drawn live so it can slide out. */
static const uint8_t SPR_MAGISTRAL[16][3] = {
    {0xFF, 0xFF, 0xC0}, {0xFF, 0xFF, 0xC0}, {0xB8, 0x39, 0x40},
    {0xB8, 0x39, 0x40}, {0xB8, 0x39, 0x40}, {0xB8, 0x39, 0x40},
    {0xB8, 0x39, 0x40}, {0xB8, 0x39, 0x40}, {0xB8, 0x39, 0x40},
    {0xFF, 0xFF, 0xC0}, {0x83, 0x30, 0x40}, {0x82, 0xD0, 0x40},
    {0x83, 0x30, 0x40}, {0x87, 0xFC, 0x40}, {0x87, 0xFC, 0x40},
    {0xFF, 0xFF, 0xC0}
};

/* Large 3: filled mountain with the emblem M cut out at the peak and a
 * full-width baseline; cloud and snowflakes are drawn live in the sky. */
static const uint8_t SPR_LARGE[14][3] = {
    {0x00, 0x18, 0x00}, {0x00, 0x3C, 0x00}, {0x00, 0x7E, 0x00},
    {0x00, 0xBB, 0x00}, {0x01, 0x93, 0x80}, {0x03, 0x83, 0xC0},
    {0x07, 0xAB, 0xE0}, {0x0F, 0x11, 0xF0}, {0x1F, 0xFF, 0xF8},
    {0x3F, 0xFF, 0xFC}, {0x7F, 0xFF, 0xFE}, {0xFF, 0xFF, 0xFF},
    {0xFF, 0xFF, 0xFF}, {0xFF, 0xFF, 0xFF}
};

/* Medium 3: bird silhouette (beak left, eye cutout) on a branch with a
 * twig, rainbow strip with separators, ground line; wing/tail flick and
 * the shimmer sweep are drawn live. */
static const uint8_t SPR_MEDIUM[12][3] = {
    {0x03, 0xC0, 0x00}, {0x06, 0xE0, 0x00}, {0x8F, 0xC0, 0x00},
    {0xCF, 0xE0, 0x00}, {0x7F, 0xC0, 0x00}, {0x7F, 0xE0, 0x00},
    {0x3F, 0xE0, 0x00}, {0x1F, 0xC0, 0x10}, {0x0F, 0x80, 0x10},
    {0xFF, 0xFF, 0xFC}, {0xEE, 0xEE, 0xEC}, {0xFF, 0xFF, 0xFC}
};

/* Voxtral: microphone capsule with grille cutouts, neck, stand and base;
 * the sound-wave bars are drawn live on both sides. */
static const uint8_t SPR_VOXTRAL[20][2] = {
    {0x3F, 0x00}, {0x7F, 0x80}, {0x6A, 0x80}, {0x7F, 0x80}, {0x6A, 0x80},
    {0x7F, 0x80}, {0x6A, 0x80}, {0x7F, 0x80}, {0x61, 0x80}, {0x1E, 0x00},
    {0x1E, 0x00}, {0x0C, 0x00}, {0x0C, 0x00}, {0x0C, 0x00}, {0x0C, 0x00},
    {0x0C, 0x00}, {0x0C, 0x00}, {0x3F, 0x00}, {0x7F, 0x80}, {0x7F, 0x80}
};

/* Timestral: symmetric hourglass — top/bottom bars, side posts and glass
 * edges; the sand levels and falling stream are drawn live. */
static const uint8_t SPR_TIMESTRAL[18][2] = {
    {0x7F, 0xF8}, {0x7F, 0xF8}, {0x50, 0x28}, {0x48, 0x48}, {0x48, 0x48},
    {0x44, 0x88}, {0x44, 0x88}, {0x43, 0x08}, {0x43, 0x08}, {0x43, 0x08},
    {0x44, 0x88}, {0x44, 0x88}, {0x48, 0x48}, {0x48, 0x48}, {0x50, 0x28},
    {0x50, 0x28}, {0x7F, 0xF8}, {0x7F, 0xF8}
};

static const char *const SCENE_NAMES[N_SCENES] = {
    "MISTRAL", "DEVSTRAL", "CODESTRAL", "PIXTRAL", "MINISTRAL",
    "MAGISTRAL", "LARGE 3", "MEDIUM 3", "VOXTRAL", "TIMESTRAL"
};

/* ---- helpers ---- */

static int iabs(int v) { return v < 0 ? -v : v; }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* Triangle wave in 100 ms frames: 0..span..0 over 2*half frames. */
static int tri_f(uint32_t f, uint32_t half, int span) {
    uint32_t m = f % (2u * half);
    uint32_t p = (m <= half) ? m : 2u * half - m;
    return (int)((p * (uint32_t)span) / half);
}

/* Integer spring: ~9% overshoot, settles in ~10 frames (1 s). */
static void spring_step(int *disp, int *vel, int target) {
    int v = *vel / 2 + (target - *disp) / 4;
    if (v == 0 && *disp != target) v = (target > *disp) ? 1 : -1;
    *vel = v;
    *disp += v;
}

/* Bounce offset for a 3-frame pop timer: -2, +1, then rest (overshoot). */
static int pop_dy(uint8_t timer) {
    return (timer >= 3u) ? -2 : (timer == 2u ? 1 : 0);
}

/* Sprite blit with integer squash & stretch. fx: 0 normal, 1 vertical
 * stretch (2x), 2 vertical squash (1/2), 3 horizontal squash (1/2). */
static void blit_fx(kso_canvas_t *c, int x, int y, int w, int h,
                    const uint8_t *rows, int fx, bool on) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        if (fx == 2 && (j & 1)) continue;
        int reps = (fx == 1) ? 2 : 1;
        for (int r = 0; r < reps; r++) {
            int dy = (fx == 1) ? 2 * j + r : (fx == 2) ? j / 2 : j;
            for (int i = 0; i < w; i++) {
                if (fx == 3 && (i & 1)) continue;
                int dx = (fx == 3) ? i / 2 : i;
                if (rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7)))
                    kso_px(c, x + dx, y + dy, on);
            }
        }
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_char(c, x, y, '0', true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void draw_u32_right(kso_canvas_t *c, int x_end, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_char(c, x_end - 5, y, '0', true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    int len = 10 - i;
    kso_draw_text(c, x_end - (len * 6 - 1), y, buf + i, true);
}

static void draw_clipped(kso_canvas_t *c, int x, int y, const char *s, int max) {
    for (int i = 0; i < max && s[i]; i++) kso_draw_char(c, x + i * 6, y, s[i], true);
}

/* Equality compare of up to n chars (strncmp(...) == 0 semantics). The wasm
 * preview shim string.h declares strncpy but not strncmp, so presets cannot
 * call strncmp when building the standalone HTML preview. */
static int str_eq(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        if (a[i] != b[i]) return 0;
        if (a[i] == '\0') return 1;
    }
    return 1;
}

static void draw_clipped_centered(kso_canvas_t *c, int y, const char *s, int max) {
    int len = 0;
    while (len < max && s[len]) len++;
    if (len == 0) return;
    int x = (64 - (len * 6 - 1)) / 2;
    for (int i = 0; i < len; i++) kso_draw_char(c, x + i * 6, y, s[i], true);
}

/* ---- left scenes (one hero motion each) ---- */

static const int8_t CAT_LEAP[3] = {8, 13, 15}; /* overshoot past the 13 px arc */
static const int8_t CAT_FALL[3] = {11, 6, 2};

/* MISTRAL: the emblem cat mirrors the yarn ball with a 6-frame lag and
 * pounces on a 24-frame cycle: crouch (squash) -> leap (stretch) -> fall ->
 * land (squash) -> idle breathing. */
static void scene_mistral(kso_canvas_t *c, uint32_t f) {
    int r = 2 + (kso_sin32(f * 2u) + 127) / 64; /* pulsing 2..5 px */
    /* yarn ball, clamped so the circle stays inside the arena frame */
    int yx = clampi(AR_X + 2 + tri_f(f, 11u, AR_W - 20), AR_X + r, AR_X + AR_W - 1 - r);
    int yy = clampi(AR_Y + 4 + tri_f(f, 7u, AR_H - 24), AR_Y + r, AR_FLOOR - r);
    for (int i = 0; i < 3; i++) {
        uint32_t ph = f * 3u + (uint32_t)i * 11u;
        kso_px(c, yx + kso_sin32(ph) / 32, yy + kso_sin32(ph + 8u) / 32, true);
    }
    kso_fill_circle(c, yx, yy, r, true);

    uint32_t fl = (f > 6u) ? f - 6u : 0u; /* follow-through lag */
    int cx = clampi(AR_X + 2 + tri_f(fl, 11u, AR_W - 20) - 10,
                    AR_X, AR_X + AR_W - 21);
    uint32_t p = f % 24u;
    int yoff = 0;
    int fx = 0;
    if (p < 3u) {
        fx = 2;                                 /* crouch: anticipation */
    } else if (p < 6u) {
        yoff = CAT_LEAP[p - 3u];
        fx = (p < 5u) ? 1 : 0;                  /* stretch while rising */
    } else if (p < 9u) {
        yoff = CAT_FALL[p - 6u];
    } else if (p == 9u) {
        fx = 2;                                 /* landing squash */
    } else {
        yoff = kso_sin32(f) / 64;               /* idle breathing */
    }
    int dh = (fx == 1) ? 30 : (fx == 2) ? 8 : 15;
    blit_fx(c, cx, AR_FLOOR + 1 - yoff - dh, 21, 15, &EMB_BIG[0][0], fx, true);
}

/* DEVSTRAL: the code window hops across the arena, sliding in from behind
 * the left frame and out behind the right one (scene drawing is clipped to
 * the arena after the dispatch, see left_display); the screen shows the
 * emblem, a growing code line and a blinking cursor, and the title-bar
 * activity dot pulses in sequence. */
static void scene_devstral(kso_canvas_t *c, uint32_t f) {
    int x = AR_X - 22 + (int)((f * 2u) % (uint32_t)(AR_W + 44));
    int bob = iabs(kso_sin32(f * 2u)) / 32;     /* 0..3 px hop bounce */
    int y = AR_FLOOR - 16 - bob;                /* rests on the arena floor */
    blit_fx(c, x, y, 22, 17, &SPR_DEVSTRAL[0][0], 0, true);
    blit_fx(c, x + 4, y + 4, 14, 10, &EMB_MID[0][0], 0, true);
    int lw = 4 + (int)((f / 3u) % 9u);          /* code line grows, rewraps */
    kso_hline(c, x + 4, y + 14, lw, true);
    if (((f / 5u) & 1u) != 0u)                  /* blinking cursor block */
        kso_fill_rect(c, x + 5 + lw, y + 14, 2, 2, true);
    int dot = (int)((f / 4u) % 3u);             /* title-bar activity dot */
    kso_fill_rect(c, x + 2 + dot * 4, y + 1, 2, 1, true);
}

/* CODESTRAL: the retro computer does a happy hop every 16 frames with a
 * landing squash; the screen emblem invert-flashes every 4 s and the
 * keyboard keys light up in a typing wave. */
static const int8_t COD_HOP[8] = {0, 2, 5, 7, 5, 2, 1, 0};
static void scene_codestral(kso_canvas_t *c, uint32_t f) {
    int cx = AR_X + (AR_W - 24) / 2;
    int base = AR_FLOOR;                        /* floor row */
    uint32_t p = f % 16u;
    if (p == 7u || p == 15u) {                  /* landing squash */
        kso_fill_rect(c, cx + 1, base - 3, 22, 4, true);
        kso_hline(c, cx + 4, base - 2, 16, false);
        return;
    }
    int yoff = (p < 8u) ? COD_HOP[p] : 0;
    int y = base - 19 - yoff;
    blit_fx(c, cx, y, 24, 20, &SPR_CODESTRAL[0][0], 0, true);
    bool inv = (f % 40u) < 3u;                  /* screen invert flash */
    if (inv) kso_fill_rect(c, cx + 5, y + 1, 14, 10, true);
    blit_fx(c, cx + 5, y + 1, 14, 10, &EMB_MID[0][0], 0, !inv);
    int active = (int)((f / 2u) % 8u);          /* typing key wave */
    for (int i = 0; i < 8; i++) {
        if (i != active) continue;
        int kx = cx + 4 + (i % 4) * 4;
        int ky = y + 15 + (i / 4) * 2;
        kso_fill_rect(c, kx, ky, 2, 2, true);
    }
}

/* PIXTRAL: the camera bounces DVD-screensaver style, squashes horizontally
 * and flips inverted on every wall hit (corner hits flip too), and
 * shutter-blinks every 47 frames. */
#define PX_HX 17u
#define PX_HY 23u
#define PX_CORNER 391u /* lcm(PX_HX, PX_HY): frames where both walls hit */
static void scene_pixtral(kso_canvas_t *c, uint32_t f) {
    int x = AR_X + tri_f(f, PX_HX, AR_W - 20);
    int y = AR_Y + tri_f(f, PX_HY, AR_H - 17);  /* bottom row stays <= AR_FLOOR */
    if ((f % 47u) < 2u) {                       /* shutter blink */
        kso_hline(c, x + 2, y + 8, 16, true);
        return;
    }
    bool hit = (f % PX_HX == 0u) || (f % PX_HY == 0u);
    /* parity flips on every wall contact; corner frames increment all three
     * terms (odd count), so corners flip as well */
    bool inv = (((f / PX_HX) + (f / PX_HY) + (f / PX_CORNER)) & 1u) != 0u;
    int w = hit ? 10 : 20;                      /* horizontal squash on hits */
    if (inv) kso_fill_rect(c, x, y, w, 16, true);
    blit_fx(c, x, y, 20, 16, &SPR_PIXTRAL[0][0], hit ? 3 : 0, !inv);
}

/* MINISTRAL: the flame creature jumps on a 16-frame cycle with a landing
 * squash, its tip flickers, and it blinks every ~4 s. */
static const int8_t MIN_HOP[8] = {0, 3, 6, 8, 6, 3, 1, 0};
static void scene_ministral(kso_canvas_t *c, uint32_t f) {
    kso_draw_text(c, AR_X + AR_W - 12, AR_Y + 2, "3B", true);
    int cx = AR_X + (AR_W - 16) / 2;
    int base = AR_FLOOR;                        /* floor row */
    uint32_t p = f % 16u;
    if (p == 7u || p == 15u) {                  /* landing squash */
        kso_fill_rect(c, cx - 1, base - 3, 18, 4, true);
        kso_px(c, cx + 3, base - 2, false);     /* eye cutouts on the squash */
        kso_px(c, cx + 12, base - 2, false);
        return;
    }
    int yoff = (p < 8u) ? MIN_HOP[p] : 0;
    int y = base - 19 - yoff;
    blit_fx(c, cx, y, 16, 20, &SPR_MINISTRAL[0][0], 0, true);
    int fl = kso_sin32(f * 3u) / 64;            /* flame tip flicker */
    kso_px(c, cx + 7, y - 1 - ((fl > 0) ? 1 : 0), true);
    kso_px(c, cx + 8, y - 1 - ((fl < 0) ? 1 : 0), true);
    if (((f / 2u) & 1u) == 0u) kso_px(c, cx + 7, y - 2, true);
    if ((f % 41u) < 2u) {                       /* eye blink */
        kso_fill_rect(c, cx + 3, y + 8, 2, 2, true);
        kso_fill_rect(c, cx + 11, y + 8, 2, 2, true);
    }
}

/* MAGISTRAL: the reading cat sits on the lower shelf between the book
 * spines; the middle book slides up and back on a 48-frame cycle, the cat
 * blinks every ~5 s and its tail flicks. */
static void scene_magistral(kso_canvas_t *c, uint32_t f) {
    int cx = AR_X + (AR_W - 18) / 2;
    int y = AR_FLOOR - 15;
    blit_fx(c, cx, y, 18, 16, &SPR_MAGISTRAL[0][0], 0, true);
    int pull = tri_f(f, 24u, 3);               /* 0..3..0 px book pull */
    kso_fill_rect(c, cx + 6, y + 2 - pull, 3, 7, true); /* middle spine */
    if ((f % 53u) < 2u) {                      /* blink: fill eye cutouts */
        kso_px(c, cx + 7, y + 11, true);
        kso_px(c, cx + 10, y + 11, true);
    }
    if (((f / 4u) & 1u) != 0u)                 /* tail flick */
        kso_px(c, cx + 14, y + 13, true);
}

/* LARGE 3: the mountain with the M snowcap; a cloud drifts across the sky
 * and snowflakes fall from the cloud band down to the slope line (or the
 * floor beside the mountain). */
static void scene_large(kso_canvas_t *c, uint32_t f) {
    int cx = AR_X + (AR_W - 24) / 2;
    int y = AR_FLOOR - 13;
    blit_fx(c, cx, y, 24, 14, &SPR_LARGE[0][0], 0, true);
    int clx = AR_X + 4 + tri_f(f, 150u, AR_W - 16); /* slow drift, 30 s */
    int cly = AR_Y + 6;
    kso_fill_rect(c, clx, cly, 5, 2, true);     /* cloud */
    kso_px(c, clx + 1, cly - 1, true);
    kso_px(c, clx + 3, cly - 1, true);
    for (int i = 0; i < 8; i++) {               /* snowflakes */
        int fx_x = AR_X + 3 + i * 7 + kso_sin32(f + (uint32_t)i * 9u) / 64;
        int col = fx_x - cx;
        int land = AR_FLOOR;
        if (col >= 0 && col <= 23)              /* over the mountain: */
            land = y + ((col <= 11) ? (11 - col) : (col - 12)); /* slope row */
        int dist = land - (AR_Y + 10);
        if (dist <= 0) continue;
        int fy = AR_Y + 10 + (int)((f * 2u + (uint32_t)i * 31u) % (uint32_t)dist);
        kso_px(c, fx_x, fy, true);
    }
}

/* MEDIUM 3: the bird bobs on its branch and flicks its tail while a dark
 * shimmer gap sweeps across the rainbow strip. */
static void scene_medium(kso_canvas_t *c, uint32_t f) {
    int cx = AR_X + (AR_W - 22) / 2;
    int y = AR_FLOOR - 11;
    int bob = kso_sin32(f * 2u) / 48;           /* -2..2 px */
    blit_fx(c, cx, y + bob, 22, 9, &SPR_MEDIUM[0][0], 0, true);  /* bird */
    blit_fx(c, cx, y + 9, 22, 3, &SPR_MEDIUM[9][0], 0, true);     /* perch */
    int tf = (int)((f / 3u) % 3u);              /* tail flick, outside body */
    kso_px(c, cx + 11, y + bob + 5 - tf, true);
    kso_px(c, cx + 12, y + bob + 6 - tf, true);
    int gap = (int)((f / 2u) % 22u);            /* shimmer sweep */
    kso_fill_rect(c, cx + gap, y + 10, 2, 1, false);
}

/* VOXTRAL: the microphone bobs gently while sound-wave bars pulse
 * outward on both sides of the capsule (a dark gap travels out). */
static void scene_voxtral(kso_canvas_t *c, uint32_t f) {
    int cx = AR_X + (AR_W - 10) / 2;
    int y = AR_FLOOR - 19 + kso_sin32(f) / 64;
    blit_fx(c, cx, y, 10, 20, &SPR_VOXTRAL[0][0], 0, true);
    int cy = y + 4;                             /* capsule center row */
    for (int i = 0; i < 3; i++) {
        if (((f / 3u) + (uint32_t)i) % 3u == 0u) continue; /* traveling gap */
        int h = 3 + i * 2;                      /* 3, 5, 7 px tall */
        kso_fill_rect(c, cx - 3 - i * 3, cy - h / 2, 1, h, true);
        kso_fill_rect(c, cx + 10 + i * 3, cy - h / 2, 1, h, true);
    }
}

/* TIMESTRAL: the hourglass drains sand from the top bulb to the bottom
 * over 20 s, then plays a 200 ms squash accent (the flip) and starts
 * over; a stream pixel runs at the waist while draining. */
static void scene_timestral(kso_canvas_t *c, uint32_t f) {
    int cx = AR_X + (AR_W - 14) / 2;
    int y = AR_FLOOR - 17;
    uint32_t p = f % 200u;
    if (p < 2u) {                               /* flip squash accent */
        blit_fx(c, cx, y + 9, 14, 18, &SPR_TIMESTRAL[0][0], 2, true);
        return;
    }
    blit_fx(c, cx, y, 14, 18, &SPR_TIMESTRAL[0][0], 0, true);
    int h_top = 5 * (200 - (int)p) / 200;       /* sand rows, top bulb */
    int h_bot = 5 * (int)p / 200;               /* sand rows, bottom bulb */
    for (int r = 0; r < h_top; r++) {           /* top bulb, bottom-anchored */
        int yy = 7 - r;
        int xl = 3 + (yy - 2) / 2, xr = 10 - (yy - 2) / 2;
        kso_hline(c, cx + xl + 1, y + yy, xr - xl - 1, true);
    }
    for (int r = 0; r < h_bot; r++) {           /* bottom bulb, floor-anchored */
        int yy = 15 - r;
        int xl = 6 - (yy - 9) / 2, xr = 7 + (yy - 9) / 2;
        kso_hline(c, cx + xl + 1, y + yy, xr - xl - 1, true);
    }
    if (h_top > 0 && h_bot < 5) {               /* falling stream at waist */
        kso_px(c, cx + 6, y + 8, true);
        kso_px(c, cx + 7, y + 9, true);
    }
}

static void left_display(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t f = s->now_ms / FRAME_MS;

    /* manual scene advance: Ctrl+Alt keypress edge on last_press_ms.
     * mods is sampled at render time, so the chord must still be held when
     * the frame renders (the firmware redraws immediately on input events).
     * The advance counts from the previously displayed scene (prev_scene),
     * so a press landing exactly on a 30 s auto boundary advances one scene,
     * not two; a manual advance also restarts the auto-rotate phase. */
    static uint32_t prev_press_ms;
    static uint32_t epoch_ms;    /* auto-rotate phase origin */
    static uint32_t scene_base;  /* scene index at epoch_ms */
    static int8_t prev_scene = -1;
    static uint32_t scene_start_f;
    if (s->last_press_ms != prev_press_ms) {
        prev_press_ms = s->last_press_ms;
        if ((s->mods & (KSO_MOD_CTRL | KSO_MOD_ALT)) == (KSO_MOD_CTRL | KSO_MOD_ALT)) {
            int cur = (prev_scene >= 0) ? (int)prev_scene
                : (int)(((s->now_ms - epoch_ms) / SCENE_AUTO_MS + scene_base)
                        % (uint32_t)N_SCENES);
            epoch_ms = s->now_ms;
            scene_base = (uint32_t)((cur + 1) % N_SCENES);
        }
    }
    int scene = (int)(((s->now_ms - epoch_ms) / SCENE_AUTO_MS + scene_base)
                      % (uint32_t)N_SCENES);

    if (scene != (int)prev_scene) {
        prev_scene = (int8_t)scene;
        scene_start_f = f;
    }

    kso_draw_text_centered(c, 32, 1, SCENE_NAMES[scene], true);
    kso_hline(c, 0, 9, 64, true);
    int sp = 64 / (N_SCENES + 1);               /* adaptive dot spacing */
    if (sp < 5) sp = 5;
    if (sp > 7) sp = 7;
    for (int i = 0; i < N_SCENES; i++) {
        int cx = 32 + (i - (N_SCENES - 1) / 2) * sp;
        if (i == scene) kso_fill_rect(c, cx - 2, 11, 5, 5, true);
        else kso_fill_rect(c, cx - 1, 12, 3, 3, true);
    }

    switch (scene) {
    case 0: scene_mistral(c, f); break;
    case 1: scene_devstral(c, f); break;
    case 2: scene_codestral(c, f); break;
    case 3: scene_pixtral(c, f); break;
    case 4: scene_ministral(c, f); break;
    case 5: scene_magistral(c, f); break;
    case 6: scene_large(c, f); break;
    case 7: scene_medium(c, f); break;
    case 8: scene_voxtral(c, f); break;
    default: scene_timestral(c, f); break;
    }

    /* keep scene drawing inside the arena frame: clear the margin columns
     * and repaint the border (scenes may slide in from behind the frame) */
    kso_fill_rect(c, 0, 18, 1, 94, false);
    kso_fill_rect(c, 63, 18, 1, 94, false);
    kso_rect(c, 1, 18, 62, 94, true);

    /* 300 ms top-down wipe reveal on scene change; confined to the arena
     * interior so the border chrome stays intact during the transition */
    uint32_t rev = f - scene_start_f;
    if (rev < 3u) {
        int wy = 18 + (int)((rev + 1u) * 31u); /* 49, 80, 111 */
        kso_fill_rect(c, AR_X, wy, AR_W, AR_FLOOR + 1 - wy, false);
        kso_hline(c, AR_X, wy - 1, AR_W, true);
    }

    /* footer: layer name and the switch hint alternate with a pop */
    kso_hline(c, 0, 113, 64, true);
    uint32_t pop = f % 30u;
    int dy = (pop < 2u) ? -2 : (pop < 4u ? 1 : 0);
    if (((f / 30u) & 1u) == 0u)
        draw_clipped_centered(c, 116 + dy, s->layer_name[0] ? s->layer_name : "BASE", 10);
    else
        draw_clipped_centered(c, 116 + dy, "C+A>NEXT", 10);
}

/* ---- right display: playful typing statistics ---- */

static void draw_lock_tag(kso_canvas_t *c, int x, int y, const char *tag,
                          bool on, uint32_t f, int phase) {
    int dy = on ? -((kso_sin32(f + (uint32_t)phase * 8u) + 127) / 128) : 0;
    if (on) {
        int w = kso_text_width(tag);
        kso_fill_rect(c, x - 1, y - 1 + dy, w + 2, 9, true);
        kso_draw_text(c, x, y + dy, tag, false);
    } else {
        kso_draw_text(c, x, y, tag, true);
    }
}

static void right_display(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t f = s->now_ms / FRAME_MS;
    static uint32_t last_f = 0xFFFFFFFFu;
    bool new_frame = (f != last_f);
    last_f = f;

    /* WPM: spring-eased value (overshoots, then settles) + pop on change */
    static int dw, wv;
    static uint8_t prev_wpm, wpm_bump;
    if (new_frame) {
        if (wpm_bump > 0u) wpm_bump--;
        if (s->wpm != prev_wpm) {
            prev_wpm = s->wpm;
            wpm_bump = 3u;
        }
        spring_step(&dw, &wv, (int)s->wpm);
        if (dw < 0) { dw = 0; wv = 0; }
        if (dw > 999) { dw = 999; wv = 0; }
    }
    int wdy = (wpm_bump >= 3u) ? -2 : 0;
    kso_draw_text(c, 2, 2 + wdy, "WPM", true);
    draw_u32_right(c, 62, 2 + wdy, (uint32_t)dw);
    /* small ball bounces higher the faster you type */
    int span = 1 + dw / 42;
    if (span > 7) span = 7;
    int hop = tri_f(f, 5u, span);
    if (hop == 0) kso_fill_rect(c, 33, 7, 3, 2, true); /* landing squash */
    else kso_fill_circle(c, 34, 7 - hop, 1, true);
    kso_hline(c, 0, 9, 64, true);

    /* history graph: sample every 10 frames (1 s), springy bars */
    static uint32_t sampled_f;
    static uint8_t hist[12];
    static int8_t hd[12], hv[12];
    if (new_frame) {
        if (f - sampled_f >= 10u) {
            sampled_f = f;
            for (int i = 0; i < 11; i++) hist[i] = hist[i + 1];
            hist[11] = s->wpm;
        }
        for (int i = 0; i < 12; i++) {
            int target = (int)hist[i] * 30 / 150;
            int d = hd[i], v = hv[i];
            v = v / 2 + (target - d) / 4;
            if (v == 0 && d != target) v = (target > d) ? 1 : -1;
            d += v;
            if (d < 0) { d = 0; v = 0; }
            if (d > 30) { d = 30; v = 0; }
            hd[i] = (int8_t)d;
            hv[i] = (int8_t)v;
        }
    }
    for (int i = 0; i < 12; i++) {
        int h = hd[i];
        if (h > 0) kso_fill_rect(c, 2 + i * 5, 46 - h, 4, h, true);
    }
    kso_hline(c, 0, 46, 64, true);

    /* press counters: bounce when they change */
    static uint32_t prev_l, prev_r;
    static uint8_t fl_l, fl_r;
    if (new_frame) {
        if (fl_l > 0u) fl_l--;
        if (fl_r > 0u) fl_r--;
        if (s->left_presses != prev_l) { prev_l = s->left_presses; fl_l = 3u; }
        if (s->right_presses != prev_r) { prev_r = s->right_presses; fl_r = 3u; }
    }
    int ly = 48 + pop_dy(fl_l);
    int ry = 58 + pop_dy(fl_r);
    kso_draw_text(c, 2, ly, "L", true);
    draw_u32(c, 12, ly, s->left_presses % 1000000u);
    kso_draw_text(c, 2, ry, "R", true);
    draw_u32(c, 12, ry, s->right_presses % 1000000u);
    kso_hline(c, 0, 66, 64, true);

    /* modifier flags: inverted box when held, pop on any change */
    static uint8_t prev_mods, mod_pop;
    if (new_frame) {
        if (mod_pop > 0u) mod_pop--;
        if (s->mods != prev_mods) { prev_mods = s->mods; mod_pop = 3u; }
    }
    static const char MOD_CH[4] = {'C', 'S', 'A', 'G'};
    kso_draw_text(c, 2, 69, "MODS", true);
    for (int i = 0; i < 4; i++) {
        int mx = 27 + i * 9;
        int my = 69 + ((mod_pop > 0u) ? -1 : 0);
        if (s->mods & (1u << i)) {
            kso_fill_rect(c, mx - 1, my - 1, 7, 9, true);
            kso_draw_char(c, mx, my, MOD_CH[i], false);
        } else {
            kso_rect(c, mx - 1, my - 1, 7, 9, true);
            kso_draw_char(c, mx, my, MOD_CH[i], true);
        }
    }
    kso_hline(c, 0, 78, 64, true);

    /* lock indicators: active tags invert and bounce (staggered phase) */
    draw_lock_tag(c, 2, 81, "CAPS", (s->locks & KSO_LOCK_CAPS) != 0u, f, 0);
    draw_lock_tag(c, 27, 81, "NUM", (s->locks & KSO_LOCK_NUM) != 0u, f, 1);
    draw_lock_tag(c, 46, 81, "SCR", (s->locks & KSO_LOCK_SCROLL) != 0u, f, 2);
    draw_lock_tag(c, 2, 90, "CW", (s->locks & KSO_LOCK_CAPS_WORD) != 0u, f, 3);
    kso_hline(c, 0, 98, 64, true);

    /* last key: pop box with horizontal overshoot + blinking cursor */
    static char prev_key[8];
    static uint8_t key_pop;
    if (new_frame) {
        if (key_pop > 0u) key_pop--;
        if (!str_eq(prev_key, s->last_key, 7)) {
            strncpy(prev_key, s->last_key, 7u);
            prev_key[7] = '\0';
            key_pop = 3u;
        }
    }
    kso_draw_text(c, 2, 101, "KEY", true);
    int klen = 0;
    while (klen < 4 && s->last_key[klen]) klen++;
    int kw = (klen > 0) ? klen * 6 - 1 : 0;
    int grow = (key_pop >= 3u) ? 2 : (key_pop == 2u ? 1 : 0);
    kso_rect(c, 24 - grow, 99, kw + 12 + 2 * grow, 11, true);
    draw_clipped(c, 26, 101, s->last_key, 4);
    if (((f / 5u) & 1u) != 0u)
        kso_fill_rect(c, 28 + kw, 101, 5, 7, true);
    kso_hline(c, 0, 110, 64, true);

    /* layer name marquee, scroll quantized to 100 ms frames */
    kso_draw_marquee_centered(c, 0, 64, 112,
                              s->layer_name[0] ? s->layer_name : "BASE",
                              f * FRAME_MS, true);

    /* bottom line: total presses and the scene-switch hint alternate */
    uint32_t pop = f % 40u;
    int bdy = (pop < 2u) ? -2 : 0;
    if (((f / 40u) & 1u) == 0u) {
        kso_draw_text(c, 2, 121 + bdy, "TOT", true);
        draw_u32(c, 24, 121 + bdy, (s->left_presses + s->right_presses) % 1000000u);
    } else {
        draw_clipped_centered(c, 121 + bdy, "C+A>NEXT", 10);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->now_ms - s->last_press_ms > IDLE_BLANK_MS) return; /* burn-in guard */
    if (s->is_left) left_display(c, s);
    else right_display(c, s);
}
