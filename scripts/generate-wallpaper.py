#!/usr/bin/env python3
"""Obsidian rice — original black/white topographic contour wallpaper generator.

Pure procedural artwork (no external/remote assets). Generates 3840x2400
(2x the laptop's 1920x1200 panel) PNGs with thin pale-grey contour lines on a
near-black #080808 base and restrained line density, especially near the top
edge where the status bar sits.
"""
import argparse
import os
import cv2
import numpy as np

BG = np.array([8, 8, 8], dtype=np.float32)       # #080808
W, H = 3840, 2400


def smooth_noise(rng, shape, cell, octaves=4):
    """Fractal value noise built from progressively finer cubic-upscaled grids."""
    h, w = shape
    out = np.zeros((h, w), dtype=np.float32)
    amp = 1.0
    total = 0.0
    for o in range(octaves):
        gh = max(2, int(h / (cell / (2 ** o))))
        gw = max(2, int(w / (cell / (2 ** o))))
        grid = rng.standard_normal((gh, gw)).astype(np.float32)
        layer = cv2.resize(grid, (w, h), interpolation=cv2.INTER_CUBIC)
        out += layer * amp
        total += amp
        amp *= 0.52
    out /= total
    out = (out - out.min()) / (out.max() - out.min() + 1e-9)
    return out


def make_field(seed):
    rng = np.random.default_rng(seed)
    ys, xs = np.mgrid[0:H, 0:W].astype(np.float32)

    # Domain-warped elevation field: a handful of anisotropic hills plus smooth
    # noise so contours nest organically across the whole canvas.
    warp_x = smooth_noise(rng, (H, W), 1400, 2) - 0.5
    warp_y = smooth_noise(rng, (H, W), 1400, 2) - 0.5
    u = xs / W + warp_x * 0.22
    v = ys / H + warp_y * 0.22

    field = np.zeros((H, W), dtype=np.float32)
    # Main formation, slightly left of centre and low, leaving the top breathable.
    hills = [
        # (center u, v, radius u, radius v, weight, angle)
        (0.40, 0.66, 0.26, 0.24, 1.00, -0.35),
        (0.72, 0.58, 0.22, 0.30, 0.58, 0.55),
        (0.18, 0.44, 0.20, 0.26, 0.46, 0.15),
        (0.58, 0.86, 0.34, 0.18, 0.42, -0.10),
        (0.85, 0.30, 0.18, 0.20, 0.30, 0.80),
        (0.09, 0.82, 0.20, 0.18, 0.32, -0.60),
        (0.52, 0.30, 0.30, 0.16, 0.22, 0.25),
    ]
    for cu, cv_, ru, rv, wt, ang in hills:
        dx = u - cu
        dy = v - cv_
        ca, sa = np.cos(ang), np.sin(ang)
        rx = dx * ca + dy * sa
        ry = -dx * sa + dy * ca
        field += wt * np.exp(-((rx / ru) ** 2 + (ry / rv) ** 2))

    # organic modulation
    field += 0.42 * (smooth_noise(rng, (H, W), 700, 4) - 0.5)
    field += 0.12 * (smooth_noise(rng, (H, W), 260, 3) - 0.5)

    field = (field - field.min()) / (field.max() - field.min() + 1e-9)
    return field


def render(seed, levels, out_path, major_every=4, line_gain=1.0):
    rng = np.random.default_rng(seed + 17)
    field = make_field(seed)

    # Vertical fade: keep the top band (where the panel floats) calm and airy.
    ys = np.linspace(0.0, 1.0, H, dtype=np.float32)[:, None]
    # 0.28 at the very top rising to 1.0 below ~28% height
    band = np.clip((ys - 0.02) / 0.30, 0.0, 1.0)
    band = 0.30 + 0.70 * (band * band * (3 - 2 * band))
    # Gentle vignette toward corners for polish
    xs = np.linspace(-1.0, 1.0, W, dtype=np.float32)[None, :]
    vig = 1.0 - 0.18 * np.clip(np.abs(xs) - 0.55, 0, 1) ** 2
    fade = (band * vig).astype(np.float32)

    canvas = np.empty((H, W, 3), dtype=np.float32)
    canvas[:] = BG

    # Work on a slightly blurred field for smoother contour curves.
    smooth = cv2.GaussianBlur(field, (0, 0), sigmaX=1.6, sigmaY=1.6)
    lo, hi = float(smooth.min()), float(smooth.max())

    # Quantise levels so all contours are evenly spaced in elevation.
    levs = np.linspace(lo + (hi - lo) * 0.06, hi - (hi - lo) * 0.06, levels)

    mask = np.zeros((H, W), dtype=np.uint8)
    for i, lv in enumerate(levs):
        # binary mask above the level gives contour boundaries at the level
        m = (smooth > lv).astype(np.uint8) * 255
        contours, _ = cv2.findContours(m, cv2.RETR_LIST, cv2.CHAIN_APPROX_NONE)
        layer = np.zeros((H, W), dtype=np.uint8)
        major = (i % major_every == 0)
        thickness = 2 if major else 1
        cv2.drawContours(layer, contours, -1, 255, thickness, lineType=cv2.LINE_AA)
        if not np.any(layer):
            continue
        # Per-level subtle brightness variation: major lines brighter.
        base = 0.62 if major else 0.36
        base = min(0.92, base * line_gain)
        # random gentle per-contour modulation already blended by fade
        a = (layer.astype(np.float32) / 255.0) * fade * base
        # very slightly warm-neutral pale grey toward white
        line_col = np.array([236, 236, 236], dtype=np.float32)
        canvas = canvas * (1.0 - a[..., None]) + line_col * a[..., None]

    out = np.clip(canvas + 0.5, 0, 255).astype(np.uint8)
    # Add a whisper of dithering/noise to avoid banding on near-black gradients
    noise = rng.normal(0, 0.55, out.shape).astype(np.float32)
    out = np.clip(out.astype(np.float32) + noise, 0, 255).astype(np.uint8)
    cv2.imwrite(out_path, out, [cv2.IMWRITE_PNG_COMPRESSION, 9])
    print(f"wrote {out_path} ({os.path.getsize(out_path)/1024:.0f} KiB)")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out-dir", default=os.path.join(os.path.dirname(__file__), "..", "assets", "wallpapers"))
    args = ap.parse_args()
    out_dir = os.path.abspath(args.out_dir)
    os.makedirs(out_dir, exist_ok=True)
    render(seed=20261225, levels=15, out_path=os.path.join(out_dir, "obsidian-topo-sparse.png"), major_every=4, line_gain=1.0)
    render(seed=20261225, levels=27, out_path=os.path.join(out_dir, "obsidian-topo-dense.png"), major_every=5, line_gain=1.0)
