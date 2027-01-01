// Animation: balanced
/*
 * PoC — "CRT Terminal Boot" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: every pixel is a pure function of (state, now_ms) — no
 * per-call counters and no persistent state, so frames are deterministic
 * and self-heal on any now_ms jump or back-jump. Motion stays modest once
 * boot finishes: the prompt cursor blinks on a 500 ms cycle with eased
 * edges and the right-half bar graph idles along; before that, the typing
 * log itself is the animation.
 *
 * Both halves share one composition: faint CRT scanlines (every 4th row,
 * one dot every 8 px) under a boot log that types itself on a fixed
 * schedule — line L starts at L*600 ms and types one character per 100 ms
 * frame (the hardware quantum at 10 fps):
 *   L0/L1  KEEBART / BIOS 0.4.2 — inverted block header (split for 64 px)
 *   L2     RAM 64K OK
 *   L3     HALF:LEFT / HALF:RIGHT
 *   L4     LAYER:<layer_name>    (clipped to 4 cells, '>' marks a cut)
 *   L5/L6  MODS: flag cells CT SG AL GU (filled square = held)
 *   L7     WPM:<3 digits>   L8 KEYS:<left+right presses, 4-digit cap>
 *   L9     K:\> prompt with a block cursor blinking on a 500 ms cycle
 * The lines carry live state, so idle and typing render differently, and
 * for large now_ms the whole log sits finished with the cursor blinking.
 *
 * Left:  a terminal parked at its prompt — log + blinking cursor.
 * Right: after boot (>= 5800 ms) also a SESSION panel: a WPM mini bar
 *        graph (a staggered, breathing kso_sin32 wave while wpm is 0, a
 *        wpm ramp while typing) plus the last key echoed in quotes.
 *
 * Motion: easing family is decelerate-first (ease_out) for line fade-ins,
 * the panel entrance and the cursor fade-in; accelerate (ease_in) for the
 * cursor fade-out; symmetric (ease_in_out) for the bar-wave breathing.
 * HERO  = the self-typing boot log: lines are staggered 600 ms apart and
 *         each line fades in through a 4x4 Bayer density ramp (ease-out
 *         over 200 ms) as its characters type on 100 ms frames.
 * SUPPORT = the SESSION panel entrance: 100 ms anticipation (border drawn
 *         1 px inset), 300 ms dithered ease-out fade-in, content lands one
 *         frame (100 ms) after the border completes (follow-through);
 *         the prompt cursor blinks on a 500 ms cycle with 100 ms dithered
 *         ease-in/ease-out edges instead of a hard on/off.
 * TEXTURE = scanline grain and the idle bar wave: staggered 100 ms per
 *         bar, amplitude breathing 2..6..2 px through ease_in_out on a
 *         2000 ms cycle. The WPM ramp bars are telemetry — no overshoot.
 * All beats are multiples of 100 ms; the boot sequence is the one wow
 * moment, then the panel holds still.
 */
#include "oled_canvas.h"

#define RT_TYPE_MS   100u                /* ms per typed character (1 frame) */
#define RT_LINE_MS   600u                /* line L starts at L*RT_LINE_MS  */
#define RT_PROMPT_MS (9u * RT_LINE_MS)   /* prompt line starts             */
#define RT_BOOT_MS   (RT_PROMPT_MS + 4u * RT_TYPE_MS) /* prompt fully typed */

/* --- Motion toolkit (docs/oled-poc/MOTION_SPEC.md) --------------------- */
/* 4x4 Bayer threshold matrix: pixel (x,y) is lit at opacity `level` (0..16)
   when BAYER4[(y&3)*4 + (x&3)] < level. Simulated opacity on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Easing on the 32-step sine table; t in [0,256] maps to [0,256]. */
static int ease_out(int t) {          /* decelerate into rest: fade-ins */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: fade-outs */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: breathing */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Ordered-dither gate: is pixel (x,y) lit at opacity level 0..16? */
static bool dither_px(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Fade-in density for a line that started at start_ms: ease-out Bayer ramp
   over the first 200 ms, solid after, empty before. */
static int rt_fade(uint32_t now_ms, uint32_t start_ms) {
    if (now_ms < start_ms) return 0;
    uint32_t el = now_ms - start_ms;
    if (el >= 200u) return 16;
    return (ease_out((int)(el * 256u / 200u)) * 16) / 256;
}

/* Characters of a `len`-char line visible at now_ms (typing starts at
 * start_ms, one character per RT_TYPE_MS). */
static int rt_typed(uint32_t now_ms, uint32_t start_ms, int len) {
    if (len <= 0 || now_ms < start_ms) return 0;
    uint32_t n = (now_ms - start_ms) / RT_TYPE_MS;
    return n >= (uint32_t)len ? len : (int)n;
}

/* One glyph through a Bayer density gate (dithered fade-ins). */
static void rt_char(kso_canvas_t *c, int x, int y, char ch, int density) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if ((bits & (uint8_t)(1u << row)) && dither_px(x + col, y + row, density))
                kso_px(c, x + col, y + row, true);
        }
    }
}

