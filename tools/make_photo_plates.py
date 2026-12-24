#!/usr/bin/env python3
"""Builds the photographic detail plates of Forza3DS from CC0 photos.

Source photos: https://github.com/Calinou/seamless-textures (CC0 1.0), files
grass03_c.jpg grass04_c.jpg gravel02_c.jpg rocks01_c.jpg. See docs/TEXTURES.md.

usage: make_photo_plates.py SOURCE_DIR OUT_DIR
 - OUT_DIR/tex_ground.bin      512x512 RGB565 little endian: grass and soil detail
   with the large-scale lighting flattened (mean about 0.5), tinted in game by the
   biome colour
 - OUT_DIR/tex_rockgrain.bin   512x512 8 bit multiplier (128 = x1) for the rock
Everything wraps, so the tiles join.
"""
import sys
import numpy as np
from PIL import Image

N = 512

def load(path):
    im = Image.open(path).convert("RGB").resize((N, N), Image.BOX)
    return np.asarray(im, dtype=np.float32) / 255.0

def blur(a, sigma):
    """Wrapping gaussian blur by FFT."""
    f = np.fft.fftfreq(N)
    k2 = (f[:, None] ** 2 + f[None, :] ** 2)
    g = np.exp(-2.0 * (np.pi ** 2) * (sigma ** 2) * k2)
    if a.ndim == 2:
        return np.real(np.fft.ifft2(np.fft.fft2(a) * g))
    return np.stack([blur(a[..., c], sigma) for c in range(a.shape[2])], axis=-1)

def noise(seed, sigma):
    rng = np.random.default_rng(seed)
    n = blur(rng.standard_normal((N, N)).astype(np.float32), sigma)
    n -= n.mean()
    return n / (n.std() + 1e-6)

def plate(img, sigma, chroma=0.5):
    """Flatten the lighting: divide by the blurred image, mean 0.5."""
    d = 0.5 * img / np.maximum(blur(img, sigma), 0.02)
    d = np.clip(d, 0.0, 1.0)
    lum = d.mean(axis=2, keepdims=True)
    return lum + chroma * (d - lum)

def smooth(x, lo, hi):
    t = np.clip((x - lo) / (hi - lo), 0.0, 1.0)
    return t * t * (3 - 2 * t)

def main(src, out):
    lush = plate(load(f"{src}/grass04_c.jpg"), 40)
    dry = plate(load(f"{src}/grass03_c.jpg"), 40)
    soil = plate(load(f"{src}/gravel02_c.jpg"), 40) * np.array([1.07, 0.98, 0.86], dtype=np.float32) * 0.86
    mask = smooth(noise(5, 26.0), -0.4, 0.8)[..., None]
    g = lush * (1 - mask) + dry * mask
    bare = smooth(noise(9, 20.0), 1.0, 1.4)[..., None]
    g = g * (1 - bare) + soil * bare
    macro = 1.0 + 0.10 * noise(13, 45.0)[..., None]
    g = np.clip(g * macro, 0.0, 1.0)
    # RGB565 little endian
    r = np.round(g[..., 0] * 31).astype(np.uint16)
    gg = np.round(g[..., 1] * 63).astype(np.uint16)
    b = np.round(g[..., 2] * 31).astype(np.uint16)
    packed = (r << 11) | (gg << 5) | b
    packed.astype("<u2").tofile(f"{out}/tex_ground.bin")
    rock = load(f"{src}/rocks01_c.jpg").mean(axis=2)
    d = 0.5 * rock / np.maximum(blur(rock, 30), 0.02)
    m = np.clip((0.55 + 0.9 * d) * 128.0, 40.0, 255.0)
    m.astype(np.uint8).tofile(f"{out}/tex_rockgrain.bin")
    print("ground mean", g.mean(axis=(0, 1)), "rock mean", m.mean() / 128)

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
