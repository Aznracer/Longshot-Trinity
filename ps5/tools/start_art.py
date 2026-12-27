#!/usr/bin/env python3
"""The start-up screen's picture (gpu/vk/start_screen.h) from the title's own background (ps5/sce_sys/pic1.dds): the knot and the words with what is behind them taken away, so
that they can be drawn at any size over a gradient drawn at run time. Writes ps5/art/start_art.rgba.zst, which the build compiles in (ps5/pylib/start_art.py).

    python3 ps5/tools/start_art.py        (needs Pillow with BC7, numpy and zstandard: a developer's PC, not the build)

The background is a radial gradient around (0.5, 0.4167) of the picture; STOPS is its fit, the same numbers as start_screen.h's kStops. Each pixel p over the background b is
p = b (1 - a) + k a: with the least a that any channel needs, then its square root, which keeps the faint glow's steps fine."""
import os
import sys

import numpy as np
import zstandard
from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
STOPS = ((0.0, (34, 9, 12)), (0.23, (30, 8, 12)), (0.343, (26, 8, 11)), (0.389, (24, 7.5, 10.5)), (0.509, (19, 6, 9)), (0.579, (16, 5, 8)), (0.648, (14, 4.7, 7.2)), (0.787, (12, 4, 6.3)),
         (0.926, (10, 3, 5.2)), (1.08, (8, 2, 5)))   # (the distance in heights of the screen; the colour, of 255)
CENTRE = (0.5, 0.41667)
BOX = (1060, 100, 2780, 1960)   # (of the 3840 x 2160 picture: x0, y0, x1, y1)
SIZE = (1290, 1395)             # (three quarters of it)


def background(w, h, box):
    x, y = np.meshgrid(np.arange(box[0], box[2]) + 0.5, np.arange(box[1], box[3]) + 0.5)
    r = np.hypot(x - CENTRE[0] * w, y - CENTRE[1] * h) / h
    at = [s[0] for s in STOPS]
    return np.stack([np.interp(r, at, [s[1][c] for s in STOPS]) for c in range(3)], axis=-1)


def main():
    picture = Image.open(os.path.join(ROOT, "ps5", "sce_sys", "pic1.dds")).convert("RGB")
    p = np.asarray(picture.crop(BOX)).astype(np.float64)
    b = background(picture.width, picture.height, BOX)
    need = np.where(p >= b, (p - b) / (255 - b), (b - p) / b).max(axis=-1)
    need = np.where(np.abs(p - b).max(axis=-1) < 1.2, 0, need)   # (the picture's own rounding)
    a = np.sqrt(np.clip(need, 0, 1))
    h, w = a.shape
    y, x = np.mgrid[0:h, 0:w]
    edge = np.minimum(np.minimum(x, w - 1 - x), np.minimum(y, h - 1 - y)) / 90.0
    k = np.clip(b + (p - b) / np.maximum(a, 1e-6)[..., None], 0, 255)
    a = a * np.clip(edge, 0, 1) ** 2 * (3 - 2 * np.clip(edge, 0, 1))
    pre = [Image.fromarray((c * a).astype(np.float32)).resize(SIZE, Image.LANCZOS) for c in np.moveaxis(k, -1, 0)]
    alpha = np.asarray(Image.fromarray(a.astype(np.float32)).resize(SIZE, Image.LANCZOS))
    rgb = np.stack([np.asarray(c) for c in pre], axis=-1) / np.maximum(alpha, 1e-4)[..., None]
    out = np.zeros(SIZE[::-1] + (4,), np.uint8)
    seen = alpha > 0.5 / 255
    out[..., :3] = np.where(seen[..., None], np.clip(rgb + 0.5, 0, 255), (120, 10, 16))
    out[..., 3] = np.clip(alpha * 255 + 0.5, 0, 255)
    raw = SIZE[0].to_bytes(4, "little") + SIZE[1].to_bytes(4, "little") + out.tobytes()
    packed = zstandard.ZstdCompressor(level=22).compress(raw)
    path = os.path.join(ROOT, "ps5", "art", "start_art.rgba.zst")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(packed)
    print("%s: %d x %d, %d KB (%d KB as it is)" % (path, *SIZE, len(packed) >> 10, len(raw) >> 10))
    return out


if __name__ == "__main__":
    sys.exit(0 if main() is not None else 1)
