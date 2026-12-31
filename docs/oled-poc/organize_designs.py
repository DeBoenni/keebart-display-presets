#!/usr/bin/env python3
"""Move poc_*.c files into docs/oled-poc/designs/<category>/

Usage:
    python organize_designs.py           # dry run
    python organize_designs.py --execute # actually move files
"""

import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DESIGNS = HERE / "designs"

PREFIX_CATEGORIES = {
    "wh_": "warhammer-40k",
    "dune_": "dune",
    "sw_": "star-wars",
    "mv_": "marvel",
    "math_": "math",
    "mc_": "minecraft",
}

KEYWORD_CATEGORIES = [
    ("games", [
        "asteroids", "breakout", "tetris", "snake", "pong", "invaders",
        "pacman", "pac_man", "flappy", "gap_flyer", "runner", "maze",
        "micromouse", "boids", "pinball", "dino", "ghost",
    ]),
    ("status", [
        "status", "battery", "keystats", "key_stats", "layerstack", "layer_stack",
        "modmatrix", "mod_matrix", "modchord", "mod_chord", "mod_grid",
        "conn", "link", "keymap", "layout", "uptime", "clock", "capsword",
        "caps_word", "session_clock", "encoder", "asciiart", "ascii_art",
        "constellation", "strata", "filmstrip", "layer_window", "heatgrid",
        "heat_grid", "goalring", "goal_ring", "sparkline", "ticker", "keyecho",
        "key_echo", "balance", "courier", "packets",
    ]),
    ("instruments", [
        "vumeter", "vu_meter", "spectrum", "dial", "tachometer", "metronome",
        "seismograph", "combo", "streak", "cadence", "geiger", "level",
        "dashboard", "flipclock", "flip_clock", "pomodoro", "scope",
        "oscilloscope", "waveform", "ecg", "sonar", "radar",
    ]),
    ("weather", [
        "rain", "storm", "snow", "wind", "weather", "lightning", "clouds",
        "fog", "autumn", "thunder",
    ]),
    ("seasonal", [
        "halloween", "pumpkin", "xmas", "christmas", "easter", "valentine",
        "heart", "patrick", "diwali", "birthday", "spring", "sakura",
    ]),
    ("ambient", [
        "aquarium", "lavalamp", "lava_lamp", "metaballs", "fireflies",
        "aurora", "ocean", "oceandream", "ocean_dream", "jelly", "campfire",
        "fire", "fireworks", "moon", "sunrise", "sunset", "galaxy", "meteor",
        "butterflies", "beehive", "lotus", "fountain", "waterfall",
        "lighthouse", "breath", "sleepingcat", "sleeping_cat", "bongocat",
        "bongo_cat", "chibiface", "chibi_face", "chibiwalk", "chibi_walk",
        "kaomoji", "pixelpet", "pixel_pet", "nature", "garden", "desert",
        "space", "synthwave", "volcano", "kirakira",
    ]),
    ("reactive", [
        "ripple", "thermal", "capacitor", "trail", "speedlines", "speed_lines",
        "dvd", "worms", "bounce", "pendulum", "spring",
    ]),
    ("demoscene", [
        "plasma", "matrix", "glyphrain", "glyph_rain", "starfield", "star_field",
        "warp", "warpstar", "warp_star", "tunnel", "flythrough", "fly_through",
        "wireframe", "cube", "scroller", "torus", "tetra", "octahedron",
        "iso", "kaleido", "kaleidoscope", "moire", "hexwave", "hex_wave",
        "flowfield", "flow_field", "cardioid", "arcweave", "arc_weave",
        "dancer", "compass", "mandala", "rose", "spirograph", "phyllotaxis",
        "lissajous", "harmonograph", "mandelbrot", "julia", "lsystem",
        "l_system", "dragon", "hilbert", "sierpinski", "fern", "wave",
        "raycast", "orbitwell", "orbit_well", "outrun", "life", "dna",
    ]),
    ("scenes", [
        "cyberpunk", "coffee", "coffee_break", "typewriter", "retroterm",
        "retro_term", "glitch", "vnbox", "vn_box", "sfxpop", "sfx_pop",
        "knight", "focus", "lights", "elevator",
    ]),
]


def categorize(path: Path) -> str:
    stem = path.stem
    name = stem[4:] if stem.startswith("poc_") else stem
    for prefix, cat in PREFIX_CATEGORIES.items():
        if name.startswith(prefix):
            return cat
    for cat, keywords in KEYWORD_CATEGORIES:
        for kw in keywords:
            if kw in name:
                return cat
    return "misc"


def main():
    execute = "--execute" in sys.argv

    # Collect files from both the flat directory and the wrong docs/designs/ location
    sources = list(HERE.glob("poc_*.c"))
    wrong_dir = HERE.parent.parent / "designs"
    if wrong_dir.exists():
        sources.extend(wrong_dir.rglob("poc_*.c"))

    moves = {}
    for f in sorted(sources):
        cat = categorize(f)
        dest = DESIGNS / cat / f.name
        moves.setdefault(cat, []).append((f, dest))

    total = sum(len(v) for v in moves.values())
    print(f"{'Executing' if execute else 'Dry run'}: {total} files -> {DESIGNS}")

    for cat in sorted(moves.keys()):
        print(f"\n## {cat} ({len(moves[cat])})")
        for src, dest in moves[cat]:
            rel_src = src.relative_to(HERE.parent.parent)
            rel_dest = dest.relative_to(HERE.parent.parent)
            print(f"  {rel_src} -> {rel_dest}")
            if execute:
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.move(str(src), str(dest))

    if execute:
        # Clean up empty wrong directory
        if wrong_dir.exists():
            try:
                import os
                for root, dirs, files in os.walk(wrong_dir, topdown=False):
                    for d in dirs:
                        p = Path(root) / d
                        if not any(p.iterdir()):
                            p.rmdir()
                    if not any(Path(root).iterdir()):
                        Path(root).rmdir()
                print(f"\nCleaned up {wrong_dir}")
            except Exception as e:
                print(f"\nCleanup warning: {e}")
        print(f"Done. Moved {total} files.")
    else:
        print(f"\nRun with --execute to perform the moves.")


if __name__ == "__main__":
    main()
