# Math animations — OLED idea catalog (64x128 1-bit, Sofle Choc Pro)

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Scope: math-themed animations for the two 64x128 1-bit portrait OLED halves
(Sofle Choc Pro, SSD1312 page layout). Every design is a C11 integer-only
renderer driven by `kso_state_t` (see `sdk/oled_preset.h`): no floats, no
heap, no sleeps, no device access. Trig comes from the 32-step `kso_sin32`
table (range [-127,127]; cos(p) = `kso_sin32(p+8)`), complex numbers and
fractions are Q8.16/Q8.24 fixed point in int32, and all motion derives from
`state->now_ms` with wrap-safe unsigned subtraction, so the same
(state, now_ms) always yields the identical frame and the harness can diff
frames. Math visuals fit this canvas naturally: curves, iterated maps and
phase-animated figures are pure 1-bit line/pixel work, and anything that
would need grey levels becomes ordered dithering or a phase shift over time.

## Community grounding

Session reference plus what the math-animation, demoscene and keyboard-OLED
communities actually ship (URLs found via web search):

- **Session reference — antogarand, "Making math animations and videos with
  code" (dev.to)**: the manim / 3Blue1Brown pipeline — `MathTex` with
  `Write`/`Transform` for step-by-step equation solving, `ThreeDScene` for
  3D — plus the wider toolbox it surveys (Reanimate, MoviePy, HTML5
  canvas/D3, Blender, Shapes). This wave ports those scene types to 1-bit.
  https://dev.to/antogarand/making-math-animations-and-videos-with-code-4181
- **3b1b/videos** — Grant Sanderson's repo holds the manim source for every
  3Blue1Brown animation; the canonical reference for epicycles, attractors,
  fractals and equation morphs. https://github.com/3b1b/videos
- **3Blue1Brown DE4, "But what is a Fourier series? From heat flow to drawing
  with circles"** — the epicycle "draw with circles" scene behind M01/M25.
  https://www.youtube.com/watch?v=r6sGWTCMz2k and
  https://www.3blue1brown.com/lessons/fourier-series/
- **Manim Community docs** — `MathTex` and `TransformMatchingTex`/`Transform`
  for equation solving (the M17 pattern), `ThreeDScene` for 3D scenes
  (M07/M08/M24). https://docs.manim.community/en/stable/ and the text/formulas
  guide https://docs.manim.community/en/stable/guides/using_text.html
- **manim-fourier-drawing / Math-To-Manim** — reusable ManimCE scenes that
  trace outlines with Fourier epicycles, including the square wave via odd
  harmonics. https://github.com/jialefu/manim-fourier-drawing and
  https://github.com/HarleyCoops/Math-To-Manim/blob/main/fourier_epicycles.py
- **Demoscene fixed-point** — sizecoding.org wiki pseudo-code for classic
  effects in integer/fixed-point math (plasma, starfield, fractal zooms);
  cowlark's "bogomandel" shows fixed-point Mandelbrot on deliberately weak
  hardware — the direct precedent for M03.
  http://www.sizecoding.org/wiki/Design_Tips_and_Demoscene_effects_with_pseudo_code
  and http://cowlark.com/2018-05-26-bogomandel/index.html
- **QMK OLED side** — per-half rendering on split keyboards
  (`is_keyboard_left()` / rotation in `oled_task_user()`) and copy-in OLED
  animation packs. https://docs.qmk.fm/features/oled_driver and
  https://github.com/marekpiechut/qmk-animations

## Implemented in this wave

28 self-contained PoC files, written in parallel by separate workers. Each is
one `.c` file in this folder following the `CATALOG.md` conventions exactly:
first line `// Animation: events|balanced|always`, a
`PoC <id> - "<Name>" (OLED 64x128, Sofle Choc Pro)` header, only
`#include "oled_canvas.h"`, exactly one non-static function
`void kso_preset_render(kso_canvas_t *c, const kso_state_t *s)`, integer-only
motion deterministic from `now_ms`, genuinely different `Left:`/`Right:`
compositions, <= 2 KiB writable statics, <= 1 KiB stack per render path,
strict-clean under `gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk`,
and verified by `docs/oled-poc/check.sh`.

Wave-local IDs M01–M28; in the `.c` headers they appear in numeric form as
`PoC 901`–`PoC 928` (901 = M01 … 928 = M28) so the generated `CATALOG.md` index
picks up the design names.