/* Plain log text at the fixed left margin (x = 2), through the density gate. */
static void rt_text(kso_canvas_t *c, int y, const char *s, int n, int density) {
    for (int i = 0; i < n && s[i] != '\0'; i++) {
        rt_char(c, 2 + i * 6, y, s[i], density);
    }
}

/* Full-width inverted banner row; the fill fades in dithered and the text
 * punches through as dark (glyph-shaped holes in the dither while fading). */
static void rt_banner(kso_canvas_t *c, int y, const char *s, int n, int density) {
    if (n <= 0 || density <= 0) return;
    for (int j = 0; j < 9; j++) {
        for (int i = 0; i < 64; i++) {
            if (dither_px(i, y + j, density)) kso_px(c, i, y + j, true);
        }
    }
    for (int i = 0; i < n && s[i] != '\0'; i++) {
        kso_draw_char(c, 2 + i * 6, y + 1, s[i], false);
    }
}

/* Copy src into dst (NUL-terminated, at most `max` cells); longer sources
 * keep max-1 chars plus a '>' cut marker. Returns the length written. */
static int rt_tag(char *dst, int max, const char *src) {
    int len = 0, n = 0;
    while (src[len] != '\0') len++;
    if (len > max) {
        n = max - 1;
        for (int i = 0; i < n; i++) dst[i] = src[i];
        dst[n++] = '>';
    } else {
        for (int i = 0; i < len; i++) dst[i] = src[i];
        n = len;
    }
    dst[n] = '\0';
    return n;
}

/* Unsigned decimal into dst (>= 11 bytes); returns the digit count. */
static int rt_u32(char *dst, uint32_t v) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) dst[i] = rev[n - 1 - i];
    return n;
}

/* Faint CRT scanline grain: one dot every 8 px on every 4th row. */
static void rt_scanlines(kso_canvas_t *c) {
    for (int y = 0; y < 128; y += 4) {
        for (int x = 0; x < 64; x += 8) kso_px(c, x, y, true);
    }
}

/* L6: four modifier flag cells, revealed left to right, 2 chars each. */
static void rt_mods(kso_canvas_t *c, int y, const kso_state_t *s, int n_chars,
                    int density) {
    static const char TAGS[4][3] = {"CT", "SG", "AL", "GU"};
    static const uint8_t MASKS[4] = {
        KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
    };
    for (int i = 0; i < 4; i++) {
        int vis = n_chars - i * 2; /* chars of this cell typed so far */
        if (vis <= 0) break;       /* cells type strictly left to right */
        if (vis > 2) vis = 2;
        int cx = 2 + i * 15;
        for (int k = 0; k < vis; k++) {
            rt_char(c, cx + k * 6, y, TAGS[i][k], density);
        }
        if (vis == 2) {
            if (s->mods & MASKS[i]) {
                for (int j = 0; j < 3; j++)
                    for (int k = 0; k < 3; k++)
                        if (dither_px(cx + 12 + k, y + 2 + j, density))
                            kso_px(c, cx + 12 + k, y + 2 + j, true);
            } else {
                kso_rect(c, cx + 12, y + 2, 3, 3, true);
            }
        }
    }
}

/* The self-typing boot log shared by both halves (fixed y offsets). Each
 * line fades in through rt_fade from its own start time. */
