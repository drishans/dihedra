"""Draw Dihedra's app icon: a ten-petal gold bloom (k = 5) with sound rings.

Writes the 1024 px light, dark and tinted images into the app's asset catalog.
Needs numpy and Pillow.

    python3 tools/app_icon.py
"""
import math
from pathlib import Path

import numpy as np
from PIL import Image

OUT = Path(__file__).resolve().parent.parent / "App/Assets.xcassets/AppIcon.appiconset"
N = 2048  # drawn at twice the size, then downsampled
PX = 2.0 / N
K = 5  # two mirrors at 180/5 degrees: ten images
BLOOM = 0.78  # the bloom's size, as a share of the icon's half-width

ys, xs = np.mgrid[0:N, 0:N].astype(np.float64)
X = (xs + 0.5) / N * 2 - 1
Y = 1 - (ys + 0.5) / N * 2
R = np.hypot(X, Y)
TH = np.arctan2(Y, X) + math.pi / 2  # a mirror points straight down


def rgb(h):
    return np.array([int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)])


def blend(c0, c1, t):
    t = np.clip(t, 0, 1)[..., None]
    return rgb(c0) * (1 - t) + rgb(c1) * t


def coverage(d):
    return np.clip(0.5 - d / PX, 0, 1)


def ellipse(px, py, cx, cy, a, b, rot):
    c, s = math.cos(rot), math.sin(rot)
    dx, dy = px - cx, py - cy
    u, v = dx * c + dy * s, -dx * s + dy * c
    return (np.sqrt((u / a) ** 2 + (v / b) ** 2) - 1) * min(a, b)


def bloom():
    """Petals and dots in the mirrors' first wedge, folded round."""
    w = math.pi / K
    t = np.mod(TH, 2 * w)
    t = np.where(t > w, 2 * w - t, t)
    r = R / BLOOM
    px, py = r * np.cos(t), r * np.sin(t)
    shapes = [
        ellipse(px, py, 0.50, 0.15, 0.31, 0.10, 0.45),
        ellipse(px, py, 0.22, 0.06, 0.14, 0.05, -0.6) + 0.002,
        np.hypot(px - 0.80, py) - 0.06,
    ]
    tint = blend("#fff3cf", "#d97a1e", (r - 0.1) / 0.7)
    light = np.zeros((N, N))
    for d in shapes:
        glow = np.exp(-np.maximum(d, 0) ** 2 / 0.0035) * 0.6
        light = np.maximum(light, np.clip(coverage(d * BLOOM) + glow, 0, 1))
    core = np.exp(-(r / 0.11) ** 2)
    return tint * light[..., None] + rgb("#fffaf0") * core[..., None]


def rings():
    """Rings rippled 2k ways, from just outside the bloom out past the corners."""
    f = R * (1 + 0.045 * np.cos(2 * K * TH))
    start = 0.62 * BLOOM / 0.66
    phase = np.mod((f - start) / 0.135 + 0.5, 1) - 0.5
    width = 0.085 * np.clip(1.15 - 0.35 * (R - start), 0.55, 1)
    amount = np.exp(-(phase / width) ** 2)
    amount *= np.clip((R - (start - 0.04)) / 0.08, 0, 1)
    amount *= np.clip(1.05 - (R - 0.6) * 0.55, 0.25, 1)
    return blend("#ffd27a", "#b85d12", (R - 0.6) / 0.8) * (amount * 0.8)[..., None]


def save(arr, name):
    im = Image.fromarray((np.clip(arr, 0, 1) * 255).astype(np.uint8))
    im.resize((1024, 1024), Image.LANCZOS).save(OUT / name)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    art = rings() + bloom()
    save(blend("#24170b", "#050302", R / 1.3) + art, "AppIcon.png")
    # Dark: the same art on pure black, so it sits in iOS's dark icons.
    save(art, "AppIcon-Dark.png")
    # Tinted: iOS colors a grayscale image, so give it the art's brightness.
    lum = (art @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
    save(np.repeat(np.clip(lum * 1.1, 0, 1), 3, axis=2), "AppIcon-Tinted.png")
    print("wrote", OUT)


main()
