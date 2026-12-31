/* Sequence harness: renders one preset over a run of timestamps inside a single
 * process, so designs that keep their own simulation state (game loops, cellular
 * automata) can be checked for motion. `harness.c` renders one frame per process
 * and therefore only ever sees such a design's first frame.
 *
 * Prints, per frame: ink percentage and how much of the framebuffer differs from
 * frame 0, then a one-line verdict the caller can parse.
 */
#include "oled_preset.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void kso_preset_render(kso_canvas_t *canvas, const kso_state_t *state);

static double ink_of(const kso_canvas_t *c) {
    unsigned lit = 0;
    for (unsigned i = 0; i < KSO_FB_BYTES; i++) {
        uint8_t byte = c->fb[i];
        while (byte) {
            lit += (unsigned)(byte & 1u);
            byte >>= 1;
        }
    }
    return (double)lit / (double)(KSO_WIDTH * KSO_HEIGHT) * 100.0;
}

static unsigned changed(const kso_canvas_t *a, const kso_canvas_t *b) {
    unsigned diff = 0;
    for (unsigned i = 0; i < KSO_FB_BYTES; i++) {
        uint8_t x = (uint8_t)(a->fb[i] ^ b->fb[i]);
        while (x) {
            diff += (unsigned)(x & 1u);
            x >>= 1;
        }
    }
    return diff;
}

int main(int argc, char **argv) {
    if (argc < 6) {
        fprintf(stderr,
                "usage: %s left(0/1) start_ms step_ms frames wpm layer [last_press_ms] "
                "[last_key] [layer_name] [mods] [locks] [presses]\n", argv[0]);
        return 2;
    }
    int left = atoi(argv[1]) != 0;
    uint32_t start = (uint32_t)strtoul(argv[2], NULL, 10);
    uint32_t step = (uint32_t)strtoul(argv[3], NULL, 10);
    int frames = atoi(argv[4]);
    if (frames < 1) frames = 1;
    if (frames > 256) frames = 256;

    kso_canvas_t first, canvas;
    memset(&first, 0, sizeof(first));
    double best = 0.0;
    unsigned distinct = 0;
    double ink_max = 0.0;

    for (int frame = 0; frame < frames; frame++) {
        kso_state_t s;
        memset(&s, 0, sizeof(s));
        s.is_left = left;
        s.now_ms = start + (uint32_t)frame * step;
        s.wpm = (uint8_t)atoi(argv[5]);
        s.layer = (uint8_t)atoi(argv[6]);
        s.last_press_ms = argc > 7 ? (uint32_t)strtoul(argv[7], NULL, 10) : 0u;
        const char *key = argc > 8 ? argv[8] : "";
        const char *lname = argc > 9 ? argv[9] : "BASE";
        s.mods = (uint8_t)(argc > 10 ? atoi(argv[10]) : 0);
        s.locks = (uint8_t)(argc > 11 ? atoi(argv[11]) : 0);
        s.left_presses = (uint32_t)(argc > 12 ? strtoul(argv[12], NULL, 10) : 42u);
        s.right_presses = 31u;
        strncpy(s.last_key, key, sizeof(s.last_key) - 1);
        strncpy(s.layer_name, lname, sizeof(s.layer_name) - 1);

        kso_preset_render(&canvas, &s);
        if (frame == 0) first = canvas;
        double ink = ink_of(&canvas);
        if (ink > ink_max) ink_max = ink;
        double moved = (double)changed(&first, &canvas) /
                       (double)(KSO_WIDTH * KSO_HEIGHT) * 100.0;
        if (moved > best) best = moved;
        if (frame > 0 && changed(&first, &canvas) > 0) distinct++;
    }
    printf("SEQ frames=%d step=%u best_change=%.2f%% distinct=%u ink_max=%.2f%%\n",
           frames, step, best, distinct, ink_max);
    return 0;
}
