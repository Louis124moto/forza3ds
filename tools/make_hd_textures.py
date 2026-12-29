#!/usr/bin/env python3
"""Builds the high definition ground and facade textures of Forza3DS, one of
each per kind of region, ready for the GPU (tiled, with their mipmaps) so that
the game streams them from the RomFS straight into texture memory.

Source photos: https://github.com/Calinou/seamless-textures (CC0 1.0).

usage: make_hd_textures.py SOURCE_DIR OUT_DIR [PREVIEW.png]
 - OUT_DIR/ground<k>.tex    1024x1024 RGB565, 6 levels
 - OUT_DIR/walls<k>.tex     1024x256 RGB5A1 (alpha: windows lit at night), 4 levels
k = REGION_ALPS, COAST, COUNTRY, FOREST, METRO (region.h)."""
import sys

import numpy as np
from PIL import Image

N = 1024


def load(path, size=N, crop=1.0):
    im = Image.open(path).convert("RGB")
    if crop < 1.0:
        im = im.crop((0, 0, int(im.width * crop), int(im.height * crop)))
    return np.asarray(im.resize((size, size), Image.LANCZOS), dtype=np.float32) / 255.0


def blur(a, sigma):
    """Wrapping gaussian blur by FFT."""
    h, w = a.shape[:2]
    k2 = np.fft.fftfreq(h)[:, None] ** 2 + np.fft.fftfreq(w)[None, :] ** 2
    g = np.exp(-2.0 * (np.pi ** 2) * (sigma ** 2) * k2)
    if a.ndim == 2:
        return np.real(np.fft.ifft2(np.fft.fft2(a) * g)).astype(np.float32)
    return np.stack([blur(a[..., c], sigma) for c in range(a.shape[2])], axis=-1)


def noise(seed, sigma, h=N, w=N):
    rng = np.random.default_rng(seed)
    n = blur(rng.standard_normal((h, w)).astype(np.float32), sigma)
    n -= n.mean()
    return n / (n.std() + 1e-6)


