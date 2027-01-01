// Animation: balanced
/*
 * PoC 917 - "Equation Solver" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the panel redraws while awake and every pixel is a pure
 * function of now_ms. A linear equation aX+b=c is solved in three stacked
 * steps (given, isolate the X term, divide), one step revealed every 1.2 s;
 * the current line is highlighted with an inverted box while its characters
 * "write in" over the first 0.7 s of the slot, manim MathTex style. After
 * a full solve the next equation in the table starts.
 *
 * Left:  the stacked solve lines, inverted-box highlight on the current step,
 *        a small operation tag per step (-5, +7, /2), a step progress bar,
 *        an EQ n/4 header and the layer marquee.
 * Right: a "STEP n/3" counter, the solution drawn big with 2x glyphs
 *        (X=? until solved, then X=<k>), step pips, a progress bar and a
 *        small WPM line.
 *
 * Motion: ease-out character write-in (sine-table ease_out on the reveal
 *   count), ease-in-out box travel between step rows with a 2 px sine arc,
 *   100 ms Bayer fade-in on the highlight box, 100 ms anticipation retract
 *   (box insets 1 px) before each step change, and 100 ms follow-through
 *   (op tags, STEP counter, pips and the big solution all settle one frame
 *   after the hero write-in lands). Layers: HERO = current-step write-in,
 *   SUPPORT = op tags / pips / readouts, TEXTURE = breathing dithered edge
 *   dots (4 s ambient loop). All beats quantized to 100 ms; the progress
 *   bar stays linear on purpose (telemetry, no easing on status data).
 */
#include "oled_canvas.h"

#define NUM_EQ    4
#define STEP_MS   1200u                 /* one solver step every 1.2 s */
#define EQ_MS     (STEP_MS * 3u)        /* full solve, then next equation */
#define REVEAL_MS 700u                  /* write-in time of the current line */
#define SETTLE_MS 100u                  /* follow-through: 1 frame late settle */
#define ANTIC_MS  100u                  /* anticipation: 1 frame counter-move */
#define BAR_W     54                    /* progress bar inner width in px */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md) --------------------------
 * Sine-table easing on the 32-step kso_sin32 and Bayer-4 ordered dithering
 * for 1-bit fades. px_fade only ever SETS pixels, never clears, so a faded
 * layer cannot punch holes in layers drawn before it. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], decelerating into rest (enters, landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* t in [0,256] -> [0,256], symmetric slow-start/slow-end (repositions).
 * (1 - cos(pi*t))/2 on the 32-step table: cos(p) = sin(p + 8). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 16) / 256;
    int frac = (t * 16) % 256;
    int s0 = kso_sin32((uint32_t)ph + 8u);
    int s1 = kso_sin32((uint32_t)ph + 9u);
    int s = s0 + ((s1 - s0) * frac) / 256;
    return 128 - (s * 128) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* (a, b, c) of aX+b=c; every (c-b)/a is an integer. */
static const int8_t EQS[NUM_EQ][3] = {
    { 2,  5, 13},   /* 2X+5=13 -> X=4 */
    { 3, -7, 14},   /* 3X-7=14 -> X=7 */
    { 5,  2, 17},   /* 5X+2=17 -> X=3 */
    { 4, -9, 11},   /* 4X-9=11 -> X=5 */
};

static int str_len(const char *s) {
    int n = 0;
    while (s[n] != '\0') n++;
    return n;
}

/* Append the signed decimal form of v at out; returns chars written. */
static int put_num(char *out, int v) {
    int i = 0;
    unsigned int u;
    if (v < 0) {
        out[i++] = '-';
        u = (unsigned int)(-(v + 1)) + 1u;
    } else {
        u = (unsigned int)v;
    }
    char tmp[10];
    int n = 0;
    if (u == 0u) tmp[n++] = '0';
    while (u > 0u) {
        tmp[n++] = (char)('0' + (int)(u % 10u));
        u /= 10u;
    }
    while (n > 0) out[i++] = tmp[--n];
    return i;
}

/* Step `line` (0..2) of equation `eq` as text: "2X+5=13", "2X=8", "X=4". */
static void build_line(char *out, int eq, int line) {
    int a = EQS[eq][0];
    int b = EQS[eq][1];
    int c = EQS[eq][2];
    int i = 0;
    if (line == 0) {
        i += put_num(out + i, a);
        out[i++] = 'X';
        if (b >= 0) out[i++] = '+';
        i += put_num(out + i, b < 0 ? -b : b);
        out[i++] = '=';
        i += put_num(out + i, c);
    } else if (line == 1) {
        i += put_num(out + i, a);
        out[i++] = 'X';
        out[i++] = '=';
        i += put_num(out + i, c - b);
    } else {
        out[i++] = 'X';
        out[i++] = '=';
        i += put_num(out + i, (c - b) / a);
    }
    out[i] = '\0';
}

