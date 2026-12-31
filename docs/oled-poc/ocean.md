# Ocean / underwater OLED ideas — research catalog

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Scope: 64x128 1-bit portrait OLED halves (Sofle Choc Pro, SSD1312 page layout),
C11 integer-only renderers driven by `kso_state_t` (see `sdk/oled_preset.h`).
Every animation below is stateless/deterministic from `state->now_ms` where
possible, so previews are reproducible.

Community grounding (what QMK / OLED / demoscene people actually ship):

- **QMK OLED animation packs**: `marekpiechut/qmk-animations` and
  `mattsn0w/qmk-animations` (GitHub) — copy-in `.c` animation headers for
  `oled_task_user()`, incl. vertical 128x64 rotation; `whoop-t/qmk-oled-collection`
  and `filterpaper/qmk_oled_animations` — per-size copy-paste collections.
- **Frame-by-frame pixel art on raw SSD1306 buffers**: `Ocelot08/QMKanim`
  (`oled_write_raw_P` sprite frames per layer), `flecherdev/corne-cli`
  (GIF -> OLED C converter), `OlexiyOdarchuk/corne-hud` (Rust, 15 animations
  incl. GIF playback on Corne OLEDs), `hexcowboy/superloop` (full-screen
  custom OLED loop).
- **"Ocean Dream"** (r/olkb post `mktnzq`, code in `snowe2010/qmk_firmware`
  `ocean-dream` branch): full-screen vertical OLED scene — twinkling stars,
  meteors that get more vibrant with WPM, **waves that get rougher with WPM**,
  island + palm tree swaying with WPM, moon phases. This is the closest
  precedent for typing-reactive sea scenes and directly inspired ideas 1, 7,
  9, 10, 11 below.
- **Demoscene effects** (demo-effects.sourceforge.net, demolegacy.net,
  `Patater/demokit`, `TheWingTheWong/termplasma`, SizeCoding wiki
  sizecoding.org pseudo-code): starfield, plasma, tunnel, fire, water.
- **Water/caustics**: NVIDIA GPU Gems ch. 2 "Rendering Water Caustics"
  (developer.nvidia.com), GameDev.net "The Water Effect Explained" (r915) —
  classic fixed-point heightfield refraction; too heavy for 64x128 fullscreen,
  but a dithered caustics tile (idea 12) is cheap.
- **Pixel-art references**: r/PixelArt "Animated submarine" (`rm3alt`),
  "An underwater encounter" (`1fe2yjm`) — sprite shapes for sub / fish / octopus.

## Implemented in this wave

| # | Idea | Where |
| - | ---- | ----- |
| 1 | Surface waves + bobbing sailboat | `poc_ocean.c` (left) |
| 2 | Rising wobbling bubbles | `poc_ocean.c` + `poc_jelly.c` |
| 3 | School of fish crossing, direction flip | `poc_ocean.c` (right, and small school left) |
| 4 | Periscope submarine cruising + periscope bubbles | `poc_ocean.c` (right) |
| 5 | Jellyfish pulsing bell + lagging tentacles | `poc_jelly.c` (big jelly left, school of 3 right) |
| 6 | God rays from the surface | `poc_ocean.c` (right, under surface line) |
| 7 | Swaying kelp / seaweed | `poc_ocean.c` (both halves, bottom) |
| 8 | Depth gauge from keypress count | `poc_ocean.c` (right bottom, `D##`) |

---

## Idea details

### 1. Animated surface waves with a bobbing sailboat — IMPLEMENTED (`poc_ocean.c`, left)
- **One-liner**: two travelling sine wave lines form the sea surface; a
  sailboat hull floats on the wave at its x position and tilts with the local slope.
- **Inspiration/source**: Ocean Dream's "waves get rougher the faster you type"
  (r/olkb `mktnzq`); in-repo `poc_wave.c` already does WPM-driven amplitude.
- **Feasibility**: trivial — 2x64 pixel lines + ~15 line/px calls for the boat.
- **State fields**: `now_ms` (phase), `wpm` + `last_press_ms` (energy 0..8 ->
  amplitude 2..6), `layer_name` (bottom label).
- **Integer math sketch**:
  `y(x) = 40 + sin32(t/130 + 2x)*amp/127 + sin32(t/310 + x)*(amp/2)/127`;
  boat `wy = y(bx)`, tilt `= clamp((y(bx+8)-y(bx-8))/2, -2, 2)`; hull = 3 lines +
  hline, mast vline, sail = 2 lines, flag hline.
- **Mode**: `balanced` — sea calms to 2 fps when idle; amplitude already
  reacts to typing so `events` would freeze the waves mid-motion.
- **Implemented**: yes, `poc_ocean.c` `render_left()`.

