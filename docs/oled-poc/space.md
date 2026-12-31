# Space theme — idea catalog for 64x128 OLED PoCs

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Research ground for space-themed animations on the Sofle Choc Pro's two
64x128 1-bit OLED halves (SSD1312, portrait page layout). Sources below
were found by searching the QMK/keyboard-OLED community (keymap repos,
r/olkb) and the SSD1306/demoscene community (Arduino/U8G2 demos,
sizecoding pseudo-code collections).

Implemented in this wave:

- `poc_aurora.c` — aurora borealis sine ribbons (`// Animation: balanced`)
- `poc_warp.c` — hyperspace starfield warp + planet/moon (`// Animation: always`)

Everything is deterministic from `state->now_ms` (plus `wpm` for
typing-reactive speed), integer-only, no heap, statics are `const` tables
only (0 bytes writable static; deepest render path ≈ 400 B stack,
limit 1 KiB).

---

## 1. Aurora borealis sine ribbons — IMPLEMENTED (`poc_aurora.c`)

- **Description:** layered sine-ribbon "curtains" hanging in the night sky, Bayer-dithered brightness gradient with vertical ray stripes, twinkling stars and a mountain horizon.
- **Inspiration/source:** aurora shader technique — curtains = low-frequency shape, vertical rays = noise sampled with high frequency in x and ~zero in y, plus a sine perturbation of x before sampling (threejsresources.com aurora/snow shader guide; heyheythere.itch.io "Northern lights in one 2D shader" devlog). QMK side: sine-wave OLED examples (Arduino forum "OLEDWave" SH1106 post) and general QMK OLED animation repos (github.com/marekpiechut/qmk-animations, github.com/mattsn0w/qmk-animations).
- **Feasibility:** high. 3 bands x 64 columns x ~20 rows ≈ 4k pixel tests/frame, trivial for RP2040 at 10 fps.
- **State fields:** `now_ms` (phase), `wpm` (shimmer speed + curtain width), `layer_name` (bottom marquee on left).
- **Integer math sketch:** per column x of band b: `edge = BASE[b] + sin32(ph + x*FREQ[b])*amp/127`; `len = LEN0[b] + sin32(ph+8+x*FREQ[b]+5)*LENVAR[b]/127`; for each y in [edge, edge+len): `bright = (len-d)*16/len + sin32(3x+2ph+7b)/16`, lit if `bright > BAYER4[(x&3)|((y&3)<<2)]` (4x4 ordered dither, 0..15).
- **Mode:** `balanced` — ambient scene, throttles to 2 fps after 10 s idle like `poc_snow.c`; still visibly shimmers at 2 fps and saves power.
- **Implemented:** yes, `poc_aurora.c` (left = scene + WPM, right = phase-shifted variant + crescent moon + "NORTHERN LIGHTS" marquee).

## 2. Hyperspace / starfield warp — IMPLEMENTED (`poc_warp.c`, left half)

- **Description:** classic demoscene starfield warp — stars with fixed direction and impact parameter fly outward from screen center with streak trails; speed scales with WPM.
- **Inspiration/source:** sizecoding.org "Design Tips and Demoscene effects with pseudo-code" starfield entry (`sx = cx + x/z*focal`, z decreases, respawn at max depth); sunshine2k.de starfield write-up; SSD1306 pseudo-3D starfield demos (github.com/plrang/starfield_esp8266_demo, github.com/sinoia/oled-starfield); QMK animation repos above.
- **Feasibility:** high. 24 stars, one integer division per star per frame.
- **State fields:** `now_ms` (tick = now/40), `wpm` (z-speed = 2 + wpm/24), `layer_name` (marquee).
- **Integer math sketch:** per star i: hash -> angle a, dir (ux,uy)= (sin32(a), sin32(a+8)), impact b = 5+(h>>5)%16, z0 = (h>>9)%72; `z = (z0 + 72 - (tick*zspeed)%72) % 72`; `r = b*48/z`; streak line from `r_prev = b*48/(z+10)` to `r` along (ux,uy)/127; bright head when z<14. No floats — projection is integer division, direction from the 32-step sine table.
- **Mode:** `always` — it is the screensaver-style spectacle (like `poc_fireworks.c`); 10 fps continuous while awake.
- **Implemented:** yes, left half of `poc_warp.c`.

## 3. Planet with orbiting moon (and ring) — IMPLEMENTED (`poc_warp.c`, right half)

