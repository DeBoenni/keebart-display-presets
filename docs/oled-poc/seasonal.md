# Seasonal & cozy OLED scene ideas — research catalog

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Idea catalog for holiday / seasonal / cozy animations on the Sofle Choc Pro's
two 64x128 1-bit OLED halves (SSD1312 page layout, ABI in `sdk/oled_preset.h`).
Grounding: what the QMK / keyboard-OLED community actually ships and what the
demoscene does on 1-bit displays (sources cited per idea). Two strongest
ideas are implemented as PoCs in this folder:

- `poc_campfire.c` — campfire with flickering flame and rising embers
- `poc_xmas.c` — Christmas tree with twinkling lights + gift half

All math below is integer-only, deterministic from `state->now_ms`, no heap,
within the 2 KiB static / 1 KiB stack budget.

---

## 1. Campfire with flickering flames and rising embers — IMPLEMENTED (`poc_campfire.c`)

- **One-liner:** a night campfire: crossed logs, a teardrop flame with a hollow
  bright core that sways and changes height, embers rising and blinking out,
  crescent moon and twinkling stars.
- **Inspiration / source:** classic demoscene "fire" effect (per-pixel cooling
  buffer) is too heavy for 64x128, so the flame is procedural instead:
  layered sine-driven outlines — the same integer sine-table trick as Lode's
  plasma tutorial (https://lodev.org/cgtutor/plasma.html) and integer-only
  terminal plasma demos (https://github.com/TheWingTheWong/termplasma). QMK
  community ships many per-layer pixel-art scenes to adapt
  (https://github.com/marekpiechut/qmk-animations,
  https://github.com/mattsn0w/qmk-animations); none do a live campfire, which
  is why a procedural one is interesting.
- **Feasibility:** high — flame is ~40 hlines/frame, embers are 12-16 pixels.
  Fits easily; verified by rendering (see header comment in the PoC).
- **State fields:** `now_ms` (all motion), `is_left` (scene vs. close-up),
  `wpm` (flame height boost = "typing stokes the fire"), `last_press_ms`
  (flare-up for ~700 ms after a keypress).
- **Integer-only sketch:** `h = 16 + boost + (kso_sin32(t/90) + kso_sin32(t/47+9))*5/127`;
  per row `i`: `half = (h-i)*5/h + 1`, tip sway
  `sway = kso_sin32(t/70 + i*2 + 5) * (i+6) / (h*24)`; draw hline, then erase
  a smaller core hline (`on=false`) for the hollow flame. Embers:
  `prog = (t/speed + phase) % rise`, `y = base - 6 - prog`,
  `x = x0 + kso_sin32(t/210 + i*9)*3/127`, blink off when
  `prog > 3*rise/4 && ((t/110 + i) & 1)`.
- **Animation mode:** `always` — the flame must flicker at 10 fps; at balanced
  mode's 2 fps idle rate the fire would strobe instead of dancing.
- **Implemented:** yes — `poc_campfire.c`. Left = wide scene (moon, stars,
  labels); right = bigger flame + embers + HEAT bar and WPM readout.

## 2. Christmas tree with twinkling lights — IMPLEMENTED (`poc_xmas.c`)

- **One-liner:** three-tier pixel tree with garland lights that twinkle out of
  phase, a blinking star, ornaments, snow drifts; right half is a wrapped gift
  under a string of lights with WPM + layer-name telemetry.
- **Inspiration / source:** QMK users share festive OLED pixel art per season —
  e.g. the r/MechanicalKeyboards Corne Halloween/Christmas posts
  (https://www.reddit.com/r/MechanicalKeyboards/comments/dpp3hm/) and bitmap
  animation repos that drive frames from `keymap.c`
  (https://github.com/Ocelot08/QMKanim,
  https://github.com/691175002/qmk-oled-animations,
  https://github.com/RustyJonez/OLED-ART-tinkering). Twinkling = per-light
  phase-shifted threshold on `kso_sin32`, the same technique as the starfield
  twinkle in `poc_fireworks.c`.
- **Feasibility:** high — tree is 3 line-pairs + hlines, 27 lights as single
  pixels; verified by rendering both halves at two timestamps (twinkle pattern
  and star size visibly change).
- **State fields:** `now_ms` (twinkle phases, star blink, marquees), `is_left`
  (tree scene vs. gift + telemetry), `wpm` (right-half WPM digits),
  `layer_name` (right-half marquee).
- **Integer-only sketch:** light `idx` on iff
  `kso_sin32(now/36 + idx*7) > -100` (each light dips off ~1/8 of its cycle,
  phase-shifted); star size `sa = ((now/500)&1) ? 2 : 4`; marquee via
  `kso_draw_marquee_centered`.
- **Animation mode:** `balanced` — twinkle reads fine at the 2 fps idle rate
  and the display sleeps after 60 s idle, which suits an ambient seasonal
  preset; full 10 fps while typing.
- **Implemented:** yes — `poc_xmas.c`.

## 3. Halloween jack-o'-lantern with inner flicker + bats — NOT implemented

- **One-liner:** pumpkin silhouette with triangle eyes and jagged mouth whose
  interior "candle" flickers (random-ish brightness via hash of time), bats
  flying across a moonlit sky on a loop.
- **Inspiration / source:** seasonal OLED art is a staple of the community —
  r/MechanicalKeyboards "HAPPY HALLOWEEN" Corne post with a jack-o'-lantern
  (https://www.reddit.com/r/MechanicalKeyboards/comments/dpp3hm/made_some_festive_oled_art_for_my_corne_happy/);
  QMK OLED driver docs cover 128x64/SH1107 rotation gotchas
  (https://docs.qmk.fm/features/oled_driver); animation frameworks in
  https://github.com/marekpiechut/qmk-animations.
- **Feasibility:** high — pumpkin is one blit mask or ~10 arcs; flicker =
  erase/fill interior pixels by `hash(now/120, x, y) > threshold`; bats = 2-3
  sprites moving on deterministic paths `(now*speed + off) % span`.
- **State fields:** `now_ms` (flicker, bats), `is_left` (pumpkin scene vs.
  bat sky + "BOO" marquee), `last_press_ms` (a keypress could make the
  pumpkin "jump" — flash scale).
- **Integer-only sketch:** interior pixel lit iff
  `(((now/130u) * 2654435761u) ^ (x*40503u + y*97u)) >> 29 >= 2` — mostly on,
  flickers off; bat x = `(now/25 + i*40) % 80 - 8`, y = `20 + kso_sin32(now/300+i*13)*8/127`.
- **Animation mode:** `always` (candle flicker + bats move continuously).
- **Implemented:** no — candidate for the follow-up wave.

## 4. Valentine's floating hearts — NOT implemented

- **One-liner:** small pixel hearts rising from the bottom with a sideways sway,
  popping at the top; bigger hearts while typing fast.
- **Inspiration / source:** heart/valentine pixel art is a classic CRKBD OLED
  theme in the art repos (https://github.com/RustyJonez/OLED-ART-tinkering) and
  the animation collections (https://github.com/marekpiechut/qmk-animations,
  https://github.com/mattsn0w/qmk-animations); hearts drawn from a 7x6 bitmap
  blitted with `kso_blit_mask`.
- **Feasibility:** high — 6-8 hearts, each one 7x6 mask blit; sway via
  `kso_sin32`.
- **State fields:** `now_ms` (rise/sway/pop), `wpm` (heart size/speed),
  `is_left` (hearts field vs. big heart + "XOXO" marquee).
- **Integer-only sketch:** heart `i`: `y = 120 - ((now/ (40 - wpm/8) + i*31) % 100)`,
  `x = x0 + kso_sin32(now/260 + i*7)*4/127`, draw 7x6 heart mask; scale 2x when
  `wpm > 60`.
- **Animation mode:** `balanced` (hearts drift slowly; idle 2 fps is fine and
  saves power).
- **Implemented:** no.

## 5. Sunrise / sunset with dithered sky bands and a crossing sun — NOT implemented

- **One-liner:** a sun (circle, radius pulsing slightly) crosses the screen
  over a long cycle, sky rendered as horizontal bands of ordered dither so the
  "gradient" reads on 1-bit, silhouette hills at the bottom.
- **Inspiration / source:** ordered dithering with Bayer 4x4 matrices is the
  standard way to fake gradients on 1-bit displays in the demoscene and pixel
  art (https://the-pixel.art/articles/dithering/,
  https://pixek.app/blog/pixel-art-dithering-gradient/); QMK keymaps do
  dithered skies in `keymap.c` (https://github.com/691175002/qmk-oled-animations
  scrolling/masking helpers; https://github.com/hexcowboy/superloop).
- **Feasibility:** medium-high — 64x~90 sky pixels, each tested against a 4x4
  Bayer threshold vs. band height; sun is `kso_fill_circle` (+ erase inner to
  make a ring when low). Deterministic cycle from `now_ms % 60000`.
- **State fields:** `now_ms` (sun position over a 60 s day cycle), `is_left`
  (sunrise left / sunset right mirrored), `wpm` (unused or tint: faster sun
  while typing? keep unused).
- **Integer-only sketch:** `Bayer4(x,y) = ((x&1)|((y&1)<<1))*4 + ...` from a
  16-entry table; band `b = y*6/height`; lit iff `band_threshold[b] > Bayer4(x,y)`;
  sun `cx = (now % 60000) * 72 / 60000 - 4`, `cy = horizon - kso_sin32(now*32/60000)*20/127`.
- **Animation mode:** `balanced` — the sun moves slowly; 2 fps idle still
  reads as a slow drift, and it sleeps after 60 s.
- **Implemented:** no — strong follow-up candidate (dithered sky is the
  showcase piece).

## 6. Rainbow after the rain — NOT implemented

- **One-liner:** rainbow arc (concentric quarter-circle bands, each band a
  different dither density) over a hill silhouette, with rain streaks while
  typing.
- **Inspiration / source:** 1-bit rainbow = stacked bands of differing Bayer
  density, the classic demoscene "rainbow stripes" look
  (https://the-pixel.art/articles/dithering/); rain = fast diagonal 2px
  streaks like the snowfall in `poc_snow.c`.
- **Feasibility:** high — arc bands via `dx*dx + dy*dy` in band ranges
  (integer), each band dithered with a threshold from a 4x4 matrix; rain
  streaks = short `kso_line` diagonals falling.
- **State fields:** `now_ms` (rain, arc shimmer), `wpm` (rain intensity),
  `is_left` (arc scene vs. cloud + rain + "RAIN" label).
- **Integer-only sketch:** for each sky pixel, `r2 = dx*dx+dy*dy`; band =
  `sqrt`-free: compare against squared radii `R_k^2`; within band k lit iff
  `Bayer4(x,y) < density[k]`; rain drop: `x = (seed + now/12) % 70 - 3`,
  `y = (now/ (6 + seed%5) + seed*7) % 100`, draw line (x,y)-(x-1,y+3).
- **Animation mode:** `balanced`.
- **Implemented:** no.

## 7. Starry night with a shooting star — NOT implemented

- **One-liner:** dense twinkling starfield; every ~4 s a shooting star streaks
  diagonally with a fading tail.
- **Inspiration / source:** SH1106 OLED starfield sims are a well-known Arduino
  showcase (https://forum.arduino.cc/t/starsimulation-sh1106-i2c-oled-animation/393311,
  demo video https://www.youtube.com/watch?v=-_1aQGY9tis); shooting-star
  starfields are standard demoscene fare (https://www.dev.to/usman_awan/how-i-built-a-grok-inspired-starfield-shooting-stars-using-html-canvas-3872).
  The twinkle pattern already exists in `poc_fireworks.c`'s `starfield()`.
- **Feasibility:** very high — reuse `starfield()`; shooting star = head
  position from `now % 4000`, tail = N previous positions with blink-off.
- **State fields:** `now_ms`, `is_left` (field + moon vs. big dipper constellation + count).
- **Integer-only sketch:** `ph = now % 4000`; if `ph < 600`: head
  `x = 60 - ph*56/600`, `y = 12 + ph*30/600`; tail pixels at `ph - k*30` for
  k=1..5 lit if `((ph/60 + k) & 1) == 0`.
- **Animation mode:** `always` (shooting star timing needs 10 fps to look smooth).
- **Implemented:** no.

## 8. Aurora borealis — NOT implemented

- **One-liner:** vertical "curtains" of light: for each column, a height
  field `h(x) = base + sin(x*f + t)*a + sin(x*f2 - t*2)*b`, rendered with
  dithered vertical gradient so the curtain fades at the top.
- **Inspiration / source:** plasma/aurora is the canonical sine-sum
  demoscene effect (https://lodev.org/cgtutor/plasma.html; integer-only variant
  https://github.com/TheWingTheWong/termplasma); on 1-bit, threshold the sum
  against a Bayer matrix, or fill below the height field with density falloff.
- **Feasibility:** medium — 64 columns x ~60 rows of tests = ~3.8k ops/frame,
  fine for RP2040 at 10 fps; visual risk is banding, mitigated by dithering the
  column heights themselves (height modulated per x by a hash).
- **State fields:** `now_ms`, `wpm` (aurora intensity/height), `is_left`
  (full sky vs. sky + "NORTHERN LIGHTS" marquee).
- **Integer-only sketch:** `h = 30 + (kso_sin32(t/9 + x*2)*20 + kso_sin32(t/5 + x*5 + 8)*10)/127`
  clamped; for `y` from horizon up to `h`: lit iff `(Bayer4(x,y) < (h-y)*4)`
  → vertical fade; a few bright stars above.
- **Animation mode:** `always` (curtains must undulate at 10 fps).
- **Implemented:** no.

## 9. Snow globe — NOT implemented (extends `poc_snow.c`)

- **One-liner:** a glass dome (circle outline) with a tiny scene inside (tree or
  house); snow falls inside the dome and "settles"; a keypress shakes the globe
  (snow swirls) for ~1 s.
- **Inspiration / source:** builds directly on this repo's `poc_snow.c`
  snowfall; snow globes are a common seasonal OLED pixel-art subject in the
  QMK art repos (https://github.com/RustyJonez/OLED-ART-tinkering).
- **Feasibility:** high — dome = `kso_fill_circle` outline trick (fill r, erase
  r-1); snowflakes constrained to `dx*dx+dy*dy <= (r-2)^2` inside the dome;
  shake = horizontal offset `kso_sin32(now/30)*3/127 * decay` after
  `now - last_press_ms < 1000`.
- **State fields:** `now_ms`, `last_press_ms` (shake), `is_left` (globe vs.
  snow count + WPM inside the base).
- **Integer-only sketch:** inside test `(x-cx)^2+(y-cy)^2 <= r^2`; flake
  `y = (now/40 + seed) % (2r)`, x within chord at that y via integer sqrt-free
  approximation (precompute per-row chord half-width table of 2r+1 entries in
  static const — 33 bytes); shake offset added to x.
- **Animation mode:** `balanced`.
- **Implemented:** no.

## 10. Moon-phase dial — NOT implemented

- **One-liner:** a large moon whose phase (crescent → full → crescent) advances
  over a long deterministic cycle, with the phase name at the bottom; stars
  around it.
- **Inspiration / source:** phase rendering = two offset circles (fill one,
  erase overlap) like the crescent in `poc_campfire.c`; moon-phase OLED widgets
  are common in QMK keymaps that show date/time
  (https://docs.qmk.fm/features/oled_driver).
- **Feasibility:** very high — one fill + one erase circle per frame; phase from
  `now_ms % 2500000u` mapped to an 8-step table.
- **State fields:** `now_ms`, `is_left` (big moon vs. phase dial with 8 pips).
- **Integer-only sketch:** `phase = (now / 300000u) & 7u`; terminator x =
  `kso_sin32(phase*4) * r / 127`; draw fill_circle(moon) then
  fill_circle(moon + (term_x, 0), r, false) — waxing/waning by sign.
- **Animation mode:** `balanced` (changes every 5 min at idle anyway; events
  would also work but balanced keeps a clock ticking).
- **Implemented:** no.

## 11. Rainy window (cozy) — NOT implemented

- **One-liner:** a window frame with rain streaks running down the "glass" and
  droplets merging, warm room implied by a small lamp/candle glow at the
  bottom; rain gets heavier while typing.
- **Inspiration / source:** rain-on-glass is a staple cozy OLED scene; streak
  rendering is the same deterministic-particle pattern as `poc_snow.c` but
  with gravity lines: `y = (now/speed + seed) % H`, x wobble small, 2-3 px
  vertical line per drop. Community examples of weather scenes on OLED:
  https://github.com/marekpiechut/qmk-animations.
- **Feasibility:** high — 10-16 streaks, window = rect frame + cross mullions.
- **State fields:** `now_ms`, `wpm` (drop count/speed), `is_left` (window scene
  vs. rain + "RAINY DAY" marquee + WPM).
- **Integer-only sketch:** drop: `y = (now/(30 + seed%20) + seed*11) % 100`,
  `x = 4 + seed % 56`, draw `kso_line(x, y, x, y+2)`; occasional "drip merge":
  two drops same x within 3 px → draw a 2x2 blob instead.
- **Animation mode:** `always` while raining (streaks at 2 fps look choppy).
- **Implemented:** no.

## 12. New Year fireworks — already shipped as `poc_fireworks.c` (reference)

- **One-liner:** rocket launches + particle bursts + "HAPPY NEW YEAR" marquee.
- **Inspiration / source:** implemented in this repo as PoC 4
  (`designs/ambient/poc_fireworks.c`), `always` mode, fully deterministic from
  `now_ms`; particle-burst math is the same family as the embers in
  `poc_campfire.c` (radial `kso_sin32` directions + integer gravity
  `age*age/120000`).
- **Feasibility:** proven — compiles clean and renders launch/burst/marquee
  phases (see README verification section).
- **State fields:** `now_ms`, `is_left`.
- **Animation mode:** `always`.
- **Implemented:** yes, by the existing `poc_fireworks.c` (not part of this
  wave).

---

## Follow-up wave candidates (not implemented here)

Ranked by visual payoff per byte of code on a 64x128 1-bit panel:

1. **Sunrise/sunset dithered sky + crossing sun (#5)** — shows off Bayer
   dithering, the thing 1-bit OLEDs do best; deterministic 60 s cycle.
2. **Halloween jack-o'-lantern + bats (#3)** — flickering candle interior via
   time-hashed pixel erase; high seasonal payoff.
3. **Aurora borealis curtains (#8)** — sine height-field + dithered fade;
   looks expensive, costs ~64 column evals.
4. **Valentine hearts (#4)** and **rainbow (#6)** — cheap particle/arc demos.
5. **Snow globe with shake-on-keypress (#9)** — reuses `poc_snow.c` machinery
   plus `last_press_ms` for a delightful physical metaphor.
