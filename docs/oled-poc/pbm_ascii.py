#!/usr/bin/env python3
"""Dump a binary PBM (P4) written by docs/oled-poc/harness.c as ASCII art.

Usage: python pbm_ascii.py frame.pbm [--invert]
Prints one char per pixel: '#' for a lit (white) pixel, '.' for dark.
The harness writes lit pixels as 0 bits (PBM 1 = black), so 0 -> '#'.
"""
import sys


def read_pbm(path):
    with open(path, "rb") as f:
        data = f.read()
    pos = 0

    def token():
        nonlocal pos
        while pos < len(data) and data[pos : pos + 1].isspace():
            pos += 1
        if pos < len(data) and data[pos : pos + 1] == b"#":
            while pos < len(data) and data[pos] != 0x0A:
                pos += 1
            return token()
        start = pos
        while pos < len(data) and not data[pos : pos + 1].isspace():
            pos += 1
        if start == pos:
            raise SystemExit(f"{path}: truncated PBM header")
        return data[start:pos]

    magic = token()
    if magic != b"P4":
        raise SystemExit(f"{path}: not a binary PBM (magic {magic!r})")
    width = int(token())
    height = int(token())
    pos += 1  # single whitespace byte before raster
    row_bytes = (width + 7) // 8
    raster = data[pos : pos + row_bytes * height]
    if len(raster) < row_bytes * height:
        raise SystemExit(f"{path}: truncated raster")
    return width, height, raster


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    w, h, raster = read_pbm(sys.argv[1])
    invert = "--invert" in sys.argv[2:]
    row_bytes = (w + 7) // 8
    lines = []
    for y in range(h):
        row = raster[y * row_bytes : (y + 1) * row_bytes]
        chars = []
        for x in range(w):
            bit = (row[x >> 3] >> (7 - (x & 7))) & 1
            lit = (bit == 0) != invert
            chars.append("#" if lit else ".")
        lines.append("".join(chars))
    print("\n".join(lines))


if __name__ == "__main__":
    main()
