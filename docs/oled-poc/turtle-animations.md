# TurtleAnimations research — pattern map onto the OLED PoCs

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Reference repo: <https://github.com/AaricaMatrix/TurtleAnimations> (MIT) — generative
art and geometric animations written in Python's `turtle` library: float math,
full colour, hundreds of particles per frame, `random()` everywhere. None of
that runs on a 64x128 1-bit OLED, so what transfers is the **pattern**, not the
code. This note records which patterns were ported into which `poc_*.c` file,
how the float/colour/random parts were translated, and which repo pieces are
still open ideas.

The folder is a shared design space: several sessions add `poc_*.c` files in
parallel. File names are the identity of a design; the `PoC <n>` header numbers
are per-author provenance only. `CATALOG.md`'s generated index lists every file.

## Porting rules (turtle/float/colour → 1-bit integer C)

| TurtleAnimations idiom | OLED PoC translation |
| --- | --- |
| `math.sin/cos`, float radians | `kso_sin32(phase)` 32-step table, range [-127,127]; cos(p) = `kso_sin32(p+8)`; degrees→phase: `deg * 32 / 360` |
| Q16 floats for positions/velocities | Q8.16/Q8.24 fixed point in `int32`/`uint32`; scale down before multiplying to stay in int32 |
| `turtle.circle(r, extent)` arcs | integer arc drawn as a short `kso_line` polyline (8–16 segments per 90°) |
| HSV colour cycling (`colorsys.hsv_to_rgb`) | monochrome: hue becomes dither density, band index, or a phase shift over time |
| `random.uniform` for particles | `hash32(seed ^ index ^ timeBucket)` — deterministic, no `rand()` |
| 3D rotation + perspective (`projections/`) | integer rotation from the sine table, clamped perspective divide `f * x / (f + z)` |
| `screen.tracer(0)` + per-frame clear | one `kso_preset_render` per frame, everything a pure function of `(state, now_ms)` |
| pen trails / fading particles | fixed-length ghost list: position at `now_ms - k*step` (stateless) or a small bounded static ring |

## Pattern map — TurtleAnimations → poc files

| TurtleAnimations source | Pattern | Ported to |
| --- | --- | --- |
| `legacy/golden_spirograph.py`, `legacy/geometricRainbow_wheel.py` | nested `circle(r, 90°)` arcs with a fixed turn per set → arc-flower | `poc_spirograph.c` |
| `legacy/oscillator.py`, `legacy/oscillator2.py` | sums of sines under a decay envelope → damped pen | `poc_harmonograph.c`, `poc_waveform.c` |
| `interactive/lissajous_controller.py` | per-key Lissajous: seed = `ord(key)`, a=(seed%7)+2, b=(seed%5)+3, delta=seed%180 | `poc_lissajous.c` (key-driven figure) |
| `legacy/crescent_cardioid.py` | polar r = a(1+cos θ), twin offset curve | `poc_cardioid.c`, `poc_moon.c` (terminator as offset ellipse) |
| (classic extension of the cardioid family) | rhodonea rose r = cos(kθ), k morphs petal count | `poc_rose.c` |
| `legacy/sunburst_spiral.py`, `legacy/colorburst_sunflower.py` | Fermat/golden-angle spiral: r = c√n, θ = n·137.508° | `poc_phyllotaxis.c` |
| `legacy/arametric_heart.py` | parametric heart x=15 sin³k, y=12cosk−5cos2k−2cos3k−cos4k | `poc_heartcurve.c`, `poc_valentine.c` (beat + ECG) |
| `Torus/lotusOf_life.py` | ring of N equal circles, rotating + pulsing → lotus | `poc_lotus.c` |
| `Torus/torus_vortex.py` | 3D torus wireframe grid, u/v steps, pulsing scale | `poc_torus.c` |
| `legacy/star_tetrahedron.py` | two interpenetrating tetrahedra, 3D rotation | `poc_tetra.c` |
| `legacy/orbital_flower_pattern.py` | `draw(ang, n)` petal arcs `circle(5+n,90)/circle(5+n,60)` | `poc_mandala.c` |
| `legacy/arc_weave.py` | interlocking circles, radius grows per step, alternating direction | `poc_arcweave.c` |
| `legacy/crazy_dancing_animation.py` | shrinking compound shape, fd(c)·lt(φ), c×0.793, φ≈9.06° | `poc_dancer.c` |
| `legacy/starburst_orbit.py` | radial lines fd/bk + small turn → starburst sweep | `poc_compass.c` (needle sweep) |
| `physics/galaxy.py` | N-body orbit around a central mass → spiral arms | `poc_galaxy.c` (48 stars on hashed analytic orbits, fixed point) |
| `physics/vectors.py` | grid of arrows from sin/cos flow, evolving with t | `poc_flowfield.c` |
| `physics/interactions.py` | particles orbiting a gravity well | `poc_orbitwell.c` (well depth = typing recency) |
| `physics/engine.py` | particle fountain, gravity, life fade | `poc_fountain.c`, `poc_volcano.c` |
| `physics/forces.py` | snow/wind with direction shifts on a timer | `poc_snow.c`, `poc_storm.c`, `poc_wind.c` |
| `physics/presets.py`, `interactive/keyboard_fireworks.py` | burst of 24 particles at 15° steps + gravity | `poc_fireworks.c`, `poc_meteor.c`, `poc_geiger.c` (event sparks) |
| `physics/neon.py` | neon Lissajous ribbon with fading trail | `poc_harmonograph.c` (trail half) |
| `fractals/mandelbrot_visualizer.py` | escape-time iteration, gradient stops | `poc_mandelbrot.c` (fixed-point z², bands via `(iter+phase)&7<4`) |
| `fractals/julia_set_explorer.py` | Julia set, seed c = −0.7+0.27015i, animated c | `poc_julia.c` |
| `core/fractal_engine.py` | L-systems (fractal plant rules) | `poc_lsystem.c` (bbox pass → auto-fit, no stored string) |
| (paper-folding classic) | dragon curve from fold bits `((i&-i)<<1)&i` | `poc_dragon.c` |
| `projections/camera.py` | rotating wireframe cube, X+Y rotation | `poc_cube.c` |
| `projections/transform.py` | spinning octahedron, tumbling X/Y speeds | `poc_wireframe.c` |
| `projections/viewport.py` | pulsing isometric diamond grid | `poc_iso.c` |
| `projections/perspective.py` | 3D starfield flythrough, z toward viewer | `poc_flythrough.c`, `poc_starfield.c`, `poc_warp.c` |