/* Operation tag for a revealed step: line 1 -> signed -b, line 2 -> "/" a. */
static void build_op(char *out, int eq, int line) {
    int a = EQS[eq][0];
    int b = EQS[eq][1];
    int i = 0;
    if (line == 1) {
        int v = -b;
        if (v >= 0) out[i++] = '+';
        i += put_num(out + i, v < 0 ? -v : v);
    } else {
        out[i++] = '/';
        i += put_num(out + i, a);
    }
    out[i] = '\0';
}

/* "EQ n/4" header. */
static void build_head(char *out, int eq) {
    int i = 0;
    out[i++] = 'E';
    out[i++] = 'Q';
    out[i++] = ' ';
    i += put_num(out + i, eq + 1);
    out[i++] = '/';
    i += put_num(out + i, NUM_EQ);
    out[i] = '\0';
}

/* "STEP n/3" counter. */
static void build_step(char *out, int line) {
    int i = 0;
    out[i++] = 'S';
    out[i++] = 'T';
    out[i++] = 'E';
    out[i++] = 'P';
    out[i++] = ' ';
    i += put_num(out + i, line + 1);
    out[i++] = '/';
    out[i++] = '3';
    out[i] = '\0';
}

/* Zero-padded three-digit decimal, wraps at 1000. */
static void dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

/* 2x-scaled text: each 5x7 font pixel becomes a 2x2 block, painted via kso_blit_mask. */
static void draw_text2(kso_canvas_t *c, int x, int y, const char *text) {
    for (; *text != '\0'; text++, x += 12) {
        uint8_t buf[28];
        for (int i = 0; i < 28; i++) buf[i] = 0;
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = (unsigned char)'?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((cols[col] & (uint8_t)(1u << row)) == 0) continue;
                for (int dy = 0; dy < 2; dy++) {
                    int yy = row * 2 + dy;
                    for (int dx = 0; dx < 2; dx++) {
                        int xx = col * 2 + dx;
                        buf[yy * 2 + (xx >> 3)] |= (uint8_t)(0x80u >> (xx & 7));
                    }
                }
            }
        }
        kso_blit_mask(c, x, y, 10, 14, buf, true);
    }
}

/* Step progress bar: outline plus a fill that sweeps once per 1.2 s slot.
 * Linear on purpose: telemetry reads as toy-like when eased (restraint). */
static void progress(kso_canvas_t *c, uint32_t now_ms, int y) {
    int t_in = (int)(now_ms % STEP_MS);
    int w = (int)((uint32_t)BAR_W * (uint32_t)t_in / STEP_MS);
    kso_rect(c, 4, y, 56, 7, true);
    if (w > 0) kso_fill_rect(c, 5, y + 1, w, 5, true);
}

/* TEXTURE: subliminal breathing dot columns on both panel edges, Bayer-
 * dithered on a 4 s ambient loop. Never competes with the hero write-in. */
