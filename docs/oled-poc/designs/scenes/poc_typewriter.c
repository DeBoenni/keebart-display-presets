// Animation: balanced
/*
 * PoC 7 — "Typewriter Terminal" (OLED 64x128, Sofle Choc Pro).
 *
 * Text-and-UI patterns, all deterministic from now_ms. Balanced mode: ~10 fps
 * while active so the typewriter cursor, marquees and countdown bar visibly
 * animate, throttled to 2 fps after 10 s idle.
 *
 * Split-half dialogue: the LEFT half plays the PROMPT (layer name typed out
 * character by character with a blinking block cursor, like a shell), the
 * RIGHT half plays the RESPONSE (last key typed out with a time offset).
 *
 * Left:  PROMPT label + typewriter line, ping-pong marquee strip of the layer
 *        name, CTRL/SHFT/ALT/GUI chips, total key counter, idle countdown bar
 *        (10 s window since last_press_ms), lock flags.
 * Right: RESP label + typewriter response line, wrap marquee strip of the
 *        layer name (SDK kso_draw_marquee_centered scrolls continuously),
 *        big 2x-scaled WPM, L/R key counters, layer number, lock flags.
 *
 * Motion: easing family is symmetric (ease_in_out) for the ping-pong
 * turnarounds and the countdown drain, decelerate (ease_out) for the cursor
 * fade-in, accelerate (ease_in) for its fade-out.
 * HERO left  = the PROMPT typewriter: characters land on 100 ms frames
 *              (quantized from 150 ms), the newest character inverts for its
 *              first frame (keystroke pop micro-interaction), and the block
 *              cursor blinks on a 500 ms cycle with 100 ms dithered
 *              ease-in/ease-out edges instead of a hard on/off.
 * HERO right = the RESP typewriter, staggered 600 ms behind the prompt,
 *              with the same keystroke pop and eased cursor.
 * SUPPORT    = the ping-pong strip: 2 px per 100 ms frame with ease_in_out
 *              turnarounds (decelerates into each edge instead of bouncing
 *              linearly) and a Bayer edge fade on clipped glyphs; the idle
 *              countdown bar drains ease_in_out over the 10 s window with a
 *              dithered leading edge.
 * TEXTURE    = modifier chips, counters, lock flags (static state readouts).
 * All beats are multiples of 100 ms; the typewriter landing is the one wow
 * moment.
 */
#include "oled_canvas.h"

#define TW_TICK_MS 100u      /* typewriter: ms per character (1 frame) */
#define TW_HOLD_TICKS 10     /* pause (in ticks) after a line is fully typed */
#define IDLE_WINDOW_MS 10000u /* countdown bar length since last keypress */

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

static int ease_in_out(int t) {       /* symmetric slow ends: turnarounds */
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

/* Draw prefix fully + first n chars of text; returns x just past the last glyph. */
static int draw_typed(kso_canvas_t *c, int x, int y, const char *prefix,
                      const char *text, int n) {
    for (; *prefix; prefix++, x += 6) kso_draw_char(c, x, y, *prefix, true);
    int i = 0;
    for (; text[i] != '\0' && i < n; i++, x += 6) kso_draw_char(c, x, y, text[i], true);
    return x;
}

/* Blinking block cursor at x (5x7) on a 500 ms cycle with 100 ms dithered
 * edges: the on-block fades out ease-in over its last 100 ms, the off-block
 * fades in ease-out over its last 100 ms. */
static void block_cursor(kso_canvas_t *c, int x, int y, uint32_t now_ms) {
    if (x + 5 > (int)KSO_WIDTH) return;
    uint32_t block = now_ms / 500u;
    uint32_t local = now_ms % 500u;
    int density = 0;
    if ((block & 1u) != 0u) {
        density = local < 400u ? 16
                  : 16 - (ease_in((int)((local - 400u) * 256u / 100u)) * 16) / 256;
    } else if (local >= 400u) {
        density = (ease_out((int)((local - 400u) * 256u / 100u)) * 16) / 256;
    }
    if (density <= 0) return;
    for (int j = 0; j < 7; j++)
        for (int i = 0; i < 5; i++)
            if (dither_px(x + i, y + j, density)) kso_px(c, x + i, y + j, true);
}

/* Keystroke pop: invert the newest character for its first 100 ms frame. */
static void keystroke_pop(kso_canvas_t *c, int x, int y, char ch) {
    kso_fill_rect(c, x, y, 5, 7, true);
    kso_draw_char(c, x, y, ch, false);
}

/* Draw text clipped to [clip_x, clip_x + clip_w) with a Bayer edge fade:
 * glyph pixels within 6 px of a clip edge thin out through the dither
 * gate instead of cutting off hard. */
static void draw_text_clip(kso_canvas_t *c, int clip_x, int clip_w, int x, int y,
                           const char *text) {
    for (const char *p = text; *p; p++, x += 6) {
        if (x + 5 < clip_x || x >= clip_x + clip_w) continue;
        unsigned char u = (unsigned char)*p;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            int px = x + col;
            if (px < clip_x || px >= clip_x + clip_w) continue;
            int edge = px - clip_x;
            if (clip_x + clip_w - 1 - px < edge) edge = clip_x + clip_w - 1 - px;
            int density = edge < 6 ? 4 + edge * 2 : 16;   /* 4..16 ramp */
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) && dither_px(px, y + row, density))
                    kso_px(c, px, y + row, true);
            }
        }
    }
}