### 2. Rising bubbles with sideways wobble — IMPLEMENTED (both files)
- **One-liner**: seeded bubbles rise from the seabed, wobble sinusoidally,
  pop at the surface; rise speed scales with WPM.
- **Inspiration/source**: ubiquitous in QMK OLED packs
  (`marekpiechut/qmk-animations`); bubble physics = terminal velocity +
  vortex-shedding wobble, approximated with a sine.
- **Feasibility**: trivial; ring drawn via `r*r-r <= dx*dx+dy*dy <= r*r`
  (r=1 -> plus shape, r=2 -> 8-px ring).
- **State fields**: `now_ms`, `wpm`.
- **Math sketch**: `tick = (t/50) % 100000`; `y = y1 - (tick*(speed+rise) + seed*7) % span`;
  `x = x0 + sin32(t/260 + i*9)*2/127`; `speed = 1 + wpm/30`.
- **Mode**: `balanced` (same scene, throttled when idle).
- **Implemented**: yes, `bubbles()` in `poc_ocean.c` and `poc_jelly.c`.

### 3. School of fish swimming across — IMPLEMENTED (`poc_ocean.c`)
- **One-liner**: a loose school of procedural fish bounces across the screen,
  flipping sprite direction at the edges, each fish bobbing on its own sine.
- **Inspiration/source**: pixel-fish sprites on r/PixelArt; sprite-flip blits as
  done by `Ocelot08/QMKanim` and GIF-to-OLED via `flecherdev/corne-cli`.
- **Feasibility**: easy; fish is ~10x5 px drawn procedurally so no sprite
  tables are needed and mirroring is free (flip `dir`).
- **State fields**: `now_ms`, `wpm` (swim speed `1 + wpm/20`).
- **Math sketch**: body ellipse `(dx*dx*4 + dy*dy*9) <= 36`, eye pixel skipped at
  `(dir*2, -1)`; tail = 3 shrinking vertical segments at the rear;
  `pos = (tick*spd + off) % (2*travel)`; if `pos > travel` mirror `x` and `dir`;
  `y = y0 + seed%span + sin32(t/300 + i*7)*2/127`.
- **Mode**: `balanced`.
- **Implemented**: yes, `school()` in `poc_ocean.c` (5 fish right, 3 left).

### 4. Periscope submarine cruising across — IMPLEMENTED (`poc_ocean.c`, right)
- **One-liner**: rounded-rect hull + conning tower + L-shaped periscope drives
  across the mid-water, 2-frame spinning propeller, blowing bubbles from the
  periscope tip.
- **Inspiration/source**: r/PixelArt "Animated submarine" (`rm3alt`);
  periscope-above-surface is the classic sub trope.
- **Feasibility**: easy; ~30 px of primitives.
- **State fields**: `now_ms`, `wpm` (cruise speed).
- **Math sketch**: `pos = (tick*spd + off) % (2*travel)` with mirror bounce;
  hull `kso_round_rect(x, y, 22, 8, 4)`, tower `kso_rect(x+8, y-4, 6, 4)`,
  periscope `vline(x+9, y-11, 7)` + `hline(x+9, y-11, 4)`; propeller alternates
  vline/hline by `(t/150)&1`; periscope bubbles `ring(x+11+(bt&1), 56-bt, 1)`.
- **Mode**: `balanced`.
- **Implemented**: yes, `submarine()` in `poc_ocean.c`.

### 5. Jellyfish with pulsing bell and trailing tentacles — IMPLEMENTED (`poc_jelly.c`)
- **One-liner**: bell radius oscillates R-2..R+2 via `kso_sin32`; on
  contraction the jelly jets upward; 5 wavy tentacles + 2 thick oral arms
  trail with a phase lag; pulse rate rises with WPM.
- **Inspiration/source**: corne-hud's animation set (OlexiyOdarchuk) and
  demoscene procedural sprites (demo-effects.sourceforge.net); real
  jellyfish locomotion = bell contraction jets water down, animal moves up.
- **Feasibility**: easy-moderate; bell arc needs integer sqrt (loop to r<=15).
- **State fields**: `now_ms`, `wpm` (pulse period `600 - wpm*4` ms, clamped
  >= 200), `layer_name` (left bottom).
- **Math sketch**: `phase = t/step + off`; `expand = sin32(phase)`;
  `r = R - expand*2/127`; `cy = base - expand*4/127` (up on contract);
  bell arc `px(cx+dx, cy - isqrt(r*r-dx*dx))`, scalloped 2-px rim via
  `sin32(phase*2 + (dx+r)*3) > 0`; tentacle point
  `x = cx + off + sin32(phase*3 + i*11 + t*2)*(1+t/5)/127`, `y = cy+2+t`,
  tentacle phase = `phase + 6` (lag).
