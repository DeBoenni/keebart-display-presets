#!/usr/bin/env python3
"""Convert a harness PBM dump into a PNG you can actually look at.

    python render_png.py out.png frame.pbm [scale]

`harness.c` writes PBM (P4, 1 = black). This flips it to white-on-black and
scales it up with nearest-neighbour sampling, so a 64x128 frame becomes a
comfortable 256x512 preview. Pure stdlib: zlib + struct, no Pillow.
"""

import struct
import sys
import zlib


def read_pbm(path):
    data = open(path, "rb").read()
    if data[:2] != b"P4":
        raise SystemExit(f"{path}: not a binary PBM (P4)")
    fields, i = [], 2
    while len(fields) < 2:
        while data[i : i + 1].isspace():
            i += 1
        if data[i : i + 1] == b"#":
            while data[i : i + 1] not in (b"\n", b""):
                i += 1
            continue
        j = i
        while not data[j : j + 1].isspace():
            j += 1
        fields.append(int(data[i:j]))
        i = j
    return fields[0], fields[1], data[i + 1 :]


def write_png(path, width, height, rows):
    def chunk(kind, payload):
        body = kind + payload
        return (
            struct.pack(">I", len(payload))
            + body
            + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)
        )

    raw = b"".join(b"\x00" + row for row in rows)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )
    with open(path, "wb") as handle:
        handle.write(png)


def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__.strip())
    out_path = argv[1]
    scale = int(argv[3]) if len(argv) > 3 else 4
    width, height, body = read_pbm(argv[2])
    stride = (width + 7) // 8
    # PBM stores 1 = black; the harness paints lit pixels as white, so a set bit
    # means an unlit pixel here.
    pixels = [[0 if (body[y * stride + (x >> 3)] >> (7 - (x & 7))) & 1 else 255
               for x in range(width)] for y in range(height)]
    rows = []
    for y in range(height):
        row = bytearray()
        for x in range(width):
            row.extend(bytes([pixels[y][x]]) * scale)
        for _ in range(scale):
            rows.append(bytes(row))
    write_png(out_path, width * scale, height * scale, rows)


if __name__ == "__main__":
    main(sys.argv)
