#!/usr/bin/env python3
"""
Deterministic generator for the sight-health acceptance fixtures (T-G4E).

Mirrors the pure-C synthesis in tests/unit/test_sight_health_acceptance.c so
the fixtures can be dumped as raw 160x90 grayscale .bin frames for eyeballing
or offline metric analysis. The C tests synthesize in-memory and do NOT need
these files; this script exists for humans and for future CI fixture dumps.

Usage:
    python3 tests/fixtures/sight/generate.py --out /tmp/sight [--metrics]

Writes one .bin per fixture (160*90 = 14400 bytes each):
    reference.bin            reference block scene (crop at 0)
    covered.bin              flat frame (covered)
    defocused.bin            blurred reference (defocused)
    moved.bin                reference translated +16 px (moved)
    frozen_00..N.bin         byte-identical reference frames (frozen)
    daynight_gamma1.5.bin    gamma-1.5 darkened reference
    daynight_gamma2.0.bin    gamma-2.0 darkened reference (strong; alerts)
    rain_NN.bin              reference + 2% sparkle (N seeds)
    ptz_00..NN.bin           smooth-scene pan, 2 px per frame up to 56 px

Requires only the Python 3 standard library.
"""

import argparse
import math
import os

W, H = 160, 90
CANVAS_W = 240


def cell_hash(bx, by):
    return ((bx * 73856093) ^ (by * 19349663)) & 0xFFFFFFFF


def build_block_canvas():
    c = [0] * (CANVAS_W * H)
    for y in range(H):
        for x in range(CANVAS_W):
            bx, by = x // 8, y // 8
            c[y * CANVAS_W + x] = 60 + (cell_hash(bx, by) % 160)
    return c


def blur_canvas(src, radius, width):
    dst = [0] * (len(src))
    for y in range(H):
        for x in range(width):
            acc = 0
            n = 0
            for dy in range(-radius, radius + 1):
                yy = y + dy
                if 0 <= yy < H:
                    for dx in range(-radius, radius + 1):
                        xx = x + dx
                        if 0 <= xx < width:
                            acc += src[yy * width + xx]
                            n += 1
            dst[y * width + x] = acc // n
    return dst


def crop(canvas, dx):
    out = []
    for y in range(H):
        out.extend(canvas[y * CANVAS_W + dx: y * CANVAS_W + dx + W])
    return out


def gamma(frame, g):
    return [min(255, max(0, int(255.0 * ((v / 255.0) ** g) + 0.5))) for v in frame]


def lcg_stream(seed):
    s = seed or 1

    def nxt():
        nonlocal s
        s = (s * 1103515245 + 12345) & 0xFFFFFFFFFFFFFFFF
        return (s >> 16) & 0x7FFF

    return nxt


def dither(frame, seed, amp):
    nxt = lcg_stream(seed)
    return [min(255, max(0, v + (nxt() % (2 * amp + 1)) - amp)) for v in frame]


def rain(frame, seed, density=0.02, sparkle=235):
    nxt = lcg_stream(seed)
    out = list(frame)
    for i in range(len(out)):
        if nxt() / 32768.0 < density:
            out[i] = sparkle
    return dither(out, seed ^ 0x5BD1E995, 1)


def frame_variance(g):
    m = sum(g) / len(g)
    return sum((v - m) ** 2 for v in g) / len(g)


def mean_abs_diff(a, b):
    return sum(abs(x - y) for x, y in zip(a, b)) / len(a)


def changed_fraction(a, b, delta=40):
    return sum(1 for x, y in zip(a, b) if abs(x - y) > delta) / len(a)


def laplacian_variance(g):
    vals = []
    for y in range(1, H - 1):
        for x in range(1, W - 1):
            i = y * W + x
            lap = 4 * g[i] - g[i - 1] - g[i + 1] - g[i - W] - g[i + W]
            vals.append(lap)
    m = sum(vals) / len(vals)
    return sum((v - m) ** 2 for v in vals) / len(vals)


def write_bin(path, frame):
    assert len(frame) == W * H
    with open(path, "wb") as f:
        f.write(bytes(frame))


def metrics(name, ref, frame):
    print(f"{name:28s} var={frame_variance(frame):9.1f} "
          f"lap={laplacian_variance(frame):9.1f} "
          f"MAD={mean_abs_diff(ref, frame):6.2f} "
          f"changed={changed_fraction(ref, frame):.3f}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True, help="output directory")
    ap.add_argument("--metrics", action="store_true",
                    help="print variance/MAD/changed-fraction per fixture")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)

    block = build_block_canvas()
    smooth = blur_canvas(block, 3, CANVAS_W)
    ref = crop(block, 0)
    blur2 = blur_canvas(ref, 2, W)
    blur2 = blur_canvas(blur2, 2, W)

    fixtures = {
        "reference": ref,
        "covered": [100] * (W * H),
        "defocused": blur2,
        "moved": crop(block, 16),
        "daynight_gamma1.5": gamma(ref, 1.5),
        "daynight_gamma1.7": gamma(ref, 1.7),
        "daynight_gamma2.0": gamma(ref, 2.0),
    }
    for name, frame in fixtures.items():
        write_bin(os.path.join(args.out, name + ".bin"), frame)
    for i in range(8):
        write_bin(os.path.join(args.out, f"frozen_{i:02d}.bin"), ref)
    for i in range(5):
        write_bin(os.path.join(args.out, f"rain_{i:02d}.bin"),
                  rain(ref, 4000 + i))
    for dx in range(0, 57, 2):
        write_bin(os.path.join(args.out, f"ptz_{dx:02d}.bin"), crop(smooth, dx))

    if args.metrics:
        print("reference        var=%.1f lap=%.1f" % (frame_variance(ref),
                                                      laplacian_variance(ref)))
        for name in ("covered", "defocused", "moved", "daynight_gamma1.5",
                     "daynight_gamma1.7", "daynight_gamma2.0"):
            metrics(name, ref, fixtures[name])
        metrics("rain_0", ref, rain(ref, 4000))
        for dx in (32, 48, 56):
            metrics(f"ptz_{dx:02d}", crop(smooth, 0), crop(smooth, dx))


if __name__ == "__main__":
    main()