- **Mode**: `balanced` — ambient pulse throttles when idle but stays alive.
- **Implemented**: yes, `poc_jelly.c` (big jelly left; 3 staggered jellies +
  seabed/starfish right).

### 6. God rays (light shafts) under the surface — IMPLEMENTED (`poc_ocean.c`, right)
- **One-liner**: 3 dashed diagonal shafts slant down from the surface line and
  sway slowly.
- **Inspiration/source**: volumetric light shafts in every water demo
  (demolegacy.net "water"; NVIDIA GPU Gems ch. 2 caustics intro).
- **Feasibility**: trivial; 3x7 dashed pixels.
- **State fields**: `now_ms`.
- **Math sketch**: `x0 = 8 + i*20 + sin32(t/900 + i*7)*2/127`; for
  `y = 16..34 step 3`: `px(x0 + (y-16)/6, y)`.
- **Mode**: `balanced` (rides with the scene).
- **Implemented**: yes, `god_rays()` in `poc_ocean.c`.

### 7. Swaying kelp / seaweed — IMPLEMENTED (both files, seabed)
- **One-liner**: vertical strands growing from the seabed, sway amplitude
  growing toward the tip.
- **Inspiration/source**: Ocean Dream's wind-blown palm tree (same author,
  same WPM-reactive trick transposed underwater).
- **Feasibility**: trivial.
- **State fields**: `now_ms` (could add `wpm` for stronger current).
- **Math sketch**: `sway = sin32(t/420 + seed + 3t)*(2 + t/4)/127`;
  `px(base_x + sway, base_y - t)`.
- **Mode**: `balanced`.
- **Implemented**: yes, `kelp()` in `poc_ocean.c`.

### 8. Depth gauge from total keypresses — IMPLEMENTED (`poc_ocean.c`, right bottom)
- **One-liner**: "D##" readout where depth in metres = total keypresses mod 99 —
  every keystroke sinks you a little deeper.
- **Inspiration/source**: in-repo `poc_status.c` key counters; gamified
  telemetry like WPM-driven effects in Ocean Dream.
- **Feasibility**: trivial.
- **State fields**: `left_presses`, `right_presses`, plus `wpm` beside it.
- **Math sketch**: `depth = (left_presses + right_presses) % 99`; 2 digits.
- **Mode**: `balanced` (redraws on press anyway via events).
- **Implemented**: yes, `render_right()` in `poc_ocean.c`.

---

## Not yet implemented — follow-up wave candidates

### 9. Twinkling starfish sky / starfield above the waves — NOT implemented
- **One-liner**: seeded sky pixels that blink on a slow hash of time (night
  sky variant of the surface scene).
- **Source**: Ocean Dream "stars that twinkle"; termplasma starfield
  (TheWingTheWong) — classic `hash(i)` + time modulo.
- **Feasibility**: trivial (10-20 px).
- **Fields**: `now_ms` only.
- **Math sketch**: for i in 0..N: `x = hash(i)%64, y = hash(i>>8)%30`;
  lit if `((t/300 + hash(i>>16)) % 7) < 2`.
- **Mode**: `balanced` (or `always` for a pure ambient sky).
- **Why not now**: left half sky already has sun+cloud+title; stars would
  fight the sun. Good as a night variant preset.

### 10. Moon with phases over the ocean — NOT implemented
- **One-liner**: 8-phase moon disc in the sky corner, phase advancing with time.
- **Source**: Ocean Dream's moon phases (same r/olkb post).
- **Feasibility**: easy; phase = `(t / (8h)) % 8` needs a long period —
  use `(t/600000) % 8` (period ~80 min) for demo purposes; draw disc minus
  shadow circle per phase (integer circle tests).
- **Fields**: `now_ms`.
- **Math sketch**: `d2_body = dx*dx+dy*dy <= r*r`;
  shadow circle offset by phase: `sx = dx - (phase-4)*r/4`; lit if body and
  not shadow.
- **Mode**: `balanced`.
- **Why not now**: crowded sky; candidate for a "night ocean" variant.

### 11. Meteors / shooting stars whose rate scales with WPM — NOT implemented
- **One-liner**: diagonal streaks with fading trails across the sky; spawn
  probability and brightness rise with typing speed.
- **Source**: Ocean Dream "meteors more vibrant the faster you type" —
  explicit WPM-reactive precedent.
- **Feasibility**: easy; streak = 5-8 px line with dimming tail.
- **Fields**: `wpm`, `last_press_ms` (energy), `now_ms`.
- **Math sketch**: meteor k active when `hash(k) % 40 < 4 + wpm/8`;
  head `x = 60 - (t/60 + k*37) % 80`, `y = 6 + (k*11) % 20`; tail 5 px along
  (-1, +1/2) with every-2nd pixel dimmed by skipping.