static void edge_texture(kso_canvas_t *c, uint32_t t) {
    int level = 3 + (kso_sin32(t / 125u) + 127) / 64;   /* 3..6, 4 s turn */
    for (int y = 20; y < 100; y += 4) {
        px_fade(c, 0, y, level);
        px_fade(c, (int)KSO_WIDTH - 1, y + 2, level);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int eq = (int)((t / EQ_MS) % (uint32_t)NUM_EQ);
    int line = (int)((t / STEP_MS) % 3u);
    int t_eq = (int)(t % EQ_MS);

    /* follow-through: the header shows the previous equation for the first
     * 100 ms of a new one, settling one frame after the lines change */
    int eq_shown = (t_eq < (int)SETTLE_MS) ? (eq + NUM_EQ - 1) % NUM_EQ : eq;
    char head[12];
    build_head(head, eq_shown);
    kso_draw_text_centered(c, 32, 3, head, true);

    edge_texture(c, t);

    /* keypress flash dot next to the header (wrap-safe age) */
    if (t - s->last_press_ms < 250u) kso_fill_rect(c, 57, 3, 5, 5, true);

    /* stacked solve lines; only steps up to `line` are on screen */
    for (int i = 0; i <= line; i++) {
        int y = 28 + i * 20;
        char lbuf[16];
        build_line(lbuf, eq, i);
        int len = str_len(lbuf);
        if (i == line) {
            /* HERO: the highlight box travels from the previous step's row
             * with ease-in-out plus a 2 px sine arc, fading in through the
             * Bayer matrix over the first 100 ms; the characters write in
             * one frame later (follow-through) with an eased reveal. */
            int t_in = (int)(t % STEP_MS);
            int prev_y = (line > 0) ? 28 + (line - 1) * 20 : y;
            int prog = (t_in < 200) ? (t_in * 256) / 200 : 256;
            int e = ease_in_out(prog);
            int box_y = prev_y + ((y - prev_y) * e) / 256;
            int arc = (kso_sin32((uint32_t)(prog / 8)) * 2) / 127;
            /* anticipation: retract 1 px during the last 100 ms of the slot */
            int retract = (t_in >= (int)(STEP_MS - ANTIC_MS)) ? 1 : 0;
            int w = len * 6 - 1;
            int bx = 32 - w / 2 - 3 + arc + retract;
            int by = box_y - 2 + retract;
            int bw = w + 6 - 2 * retract;
            int bh = 11 - 2 * retract;
            int fade = (t_in < (int)SETTLE_MS)
                     ? (ease_out((t_in * 256) / (int)SETTLE_MS) * 16) / 256
                     : 16;
            for (int yy = 0; yy < bh; yy++) {
                for (int xx = 0; xx < bw; xx++) {
                    px_fade(c, bx + xx, by + yy, fade);
                }
            }
            /* write-in starts one frame after the box lands (follow-through) */
            int t_w = t_in - (int)SETTLE_MS;
            int n = 0;
            if (t_w > 0) {
                int e_w = ease_out((int)((uint32_t)t_w * 256u / REVEAL_MS));
                n = (int)((uint32_t)len * (uint32_t)e_w / 256u);
                if (n > len) n = len;
            }
            char tmp[16];
            for (int k = 0; k < n; k++) tmp[k] = lbuf[k];
            tmp[n] = '\0';
            if (n > 0) {
                int wt = n * 6 - 1;
                kso_draw_text(c, 32 - wt / 2, box_y, tmp, false);
            }
            /* op tag settles one frame after the write-in completes */
            if (i > 0 && t_in >= (int)(2u * SETTLE_MS + REVEAL_MS)) {
                char op[8];
                build_op(op, eq, i);
                kso_draw_text(c, 3, y, op, true);
            }
        } else {
            kso_draw_text_centered(c, 32, y, lbuf, true);
            if (i > 0) {
                char op[8];
                build_op(op, eq, i);
                kso_draw_text(c, 3, y, op, true);
            }
        }
    }

    progress(c, t, 88);
    kso_draw_text_centered(c, 32, 104, "SOLVE", true);
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 116, s->layer_name, t, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int eq = (int)((t / EQ_MS) % (uint32_t)NUM_EQ);
    int line = (int)((t / STEP_MS) % 3u);
    int t_in = (int)(t % STEP_MS);

    edge_texture(c, t);

    /* follow-through + stagger: the STEP counter and pips lag one frame
     * (100 ms) behind the left half's header, which itself lags the lines */
    int line_shown = (t_in < (int)SETTLE_MS) ? (line + 2) % 3 : line;

    char step[12];
    build_step(step, line_shown);
    kso_draw_text_centered(c, 32, 3, step, true);

    /* big solution: X=? until the last step's write-in has settled, then
     * X=<k> lands with an eased underline accent (the one "wow" moment) */
    char big[8];
    int bi = 0;
    big[bi++] = 'X';
    big[bi++] = '=';
    bool solved = (line == 2) && (t_in >= (int)(2u * SETTLE_MS + REVEAL_MS));
    if (solved) {
        int a = EQS[eq][0];
        int b = EQS[eq][1];
        int cc = EQS[eq][2];
        bi += put_num(big + bi, (cc - b) / a);
    } else {
        big[bi++] = '?';
    }
    big[bi] = '\0';
    int blen = str_len(big);
    int bw2 = blen * 12 - 2;
    draw_text2(c, 32 - bw2 / 2, 20, big);
    if (solved) {
        /* underline sweeps out with ease-out over 100 ms, then holds */
        int ul = (bw2 * ease_out((t_in - (int)(2u * SETTLE_MS + REVEAL_MS)) * 256 / (int)SETTLE_MS)) / 256;
        if (ul > 0) kso_hline(c, 32 - bw2 / 2, 36, ul, true);
    }

    char head[12];
    build_head(head, eq);
    kso_draw_text_centered(c, 32, 44, head, true);

    /* step pips: filled = done, outline = current, absent = pending;
     * they follow the same one-frame lag as the STEP counter */
    for (int i = 0; i < 3; i++) {
        int x = 17 + i * 12;
        if (i < line_shown) kso_fill_rect(c, x, 56, 6, 6, true);
        else if (i == line_shown) kso_rect(c, x, 56, 6, 6, true);
    }

    progress(c, t, 72);

    kso_hline(c, 4, 88, 56, true);
    char w[4];
    dec3(w, s->wpm);
    kso_draw_text(c, 4, 94, "WPM", true);
    kso_draw_text(c, 28, 94, w, true);
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 110, s->layer_name, t, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