| ID | File | Concept |
|----|------|---------|
| M01 | `poc_math_epicycles.c` | Fourier epicycles / square wave |
| M02 | `poc_math_lissajous.c` | morphing Lissajous |
| M03 | `poc_math_mandelbrot.c` | Mandelbrot + Julia fixed point |
| M04 | `poc_math_spirograph.c` | hypotrochoid |
| M05 | `poc_math_rose.c` | rhodonea roses |
| M06 | `poc_math_phyllotaxis.c` | golden-angle seed head |
| M07 | `poc_math_lorenz.c` | Lorenz attractor |
| M08 | `poc_math_dpendulum.c` | double pendulum |
| M09 | `poc_math_sierpinski.c` | chaos game + Pascal mod 2 |
| M10 | `poc_math_hilbert.c` | Hilbert + dragon curves |
| M11 | `poc_math_ulam.c` | prime spiral |
| M12 | `poc_math_collatz.c` | stopping-time bars + hailstone path |
| M13 | `poc_math_euler.c` | e^{iπ}+1=0 identity |
| M14 | `poc_math_matrix.c` | animated 2x2 transform |
| M15 | `poc_math_flowfield.c` | vector field + particles |
| M16 | `poc_math_kaleidoscope.c` | rotational symmetry |
| M17 | `poc_math_algebra.c` | equation-solve steps, manim MathTex pattern |
| M18 | `poc_math_graph.c` | morphing y=f(x) + derivative |
| M19 | `poc_math_cellular.c` | Rule 30/110 CA |
| M20 | `poc_math_chladni.c` | Chladni nodal plate |
| M21 | `poc_math_fibonacci.c` | spiral tiling + phi |
| M22 | `poc_math_recaman.c` | Recamán arcs |
| M23 | `poc_math_fern.c` | Barnsley fern IFS |
| M24 | `poc_math_knots.c` | torus knots |
| M25 | `poc_math_harmonograph.c` | damped Lissajous |
| M26 | `poc_math_pi.c` | pi digit rain + odometer |
| M27 | `poc_math_trigcircle.c` | unit circle sin/cos/tan |
| M28 | `poc_math_clifford.c` | Clifford attractor |

## Idea backlog (not yet implemented)

Further math-animation ideas for a next wave. Each line: what Left/Right show,
and the integer-math trick that keeps it inside 64x128 / 2 KiB statics /
1 KiB stack.

- **Newton fractal** — Left: basin map of z³−1 colored by nearest root, Right:
  zoom window + iteration-count bars. Trick: one Q8.24 fixed-point complex
  Newton step per cell (`z -= (z³−1)/(3z²)`), lit by root index, <= 24
  iterations, guard the division on |z|² never being 0.
- **Domain coloring** — Left: arg(f) as 8 sector wedges around the zeros/poles
  of f(z)=z²−1, Right: magnitude contour rings of the same f. Trick: angle
  from the sign bits of (re,im) instead of atan2, magnitude from re²+im²
  against thresholds — pure int32.
- **Superformula** — Left: Gielis superformula outline morphing n1/n2/n3 over
  time, Right: current parameters + rough area. Trick: r(φ) via
  |cos(mφ/4)|^n2 + |sin(mφ/4)|^n3 with cos/sin from `kso_sin32` and integer
  pow-by-repeated-square, sampled at 64 φ points into a polyline.
- **Quaternion rotation** — Left: tesseract wireframe rotating under a
  quaternion, stereographically projected from 4D, Right: w/x/y/z as four
  bars. Trick: fixed-point quat multiply (16 muls), divide by (1−w) in Q16,
  then 2D scale — 16 vertices x 32 edges.
- **Spherical harmonics** — Left: unit sphere shaded by Y_l^m for steppable
  l,m, Right: l/m readout + legend. Trick: Y ≈ sin32(θ)^m · sin32(m·φ)
  products, shade clamped 0..15 and thresholded against a 4x4 Bayer matrix.
- **Penrose rhombus tiling** — Left: kite/dart patch growing by deflation from
  center, Right: inflation depth + tile counts. Trick: substitution rules over
  integer edge vectors, tiles drawn as `kso_line` quads, bounded depth.
- **Continued fractions of π** — Left: convergents p_n/q_n of π as bar pairs
  approaching 355/113, Right: the CF digit stream [3; 7, 15, 1, 292, ...]
  scrolling. Trick: Euclid's algorithm on int32 plus the convergent recurrence
  p_n = a_n·p_{n−1} + p_{n−2} — exact integers, no floats.
- **Prime race** — Left: two race lines counting primes ≡ 1 vs ≡ 3 (mod 4) up
  to x (Chebyshev's bias), Right: counts and the signed gap. Trick: small
  sieve in a static byte array (< 2 KiB), race progress = step index derived
  from `now_ms`, replayed deterministically.
- **Langton's ant** — Left: ant + visited-cell trail on a 32x64 grid, Right:
  step counter + highway/period stat. Trick: 1 bit per cell (256 B), 4-entry
  rule table, re-run from a fixed seed up to the now_ms step index — no
  persistent state across frames.
- **Brian's Brain** — Left: 3-state CA (alive/dying/dead) on a small grid,
  Right: per-state cell counts. Trick: 2 bits per cell (32x48 -> 384 B per
  buffer, two buffers), replay from seed to the now_ms step index.
- **Gray-Scott reaction-diffusion** — Left: U/V concentration pattern on a
  32x64 field, Right: feed F / kill k readout. Trick: 5-point Laplacian in Q8
  fixed point with Δt folded into the constants, re-simulated from seed to the
  now_ms step index so frames stay deterministic.