/* Ping-pong marquee: text slides right until flush, then back, looping.
 * 2 px per 100 ms frame (quantized); ease_in_out at each turnaround so the
 * strip decelerates into the edges instead of bouncing linearly. */
static void draw_pingpong(kso_canvas_t *c, int clip_x, int clip_w, int y,
                          const char *text, uint32_t now_ms) {
    int w = kso_text_width(text);
    int max = w - clip_w;
    if (max <= 0) {
        kso_draw_text(c, clip_x + (clip_w - w) / 2, y, text, true);
        return;
    }
    uint32_t t = ((now_ms / 100u) * 2u) % (uint32_t)(2 * max);
    int off;
    if (t < (uint32_t)max) {
        off = (ease_in_out((int)(t * 256u / (uint32_t)max)) * max) / 256;
    } else {
        off = max - (ease_in_out((int)((t - (uint32_t)max) * 256u / (uint32_t)max)) * max) / 256;
    }
    draw_text_clip(c, clip_x, clip_w, clip_x + off, y, text);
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

static void draw_locks(kso_canvas_t *c, int y, uint8_t locks) {
    int x = 2;
    if (locks & KSO_LOCK_CAPS) { kso_draw_text(c, x, y, "CAPS", true); x += 26; }
    if (locks & KSO_LOCK_NUM) { kso_draw_text(c, x, y, "NUM", true); x += 22; }
    if (locks & KSO_LOCK_SCROLL) { kso_draw_text(c, x, y, "SCR", true); }
    if (!(locks & (KSO_LOCK_CAPS | KSO_LOCK_NUM | KSO_LOCK_SCROLL))) {
        kso_draw_text_centered(c, 32, y, "NO LOCKS", true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    char name[10]; /* prompt line shows at most 9 chars of the layer name */
    int ni = 0;
    while (lname[ni] != '\0' && ni < 9) { name[ni] = lname[ni]; ni++; }
    name[ni] = '\0';

    /* --- prompt line: typewriter reveal of the layer name on 100 ms
       frames, with a keystroke pop on the newest character --- */
    kso_draw_text(c, 2, 0, "PROMPT", true);
    int cycle = ni + TW_HOLD_TICKS;
    int pos = (int)((s->now_ms / TW_TICK_MS) % (uint32_t)cycle);
    int shown = pos > ni ? ni : pos;
    int cx = draw_typed(c, 2, 10, "> ", name, shown);
    if (shown > 0 && pos == shown)
        keystroke_pop(c, cx - 6, 10, name[shown - 1]);
    block_cursor(c, cx, 10, s->now_ms);

    kso_hline(c, 2, 24, 60, true);

    /* --- ping-pong marquee strip (eased turnarounds + Bayer edge fade) --- */
    kso_draw_text(c, 2, 28, "PINGPONG", true);
    kso_rect(c, 2, 38, 60, 12, true);
    draw_pingpong(c, 3, 58, 41, lname, s->now_ms);

    /* --- modifier chips --- */
    static const char *MLAB[4] = { "C", "S", "A", "G" };
    for (int i = 0; i < 4; i++) {
        int x = 2 + i * 15;
        uint8_t bit = (uint8_t)(1u << i);
        if (s->mods & bit) {
            kso_fill_round_rect(c, x, 56, 12, 10, 3, true);
            kso_draw_text_centered(c, x + 6, 58, MLAB[i], false);
        } else {
            kso_round_rect(c, x, 56, 12, 10, 3, true);
            kso_draw_text_centered(c, x + 6, 58, MLAB[i], true);
        }
    }

    /* --- total key counter --- */
    kso_hline(c, 2, 72, 60, true);
    kso_draw_text(c, 2, 78, "KEYS", true);
    draw_u32(c, 32, 78, s->left_presses + s->right_presses);

    /* --- idle countdown bar: 10 s window since last keypress, drained
       ease_in_out (slow start, fast middle, gentle end) with a dithered
       leading edge --- */
    uint32_t elapsed = s->last_press_ms <= s->now_ms ? s->now_ms - s->last_press_ms : 0u;
    int p = elapsed >= IDLE_WINDOW_MS ? 256 : (int)(elapsed * 256u / IDLE_WINDOW_MS);
    int fill = (58 * (256 - ease_in_out(p))) / 256;
    int secs = (int)((IDLE_WINDOW_MS - (elapsed >= IDLE_WINDOW_MS ? IDLE_WINDOW_MS : elapsed)) / 1000u);
    char sec[4] = {
        (char)('0' + (unsigned)secs / 10u),
        (char)('0' + (unsigned)secs % 10u),
        'S', '\0'
    };
    kso_draw_text(c, 2, 90, "IDLE", true);
    kso_draw_text(c, 44, 90, sec, true);
    kso_rect(c, 2, 100, 60, 9, true);
    if (fill > 0) {
        kso_fill_rect(c, 3, 101, fill, 7, true);
        for (int j = 0; j < 7; j++)
            if (dither_px(3 + fill, 101 + j, 8)) kso_px(c, 3 + fill, 101 + j, true);
    }

    draw_locks(c, 118, s->locks);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    const char *key = s->last_key[0] ? s->last_key : "IDLE";
    char kbuf[10]; /* response line shows at most 9 chars of the key name */
    int ki = 0;
    while (key[ki] != '\0' && ki < 9) { kbuf[ki] = key[ki]; ki++; }
    kbuf[ki] = '\0';

    /* --- response line: typewriter reveal of the last key, staggered
       600 ms behind the prompt, same keystroke pop and eased cursor --- */
    kso_draw_text(c, 2, 0, "RESP", true);
    int cycle = ki + TW_HOLD_TICKS;
    int pos = (int)(((s->now_ms + 6u * TW_TICK_MS) / TW_TICK_MS) % (uint32_t)cycle);
    int shown = pos > ki ? ki : pos;
    int cx = draw_typed(c, 2, 10, "< ", kbuf, shown);
    if (shown > 0 && pos == shown)
        keystroke_pop(c, cx - 6, 10, kbuf[shown - 1]);
    block_cursor(c, cx, 10, s->now_ms);

    kso_hline(c, 2, 24, 60, true);

    /* --- wrap marquee strip: SDK helper scrolls the text continuously
       (status marquee, linear by design) --- */
    kso_draw_text(c, 2, 28, "WRAP", true);
    kso_rect(c, 2, 38, 60, 12, true);
    kso_draw_marquee_centered(c, 3, 58, 41, lname, s->now_ms, true);

    /* --- big 2x-scaled WPM digits (telemetry, no overshoot) --- */
    kso_draw_text(c, 2, 58, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    int w2 = (int)strlen(n) * 12 - 2; /* 2x scale: 10px glyph + 2px gap */
    int x0 = 62 - w2;
    for (const char *p = n; *p; p++, x0 += 12) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + col * 2, 54 + row * 2, 2, 2, true);
                }
            }
        }
    }

    kso_hline(c, 2, 76, 60, true);

    /* --- per-half key counters + layer number --- */
    kso_draw_text(c, 2, 82, "L", true);
    draw_u32(c, 12, 82, s->left_presses);
    kso_draw_text(c, 34, 82, "R", true);
    draw_u32(c, 44, 82, s->right_presses);
    kso_draw_text(c, 2, 94, "LYR", true);
    draw_u32(c, 26, 94, s->layer);

    /* --- full last-key echo, capped to fit --- */
    kso_draw_text(c, 2, 106, "KEY", true);
    char echo[7];
    int ei = 0;
    while (key[ei] != '\0' && ei < 6) { echo[ei] = key[ei]; ei++; }
    echo[ei] = '\0';
    kso_draw_text(c, 26, 106, echo, true);

    draw_locks(c, 118, s->locks);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