def smooth(x, lo, hi):
    t = np.clip((x - lo) / (hi - lo), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def plate(img, sigma=80, chroma=0.55):
    """Large scale lighting removed, mean 0.5, detail sharpened."""
    d = 0.5 * img / np.maximum(blur(img, sigma), 0.02)
    d = np.clip(d + 0.35 * (d - blur(d, 1.2)), 0.0, 1.0)
    lum = d.mean(axis=2, keepdims=True)
    return lum + chroma * (d - lum)


def ground(src, kind):
    p = lambda n, c=1.0: plate(load(f"{src}/{n}_c.jpg", crop=c))
    soil = p("gravel02") * np.array([1.07, 0.98, 0.86], dtype=np.float32) * 0.88
    recipes = [  # base, second, patches, patch strength
        (p("grass03"), p("grass04"), p("rocks01") * 1.02, 0.55),          # alps: stony meadow
        (p("grass03") * [1.06, 1.02, 0.90], soil * 1.08, p("gravel01") * [1.10, 1.04, 0.90], 0.40),  # coast
        (p("grass04"), p("grass01"), soil, 1.10),                          # countryside
        (p("grass02"), p("grass04") * [0.94, 0.98, 0.90], soil * 0.9, 0.80),  # forest floor
        (p("grass04"), p("gravel01"), p("stone01"), 0.20),                 # town: worn lots
    ]
    base, second, patches, threshold = recipes[kind]
    mask = smooth(noise(5 + kind, 52.0), -0.4, 0.8)[..., None]
    g = base * (1 - mask) + second * mask
    bare = smooth(noise(19 + kind, 40.0), threshold, threshold + 0.4)[..., None]
    g = g * (1 - bare) + patches * bare
    g = g * (1.0 + 0.10 * noise(31 + kind, 90.0)[..., None])
    rgba = np.ones((N, N, 4), dtype=np.float32)
    rgba[..., :3] = np.clip(g, 0.0, 1.0)
    return rgba


def walls(src, kind):
    """The eight facade columns of textures.h at twice the built in size, with
    photographic grain: apartment, tower, house, shop, warehouse, roof, plain,
    planks. Image row 0 is the foot of the wall."""
    W, H, COL = 1024, 256, 128
    stone = [load(f"{src}/{n}_c.jpg", 256) for n in ("stone01", "stone02", "stone03")]
    wood = load(f"{src}/wood01_c.jpg", 256)

    def detail(img, strength):
        lum = img.mean(axis=2)
        lum = lum / np.maximum(blur(lum, 12), 0.02) - 1.0
        return np.tile(lum, (1, 1))[:H, :COL] * strength

    wall_stone = stone[(2, 1, 0, 1, 2)[kind]]
    wall_tint = [(0.96, 0.93, 0.88), (1.04, 1.02, 0.96), (1.02, 0.96, 0.86), (0.94, 0.92, 0.84),
                 (0.92, 0.94, 0.97)][kind]
    grain = detail(wall_stone, 0.55)
    planks = detail(np.rot90(wood).copy(), 0.9)
    rs = np.random.RandomState(100 + kind)
    rgb = np.zeros((H, W, 3), dtype=np.float32)
    lit = np.zeros((H, W), dtype=np.float32)
    y, x = np.mgrid[0:H, 0:COL]
    fy = y % 64
    speck = rs.random_sample((H, COL)).astype(np.float32) - 0.5
    for column in range(8):
        s = 0.80 + grain * 0.6 + speck * 0.05
        # streaks of rain under the sills and grime near the street
        s = s * (1.0 - 0.14 * np.clip(noise(column + 7, 3.0, H, COL), 0, 2) / 2 * (fy < 20))
        s = s * (0.86 + 0.14 * smooth(y, 0, 40))
        r, g, b = s * wall_tint[0], s * wall_tint[1], s * wall_tint[2]
        glass = np.zeros((H, COL), bool)
        frame = np.zeros((H, COL), bool)
        cell = np.zeros((H, COL), int)
        sill = np.zeros((H, COL), bool)
        if column == 0:  # apartments: windows with balcony slabs and railings
            fx = x % 42
            cell = x // 42
            glass = (fx >= 8) & (fx < 34) & (fy >= 18) & (fy < 50)
            frame = (fx >= 6) & (fx < 36) & (fy >= 14) & (fy < 54)
            sill = (fy < 8) | ((fy >= 20) & (fy < 22) & frame) | ((fx % 6 == 0) & (fy >= 8) & (fy < 22))
        elif column == 1:  # glass tower: curtain wall with mullions
            fx = x % 32
            cell = x // 32
            glass = (fx >= 2) & (fx < 30) & (fy >= 8) & (fy < 60)
            frame = np.ones((H, COL), bool)
            glass &= ~((fy >= 40) & (fy < 42))
        elif column == 2:  # house: cross windows, shutters, timber
            fx = x % 64
            cell = x // 64
            glass = (fx >= 16) & (fx < 48) & (fy >= 20) & (fy < 48) & (np.abs(fx - 32) > 1) & (np.abs(fy - 34) > 1)
            frame = (fx >= 13) & (fx < 51) & (fy >= 16) & (fy < 52)
        elif column == 3:  # shop: display windows and striped awning at street level
            fx = x % 64
            cell = x // 64
            street = y < 64
            glass = np.where(street, (fx >= 4) & (fx < 60) & (fy >= 4) & (fy < 44) & (np.abs(fx - 40) > 1),
                             (fx >= 14) & (fx < 50) & (fy >= 20) & (fy < 48))
            frame = np.where(street, fy < 48, (fx >= 12) & (fx < 52) & (fy >= 18) & (fy < 50))
        elif column == 4:  # warehouse: corrugated sheets, strip windows
            ridge = 0.09 * np.sin(x * 2 * np.pi / 12)
            r, g, b = s * 0.86 + ridge, s * 0.88 + ridge, s * 0.90 + ridge
            cell = x // 64
            glass = (y >= 92) & (y < 114) & (x % 64 >= 16) & (x % 64 < 48)
        elif column == 5:  # roof tiles
            row = y % 16
            off = np.where((y // 16) & 1, 8, 0)
            k = 0.60 + row * 0.028 + speck * 0.08 + grain * 0.4
            k = np.where((x + off) % 16 < 2, k * 0.72, k)
            r = g = b = k
        elif column == 6:  # plain rendered wall
            pass
        else:  # planks
            k = 0.84 + planks + speck * 0.06
            k = np.where(x % 20 < 2, k * 0.62, k)
            r, g, b = k, k, k
        r, g, b = np.array(r, np.float32), np.array(g, np.float32), np.array(b, np.float32)
        if column == 2:
            timber = (x % 64 < 4) | (fy < 4)
            r[timber], g[timber], b[timber] = 0.36, 0.24, 0.15
            shutter = (((x % 64 >= 5) & (x % 64 < 13)) | ((x % 64 >= 51) & (x % 64 < 59))) & (fy >= 18) & (fy < 50)
            colour = [(0.36, 0.44, 0.30), (0.20, 0.42, 0.62), (0.52, 0.30, 0.20), (0.34, 0.26, 0.18),
                      (0.40, 0.42, 0.46)][kind]
            louvre = np.where(fy % 4 < 2, 1.0, 0.75)
            for chan, v in zip((r, g, b), colour):
                chan[shutter] = (v * louvre)[shutter]
        if column == 3:
            awning = (y >= 48) & (y < 60)
            stripe = (x // 12) & 1
            colour = [(0.62, 0.14, 0.12), (0.12, 0.36, 0.62), (0.16, 0.45, 0.24), (0.55, 0.36, 0.14),
                      (0.80, 0.20, 0.16)][kind]
            for chan, v, white in zip((r, g, b), colour, (0.92, 0.90, 0.85)):
                chan[awning] = np.where(stripe == 1, white, v)[awning] * (0.75 + 0.025 * (y - 48))[awning]
        dark = frame & ~glass & (column != 3)
        k = np.where((fy % 64 >= 50) | (x % 4 == 0), 0.70, 0.60)
        if column != 1:
            r[dark] *= k[dark]
            g[dark] *= k[dark]
            b[dark] *= k[dark] * 1.03
        else:
            mullion = frame & ~glass
            r[mullion], g[mullion], b[mullion] = 0.55, 0.58, 0.62
        r[sill], g[sill], b[sill] = 0.62, 0.61, 0.58
        glass &= ~sill
        # panes: the sky mirrored, brighter at the top, curtains and reflections
        up = fy / 64.0
        cloudy = noise(column + 40 + kind, 9.0, H, COL)
        glow = np.clip(cloudy, 0, 2) * 0.06
        r[glass] = (0.12 + 0.20 * up + glow)[glass]
        g[glass] = (0.20 + 0.26 * up + glow)[glass]
        b[glass] = (0.29 + 0.36 * up + glow)[glass]
        band = glass & (((x + fy) % 46) < 6)
        r[band] += 0.12
        g[band] += 0.12
        b[band] += 0.10
        floors = y // 64
        lights = rs.random_sample((8, 16)) < 0.48
        lit_here = glass & lights[floors % 8, cell % 16]
        curtain = glass & lit_here & ((x % 16) < 5) & (column != 1)
        r[curtain] += 0.20
        g[curtain] += 0.14
        x0 = column * COL
        rgb[:, x0:x0 + COL] = np.stack([r, g, b], axis=-1)
        lit[:, x0:x0 + COL] = lit_here
    rgba = np.zeros((H, W, 4), dtype=np.float32)
    rgba[..., :3] = np.clip(rgb, 0.0, 1.0)
    rgba[..., 3] = lit
    return rgba


def morton_order():
    m = np.zeros((8, 8), dtype=int)
    for y in range(8):
        for x in range(8):
            m[y, x] = sum(((x >> i) & 1) << (2 * i) | ((y >> i) & 1) << (2 * i + 1) for i in range(3))
    return m


def encode(rgba, fmt):
    """As texture_encode(): 8x8 tiles in Z order, the row of v = 0 last."""
    h, w = rgba.shape[:2]
    q = lambda c, m: np.round(np.clip(rgba[..., c], 0, 1) * m).astype(np.uint16)
    if fmt == "565":
        v = (q(0, 31) << 11) | (q(1, 63) << 5) | q(2, 31)
    else:
        v = (q(0, 31) << 11) | (q(1, 31) << 6) | (q(2, 31) << 1) | (rgba[..., 3] >= 0.5)
    v = v[::-1]
    tiles = v.reshape(h // 8, 8, w // 8, 8).transpose(0, 2, 1, 3).reshape(-1, 64)
    out = np.zeros_like(tiles)
    out[:, morton_order().ravel()] = tiles
    return out.astype("<u2").tobytes()


def levels(rgba, n, fmt):
    data = b""
    for _ in range(n):
        data += encode(rgba, fmt)
        h, w = rgba.shape[:2]
        rgba = rgba.reshape(h // 2, 2, w // 2, 2, 4).mean((1, 3))
    return data


def main(src, out, preview=None):
    shots = []
    for kind in range(5):
        g = ground(src, kind)
        a = walls(src, kind)
        with open(f"{out}/ground{kind}.tex", "wb") as f:
            f.write(levels(g, 6, "565"))
        with open(f"{out}/walls{kind}.tex", "wb") as f:
            f.write(levels(a, 4, "5551"))
        shots.append((g, a))
        print("region", kind, "ground mean", g[..., :3].mean(axis=(0, 1)).round(3))
    if preview:
        sheet = np.zeros((256 * 5, 1280, 3), dtype=np.float32)
        for i, (g, a) in enumerate(shots):
            sheet[256 * i:256 * (i + 1), :256] = g[:512:2, :512:2, :3]
            sheet[256 * i:256 * (i + 1), 256:] = a[::-1, :, :3]
        Image.fromarray((sheet * 255).astype(np.uint8)).save(preview)


if __name__ == "__main__":
    main(*sys.argv[1:])
