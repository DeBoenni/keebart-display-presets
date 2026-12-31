# Status & telemetry OLED patterns — idea catalog (64x128, Sofle Choc Pro)

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Research ground for status-display / telemetry presets, mostly in `events`
mode (redraw only on key/status change — lowest power). The two strongest
ideas are implemented as PoCs:

- `poc_clock.c` — analog clock face + digital clock/date (`balanced`, see idea 1)
- `poc_battery.c` — battery gauge with charging bolt + uptime/heat/mods/locks/link telemetry (`events`)

ABI note: `kso_state_t` exposes `is_left, layer, layer_name, mods, locks, wpm,
left_presses, right_presses, last_press_ms, now_ms, last_key`. There is **no
battery %, no USB/BLE link flag, and no wall-clock RTC field** — only `now_ms`.
Where an idea needs those, the PoC derives a deterministic demo value from
`now_ms`; on real firmware you would map `battery_percentage()` (nice!nano),
`is_usb_connected()`, and the RTC epoch into the same rendering code.

Sources consulted (QMK/keyboard-OLED community + demoscene):

- QMK OLED driver docs — `oled_task_user()`, `oled_write_pixel`, raw buffers: https://docs.qmk.fm/features/oled_driver
- marekpiechut/qmk-animations, mattsn0w/qmk-animations, 691175002/qmk-oled-animations, Ocelot08/QMKanim — GitHub collections of WPM-reactive OLED animations for QMK keymaps
- brickbots Kyria keymap with WPM text+graph (qmk_firmware PR #8056) and wilson289296/Nibble-WPM-Graph — scrolling WPM history graphs on OLED; r/nullbits "WPM Graph for all your OLED screens"
- QMK `quantum/rgb_matrix/animations/typing_heatmap_anim.h` — last-N-presses heat logic, adaptable to OLED; j-inc PR #9264 (WPM-reactive Bongo Cat OLED)
- crkbd `oled_sample` keymap: `render_status_main` / `render_mod_status` / `render_keylock_status` / `timer_elapsed` uptime — the classic status-screen layout; r/olkb + r/crkbd threads on layer/mod/lock displays
- nice!nano docs (splitkb.com) — `battery_percentage()` / `is_usb_connected()` OLED battery+link examples on wireless splits; Arquivity guide "How to display a battery level on a 0.96 inch I2C OLED"
- Analog clock on SSD1306: Instructables "Analog Style Arduino OLED Clock", ThingPulse esp8266-oled-ssd1306 `SSD1306ClockDemo`, Alexm-picard/OLED-Watch (STM32 RTC watch face)
- Demoscene refs for 1-bit flavor: demolegacy.net, TheWingTheWong/termplasma, sizecoding.org wiki (plasma/tunnel/starfield pseudo-code), OkuboHeavyIndustries/U8G2_SSD1306_graphics_demos, theor.xyz ESP32+SSD1306 demoscene

---

## 1. Analog clock face with hands — **IMPLEMENTED** (`poc_clock.c`, left half)

- **Description:** round watch-style face: 2 px ring, 12 hour ticks (longer at quarters), hour/minute/second hands plus second-hand tail, center dot.
- **Inspiration:** Arduino/Adafruit SSD1306 analog clock demos (Instructables, ThingPulse `SSD1306ClockDemo`), STM32 `OLED-Watch` — all draw circle + hands from `cos/sin` of RTC time; here from `now_ms`.
- **Feasibility:** high. Ring = `kso_fill_circle` r then clear r-2; hands = `kso_line` to `(cx + len*sin(p)/127, cy - len*sin(p+8)/127)` using the built-in `kso_sin32` 32-step table — no floats, no sqrt.
- **State fields:** `now_ms` only (plus `layer_name` for the bottom marquee).
- **Integer math sketch:** `t = now_ms/1000; ss=t%60; mm=(t/60)%60; hh=(t/3600)%24; sp = ss*32/60; mp = (mm*1920 + ss*32)/3600; hp = ((hh%12)*1920 + mm*32)/720;` endpoint `x = cx + len*kso_sin32(p)/127`, `y = cy - len*kso_sin32(p+8)/127` (sin(p+8)=cos p, phase 0 = 12 o'clock).
- **Mode:** `balanced`, deliberately not `events`: hands must advance while idle; balanced still throttles to 2 fps after 10 s idle, enough to tick the second hand at low power. Events would freeze the face between keypresses.
- **Implemented:** yes — `poc_clock.c` left half.

## 2. Digital clock + date — **IMPLEMENTED** (`poc_clock.c`, right half)

- **Description:** big 2x-scaled `HH:MM`, a seconds progress bar, and a `DAY nnn` counter; plus WPM gauge, per-half key counters, lock flags, last key.
- **Inspiration:** crkbd `oled_sample` status screens and every QMK "clock" keymap; date from RTC on real firmware.
- **Feasibility:** high — 2x font = each 5x7 font pixel drawn as a 2x2 `kso_fill_rect` ("HH:MM" = 58 px wide, fits 64).
- **State fields:** `now_ms` (time + `DAY n` = `now_ms/86400000`), `wpm`, `left/right_presses`, `locks`, `last_key`.
- **Integer math sketch:** `fmt_hms`: `hh=(t/3600)%24` etc., digit pairs via `'0'+v/10`, `'0'+v%10`; seconds bar fill `= 56*ss/60`; day `= (now_ms/86400000)%1000`.
- **Mode:** `balanced` (shares the clock's redraw cadence, see idea 1).
- **Implemented:** yes — `poc_clock.c` right half.

## 3. Battery gauge with charging bolt — **IMPLEMENTED** (`poc_battery.c`, left half)

- **Description:** battery outline 46x22 + terminal tip, proportional fill, 2x percent readout, `CHARGING` / `ON BATTERY` / `LOW BATT` status line, inverted lightning bolt while plugged in.
- **Inspiration:** nice!nano `battery_percentage()` OLED examples (splitkb.com nice!nano FAQ, r/ErgoMechKeyboards battery-preview thread) and the Arquivity "battery level on 0.96" OLED guide (outline + tip + proportional fill + bolt bitmap — the exact pattern used there).
- **Feasibility:** high; the bolt is a 7-row 1bpp mask drawn 2x2 per bit and **pixel-inverted** (`!kso_get_px`) so it stays visible over both lit and unlit fill.
- **State fields:** none exist for battery in the ABI — demo value derived deterministically from `now_ms` (`charging = ((now_ms/30000)&1)==0`, `level = 15+(now_ms/500)%85` while charging else `100-(now_ms/500)%85`). Real firmware maps `battery_percentage()` + charge/USB flag here.
- **Integer math sketch:** `fill_w = 42*level/100` inside a fixed interior rect; percent digits from `level/10`, `level%10`.
- **Mode:** `events` — battery/link state changes are rare status events; no periodic redraw needed, lowest power.
- **Implemented:** yes — `poc_battery.c` left half.

## 4. Uptime counter — **IMPLEMENTED** (`poc_battery.c`, right half)

- **Description:** `UPTIME` label + `HH:MM:SS` since boot.
- **Inspiration:** crkbd `oled_sample` uses `timer_elapsed32(oled_timer)` for idle timeouts and community keymaps show uptime the same way.
- **Feasibility:** trivial — `fmt_hms(now_ms)` with hours mod 100.
- **State fields:** `now_ms`.
- **Integer math sketch:** `t=now_ms/1000; hh=(t/3600)%100; mm=(t/60)%60; ss=t%60;` two-digit pairs.
- **Mode:** `events` would freeze it, but it ships with the `events` PoC and still updates on every keypress/status change; a live idle counter belongs to a `balanced` preset (idea 10).
- **Implemented:** yes — `poc_battery.c` right half.

## 5. Keypress heat strip (recent presses as columns) — **IMPLEMENTED** (`poc_battery.c`, right half)

- **Description:** 15 vertical columns, one per recent press bucket; heights re-roll with the total press count so every keypress visibly changes the strip; the rightmost column flashes full height while `now_ms - last_press_ms < 300`.
- **Inspiration:** QMK `rgb_matrix` `typing_heatmap_anim.h` (heat decays per keypress) rendered as columns instead of underglow; marekpiechut/mattsn0w qmk-animations (WPM/press-reactive OLED); j-inc's PR #9264 shows press-reactive OLED art.
- **Feasibility:** high. The ABI has only aggregate counters, so the strip is a deterministic hash of `left_presses+right_presses`: `h_i = 2 + ((total*2654435761)>>i) % 23` (Knuth multiplicative hash, wraps mod 2^32 — defined behavior).
- **State fields:** `left_presses`, `right_presses`, `last_press_ms`, `now_ms`.
- **Integer math sketch:** as above; fresh-press boost `if (now_ms-last_press_ms < 300) h_14 = 26`; column `x = 2+i*4`, bottom-aligned at y=72.
- **Mode:** `events` — the strip changes exactly when a keypress event fires.
- **Implemented:** yes — `poc_battery.c` right half.

## 6. Modifier / lock indicator matrix — **IMPLEMENTED** (`poc_battery.c`, right half; also baseline in `poc_status.c`)

- **Description:** 4 modifier chips (CTRL/SHFT/ALT/GUI, filled+inverted label when held) + 4 lock cells (C/N/S/W letter cells, filled when the lock is on).
- **Inspiration:** crkbd `render_mod_status()` / `render_keylock_status()` in `keyboards/crkbd/keymaps/oled_sample`; r/olkb layer/mod display threads.
- **Feasibility:** trivial — `kso_fill_round_rect` + centered label with `on = !active`.
- **State fields:** `mods` (KSO_MOD_* bits), `locks` (KSO_LOCK_* bits).
- **Integer math sketch:** none — bit tests only.
- **Mode:** `events` — pure function of mod/lock state.
- **Implemented:** yes — `poc_battery.c` right half.

## 7. WPM gauge variants — **PARTIALLY IMPLEMENTED** (linear bar in both PoCs)

- **Description:** typing-speed gauge. Implemented variant: horizontal bar gauge, outline 60x9, fill `= 58*min(wpm,120)/120`, with numeric readout right-aligned (`poc_clock.c` right, `poc_battery.c` left). Unimplemented variants: (a) needle gauge — semicircular tick arc + needle angle `p = wpm*32/120` drawn with the `kso_sin32` hand helper from idea 1; (b) radial arc fill around a ring; (c) scrolling WPM history sparkline, one column per second.
- **Inspiration:** brickbots Kyria keymap WPM text+graph (qmk_firmware PR #8056), wilson289296/Nibble-WPM-Graph scrolling graph, r/nullbits WPM-graph thread, marekpiechut qmk-animations FAST_TYPE_WPM thresholds.
- **Feasibility:** all high on 64x128; history sparkline needs a ring buffer of past `wpm` samples — that requires per-frame state, so it only fits `balanced`/`always`, not `events` (noted as follow-up).
- **State fields:** `wpm` (bar/needle/arc); sparkline additionally needs sampled history (not in ABI — would be firmware-side state).
- **Integer math sketch:** bar as implemented; needle = idea-1 `hand()` with `phase = wpm*32/120`, length r-4.
- **Mode:** `events` for the reactive bar (redrawn on each press anyway); `balanced` for a sampled history sparkline.
- **Implemented:** linear bar in `poc_clock.c` right + `poc_battery.c` left; needle/arc/sparkline are follow-up candidates.

## 8. Layer stack diagram — NOT implemented (follow-up candidate)

- **Description:** 8 stacked horizontal bars (one per layer bit), the active `layer` bar elongated/filled, layer name next to it — a "stack" instead of a single pill.
- **Inspiration:** the QMK docs' loop over `layer_state & (1<<i)` to list all active layers; r/olkb "layer state reader" posts; poc_status.c's pips are the degenerate case.
- **Feasibility:** high; 8 bars of 4 px + gaps fit easily.
- **State fields:** `layer`, `layer_name`.
- **Integer math sketch:** `for i in 0..7: y = y0 + i*5; w = (i==layer) ? 60 : 40; fill/rect`.
- **Mode:** `events` — changes only on layer switch.
- **Implemented:** no.

## 9. Connection / USB status icons — **IMPLEMENTED** (`poc_battery.c`, left half)

- **Description:** link row: USB-A plug icon (prongs + body + tip) + `USB` label when wired, `BLE` text when wireless; `HOST` label with filled/outline dot for host connection.
- **Inspiration:** nice!nano `is_usb_connected()` OLED examples (splitkb.com FAQ, r/ErgoMechKeyboards); community keymaps draw a plug glyph or `USB:`/`BLE:` text.
- **Feasibility:** high; plug is 2 vlines + rect + 4 tip pixels.
- **State fields:** none in ABI — demo-derived from `now_ms` (`usb = ((now_ms/45000)&1)==0`); real firmware maps `is_usb_connected()` / Bluetooth state here.
- **Integer math sketch:** none — rect/px icon + text.
- **Mode:** `events`.
- **Implemented:** yes — `poc_battery.c` left half.

## 10. "Time since last keypress" idle meter — NOT implemented (follow-up candidate)

- **Description:** `IDLE 03s` / `IDLE 1m12s` counter, or a shrinking bar, since the last press.
- **Inspiration:** crkbd `timer_elapsed` idle-timeout pattern repurposed as a visible metric.
- **Feasibility:** high.
- **State fields:** `last_press_ms`, `now_ms`.
- **Integer math sketch:** `d = (now_ms - last_press_ms)/1000` (unsigned wrap-safe for `now>=last`), format `m:ss`.
- **Mode:** `balanced` — a live countdown needs periodic redraw (this is the one telemetry idea that genuinely cannot be `events`).
- **Implemented:** no.

## 11. Demoscene-flavored idle backdrop behind status — NOT implemented here (owned by other PoCs)

- **Description:** raster bars / palette-cycled starfield / bouncing logo as the idle layer under a small status strip — classic 1-bit demoscene look on SSD1306.
- **Inspiration:** demolegacy.net live demoscene archive, termplasma (plasma/tunnel/starfield in terminal), sizecoding.org pseudo-code, U8G2 SSD1306 graphics demos, theor.xyz ESP32+SSD1306 demos.
- **Feasibility:** medium — plasma per-pixel is too heavy for 64x128 at 10 fps on RP2040, but dithered raster bars, starfields (like poc_snow) and tunnel-lite are fine.
- **State fields:** `now_ms` (deterministic), `wpm` for speed.
- **Integer math sketch:** `px = (x+y+t)&31` style bit tricks; sin table for tunnel radius.
- **Mode:** `always`/`balanced` — this is ambient animation, not telemetry.
- **Implemented:** no (poc_bounce/poc_snow/poc_fireworks already cover the ambient space in this repo).

## 12. Split-mirrored telemetry (same data both halves, 180° apart) — NOT implemented (follow-up candidate)

- **Description:** both OLEDs render the identical status board so each half reads correctly from its own orientation (QMK `OLED_ROTATION_180` on the slave); `is_left` only flips the text baseline.
- **Inspiration:** QMK split docs — `oled_rotation_t` + `is_keyboard_master()` pattern in the OLED driver docs; r/crkbd "what do you have on your OLEDs" threads.
- **Feasibility:** high — wrap the shared render in `if (s->is_left) render_a(...) else render_b(...)` with mirrored y.
- **State fields:** all; `is_left` selects the mirror.
- **Integer math sketch:** `y' = 127 - y - h` for every element (or render normally and let rotation handle it).
- **Mode:** `events`.
- **Implemented:** no.

## 13. Rotating "big stat" spotlight — NOT implemented (follow-up candidate)

- **Description:** one stat (WPM / total keys / uptime / battery) gets the 2x-3x treatment and rotates every ~5 s, with a small progress dots indicator showing which stat is up.
- **Inspiration:** smartwatch complication rotation; crkbd keymaps that cycle logos on a timer.
- **Feasibility:** high.
- **State fields:** `wpm`, `left_presses+right_presses`, `now_ms` (selects stat + drives rotation).
- **Integer math sketch:** `slot = (now_ms/5000)%4`; big digits via the 2x/3x text helper from `poc_clock.c`.
- **Mode:** `balanced` — needs periodic redraw to rotate; still throttles when idle.
- **Implemented:** no.

## 14. Seconds ring around the analog face — NOT implemented (variant of idea 1)

- **Description:** instead of a seconds bar, light one of 60 ring pixels (or 12 arc segments) for the current second around the clock face.
- **Inspiration:** watch faces with a progress bezel (OLED-Watch, SSD1306 clock demos).
- **Feasibility:** high — reuse the tick loop with per-second radius: `r_outer` lit pixel at `phase = ss*32/60`.
- **State fields:** `now_ms`.
- **Integer math sketch:** same `kso_sin32` endpoint math as idea 1 with r = r_face+2, single `kso_px`.
- **Mode:** `balanced` (with the clock).
- **Implemented:** no — the seconds progress bar in `poc_clock.c` right half is the implemented sibling.

---

## Verification notes for the two implemented PoCs

- Compiled with `-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic` (LLVM clang 23, mingw-w64 headers): zero warnings, both files.
- Stack per render path (`-fstack-usage`): max 184 B (limit 1 KiB); static writable data: only a 7-byte const bolt mask (limit 2 KiB).
- Frames rendered via `harness.c` and inspected as ASCII: clock left/right at `now_ms` 8200 / 41000 / 3661000 / 90061000 (hands move, `DAY 000`→`DAY 001`, seconds bar fill matches `ss/60`, WPM bar/keys/locks/last-key all placed without collisions); battery left at 8200 (charging, 31 %, bolt visible inverted over fill, USB plug + filled HOST dot), 42100 (LOW BATT 16 %, no bolt), 50000 (85 %, BLE text + outline HOST dot); battery right at 41000 (idle heat strip, no fresh flash, empty mod chips/lock cells, BASE marquee) and 41000 with fresh press (rightmost heat column full height, SHFT/ALT chips filled, C/W lock cells filled).