- **Mode**: `balanced`.
- **Why not now**: sky band is only ~30 px tall on the left half; better on a
  dedicated full-width sky preset.

### 12. Dithered caustics light pattern on the seabed — NOT implemented (top candidate)
- **One-liner**: scrolling 1-bit caustics on the ocean floor — the classic
  demoscene water light pattern reduced to a cheap dither.
- **Source**: NVIDIA GPU Gems ch. 2 (caustics), GameDev.net r915 water
  effect, demo-effects.sourceforge.net — all do refraction heightfields;
  we approximate with additive sines thresholded to 1 bit.
- **Feasibility**: moderate — 64x16 tile = 1024 px x ~3 sin32 lookups per
  frame; fine on RP2040 at 10 fps if drawn into the framebuffer directly.
- **Fields**: `now_ms` (scroll), optionally `wpm` (brightness/threshold).
- **Math sketch**: `v = sin32(x*3 + t/7) + sin32(y*5 - t/9) + sin32((x+y)*2 + t/11)`;
  lit if `v > 60 + wpm` (threshold reacts to typing). Integer-only.
- **Mode**: `balanced` (or `always` for a pure ambient floor).
- **Why not now**: needs a seabed band layout decision (would replace kelp
  band); strongest unimplemented idea for wave 2.

### 13. Sonar ping rings reacting to keypresses — NOT implemented
- **One-liner**: the submarine emits expanding sonar rings; each keypress
  triggers a fresh ping (ring radius = time since `last_press_ms`).
- **Source**: submarine trope from r/PixelArt animated submarine; reactive
  ring precedent in `hexcowboy/superloop` custom OLED loops.
- **Feasibility**: easy; 2-3 concentric rings.
- **Fields**: `last_press_ms`, `now_ms`, plus periodic ambient ping from
  `now_ms`.
- **Math sketch**: `r = (now - last_press)/40` clamped to 0..30; draw ring where
  `|d2 - r*r| <= r` via the same ring test; fade = skip when `r > 30`.
- **Mode**: `balanced` (redraws immediately on keypress anyway).
- **Why not now**: needs the sub to be the anchor of the whole half; good
  standalone "sonar" preset.

### 14. Octopus that waves a tentacle on each keypress — NOT implemented
- **One-liner**: 2-frame octopus sprite on the seabed; a tentacle flicks when
  `last_key` changes.
- **Source**: r/PixelArt "An underwater encounter" (`1fe2yjm`); GIF/sprite
  playback precedent in corne-hud / corne-cli.
- **Feasibility**: moderate; body = fill_circle + eye pixels, arms =
  4 short polylines whose endpoint angle depends on `(now - last_press)/100 % 4`.
- **Fields**: `last_key`, `last_press_ms`, `layer`.
- **Math sketch**: arm tip `x = cx + dir*sin32(ph)*6/127`,
  `y = cy + 4 + cos-ish` via `sin32(ph+8)`; frame = `(now/200)&1`.
- **Mode**: `events` would suffice (redraw on keypress) but `balanced` keeps
  idle wiggle alive.
- **Why not now**: sprite art needs iteration; fits a "reef" preset.

### 15. Treasure chest that opens on layer change + diver — NOT implemented
- **One-liner**: seabed treasure chest whose lid angle = f(`layer`), plus a
  2-frame kicking diver drifting by.
- **Source**: layer-dependent sprite animations in `Ocelot08/QMKanim`;
  collections in `whoop-t/qmk-oled-collection` / `filterpaper/qmk_oled_animations`.
- **Feasibility**: moderate; chest = rect + lid line rotated by layer (precomputed
  4-5 lid slopes); diver = 8x10 sprite, 2 frames, bubbles from regulator.
- **Fields**: `layer`, `layer_name`, `now_ms`.
- **Math sketch**: lid angle index = `layer % 5`; lid = line from hinge with
  precomputed (dx, dy) pairs `{(4,-2),(4,-4),(3,-6),(2,-7),(0,-8)}`.
- **Mode**: `events` for the chest (layer changes are events) + `balanced`
  for the diver — in practice `balanced` covers both.
- **Why not now**: needs the seabed band; pairs naturally with idea 12.

---

## Notes on constraints

- All implemented code is C11, integer-only, no heap/sleeps/polling/device
  access; zero static *writable* data (only `static const` tables), so the
  2 KiB writable cap is untouched; max stack frame measured with
  `-fstack-usage`: 280 B (`poc_ocean.c` `kso_preset_render` incl. inlined
  callees), 200 B (`poc_jelly.c` `bubbles`) — limit is 1 KiB per render path.
- Both presets are deterministic from `now_ms` (verified: identical PBM on
  re-render), animate between timestamps, and throttle under `balanced`.
