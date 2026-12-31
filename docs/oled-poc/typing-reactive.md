# Typing-reactive OLED ideas — catalog

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Scope: animations for the 64x128 1-bit SSD1312 halves of the Sofle Choc Pro that
react to *typing*: `last_press_ms`, `now_ms`, `wpm`, `last_key`,
`left_presses` / `right_presses`. All ideas are integer-only, stateless
(deterministic from `now_ms` where possible), <= 2 KiB static writable data,
<= 1 KiB stack per render path.

Implemented in this wave:

- `poc_ripple.c` — expanding ripple rings (center + last-key position),
  impact splash, WPM-burst screen shake, energy bar. Mode: `balanced`.
- `poc_trail.c` — comet trail of reconstructed recent keypresses, bouncing
  last-key glyph, hero last-key pop, energy bar. Mode: `balanced`.

Sources consulted (QMK / keyboard-OLED community and 1-bit demoscene):

- marekpiechut/qmk-animations and mattsn0w/qmk-animations — collections of
  QMK OLED animations, several WPM-reactive and keypress-reactive
  (github.com/marekpiechut/qmk-animations, github.com/mattsn0w/qmk-animations)
- 691175002/qmk-oled-animations — WPM-dependent OLED animations, scrolling
  bitmaps in keymap.c (github.com/691175002/qmk-oled-animations)
- nwii/oledbongocat and CountKeepo/Bongocat-animation-in-QMK-and-VIAL —
  Bongo Cat OLED animation that switches on a WPM threshold
  (github.com/nwii/oledbongocat, github.com/CountKeepo/Bongocat-animation-in-QMK-and-VIAL);
  also QMK PR qmk/qmk_firmware#9264 (WPM-responsive OLED animation)
- QMK docs: `oled_task_user()` rendering and matrix position of the last
  pressed key (`process_record_user` + LAYOUT mapping) —
  docs.qmk.fm OLED/display support; precondition.github.io/qmk-heatmap for
  keymap heatmaps
- Demoscene integer effects: plasma / starfield / tunnel pseudocode —
  sizecoding.org "Design Tips and Demoscene Effects with Pseudo Code",
  Rosetta Code "Plasma effect", github.com/TheWingTheWong/termplasma
- 1-bit "game juice": hit stop, screen shake, impact flash —
  juice.gamemellow.dev (Game Juice Studio), pixelartvfx.com/feel/hit
- 1-bit grayscale via checkerboard/Bayer dithering on SSD1306 —
  community.ardubyo.com "Undocumented grayscale mode on the ssd1306",
  zbotic.in SSD1306 tutorial

---

## 1. Expanding ripple rings from screen center — IMPLEMENTED (`poc_ripple.c`, left half)

- **One-liner:** concentric midpoint-circle rings that expand from the screen
  center on each keypress and fade as they grow.
- **Inspiration:** keypress-reactive OLED effects in the QMK animation repos
  (marekpiechut/qmk-animations); expanding-ring impact telegraphs are a staple
  of 1-bit game-juice hit effects (pixelartvfx.com/feel/hit).
- **Feasibility:** trivial. Three rings of a 64x128 canvas cost ~3x90 pixel
  plots per frame — nothing. Radius grows off-screen and is clamped; life
  capped at 1600 ms so idle frames are static.
- **State fields:** `last_press_ms`, `now_ms` (ring age), `wpm` (ring speed).
- **Integer math:** `age = now_ms - last_press_ms` (guard `last_press_ms == 0`
  or `now_ms < last_press_ms`); `speed_px_s = 24 + wpm/2`;
  `r = age * speed / 1000`; draw rings at `r`, `r-4`, `r-8` with plot-step
  1/2/4 (step > 1 = dithered fade, no grayscale LUT needed).
- **Mode:** `balanced` — rings only exist for ~1.6 s after a press, so 10 fps
  while active, 2 fps after 10 s idle, sleep after 60 s; any press wakes the
  display immediately, which is exactly when a ripple starts.
- **Implemented:** yes, `poc_ripple.c` `render_left`.

## 2. Ripple from the last key's position on a mini keymap — IMPLEMENTED (`poc_ripple.c`, right half)

- **One-liner:** a 6x5 mini keyboard grid where the last-pressed key lights up
  and the ripple emanates from that key.
- **Inspiration:** QMK keymaps that draw the matrix position of the last key
  on the OLED (QMK OLED docs; precondition.github.io/qmk-heatmap shows the
  same idea offline). The ABI has no matrix position, so the hot key is
  derived deterministically: `hash(presses_total ^ str_hash(last_key)) % 30`.
- **Feasibility:** high. 30 key rects + one ring stack per frame.
- **State fields:** `left_presses + right_presses`, `last_key`,
  `last_press_ms`, `now_ms`, `wpm`.
