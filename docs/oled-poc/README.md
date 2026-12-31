# OLED display proof of concepts — Sofle Choc Pro (64x128)

Sandbox-first exploration of custom OLED display designs for a wired
**Sofle Choc Pro** with two 64x128 OLED halves. This folder documents the
findings and ships the proof-of-concept renderer code. It is **not** a
`presets/community/` submission yet — see "Next steps" below.

## How custom OLED designs work in this repo

- One C file implements `kso_preset_render(kso_canvas_t *, const kso_state_t *)`
  (ABI in `sdk/oled_preset.h`). Drawing helpers (pixels, lines, rects,
  circles, 5x7 font, marquee text, `kso_sin32`) live in `sdk/oled_canvas.h`.
- The canvas is a 64x128 1-bit framebuffer in SSD1312 portrait page layout
  (byte = `(y/8)*64 + x`, bit = `y%8`).
- `state->is_left` selects the left/right half. Available state: `layer`,
  `layer_name[33]`, `mods` (CTRL/SHIFT/ALT/GUI bits), `locks`
  (NUM/CAPS/SCROLL/CAPS_WORD), `wpm`, `left_presses`, `right_presses`,
  `last_press_ms`, `now_ms`, `last_key[33]`.
- The first line `// Animation: events | balanced | always` selects the
  redraw cadence: events = redraw only on key/status change, balanced =
  ~10 fps active, 2 fps after 10 s idle, sleep after 60 s, always = 10 fps
  while awake. `now_ms` drives time-based animation.
- Hard limits: C11, integer-only math, no heap/sleeps/device access,
  <= 2 KiB static writable data, <= 1 KiB stack per render path.
- Build/simulator flags used by `preview.py`:
  `-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic` against `sdk/`.
- Submission shape (later): `presets/community/<id>/` with `preset.json`
  (schema example: `presets/official/keebart_horizon/preset.json`,
  `boards: ["sofle_choc_pro"]` for the wired OLED Sofle), an open-source
  license, and `oled/preset.c`. Live preview: `python3 preview.py --name <id>`.
  Flash via the fork's Actions workflow "Test on my keyboard".

## Proof of concepts

| File | Animation mode | Content |
| --- | --- | --- |
| `poc_status.c` | `events` | Left: layer pill + pips, CTRL/SHFT/ALT/GUI chips, last-key box, lock flags. Right: 3x-scaled WPM, total/L/R key counters, layer/key echo. Redraws only on change (lowest power). |
| `poc_bounce.c` | `always` | Left: bouncing ball with fading trail, speed scales with WPM. Right: travelling-wave equalizer bars + WPM. Stateless — position derived from `now_ms`. |
| `poc_wave.c` | `balanced` | Typing-reactive sine wave (amplitude from `wpm` + time since `last_press_ms`). Left: wave + layer pill + last key. Right: wave + 1 s-sampled WPM history bars. |
| `poc_fireworks.c` | `always` | Sylvester/New Year fireworks, fully deterministic from `now_ms`. Left: starfield + two staggered launching rockets with particle bursts + `HNY`. Right: big central burst + scrolling `HAPPY NEW YEAR` marquee. |
| `poc_snow.c` | `balanced` | Snowfall scene, deterministic from `now_ms`; fall speed follows `wpm`. Left: six-arm snowflake ornament + snow + `SNOW` / `LET IT SNOW`. Right: denser snowfall + WPM readout. |

## Verification (headless, no keyboard)

- `harness.c` feeds a simulated `kso_state_t` (layer/mods/locks/wpm/presses/
  `now_ms`) into a preset and dumps the framebuffer as a binary PBM.
- All five PoCs compile cleanly with the repo's strict flags
  (`gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk`).
- Scenario frames per preset (both halves x idle/typing/animation steps,
  plus firework cycle phases 400/1200/1500/1800/2100/2300/3900 ms and snow
  frames at several timestamps) were rendered and visually inspected: layouts
  read correctly, the bounce ball and snowflakes visibly move between
  timestamps, the wave flattens when idle and oscillates while typing, and the
  fireworks show launch trail, burst ring and marquee in the right places.
- Stack usage via `gcc -fstack-usage`: max 112 bytes per render path
  (limit 1 KiB); static data is far below the 2 KiB cap.
  (`stack_usage.py` needs `arm-none-eabi-gcc`, not available in the sandbox.)

Reproduce locally:

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk \
    docs/oled-poc/harness.c docs/oled-poc/poc_wave.c -o /tmp/poc
/tmp/poc /tmp/frame.pbm 1 8200 87 2 7800 k NAV 2 1 42 31   # left half, typing
```

## Next steps

1. Pick a PoC, copy it to `presets/community/<id>/oled/preset.c`, add
   `preset.json` + LICENSE.
2. `python3 preview.py --name <id>` for live browser preview.
3. Open a design PR (or flash directly via "Test on my keyboard").
