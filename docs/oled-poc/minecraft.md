# Minecraft-themed OLED animations — idea catalog

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/minecraft/poc_mc_*.c` — bare
> `poc_mc_*` references in this doc resolve there.

Scope: 64x128 1-bit SSD1312 OLED halves (Sofle Choc Pro), `kso_canvas_t` page-layout
framebuffer, integer-only C11, no heap/sleeps/device access, <= 2 KiB static writable
data, <= 1 KiB stack per render path, first line of each poc is the animation mode
(`events` / `balanced` / `always`). All scenes in this wave are **stateless**: every
pixel is a pure function of `(state, now_ms)` (plus `wpm` / press counters for
intensity), so previews are reproducible and no hidden state survives between frames.
Art is original blocky geometric interpretation inspired by Minecraft — no actual game
textures or sprite bitmaps are copied.

## Sources surveyed

- Minecraft Wiki — Animation, Textures, Particles pages (what is animated in-game and
  which particles exist): https://minecraft.wiki/w/Animation ,
  https://minecraft.wiki/w/Textures , https://minecraft.wiki/w/Particles
- Minecraft icon/symbol inventories (item, block, mob and UI iconography to reduce to
  1-bit glyphs): https://text.9minecraft.net/symbols/minecraft-icons/
- Prior art in this repo's other families for the same mechanics re-used here:
  HUD rows and bars (`status/`, `instruments/`), self-playing loops (`games/`),
  weather (`weather.md`), portal/tunnel swirl (`demoscene/poc_tunnel.c`).

## Idea space -> implemented designs

Idea clusters researched, each mapped to the `poc_mc_*.c` files that implement them
(PoC numbers are the header numbers; all verified with `check.sh`, RESULT: PASS):

- Hostile mobs — `poc_mc_creeper.c` (940, swell + flash explosion), `poc_mc_enderman.c`
  (941, teleport scatter), `poc_mc_skeleton.c` (942, bow + arrow), `poc_mc_ghast.c`
  (943, wail + tear projectile)
- Passive mobs & player — `poc_mc_steve.c` (944, walk cycle + pickaxe swing),
  `poc_mc_pig.c` (945, pig/sheep/chicken pen), `poc_mc_villager.c` (946, trade UI),
  `poc_mc_wolf.c` (947, sit/stand tame)
- Mining & ores — `poc_mc_diamond_ore.c` (948, twinkle + crack stages + pickup),
  `poc_mc_tnt.c` (949, fuse + flash + chain blast), `poc_mc_pickaxe.c` (950, swing arc,
  durability), `poc_mc_redstone_ore.c` (951, glow pulse)
- Redstone & machines — `poc_mc_dust.c` (952, travelling signal), `poc_mc_piston.c`
  (953, extend/push), `poc_mc_lever.c` (954, events-mode toggle), `poc_mc_minecart.c`
  (955, rail hill + junction)
- Dimensions — `poc_mc_portal.c` (956, portal swirl + warp), `poc_mc_lava.c` (957, lava
  pool + magma), `poc_mc_end.c` (958, end island + dragon flyby), `poc_mc_daynight.c`
  (959, sun/moon cycle + day counter)
- Weather & biomes — `poc_mc_rain.c` (960, storm + lightning flash), `poc_mc_snowbiome.c`
  (961, taiga snowfall + snowman), `poc_mc_desert.c` (962, mirage + tumbleweed),
  `poc_mc_ocean.c` (963, waves + fish + depth beam)
- HUD / UI — `poc_mc_hotbar.c` (964, events-mode 9-slot bar + item glyphs),
  `poc_mc_hearts.c` (965, health/armor/hunger), `poc_mc_xp.c` (966, XP bar + levels),
  `poc_mc_breath.c` (967, air bubbles + depth)
- Gameplay loops — `poc_mc_splash.c` (968, title splash wobble), `poc_mc_fishing.c`
  (969, cast/tug/catch), `poc_mc_enchant.c` (970, rune orbit + cost), `poc_mc_bossbar.c`
  (971, boss bar drained by typing)
- Extra mechanics — `poc_mc_beacon.c` (972, beam + effect cycle), `poc_mc_elytra.c`
  (973, glide over clouds), `poc_mc_chorus.c` (974, teleport poof), `poc_mc_fallsand.c`
  (975, grain pour + pile), `poc_mc_advancement.c` (976, toast cards), `poc_mc_brewing.c`
  (977, stand + bubbles + fuel)

## Feasibility notes for 64x128 1-bit

- Mobs read by silhouette + one moving part (tail wag, bow draw, teleport poof); body
  proportions are 4-8 px wide, animated with 2-frame cycles driven by `now_ms`.
- Blocks are 8x8 or 16x16 cells on a grid; ore "glow" is a hash-twinkling sparkle and a
  pulsing outline — no grey levels needed.
- HUD rows (hearts, hunger, air, hotbar) are the most power-efficient: `events` mode
  where nothing moves unless the state changes (`poc_mc_hotbar.c`, `poc_mc_lever.c`).
- "Liquid" surfaces (lava, water) are a 1-2 px wobbling top line + rising bubbles that
  pop into rings; portal swirl is per-cell integer hash rotated toward the center.
- Typing feeds intensity everywhere: wpm scales speed/density, `now_ms - last_press_ms`
  gates burst effects (explosions, hearts, trades, damage), press counters become
  scores/counts (diamonds, days, levels, HP damage).

## Verification

All 38 files pass `check.sh` (strict `-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic`
compile against `sdk/`, headless render of both halves at idle/typing/+300 ms/+1.3 s/+4 s,
ink-coverage bounds, frame-to-frame motion for `balanced`/`always`, 0 B writable statics,
max stack <= 176 B of the 1024 B limit):

```sh
MSYS_NO_PATHCONV=1 wsl -d Debian -e bash \
  /mnt/c/Users/benja/projects/keebart-display-presets/docs/oled-poc/check.sh \
  docs/oled-poc/designs/minecraft/*.c     # RESULT: PASS (38 file(s))
```

Frames were additionally eyeballed as ASCII via `pbm_ascii.py`; `index.py --check` keeps
`CATALOG.md` current (310 designs total, 38 in the minecraft family).