- **Integer math:** FNV-1a over `last_key`, mix with press total, split into
  `col = h % 6`, `row = (h/6) % 5`; key cell center becomes the ripple origin.
- **Mode:** `balanced` (same reasoning as #1).
- **Implemented:** yes, `poc_ripple.c` `render_right`.

## 3. Comet trail of recent keypresses, fading over time — IMPLEMENTED (`poc_trail.c`, left half)

- **One-liner:** the last N keypresses shown as a comet — bright head with a
  short tail at the newest press, fading dots for older presses.
- **Inspiration:** demoscene particle/comet trails (sizecoding.org pseudocode;
  termplasma starfield trails); QMK keypress-reactive repos use the same
  "recent events leave fading particles" pattern.
- **Feasibility:** high. 14 particles, each a 1-5 px blob.
- **State fields:** `left_presses + right_presses` (press indices),
  `last_press_ms`, `now_ms`, `wpm` (to estimate inter-press interval),
  `last_key` (head glyph).
- **Integer math (the key trick — the ABI only has ONE `last_press_ms`):** at
  `wpm` W the mean inter-press interval is `iv = clamp(60000/(5*W), 80,
  2000)` ms (5 keys per word). Press `#(total-1-i)` is assumed to have happened
  at `t_i = last_press_ms - i*iv`; `age_i = now_ms - t_i`. Position is
  `hash(press_index)` mapped into the playfield; the tail runs opposite the
  vector to the previous press: `tail_j = head - (pos_i - pos_{i+1}) * j/4`,
  `j = 1..3`. Fade: head r=2 while `age < 500`, else r=1; dots vanish past
  `age >= 1800..2400`.
- **Mode:** `balanced` — trail lives ~2.4 s after the last press.
- **Implemented:** yes, `poc_trail.c` `trail_field`.

## 4. Bouncing / popping last-key glyph — IMPLEMENTED (`poc_trail.c`)

- **One-liner:** the `last_key` character bounces on the comet head (left) and
  as a big 3x/4x hero glyph on the right half, popping to 4x for 150 ms after a
  press.
- **Inspiration:** Bongo Cat WPM-reactive OLED animations
  (nwii/oledbongocat, QMK PR #9264) — a character reacting to keypresses;
  repo's own `poc_bounce.c` for the bounce motion.
- **Feasibility:** trivial. Bounce via `kso_sin32`: `dy = sin32(now/60) *
  amp / 127` with `amp = (600 - age)/100` decaying to 0.
- **State fields:** `last_key`, `last_press_ms`, `now_ms`.
- **Integer math:** glyph scale = 4 if `age < 150` else 3, shrunk while
  `len*6*scale - scale > 62`; draw each font bit as a `scale x scale` block.
- **Mode:** `balanced`.
- **Implemented:** yes, `poc_trail.c` (head glyph in `trail_field`, hero in
  `render_right` via `draw_text_scaled`).

## 5. Screen shake on hard WPM bursts — IMPLEMENTED (`poc_ripple.c`, both halves)

- **One-liner:** the whole framebuffer jitters by a decaying ±3 px when
  `wpm >= 60` within 300 ms of a press.
- **Inspiration:** game-juice screen shake (juice.gamemellow.dev, "Hit Stop,
  Shake & Knockback" on pixelartvfx.com).
- **Feasibility:** high. The SSD1312 page layout makes a whole-fb shift cheap:
  horizontal shake = byte move within each page row; vertical shake = bit move
  across pages of one column (`new[p] = (lo >> r) | (hi << (8-r))`).
- **State fields:** `wpm`, `last_press_ms`, `now_ms`, press counters (as hash
  salt).
- **Integer math:** `amp = (300 - age)/100` clamped to 3;
  `dx = hash(now/50, presses) % (2*amp+1) - amp`, same for `dy`.
- **Mode:** `balanced` — shake only happens right after a press.
- **Implemented:** yes, `poc_ripple.c` `fb_shift` + `apply_shake`.

## 6. Splash / impact flash on each press — IMPLEMENTED (`poc_ripple.c`)

- **One-liner:** a filled circle grows at the ripple origin for the first
  160 ms of a press (impact flash), leaving a small persistent core dot.
- **Inspiration:** 1-bit impact flash / hit-stop juice
  (pixelartvfx.com/feel/hit; juice.gamemellow.dev).
- **Feasibility:** trivial — `kso_fill_circle(cx, cy, 2 + age/40)`.
- **State fields:** `last_press_ms`, `now_ms`.
- **Integer math:** radius `2 + age/40` for `age < 160`, else core r=2 for
  `age < 400`.
- **Mode:** `balanced`.
- **Implemented:** yes, inside `poc_ripple.c` `ripple`.

## 7. Energy level that decays when idle — IMPLEMENTED (both pocs)

- **One-liner:** a 10-segment bar combining sustained speed and recency;
  it drains within ~3 s of the last press.
- **Inspiration:** WPM-threshold state switching in QMK OLED keymaps
  (nwii/oledbongocat `FAST_TYPE_WPM` pattern; 691175002/qmk-oled-animations
  WPM-dependent animations).
- **Feasibility:** trivial.
- **State fields:** `wpm`, `last_press_ms`, `now_ms`.
- **Integer math:** `e = clamp(wpm/12 + (age < 3000 ? (3000-age)/500 : 0),
  0, 10)`; draw 10 segments, filled for `i < e`.
- **Mode:** `balanced` — the decay animation needs frames while idle-ish,
  which balanced provides (2 fps after 10 s, sleep after 60 s).
- **Implemented:** yes, `energy_bar` in both `poc_ripple.c` and `poc_trail.c`.

## 8. Keypress heatmap accumulator on the mini keymap — NOT implemented (follow-up)

- **One-liner:** the mini keymap from idea #2 accumulates a per-key heat
  level that decays slowly, so your most-used keys glow.
- **Inspiration:** precondition.github.io/qmk-heatmap (per-key usage heatmap);
  QMK keymaps drawing the last key's matrix position on the OLED.
- **Feasibility:** medium — the ABI has no per-key counts, only totals, so a
  honest version needs ~30 bytes of static heat state updated from
  `hash(press_index)` + decay per frame (fits the 2 KiB budget), or a purely
  derived approximation like #2.
- **State fields:** `left_presses + right_presses`, `last_key`, `now_ms`.
- **Integer math:** `heat[k] = max(heat[k] - decay, base)` each frame with
  `k = hash(total) % 30`; render cell brightness as fill / outline / dot.
- **Mode:** `balanced` (decays need occasional frames while idle).
- **Implemented:** no — stateless hash version is in `poc_ripple.c`; true
  accumulating heatmap is the follow-up.

## 9. WPM starfield warp — NOT implemented (follow-up)

- **One-liner:** a 3D starfield whose star speed equals `wpm`, so the screen
  "warps" while you type and freezes when you stop.
- **Inspiration:** classic demoscene starfield (sizecoding.org pseudocode,
  x/z projection); the repo's `poc_bounce.c` already scales motion by wpm.
- **Feasibility:** high. ~40 stars, each `(x, y, z)` in 8.8 fixed point,
  `z -= speed` per tick, `px = cx + x/z*scale`; integer division by z via
  small loop or reciprocal table.
- **State fields:** `wpm`, `now_ms`.
- **Integer math:** `z_i = (z0_i - now/8 * (1 + wpm/10)) % ZMAX`;
  project with `x*64/z` style scaled division; brightness by z (near = 2x2
  block, far = 1 px).
- **Mode:** `always` or `balanced`; `balanced` suffices since speed comes from
  wpm, but `always` looks better when idle (stars still crawl).
- **Implemented:** no.

## 10. Energy-driven 1-bit plasma background — NOT implemented (follow-up)

- **One-liner:** full-screen plasma thresholded to 1-bit, amplitude driven by
  the energy function from idea #7.
- **Inspiration:** Rosetta Code plasma effect; sizecoding.org plasma pseudocode;
  1-bit dithering discussion (Ardubyo SSD1306 grayscale thread) for faking
  shades with Bayer/checkerboard patterns.
- **Feasibility:** medium-high. 64x128 = 8192 px; with the 32-step
  `kso_sin32` table, `v = sin(x+t) + sin(y-t) + sin((x+y+t)/2)` costs ~3
  lookups + adds per pixel — fine at 10 fps on RP2040, but it is the most
  expensive idea here; use a coarser 2x2 block grid (32x64 = 2048 px) if needed.
- **State fields:** `wpm`, `last_press_ms`, `now_ms`.
- **Integer math:** `on = (sin32(x*2 + t) + sin32(y*3 - t) + sin32((x+y+t)))`
  thresholded at `127 * e / 10`.
- **Mode:** `balanced` (10 fps while typing; plasma freezes when idle —
  acceptable and saves power).
- **Implemented:** no.

## 11. Full-screen invert flash on very hard presses — NOT implemented (follow-up)

- **One-liner:** for ~100 ms after a press with `wpm >= 100`, invert the whole
  framebuffer (impact flash).
- **Inspiration:** 1-bit impact flash in game juice (juice.gamemellow.dev).
- **Feasibility:** trivial (`for i: fb[i] ^= 0xFF`) but harsh on OLED wear /
  power; keep it rare.
- **State fields:** `wpm`, `last_press_ms`, `now_ms`.
- **Integer math:** `if (age < 100 && wpm >= 100) memset(fb, ~0)`... i.e.
  invert all 1024 bytes.
- **Mode:** `balanced`.
- **Implemented:** no — deliberately left out to avoid flashing whole-screen
  frames; candidate if users want maximum punch.

## 12. Combo / streak flame — NOT implemented (follow-up)

- **One-liner:** a flame or streak counter that flickers while typing and
  gutters out when idle, driven by the energy function.
- **Inspiration:** combo meters in rhythm/typing games; Bongo Cat intensity
  tiers in the QMK community keymaps (nwii/oledbongocat switches animation
  speed at WPM thresholds).
- **Feasibility:** high. Flame = 2-3 px wide column whose height = energy,
  flicker from `hash(now/100)`.
- **State fields:** `wpm`, `last_press_ms`, `now_ms`.
- **Integer math:** `h = 4 + e * 3`; per row `on = hash(x, y, now/90) % 10 < e`.
- **Mode:** `balanced`.
- **Implemented:** no.

## 13. Typewriter echo of the last key with caret — NOT implemented (follow-up)

- **One-liner:** the `last_key` string types out character by character with
  a blinking caret, resetting on each new press.
- **Inspiration:** `kso_draw_marquee_centered` in sdk/oled_canvas.h; typewriter
  OLED keymaps in the QMK community.
- **Feasibility:** high. Only the latest `last_key` is available, so the
  "history" is just the current string growing over ~300 ms.
- **State fields:** `last_key`, `last_press_ms`, `now_ms`.
- **Integer math:** `shown = min(len, 1 + age/60)` chars, caret blinks with
  `(now/400) % 2`.
- **Mode:** `events` would redraw only on press — but the type-out and caret
  need frames, so `balanced`.
- **Implemented:** no.

## 14. Dithered-fade comet tails (Bayer 2x2 instead of sparse plots) — NOT implemented (follow-up)

- **One-liner:** replace the step-plot fade in ideas #1/#3 with a 2x2 Bayer
  threshold mask for smoother gray levels on the 1-bit panel.
- **Inspiration:** SSD1306 1-bit dithering (community.ardubyo.com
  undocumented grayscale; zbotic.in tutorial; Floyd-Steinberg/Bayer on
  oledanimationmaker.com).
- **Feasibility:** high — a 4-entry threshold table indexed by `(x&1) + 2*(y&1)`.
- **State fields:** same as #1/#3.
- **Integer math:** ring/dot drawn if `alpha * 4 > BAYER[(x&1) + (y&1)*2]` where
  `alpha` decays with age.
- **Mode:** `balanced`.
- **Implemented:** no — current pocs use plot-step sparsity, which is cheaper;
  Bayer is the upgrade path for smoother fades.

## 15. Typing mascot (mini Bongo Cat) whose paws speed up with wpm — NOT implemented (follow-up)

- **One-liner:** a small sprite on one half that "types" (paw frames) at a
  rate proportional to `wpm`, idle pose when you stop.
- **Inspiration:** nwii/oledbongocat, CountKeepo/Bongocat-animation-in-QMK-and-VIAL,
  QMK PR #9264 — the most popular typing-reactive OLED animation in the QMK
  community; r/olkb and r/MechanicalKeyboards showcases.
- **Feasibility:** medium — a 24x24 1bpp sprite with 2-3 frames via
  `kso_blit_mask`, frame index from `now_ms * wpm / 1000`.
- **State fields:** `wpm`, `now_ms`, `last_press_ms` (sleep pose when idle).
- **Integer math:** `frame = (now_ms/200 * (1 + wpm/30)) % NFRAMES`.
- **Mode:** `balanced` (10 fps active, throttled idle — mascot naps).
- **Implemented:** no — biggest sprite budget of the list; best as its own PoC.

---

## Implementation notes for the implemented ideas

- Both pocs are **stateless**: every frame is a pure function of the
  `kso_state_t` snapshot, so harness previews are reproducible bit-for-bit.
- The single-`last_press_ms` limitation is handled by the interval model in
  idea #3 (`iv = 60000/(5*wpm)`), which reconstructs plausible older press
  times; positions come from `hash32(press_index)` so the trail is stable
  across frames.
- Guards: `last_press_ms == 0` or `now_ms < last_press_ms` means "no valid
  press" — ripples/trails collapse to a static origin dot / empty field, and
  energy falls back to `wpm/12` only.
- Verified: both files compile clean with
  `clang/gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk`;
  max stack per render path 144 B (`gcc -fstack-usage`), zero static
  writable data; frames rendered through `harness.c` for typing / fresh
  press / burst / idle states on both halves and inspected as ASCII grids
  (no layout collisions; rings/trail clear of text; energy bar full while
  typing, empty when idle).
