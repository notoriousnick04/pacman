#!/usr/bin/env python3
"""Generate a 512x512 Pacman icon PNG with no dependencies."""
import math
import struct
import sys
import zlib

W = H = 512
CX = CY = W / 2.0
RADIUS = 224.0
MOUTH = math.radians(28)
BG = (18, 18, 28, 255)
YELLOW = (255, 204, 0, 255)


def color(x, y):
    dx, dy = x - CX, y - CY
    if dx * dx + dy * dy > RADIUS * RADIUS:
        return BG
    if abs(math.atan2(dy, dx)) <= MOUTH:
        return BG
    return YELLOW


def chunk(tag, data):
    return (struct.pack(">I", len(data)) + tag + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))


def main(out):
    rows = []
    for y in range(H):
        row = bytearray([0])  # filter: none
        for x in range(W):
            row.extend(color(x, y))
        rows.append(bytes(row))
    raw = b"".join(rows)
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9))
           + chunk(b"IEND", b""))
    with open(out, "wb") as f:
        f.write(png)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "assets/icon0.png")