- **Description:** shaded ringed planet in the middle of a slow warp field; a moon orbits on an ellipse and passes behind the disc half of each orbit.
- **Inspiration/source:** per-half rendering on split keyboards via `is_keyboard_left()`/`is_keyboard_master()` (QMK OLED driver docs, docs.qmk.fm/features/oled_driver; qmk_firmware issue #19990); planet/moon OLED keymaps in the wild (github.com/PiXeL16/Lily58_PiXeL16 and friends). 1-bit shaded sphere = Lambert dot product + ordered dither (standard technique, cf. demo-effects.sourceforge.net).
- **Feasibility:** high. 35x35 disc loop with one mul+div per pixel.
- **State fields:** `now_ms` (orbit phase m = (now/90)&31), `wpm` (background warp speed).
- **Integer math sketch:** moon pos `mx = cx + sin32(m)*(r+8)/127`, `my = cy + sin32(m+8)*(r+8)/127/2`; drawn before the planet when `sin32(m+8) > 0` (back half) else after (front). Ring = ellipse `x = cx + sin32(a)*(r+13)/127`, `y = cy + sin32(a+8)*(r+13)/127/3`, drawn before the disc so the planet occludes the back. Disc: for each (dx,dy) with dx²+dy²<=r², `level = clamp(-(dx+dy)*90*16/(r*r) + 8, 0, 15)`, lit if `level > BAYER4[...]`; two fixed "maria" circles forced dark.
- **Mode:** `always` (rides along with the warp PoC).
- **Implemented:** yes, right half of `poc_warp.c`.

## 4. Shooting stars / meteors — PARTIALLY IMPLEMENTED (`poc_warp.c` left)

- **Description:** periodic meteor streak crossing the sky on a 5.2 s cycle, deterministic from the cycle index.
- **Inspiration/source:** "Ocean Dream" full-screen vertical OLED animation by snowe2010 (github.com/snowe2010/qmk_firmware users/snowe/ocean_dream.c, announced on r/olkb) — configurable shooting stars that react to WPM.
- **Feasibility:** high (one line + 2 px head per active frame).
- **State fields:** `now_ms` (cycle phase); a keypress-triggered variant would use `last_press_ms` / `last_key`.
- **Integer math sketch:** `ph = now % 5200`; if ph < 800: hash cycle -> (x0,y0,dx,dy); `dist = ph*64/800`; line from dist-16 to dist along (dx,dy)/127; twinkle off in last 200 ms.
- **Mode:** `always` inside warp PoC; a dedicated meteor-shower preset would be `balanced`.
- **Implemented:** partially — one periodic meteor in `poc_warp.c` left. **Not implemented:** meteor *on every keypress* (event-driven burst using `last_press_ms` recency) — follow-up candidate.

## 5. Rocket launch with exhaust particles — NOT IMPLEMENTED (top follow-up candidate)

- **Description:** rocket rises from a ground line with a flickering exhaust particle trail, then bursts (firework-style) at the apex; repeats on a cycle.
- **Inspiration/source:** in-repo precedent `poc_fireworks.c` (rising shell + 14-spark gravity burst); Ocean Dream (snowe2010) again; demoscene particle systems (demo-effects.sourceforge.net).
- **Feasibility:** high — the burst math already exists in `poc_fireworks.c`.
- **State fields:** `now_ms` (cycle phase), `wpm` (launch cadence / exhaust flicker rate), optionally `last_press_ms` to trigger a launch on typing bursts.
- **Integer math sketch:** `ph = now % CYCLE`; rise: `head_y = ground - ph*(ground-apex)/RISE`; exhaust: for k particles, age = ph - k*step, `x = x0 + vx*age/1000`, `y = head_y + vy*age/1000 + g*age²/2000`, lit if hash(age,i) passes a twinkle threshold; burst: reuse `fw_burst` (14 sparks, `dist = age*speed/BURST`, gravity term `age²/120000`).
- **Mode:** `always` if it is the main scene; `balanced` if it shares the screen with status info.
- **Implemented:** no — candidate for the next wave (could combine with idea 4: launch on keypress, meteor on idle).

## 6. Moon phases cycle — NOT IMPLEMENTED

- **Description:** waxing/waning moon over a 29.5-day-equivalent compressed cycle (e.g. 8 phases over ~30 s), big disc centered, stars around.
- **Inspiration/source:** moon-phase OLED keymaps for Lily58/Corne (github.com/PiXeL16/Lily58_PiXeL16 and other QMK users' repos); classic two-circle crescent trick.
- **Feasibility:** high. Crescent = filled circle A minus offset filled circle B; offset grows with phase.
- **State fields:** `now_ms` only.
- **Integer math sketch:** `phase = (now/3750) % 8`; terminator x-offset `t = (phase<4 ? phase : 8-phase) * r/4` with sign flip for waxing/waning; lit if inside circle and `dx > t*dir` (plus dither at the terminator).
- **Mode:** `balanced` — the image changes only ~8 times per cycle, so redraw-on-change (`events`) would also work; balanced keeps it simple with occasional redraws.
- **Implemented:** no.

## 7. Parallax starfield scroll — NOT IMPLEMENTED

- **Description:** 3 layers of stars scrolling horizontally at different speeds with per-star twinkle; foreground layer reacts to WPM.
- **Inspiration/source:** github.com/sinoia/oled-starfield (SSD1306 starfield with YouTube demo) and github.com/plrang/starfield_esp8266_demo (pseudo-3D layers on SSD1306).
- **Feasibility:** high; ~40 stars total, x = (seed - layer_speed*tick) mod 64.
- **State fields:** `now_ms`, `wpm` (scroll speed of the fast layer).
- **Integer math sketch:** per layer L with speed s_L: `x = (seed_x + (now/ s_L)) % 64`, brightness blink via `((now + seed*370) % period)*16/period >= 4`.
- **Mode:** `always` (continuous scroll) or `balanced`.
- **Implemented:** no.

## 8. Demoscene plasma (dithered) — NOT IMPLEMENTED

- **Description:** classic 4-sine plasma mapped onto 1-bit via the 4x4 Bayer matrix — slowly undulating "nebula".
- **Inspiration/source:** sizecoding.org demo-effects pseudo-code (plasma = sum of sines of x, y, x+y, radius, each with own time phase); demo-effects.sourceforge.net; github.com/TheWingTheWong/termplasma (seven classic effects in a terminal).
- **Feasibility:** medium-high; 64 x ~64 px x 4 sin32 lookups ≈ 16k table reads/frame — fine at 10 fps on RP2040, but the full screen is busy (no room for text unless plasma occupies only the top 2/3).
- **State fields:** `now_ms`, `wpm` (plasma speed).
- **Integer math sketch:** `v = sin32(x*a + t) + sin32(y*b - t) + sin32((x+y)*c + 2t) + sin32(((x-cx)²+(y-cy)²)/k + t)` in [-508,508]; lit if `v/32 > BAYER4[...]` (scale to 0..15).
- **Mode:** `always`.
- **Implemented:** no — strong visual, but eats the whole screen; better as a full-screen takeover preset.

## 9. Tunnel effect — NOT IMPLEMENTED

- **Description:** demoscene tunnel — concentric rings radiating from center with rotating stripes, giving a flight-through-tunnel feel.
- **Inspiration/source:** sizecoding.org tunnel entry; termplasma (idea 8 source).
- **Feasibility:** medium; needs an integer angle approximation. With radius = sqrt-free approximation: use `r2 = dx*dx+dy*dy`, ring index = `K*8/r2` (integer div per pixel), angle approximated by comparing dx,dy (|dx|>|dy| swaps) — or skip angle and use stripes on r2 plus sin32 of a cheap pseudo-angle `atan2 approx = dx*4/(|dy|+1) - dy*4/(|dx|+1)`.
- **State fields:** `now_ms`, `wpm` (tunnel speed).
- **Integer math sketch:** `ring = (t*speed + K*64/r2) % 16`, `stripe = sin32((dx*8/(|dy|+1) - dy*8/(|dx|+1) + t*2)*32/127 ... )`; lit = bayer threshold on ring^stripe.
- **Mode:** `always`.
- **Implemented:** no.

## 10. Constellations (connect-the-stars) — NOT IMPLEMENTED

- **Description:** a named constellation (e.g. Ursa Major / Cassiopeia) drawn as fixed stars joined by lines; stars twinkle and the pattern "draws itself" line by line on a loop.
- **Inspiration/source:** star charts + QMK OLED animation repos (marekpiechut/qmk-animations includes constellation-style art); demoscene "vector line" aesthetics.
- **Feasibility:** high; <= 10 stars, a few lines.
- **State fields:** `now_ms` (twinkle + progressive draw phase).
- **Integer math sketch:** fixed point table + line list; `seg = (now/700) % (n_segments+2)` draws the first `seg` segments, then all twinkle for 2 beats.
- **Mode:** `balanced`.
- **Implemented:** no.

## 11. Rotating planet globe (Earth-like) — NOT IMPLEMENTED

- **Description:** shaded sphere with moving "continent" bands rotating around the vertical axis, like a tiny spinning Earth.
- **Inspiration/source:** classic sphere-mapping demos; keyboard OLED planet art in QMK user repos.
- **Feasibility:** medium; per-pixel normal dot product plus a rotating longitude coordinate `lon = (x' + spin) mod 32` where x' is the un-rotated coordinate — needs a small fixed-point rotation (2 muls per pixel).
- **State fields:** `now_ms` (spin), `wpm` (spin speed).
- **Integer math sketch:** for each disc pixel: rotate (dx,dz) by angle a = now/40: `dx2 = dx*cos - dz*sin`, with dz from `dz = sqrt-free: dz = (r2 - dx2')...` — simpler: precompute per-row chord half-width `hw = isqrt(r²-dy²)` (integer sqrt via small loop), sample a hash of (row, rotated x) for "land".
- **Mode:** `always`.
- **Implemented:** no.

## 12. Satellite / ISS pass with blinking beacon — NOT IMPLEMENTED

- **Description:** a small satellite sprite crosses the sky on a shallow sine path, beacon blinks; a ground-station dish silhouette at the bottom.
- **Inspiration/source:** satellite-tracker UIs; Ocean Dream's moving elements (snowe2010); QMK OLED repos.
- **Feasibility:** high.
- **State fields:** `now_ms`; `layer` could switch between "day pass" and "night pass" scenes.
- **Integer math sketch:** `x = (now/30) % 96 - 16`, `y = horizon - 20 - sin32((now/30)*2)*10/127`; sprite = 3x3 plus shape; beacon on when `(now/250)&1`.
- **Mode:** `balanced`.
- **Implemented:** no.

## 13. Keypress-triggered space events (cross-cutting) — NOT IMPLEMENTED

- **Description:** not a scene but a reaction layer: each keypress spawns a shooting star / star flash / warp "kick" whose intensity decays with `now_ms - last_press_ms`; layer changes could trigger a "hyperspace jump" transition.
- **Inspiration/source:** WPM-reactive OLED animations in 691175002/qmk-oled-animations and whoop-t/qmk-oled-collection (typing energy driving animation parameters); poc_bounce.c in this repo (energy = f(now - last_press)).
- **Feasibility:** high — this repo's `poc_bounce.c` already has the energy formula.
- **State fields:** `last_press_ms`, `now_ms`, `wpm`, `last_key`, `layer`.
- **Integer math sketch:** `energy = (now >= last_press && now-last_press < 3000) ? (3000-(now-last_press))/500 : 0`; warp kick: zspeed += energy*4; meteor spawn when energy crosses 6->5; flash star i if `((last_press/90)+i) % 3 == 0`.
- **Mode:** `events` — redraw only on keypresses/status changes; the decay is drawn per frame though, so `balanced` is the safer pick (10 fps while active, 2 fps idle).
- **Implemented:** no — `poc_warp.c` uses `wpm` for speed only; the per-keypress meteor/kick layer is the follow-up.

---

## Summary table

| # | Idea | Mode | Implemented |
|---|------|------|-------------|
| 1 | Aurora sine ribbons | balanced | yes — `poc_aurora.c` |
| 2 | Hyperspace warp starfield | always | yes — `poc_warp.c` left |
| 3 | Planet + orbiting moon + ring | always | yes — `poc_warp.c` right |
| 4 | Shooting stars | always/balanced | partial — periodic meteor in `poc_warp.c`; keypress meteors not done |
| 5 | Rocket launch + exhaust particles | always/balanced | no |
| 6 | Moon phases | balanced/events | no |
| 7 | Parallax starfield scroll | always/balanced | no |
| 8 | Dithered plasma | always | no |
| 9 | Tunnel effect | always | no |
| 10 | Constellations | balanced | no |
| 11 | Rotating globe | always | no |
| 12 | Satellite pass | balanced | no |
| 13 | Keypress-triggered events | balanced | no |

## Top follow-up candidates (next wave)

1. **Rocket launch with exhaust particles** (#5) — burst math already proven in `poc_fireworks.c`; combine with #4/#13 so typing launches rockets.
2. **Keypress-triggered events** (#13) — turns any static space scene into a reactive one; cheapest high-impact addition.
3. **Moon phases** (#6) — pairs naturally with the planet scene in `poc_warp.c` right half as a "night sky" idle view.
4. **Plasma / tunnel** (#8/#9) — full-screen demoscene takeovers for a dedicated preset.