## Status displays and themed scenes from the same research wave

The reference repo is pure eye candy; the keyboard-facing half of the wave is
status and theme designs that read at a glance and mostly run in `events`
mode: `poc_conn.c` (link panel), `poc_layout.c` (layout/keymap), `poc_encoder.c`
(knob dial), `poc_pomodoro.c` (focus timer), plus the missing catalog fills
`poc_modmatrix.c`, `poc_uptime.c`, `poc_sparkline.c`, `poc_goalring.c`,
`poc_fireflies.c`, `poc_coffee.c`. Themed scenes: `poc_easter.c`,
`poc_valentine.c`, `poc_patrick.c`, `poc_birthday.c`, `poc_ghost.c` alongside
the existing `poc_xmas.c`, `poc_halloween.c`, `poc_pumpkin.c`, `poc_hearts.c`,
`poc_autumn.c`, `poc_spring.c`, `poc_lights.c`. Weather/ambient:
`poc_fog.c`, `poc_moon.c`, `poc_clouds.c`, `poc_meteor.c`, `poc_volcano.c`.
Self-playing games: `poc_flappy.c`, `poc_maze.c`, `poc_boids.c`,
`poc_breakout.c`, `poc_asteroids.c`. Instruments: `poc_scope.c`,
`poc_waveform.c`, `poc_level.c`, `poc_compass.c`, `poc_geiger.c`.

## Still open (not yet ported)

- `interactive/mouse_painter.py` — freehand canvas; the keyboard analogue is a
  key-driven plotter (last-key as pen position). Candidate: a "type to draw"
  events-mode canvas.
- `assets/fonts/neon_text_demo.py` — glowing multi-layer text; monochrome
  version = double-drawn text with a 1 px offset "glow" (see `poc_glitch.c`,
  `poc_typewriter.c` for cousins).
- `physics/neon.py` full neon-glow dot stack (sizes 8/5/2) — needs grey; the
  1-bit version is a 3-ring dot, partially covered by fireflies/fountain.
- `fractals/mandelbrot_visualizer.py` 4-stop gradient — approximated by banded
  escape counts; a Bayer-dithered escape map would be the next step up.
- Larger galaxy (300 stars) — memory-bound; 48 hashed orbits is the 1-bit budget.
