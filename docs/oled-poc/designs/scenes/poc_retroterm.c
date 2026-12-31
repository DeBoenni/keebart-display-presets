// Animation: balanced
/*
 * PoC — "CRT Terminal Boot" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: every pixel is a pure function of (state, now_ms) — no
 * per-call counters and no persistent state, so frames are deterministic
 * and self-heal on any now_ms jump or back-jump. Motion stays modest once
 * boot finishes: the prompt cursor blinks at 500 ms and the right-half bar
 * graph idles along; before that, the typing log itself is the animation.
 *
 * Both halves share one composition: faint CRT scanlines (every 4th row,
 * one dot every 8 px) under a boot log that types itself on a fixed
 * schedule — line L starts at L*600 ms and types ~30 ms per char:
 *   L0/L1  KEEBART / BIOS 0.4.2 — inverted block header (split for 64 px)
 *   L2     RAM 64K OK
 *   L3     HALF:LEFT / HALF:RIGHT
 *   L4     LAYER:<layer_name>    (clipped to 4 cells, '>' marks a cut)
 *   L5/L6  MODS: flag cells CT SG AL GU (filled square = held)
 *   L7     WPM:<3 digits>   L8 KEYS:<left+right presses, 4-digit cap>
 *   L9     K:\> prompt with a block cursor blinking ((now_ms/500) & 1)
 * The lines carry live state, so idle and typing render differently, and
 * for large now_ms the whole log sits finished with the cursor blinking.
 *
 * Left:  a terminal parked at its prompt — log + blinking cursor.
 * Right: after boot (>= 5520 ms) also a SESSION panel: a WPM mini bar
 *        graph (a kso_sin32(now_ms) wave while wpm is 0, a wpm ramp while
 *        typing) plus the last key echoed in quotes.
 */
#include "oled_canvas.h"

#define RT_TYPE_MS   30u                 /* ms per typed character         */
#define RT_LINE_MS   600u                /* line L starts at L*RT_LINE_MS  */
#define RT_PROMPT_MS (9u * RT_LINE_MS)   /* prompt line starts             */
#define RT_BOOT_MS   (RT_PROMPT_MS + 4u * RT_TYPE_MS) /* prompt fully typed */

/* Characters of a `len`-char line visible at now_ms (typing starts at
 * start_ms, one character per RT_TYPE_MS). */
static int rt_typed(uint32_t now_ms, uint32_t start_ms, int len) {
    if (len <= 0 || now_ms < start_ms) return 0;
    uint32_t n = (now_ms - start_ms) / RT_TYPE_MS;
    return n >= (uint32_t)len ? len : (int)n;
}

/* Plain log text at the fixed left margin (x = 2). */
static void rt_text(kso_canvas_t *c, int y, const char *s, int n) {
    for (int i = 0; i < n && s[i] != '\0'; i++) {
        kso_draw_char(c, 2 + i * 6, y, s[i], true);
    }
}

/* Full-width inverted banner row; the text punches through as dark. */
static void rt_banner(kso_canvas_t *c, int y, const char *s, int n) {
    if (n <= 0) return;
    kso_fill_rect(c, 0, y, 64, 9, true);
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
static void rt_mods(kso_canvas_t *c, int y, const kso_state_t *s, int n_chars) {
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
            kso_draw_char(c, cx + k * 6, y, TAGS[i][k], true);
        }
        if (vis == 2) {
            if (s->mods & MASKS[i]) kso_fill_rect(c, cx + 12, y + 2, 3, 3, true);
            else kso_rect(c, cx + 12, y + 2, 3, 3, true);
        }
    }
}

/* The self-typing boot log shared by both halves (fixed y offsets). */
static void rt_boot_log(kso_canvas_t *c, const kso_state_t *s, uint32_t now_ms) {
    char line[12];

    rt_banner(c, 0, "KEEBART", rt_typed(now_ms, 0u, 7));
    rt_banner(c, 9, "BIOS 0.4.2", rt_typed(now_ms, RT_LINE_MS, 10));
    rt_text(c, 19, "RAM 64K OK", rt_typed(now_ms, 2u * RT_LINE_MS, 10));
    rt_text(c, 27, s->is_left ? "HALF:LEFT" : "HALF:RIGHT",
            rt_typed(now_ms, 3u * RT_LINE_MS, s->is_left ? 9 : 10));

    /* L4: "LAYER:" + layer name, clipped to the 4 cells left of the margin. */
    {
        char name[6];
        int n = rt_tag(name, 4, s->layer_name[0] ? s->layer_name : "BASE");
        int len = 0;
        const char *p = "LAYER:";
        while (*p != '\0') line[len++] = *p++;
        for (int i = 0; i < n; i++) line[len++] = name[i];
        line[len] = '\0';
        rt_text(c, 35, line, rt_typed(now_ms, 4u * RT_LINE_MS, len));
    }

    rt_text(c, 43, "MODS:", rt_typed(now_ms, 5u * RT_LINE_MS, 5));
    rt_mods(c, 51, s, rt_typed(now_ms, 6u * RT_LINE_MS, 8));

    /* L7: "WPM: " + wpm as 3 zero-padded digits (wpm is a uint8). */
    {
        int len = 0;
        const char *p = "WPM: ";
        while (*p != '\0') line[len++] = *p++;
        line[len++] = (char)('0' + (s->wpm / 100u) % 10u);
        line[len++] = (char)('0' + (s->wpm / 10u) % 10u);
        line[len++] = (char)('0' + s->wpm % 10u);
        line[len] = '\0';
        rt_text(c, 59, line, rt_typed(now_ms, 7u * RT_LINE_MS, 8));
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
        rt_text(c, 67, line, rt_typed(now_ms, 8u * RT_LINE_MS, len));
    }

    /* L9: prompt; the block cursor blinks once the prompt is typed. */
    {
        int n = rt_typed(now_ms, RT_PROMPT_MS, 4);
        rt_text(c, 75, "K:\\>", n);
        if (n >= 4 && ((now_ms / 500u) & 1u) != 0u) {
            kso_fill_rect(c, 26, 75, 5, 7, true);
        }
    }
}

/* Right half only: SESSION panel with a WPM bar graph and key echo. */
static void rt_session_panel(kso_canvas_t *c, const kso_state_t *s, uint32_t now_ms) {
    kso_rect(c, 1, 84, 62, 38, true);
    kso_draw_text_centered(c, 32, 86, "SESSION", true);

    /* Mini bar graph: idle -> slow kso_sin32 wave, typing -> wpm ramp. */
    kso_hline(c, 3, 108, 58, true);
    for (int i = 0; i < 11; i++) {
        int h;
        if (s->wpm == 0u) {
            h = 7 + (kso_sin32(now_ms / 64u + (uint32_t)i * 3u) * 6) / 127;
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