static void rt_boot_log(kso_canvas_t *c, const kso_state_t *s, uint32_t now_ms) {
    char line[12];

    rt_banner(c, 0, "KEEBART", rt_typed(now_ms, 0u, 7), rt_fade(now_ms, 0u));
    rt_banner(c, 9, "BIOS 0.4.2", rt_typed(now_ms, RT_LINE_MS, 10),
              rt_fade(now_ms, RT_LINE_MS));
    rt_text(c, 19, "RAM 64K OK", rt_typed(now_ms, 2u * RT_LINE_MS, 10),
            rt_fade(now_ms, 2u * RT_LINE_MS));
    rt_text(c, 27, s->is_left ? "HALF:LEFT" : "HALF:RIGHT",
            rt_typed(now_ms, 3u * RT_LINE_MS, s->is_left ? 9 : 10),
            rt_fade(now_ms, 3u * RT_LINE_MS));

    /* L4: "LAYER:" + layer name, clipped to the 4 cells left of the margin. */
    {
        char name[6];
        int n = rt_tag(name, 4, s->layer_name[0] ? s->layer_name : "BASE");
        int len = 0;
        const char *p = "LAYER:";
        while (*p != '\0') line[len++] = *p++;
        for (int i = 0; i < n; i++) line[len++] = name[i];
        line[len] = '\0';
        rt_text(c, 35, line, rt_typed(now_ms, 4u * RT_LINE_MS, len),
                rt_fade(now_ms, 4u * RT_LINE_MS));
    }

    rt_text(c, 43, "MODS:", rt_typed(now_ms, 5u * RT_LINE_MS, 5),
            rt_fade(now_ms, 5u * RT_LINE_MS));
    rt_mods(c, 51, s, rt_typed(now_ms, 6u * RT_LINE_MS, 8),
            rt_fade(now_ms, 6u * RT_LINE_MS));

    /* L7: "WPM: " + wpm as 3 zero-padded digits (wpm is a uint8). */
    {
        int len = 0;
        const char *p = "WPM: ";
        while (*p != '\0') line[len++] = *p++;
        line[len++] = (char)('0' + (s->wpm / 100u) % 10u);
        line[len++] = (char)('0' + (s->wpm / 10u) % 10u);
        line[len++] = (char)('0' + s->wpm % 10u);
        line[len] = '\0';
        rt_text(c, 59, line, rt_typed(now_ms, 7u * RT_LINE_MS, 8),
                rt_fade(now_ms, 7u * RT_LINE_MS));
    }

    /* L8: "KEYS: " + total presses, capped to 4 digits to fit the row. */
    {
        char digits[11];
        int dn = rt_u32(digits, s->left_presses + s->right_presses);
        int len = 0;
        const char *p = "KEYS: ";
        if (dn > 4) dn = 4;
        while (*p != '\0') line[len++] = *p++;
        for (int i = 0; i < dn; i++) line[len++] = digits[i];
        line[len] = '\0';
        rt_text(c, 67, line, rt_typed(now_ms, 8u * RT_LINE_MS, len),
                rt_fade(now_ms, 8u * RT_LINE_MS));
    }

    /* L9: prompt; the block cursor blinks on a 500 ms cycle with 100 ms
     * dithered edges — the on-block fades out ease-in over its last
     * 100 ms, the off-block fades in ease-out over its last 100 ms. */
    {
        int n = rt_typed(now_ms, RT_PROMPT_MS, 4);
        rt_text(c, 75, "K:\\>", n, rt_fade(now_ms, RT_PROMPT_MS));
        uint32_t block = now_ms / 500u;
        uint32_t local = now_ms % 500u;
        int density = 0;
        if ((block & 1u) != 0u) {
            density = local < 400u ? 16
                      : 16 - (ease_in((int)((local - 400u) * 256u / 100u)) * 16) / 256;
        } else if (local >= 400u) {
            density = (ease_out((int)((local - 400u) * 256u / 100u)) * 16) / 256;
        }
        if (n >= 4 && density > 0) {
            for (int j = 0; j < 7; j++)
                for (int i = 0; i < 5; i++)
                    if (dither_px(26 + i, 75 + j, density)) kso_px(c, 26 + i, 75 + j, true);
        }
    }
}

/* Right half only: SESSION panel with a WPM bar graph and key echo.
 * Entrance choreography after boot: 0-100 ms anticipation (border drawn
 * 1 px inset), 100-400 ms dithered ease-out fade-in at full size, content
 * lands at 400 ms — one frame after the border completes (follow-through). */
static void rt_session_panel(kso_canvas_t *c, const kso_state_t *s, uint32_t now_ms) {
    uint32_t el = now_ms - RT_BOOT_MS;
    int inset = el < 100u ? 1 : 0;
    int density = 16;
    if (el >= 100u && el < 400u) {
        density = (ease_out((int)((el - 100u) * 256u / 300u)) * 16) / 256;
    }
    int x = 1 + inset, y = 84 + inset, w = 62 - 2 * inset, h = 38 - 2 * inset;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            bool edge = (i == 0 || i == w - 1 || j == 0 || j == h - 1);
            if (edge && dither_px(x + i, y + j, density)) kso_px(c, x + i, y + j, true);
        }
    }
    if (el < 400u) return;                 /* content follow-through */

    kso_draw_text_centered(c, 32, 86, "SESSION", true);

    /* Mini bar graph: idle -> staggered traveling wave with breathing
     * amplitude, typing -> wpm ramp (telemetry, no overshoot). */
    kso_hline(c, 3, 108, 58, true);
    for (int i = 0; i < 11; i++) {
        int h;
        if (s->wpm == 0u) {
            uint32_t cyc = now_ms % 2000u;
            int tri = (int)(cyc < 1000u ? cyc * 256u / 1000u
                                        : (2000u - cyc) * 256u / 1000u);
            int amp = 2 + (ease_in_out(tri) * 4) / 256;   /* 2..6 px */
            h = 7 + (kso_sin32((now_ms - (uint32_t)i * 100u) / 100u +
                               (uint32_t)i * 3u) * amp) / 127;
        } else {
            h = ((int)s->wpm * (i + 2)) / 90;
        }
        if (h < 1) h = 1;
        if (h > 13) h = 13;
        kso_fill_rect(c, 4 + i * 5, 108 - h, 4, h, true);
    }

    /* Last key echoed in quotes. */
    {
        char key[6];
        char echo[8];
        int n = rt_tag(key, 4, s->last_key);
        int len = 0;
        echo[len++] = '"';
        for (int i = 0; i < n; i++) echo[len++] = key[i];
        echo[len++] = '"';
        echo[len] = '\0';
        kso_draw_text_centered(c, 32, 111, echo, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    rt_scanlines(c);
    rt_boot_log(c, s, s->now_ms);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    rt_scanlines(c);
    rt_boot_log(c, s, s->now_ms);
    if (s->now_ms >= RT_BOOT_MS) rt_session_panel(c, s, s->now_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
