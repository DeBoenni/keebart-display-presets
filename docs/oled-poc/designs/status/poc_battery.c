// Animation: events
/*
 * PoC — "Power & Telemetry" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven status board: redraws only on key presses / status changes, so
 * it uses almost no power while idle. The kso_state_t ABI has no battery or
 * USB fields, so battery level, charging and link state are derived
 * deterministically from now_ms purely to demo the rendering patterns; on real
 * firmware map battery_percentage() / is_usb_connected() here.
 *
 * Left:  big battery gauge (outline + tip + proportional fill), inverted
 *        charging bolt while plugged in, 2x percent readout, CHG/LOW status
 *        line, USB plug vs BLE link icon + HOST dot, WPM bar at the bottom.
 * Right: uptime counter, keypress heat strip (recent presses as columns that
 *        re-roll on every press + fresh-press flash), modifier chips,
 *        lock indicator matrix (C/N/S/W cells), layer-name marquee.
 */
#include "oled_canvas.h"

/* Demo power model, deterministic from now_ms (see header note). */
static void power_state(const kso_state_t *s, bool *charging, bool *usb, uint32_t *level) {
    uint32_t t = s->now_ms;
    *charging = ((t / 30000u) & 1u) == 0u;        /* plugged in every other 30 s window */
    *usb = ((t / 45000u) & 1u) == 0u;              /* wired link toggles every 45 s window */
    if (*charging) *level = 15u + (t / 500u) % 85u;  /* rises 15..99 while charging */
    else *level = 100u - (t / 500u) % 85u;            /* drains 100..15 on battery */
}

/* Right-aligned decimal, no stdio. */
static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, right - 5, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, right - kso_text_width(buf + i), y, buf + i, true);
}

/* buf >= 9 bytes: "HH:MM:SS", hours mod 100 (uptime-friendly). */
static void fmt_hms(char *buf, uint32_t now_ms) {
    uint32_t t = now_ms / 1000u;
    unsigned hh = (unsigned)((t / 3600u) % 100u);
    unsigned mm = (unsigned)((t / 60u) % 60u);
    unsigned ss = (unsigned)(t % 60u);
    buf[0] = (char)('0' + hh / 10u);
    buf[1] = (char)('0' + hh % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + mm / 10u);
    buf[4] = (char)('0' + mm % 10u);
    buf[5] = ':';
    buf[6] = (char)('0' + ss / 10u);
    buf[7] = (char)('0' + ss % 10u);
    buf[8] = '\0';
}

/* 2x-scaled 5x7 text (each font pixel becomes a 2x2 block). */
static void draw_text_2x(kso_canvas_t *c, int x, int y, const char *t) {
    for (; *t; t++, x += 12) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*t - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = g[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

static int text_2x_width(const char *t) {
    size_t n = strlen(t);
    return n == 0 ? 0 : (int)(n * 12u - 2u);
}

/* 8x7 lightning bolt, each set bit drawn as a 2x2 block, pixel-inverted so it
   stays visible on top of both lit and unlit battery fill. */
static void draw_bolt_inv(kso_canvas_t *c, int x, int y) {
    static const uint8_t B[7] = {
        0x0C, /* ....##.. */
        0x18, /* ...##... */
        0x3E, /* ..#####. */
        0x18, /* ...##... */
        0x30, /* ..##.... */
        0x60, /* .##..... */
        0xC0  /* ##...... */
    };
    for (int j = 0; j < 7; j++) {
        for (int i = 0; i < 8; i++) {
            if (B[j] & (uint8_t)(0x80u >> i)) {
                for (int dy = 0; dy < 2; dy++) {
                    for (int dx = 0; dx < 2; dx++) {
                        int px = x + i * 2 + dx;
                        int py = y + j * 2 + dy;
                        kso_px(c, px, py, !kso_get_px(c, px, py));
                    }
                }
            }
        }
    }
}

/* Small USB-A plug icon. */
static void draw_plug(kso_canvas_t *c, int x, int y) {
    kso_vline(c, x + 2, y, 4, true);      /* prongs */
    kso_vline(c, x + 5, y, 4, true);
    kso_rect(c, x, y + 4, 8, 6, true);    /* body */
    kso_px(c, x + 8, y + 5, true);        /* tip */
    kso_px(c, x + 9, y + 5, true);
    kso_px(c, x + 8, y + 8, true);
    kso_px(c, x + 9, y + 8, true);
}

static void mod_chip(kso_canvas_t *c, int x, int y, bool active, const char *label) {
    if (active) {
        kso_fill_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, false);
    } else {
        kso_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, true);
    }
}

