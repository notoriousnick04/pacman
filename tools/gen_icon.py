#!/usr/bin/env python3
"""Generate the 512x512 Pacman app icon (pixel-art, no dependencies)."""
import math
import struct
import sys
import zlib

W = H = 512
BG = (16, 18, 38, 255)        # theme kBg
YELLOW = (255, 210, 63, 255)  # theme kAccent
PELLET = (255, 184, 151, 255)  # theme kPellet

GRID = 15
PIXEL = 28
ORIGIN = (W - GRID * PIXEL) // 2


def in_pacman(gx, gy):
    c = 7.5
    r = 7.3
    dx = gx + 0.5 - c
    dy = gy + 0.5 - c
    if dx * dx + dy * dy > r * r:
        return False
    if dx > 0 and abs(math.atan2(dy, dx)) < 0.42:
        return False
    return True


# Precompute pellet squares (2x2 grid cells worth of dots on the right).
PELLETS = [(GRID + 2, 7), (GRID + 5, 7)]


def color(x, y):
    gx = (x - ORIGIN) // PIXEL
    gy = (y - ORIGIN) // PIXEL
    if 0 <= gx < GRID and 0 <= gy < GRID and in_pacman(gx, gy):
        return YELLOW
    for pgx, pgy in PELLETS:
        px0 = ORIGIN + pgx * PIXEL
        py0 = ORIGIN + pgy * PIXEL
        if px0 <= x < px0 + PIXEL and py0 <= y < py0 + PIXEL:
            return PELLET
    return BG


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
