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
 */
#include "oled_canvas.h"

#define NUM_EQ    4
#define STEP_MS   1200u                 /* one solver step every 1.2 s */
#define EQ_MS     (STEP_MS * 3u)        /* full solve, then next equation */
#define REVEAL_MS 700u                  /* write-in time of the current line */
#define BAR_W     54                    /* progress bar inner width in px */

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

/* Step progress bar: outline plus a fill that sweeps once per 1.2 s slot. */
static void progress(kso_canvas_t *c, uint32_t now_ms, int y) {
    int t_in = (int)(now_ms % STEP_MS);
    int w = (int)((uint32_t)BAR_W * (uint32_t)t_in / STEP_MS);
    kso_rect(c, 4, y, 56, 7, true);
    if (w > 0) kso_fill_rect(c, 5, y + 1, w, 5, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int eq = (int)((t / EQ_MS) % (uint32_t)NUM_EQ);
    int line = (int)((t / STEP_MS) % 3u);

    char head[12];
    build_head(head, eq);
    kso_draw_text_centered(c, 32, 3, head, true);

    /* keypress flash dot next to the header (wrap-safe age) */
    if (t - s->last_press_ms < 250u) kso_fill_rect(c, 57, 3, 5, 5, true);

    /* stacked solve lines; only steps up to `line` are on screen */
    for (int i = 0; i <= line; i++) {
        int y = 28 + i * 20;
        char lbuf[16];
        build_line(lbuf, eq, i);
        int len = str_len(lbuf);
        if (i == line) {
            /* current step: inverted box, characters write in over REVEAL_MS */
            int t_in = (int)(t % STEP_MS);
            int n = (int)((uint32_t)len * (uint32_t)t_in / REVEAL_MS);
            if (n > len) n = len;
            char tmp[16];
            for (int k = 0; k < n; k++) tmp[k] = lbuf[k];
            tmp[n] = '\0';
            int w = len * 6 - 1;
            kso_fill_rect(c, 32 - w / 2 - 3, y - 2, w + 6, 11, true);
            if (n > 0) {
                int wt = n * 6 - 1;
                kso_draw_text(c, 32 - wt / 2, y, tmp, false);
            }
            if (i > 0) {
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

    char step[12];
    build_step(step, line);
    kso_draw_text_centered(c, 32, 3, step, true);

    /* big solution: X=? until the last step, then X=<k> at 2x scale */
    char big[8];
    int bi = 0;
    big[bi++] = 'X';
    big[bi++] = '=';
    if (line == 2) {
        int a = EQS[eq][0];
        int b = EQS[eq][1];
        int cc = EQS[eq][2];
        bi += put_num(big + bi, (cc - b) / a);
    } else {
        big[bi++] = '?';
    }
    big[bi] = '\0';
    int blen = str_len(big);
    draw_text2(c, 32 - (blen * 12 - 2) / 2, 20, big);

    char head[12];
    build_head(head, eq);
    kso_draw_text_centered(c, 32, 44, head, true);

    /* step pips: filled = done, outline = current, absent = pending */
    for (int i = 0; i < 3; i++) {
        int x = 17 + i * 12;
        if (i < line) kso_fill_rect(c, x, 56, 6, 6, true);
        else if (i == line) kso_rect(c, x, 56, 6, 6, true);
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