static void lock_cell(kso_canvas_t *c, int x, int y, bool active, char label) {
    char l[2] = { label, '\0' };
    if (active) {
        kso_fill_round_rect(c, x, y, 14, 12, 3, true);
        kso_draw_text_centered(c, x + 7, y + 3, l, false);
    } else {
        kso_round_rect(c, x, y, 14, 12, 3, true);
        kso_draw_text_centered(c, x + 7, y + 3, l, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bool charging, usb;
    uint32_t level;
    power_state(s, &charging, &usb, &level);

    kso_draw_text_centered(c, 32, 2, "POWER", true);

    /* battery gauge: outline 46x22 + terminal tip, proportional fill */
    kso_rect(c, 6, 14, 46, 22, true);
    kso_fill_rect(c, 52, 20, 4, 10, true);
    int fill_w = (int)((42u * level) / 100u); /* interior x 8..49, y 16..33 */
    if (fill_w > 0) kso_fill_rect(c, 8, 16, fill_w, 18, true);
    if (charging) draw_bolt_inv(c, 21, 18);    /* centered 16x14 bolt */

    /* percent readout, 2x scaled */
    char pct[4];
    pct[0] = (char)('0' + (level / 10u) % 10u);
    pct[1] = (char)('0' + level % 10u);
    pct[2] = '%';
    pct[3] = '\0';
    draw_text_2x(c, 32 - text_2x_width(pct) / 2, 44, pct);

    const char *status = charging ? "CHARGING" : (level < 20u ? "LOW BATT" : "ON BATTERY");
    kso_draw_text_centered(c, 32, 64, status, true);

    kso_hline(c, 4, 78, 56, true);

    /* link row: USB plug icon vs BLE text, HOST dot on the right */
    if (usb) {
        draw_plug(c, 4, 84);
        kso_draw_text(c, 16, 87, "USB", true);
    } else {
        kso_draw_text(c, 4, 87, "BLE", true);
    }
    kso_vline(c, 36, 84, 12, true);
    kso_draw_text(c, 40, 87, "HOST", true);
    if (usb) kso_fill_rect(c, 60, 95, 3, 3, true);  /* link dot below the label */
    else kso_rect(c, 60, 95, 3, 3, true);

    kso_hline(c, 4, 102, 56, true);

    /* WPM bar along the bottom */
    kso_draw_text(c, 2, 110, "WPM", true);
    draw_u32_right(c, 62, 110, s->wpm);
    kso_rect(c, 2, 120, 60, 8, true);
    int wpm = s->wpm > 120u ? 120 : (int)s->wpm;
    int wf = (58 * wpm) / 120;
    if (wf > 0) kso_fill_rect(c, 3, 121, wf, 6, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[9];
    kso_draw_text_centered(c, 32, 2, "TELEMETRY", true);

    /* uptime counter */
    kso_draw_text(c, 2, 12, "UPTIME", true);
    fmt_hms(buf, s->now_ms);
    kso_draw_text(c, 2, 22, buf, true);

    kso_hline(c, 4, 34, 56, true);

    /* keypress heat strip: 15 columns, heights re-roll with every press count,
       rightmost column flashes tall while the last press is fresh */
    kso_draw_text(c, 2, 38, "HEAT", true);
    uint32_t total = s->left_presses + s->right_presses;
    draw_u32_right(c, 62, 38, total);
    uint32_t mix = total * 2654435761u;
    bool fresh = (s->now_ms - s->last_press_ms) < 300u;
    for (int i = 0; i < 15; i++) {
        int h = 2 + (int)((mix >> (unsigned)i) % 23u); /* 2..24 */
        if (fresh && i == 14) h = 26;
        int x = 2 + i * 4;
        kso_fill_rect(c, x, 72 - h, 2, h, true);
    }
    kso_hline(c, 2, 72, 60, true);

    /* modifier chips */
    mod_chip(c, 2, 82, (s->mods & KSO_MOD_CTRL) != 0, "CTRL");
    mod_chip(c, 17, 82, (s->mods & KSO_MOD_SHIFT) != 0, "SHFT");
    mod_chip(c, 32, 82, (s->mods & KSO_MOD_ALT) != 0, "ALT");
    mod_chip(c, 47, 82, (s->mods & KSO_MOD_GUI) != 0, "GUI");

    /* lock indicator matrix: C N S W cells */
    lock_cell(c, 2, 98, (s->locks & KSO_LOCK_CAPS) != 0, 'C');
    lock_cell(c, 18, 98, (s->locks & KSO_LOCK_NUM) != 0, 'N');
    lock_cell(c, 34, 98, (s->locks & KSO_LOCK_SCROLL) != 0, 'S');
    lock_cell(c, 50, 98, (s->locks & KSO_LOCK_CAPS_WORD) != 0, 'W');

    kso_hline(c, 4, 116, 56, true);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 64, 120, lname, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
