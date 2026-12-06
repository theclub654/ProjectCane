#!/usr/bin/env python3
"""Generate an original ProjectCane app icon: a 16x16 pixel mark of a masked
night-time bandit face under a gold moon, on a navy tile. Original art authored
here; it is not the game's logo or any character artwork.

  tools/gen_app_icon.py --png ios/Assets.xcassets/AppIcon.appiconset/icon-1024.png --png-size 1024

iOS app icons must be opaque, so the tile fills the whole square (no transparent
corners); iOS applies the rounded mask itself.
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

# Legend: N navy, B deeper navy (vignette), G gold moon, g pale gold highlight,
# S dark fur, F light fur, K mask black, W eye white, P pupil, X nose, s star.
GRID = [
    "BBBBBBBBBBBBBBBB",
    "BNNNNNNNNNNNGGNB",
    "BNNNsNNNNNNGgGGB",
    "BNNNNNNNSNNGGGGB",
    "BNNNNNNSSSNNGGNB",
    "BNNNNSSFFFSSNNNB",
    "BNNNSFFFFFFFSNNB",
    "BNNSFFFFFFFFFSNB",
    "BNNSKKKKFKKKKSNB",
    "BNNSKWPKFKPWKSNB",
    "BNNSKKKKFKKKKSNB",
    "BNNNSFFFFFFFSNNB",
    "BNNNNSFFXXFFSNNB",
    "BNsNNNSFFFFSNNNB",
    "BNNNNNNSSSSNNNNB",
    "BBBBBBBBBBBBBBBB",
]
PALETTE = {
    "N": (24, 38, 84), "B": (14, 22, 54),
    "G": (244, 190, 52), "g": (255, 232, 150),
    "S": (70, 74, 88), "F": (186, 192, 204),
    "K": (18, 18, 28), "W": (250, 250, 250), "P": (18, 18, 28),
    "X": (30, 30, 40), "s": (255, 244, 200),
}
W = H = 16


def png_bytes(px, w, h):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            raw += bytes(px[y * w + x][:3])
    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--png", type=Path, required=True)
    ap.add_argument("--png-size", type=int, default=1024)
    a = ap.parse_args()
    for r in GRID:
        assert len(r) == W
    assert len(GRID) == H
    k = max(1, a.png_size // W)
    size = W * k
    px = [PALETTE[GRID[y // k][x // k]] for y in range(size) for x in range(size)]
    a.png.write_bytes(png_bytes(px, size, size))
    return 0


if __name__ == "__main__":
    sys.exit(main())
