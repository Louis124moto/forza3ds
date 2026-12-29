#!/usr/bin/env python3
"""Builds romfs/trees.f3a: the tree models (detailed and simplified) and their
texture atlas (leaf clusters, bark, and a picture of every tree for the far
level). Everything is generated here: no third party asset. Deterministic.

Models are in units of the tree: x, z in crown widths, y in heights.
Image row 0 of the atlas is v = 0, so pictures stand with their foot at row 0."""
import math
import os
import random
import struct
import sys

import numpy as np

W, H = 1024, 512
CELL = 128
PICT_W, PICT_H = 102, 256
KINDS = 10  # the leaf cells of textures.h 0..8, then the bare winter broadleaf
PINE, CEDAR, SAKURA, MAPLE, BAMBOO, PALM, BUSH, SNOWPINE, OAK, BARE = range(10)
BARK, PALMBARK, STEM, TWIGS = 9, 10, 11, 12
# nominal width and height in metres, as tree_of() in sectormesh.c
SIZE = [(5.2, 9.5), (5.6, 14.0), (6.4, 7.0), (6.8, 8.0), (4.4, 10.5), (6.0, 8.0), (2.2, 1.5), (5.2, 9.5),
        (7.4, 9.6), (7.0, 8.8)]

atlas = np.zeros((H, W, 4), dtype=np.uint8)


def cell_origin(c):
    return (c % 4) * CELL, (c // 4) * CELL


# ---------------------------------------------------------------- textures --

def disc(img, cx, cy, rx, ry, angle, colour, alpha, rng):
    """A leaf: an ellipse with a midrib and dissolve noise in the alpha."""
    r = int(max(rx, ry)) + 1
    ca, sa = math.cos(angle), math.sin(angle)
    for y in range(max(0, int(cy) - r), min(img.shape[0], int(cy) + r + 1)):
        for x in range(max(0, int(cx) - r), min(img.shape[1], int(cx) + r + 1)):
            dx, dy = x - cx, y - cy
            u, v = dx * ca + dy * sa, -dx * sa + dy * ca
            if (u / rx) ** 2 + (v / ry) ** 2 <= 1.0:
                k = 1.0 + 0.18 * (v / ry) - (0.16 if abs(v) < 0.6 else 0.0) + rng.uniform(-0.05, 0.05)
                img[y, x, :3] = np.clip(np.array(colour) * k, 0, 255)
                img[y, x, 3] = alpha


def cluster(c, base, shape, count, rng):
    """A bunch of leaves or needles filling a cell, thinner towards its edge."""
    img = np.zeros((CELL, CELL, 4), dtype=np.uint8)
    img[..., :3] = np.array(base) * 0.8
    for i in range(count):
        a, d = rng.uniform(0, 2 * math.pi), math.sqrt(rng.random()) * 56
        cx, cy = 64 + math.cos(a) * d, 64 + math.sin(a) * d
        shade = rng.uniform(0.72, 1.22) * (0.85 + 0.3 * cy / CELL)
        col = [v * shade for v in base]
        alpha = rng.randint(150, 255)
        if shape == "needle":
            disc(img, cx, cy, rng.uniform(8, 13), 1.5, a + rng.uniform(-0.5, 0.5), col, alpha, rng)
        elif shape == "blade":
            disc(img, cx, cy, rng.uniform(10, 17), 2.6, rng.uniform(-1.3, -0.2), col, alpha, rng)
        elif shape == "petal":
            disc(img, cx, cy, rng.uniform(4, 6), rng.uniform(3, 5), a, col, alpha, rng)
        else:
            disc(img, cx, cy, rng.uniform(6, 9), rng.uniform(3.5, 5), rng.uniform(0, math.pi), col, alpha, rng)
    put(c, img)


def put(c, img):
    x, y = cell_origin(c)
    atlas[y:y + CELL, x:x + CELL] = img


def frond(rng):
    """A palm leaf along u: a midrib and leaflets."""
    img = np.zeros((CELL, CELL, 4), dtype=np.uint8)
    img[..., :3] = (58, 110, 38)
    for i in range(34):
        u = 4 + i * 3.5
        length = 56 * math.sin(math.pi * (0.12 + 0.82 * i / 34))
        for side in (-1, 1):
            a = side * 1.05
            col = [v * rng.uniform(0.85, 1.15) for v in (72, 132, 44)]
            disc(img, u + math.cos(a) * length * 0.5, 64 + math.sin(a) * length * 0.5, length * 0.52, 2.6, a, col,
                 rng.randint(170, 255), rng)
    img[62:66, 2:124] = (120, 130, 60, 255)
    put(PALM, img)


def bark(c, base, rings, rng):
    img = np.zeros((CELL, CELL, 4), dtype=np.uint8)
    columns = [rng.uniform(0.7, 1.2) for _ in range(CELL // 4)]
    for y in range(CELL):
        for x in range(CELL):
            k = columns[((x + (y // 17) * 3) // 4) % len(columns)] * rng.uniform(0.9, 1.1)
            if rings and y % rings < 2:
                k *= 0.6
            img[y, x, :3] = np.clip(np.array(base) * k, 0, 255)
            img[y, x, 3] = rng.randint(150, 255)
    put(c, img)


def twigs(rng):
    img = np.zeros((CELL, CELL, 4), dtype=np.uint8)
    img[..., :3] = (92, 72, 58)

    def branch(x, y, a, length, width, depth):
        ex, ey = x + math.cos(a) * length, y + math.sin(a) * length
        disc(img, (x + ex) / 2, (y + ey) / 2, length / 2 + 1, width, a, (104, 82, 64), rng.randint(180, 255), rng)
        if depth:
            for turn in (-0.6, 0.5):
                branch(ex, ey, a + turn + rng.uniform(-0.3, 0.3), length * 0.72, max(width * 0.65, 0.8), depth - 1)

    for start in (-0.7, 0.0, 0.7):
        branch(64, 16, math.pi / 2 + start, 32, 2.6, 3)
    put(TWIGS, img)


def paint():
    rng = random.Random(1207)
    cluster(PINE, (46, 98, 58), "needle", 420, rng)
    cluster(CEDAR, (38, 82, 52), "needle", 460, rng)
    cluster(SAKURA, (238, 166, 190), "petal", 430, rng)
    cluster(MAPLE, (104, 148, 44), "leaf", 300, rng)
    cluster(BAMBOO, (122, 170, 60), "blade", 170, rng)
    frond(rng)
    cluster(BUSH, (70, 122, 46), "leaf", 330, rng)
    cluster(SNOWPINE, (58, 100, 76), "needle", 420, rng)
    x, y = cell_origin(SNOWPINE)
    snow = atlas[y + 64:y + CELL, x:x + CELL]
    white = (np.random.RandomState(5).random_sample(snow.shape[:2]) < 0.55) & (snow[..., 3] > 0)
    snow[white, :3] = (232, 238, 246)
    cluster(OAK, (66, 120, 40), "leaf", 320, rng)
    bark(BARK, (108, 82, 60), 0, rng)
    bark(PALMBARK, (138, 112, 76), 11, rng)
    bark(STEM, (146, 168, 72), 31, rng)
    twigs(rng)


# ------------------------------------------------------------------ models --

def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def mul(a, k):
    return (a[0] * k, a[1] * k, a[2] * k)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    n = math.sqrt(a[0] ** 2 + a[1] ** 2 + a[2] ** 2) or 1.0
    return (a[0] / n, a[1] / n, a[2] / n)


def uv(c, a, b):
    x, y = cell_origin(c)
    return ((x + 2 + a * (CELL - 4)) / W, (y + 2 + b * (CELL - 4)) / H)


class Mesh:
    """Triangles in metres: (position, uv, normal, shade)."""

    def __init__(self):
        self.tris = []

    def quad(self, p, t, n, s):
        for i in (0, 1, 2, 0, 2, 3):
            self.tris.append((p[i], t[i], n[i], s[i]))

    def card(self, centre, right, up, c, normal, shade):
        p = [add(centre, add(mul(right, -0.5), mul(up, -0.5))), add(centre, add(mul(right, 0.5), mul(up, -0.5))),
             add(centre, add(mul(right, 0.5), mul(up, 0.5))), add(centre, add(mul(right, -0.5), mul(up, 0.5)))]
        t = [uv(c, 0, 0), uv(c, 1, 0), uv(c, 1, 1), uv(c, 0, 1)]
        self.quad(p, t, [normal] * 4, [shade * 0.86, shade * 0.86, shade, shade])

    def limb(self, a, b, r0, r1, sides, c, shade=1.0):
        d = norm(sub(b, a))
        u = norm(cross(d, (0, 1, 0) if abs(d[1]) < 0.9 else (1, 0, 0)))
        v = cross(d, u)
        for i in range(sides):
            n = []
            for k in (i, i + 1):
                ang = 2 * math.pi * k / sides
                n.append(add(mul(u, math.cos(ang)), mul(v, math.sin(ang))))
            p = [add(a, mul(n[0], r0)), add(a, mul(n[1], r0)), add(b, mul(n[1], r1)), add(b, mul(n[0], r1))]
            t = [uv(c, i / sides, 0), uv(c, (i + 1) / sides, 0), uv(c, (i + 1) / sides, 1), uv(c, i / sides, 1)]
            self.quad(p, t, [n[0], n[1], n[1], n[0]], [shade * 0.75, shade * 0.75, shade, shade])


def crown(m, rng, cell, centre, rx, ry, count, size, near):
    """Leaf cards spread over and inside an ellipsoid."""
    for i in range(count):
        # spread evenly on a sphere, then pull some inwards
        y = 1 - 2 * (i + 0.5) / count
        ring = math.sqrt(1 - y * y)
        a = i * 2.39996 + rng.uniform(-0.3, 0.3)
        depth = rng.uniform(0.62, 1.0) if i % 4 else rng.uniform(0.2, 0.55)
        out = (math.cos(a) * ring, y, math.sin(a) * ring)
        p = (centre[0] + out[0] * rx * depth, centre[1] + out[1] * ry * depth, centre[2] + out[2] * rx * depth)
        n = norm((out[0], out[1] * 0.6 + 0.55, out[2]))
        right = norm((-math.sin(a) + rng.uniform(-0.3, 0.3), rng.uniform(-0.25, 0.25), math.cos(a)))
        up = norm(cross(right, norm((out[0] + rng.uniform(-0.3, 0.3), rng.uniform(-0.4, 0.4), out[2] + 0.01))))
        if up[1] < 0:
            up = mul(up, -1)
        s = size * rng.uniform(0.85, 1.2)
        shade = (0.62 + 0.38 * depth) * (0.86 + 0.14 * y)
        m.card(p, mul(right, s), mul(up, s), cell, n, shade)


def broadleaf(kind, near, rng):
    m = Mesh()
    w, h = SIZE[kind]
    top = h * 0.46
    m.limb((0, -0.2, 0), (0, top, 0), w * 0.055, w * 0.034, 8 if near else 4, BARK)
    for k in range(5 if near else 0):
        a = k * 1.2566 + rng.uniform(-0.3, 0.3)
        m.limb((0, h * (0.32 + 0.03 * k), 0), (math.cos(a) * w * 0.3, h * rng.uniform(0.58, 0.72),
                                               math.sin(a) * w * 0.3), w * 0.022, w * 0.008, 4, BARK)
    centre = (0, h * 0.68, 0)
    if near:
        crown(m, rng, kind, centre, w * 0.46, h * 0.30, 86, w * 0.27, True)
    else:
        crown(m, rng, kind, centre, w * 0.38, h * 0.24, 17, w * 0.47, False)
    return m


def conifer(kind, near, rng):
    m = Mesh()
    w, h = SIZE[kind]
    m.limb((0, -0.2, 0), (0, h * 0.95, 0), w * 0.055, w * 0.006, 7 if near else 4, BARK)
    tiers, around = (11 if kind == CEDAR else 9, 8) if near else (5, 4)
    for t in range(tiers):
        f = t / tiers
        y = h * (0.16 + 0.76 * f)
        reach = w * 0.52 * (1.0 - 0.8 * f) * (0.85 if kind == CEDAR else 1.0)
        count = max(4, around - (t * 3 // tiers))
        for k in range(count):
            a = 2 * math.pi * (k + 0.5 * (t & 1)) / count + rng.uniform(-0.2, 0.2)
            out = (math.cos(a), 0, math.sin(a))
            side = (-math.sin(a), 0, math.cos(a))
            droop = rng.uniform(0.25, 0.45)
            along = norm((out[0], -droop, out[2]))
            centre = add((0, y + h * 0.035, 0), mul(along, reach * 0.55))
            width = reach * (1.25 if near else 2.0)
            m.card(centre, mul(side, width), mul(mul(along, -1), reach * 1.15), kind,
                   norm((out[0], 0.9, out[2])), 0.68 + 0.32 * f)
    for a in (0.0, 1.5708):
        m.card((0, h * 0.93, 0), (math.cos(a) * w * 0.2, 0, math.sin(a) * w * 0.2), (0, h * 0.16, 0), kind,
               (0, 1, 0), 1.0)
    return m


def palm(near, rng):
    m = Mesh()
    w, h = SIZE[PALM]
    bend = [(0, -0.2, 0), (w * 0.03, h * 0.3, 0), (w * 0.09, h * 0.58, 0), (w * 0.14, h * 0.84, 0)]
    for i in range(3):
        m.limb(bend[i], bend[i + 1], w * (0.055 - 0.008 * i), w * (0.047 - 0.008 * i), 8 if near else 4,
               PALMBARK)
    fronds, parts = (11, 4) if near else (7, 1)
    tip = bend[-1]
    for k in range(fronds):
        a = 2 * math.pi * k / fronds + rng.uniform(-0.2, 0.2)
        lift = rng.uniform(0.15, 0.55)
        out, side = (math.cos(a), 0, math.sin(a)), (-math.sin(a), 0, math.cos(a))
        length, wide = w * 0.56, w * 0.20

        def at(s):
            return (tip[0] + out[0] * length * s, tip[1] + h * 0.22 * (lift * s * 2 - s * s * 1.1),
                    tip[2] + out[2] * length * s)

        for j in range(parts):
            s0, s1 = j / parts, (j + 1) / parts
            p = [add(at(s0), mul(side, -wide / 2)), add(at(s1), mul(side, -wide / 2)),
                 add(at(s1), mul(side, wide / 2)), add(at(s0), mul(side, wide / 2))]
            t = [uv(PALM, s0, 0.04), uv(PALM, s1, 0.04), uv(PALM, s1, 0.96), uv(PALM, s0, 0.96)]
            n = norm((out[0] * 0.4, 1, out[2] * 0.4))
            m.quad(p, t, [n] * 4, [0.8, 1.0, 1.0, 0.8])
    return m


def bamboo(near, rng):
    m = Mesh()
    w, h = SIZE[BAMBOO]
    for k in range(7):
        a = k * 2.39996
        d = w * 0.30 * math.sqrt((k + 0.5) / 7)
        x, z, stem = math.cos(a) * d, math.sin(a) * d, h * rng.uniform(0.72, 0.98)
        lean = (x * 0.5, stem, z * 0.5)
        if near or k < 3:
            m.limb((x, -0.2, z), add((x, 0, z), lean), w * 0.018, w * 0.010, 5 if near else 3, STEM)
        for j in range(9 if near else 2):
            f = rng.uniform(0.45, 1.02)
            c = (x + lean[0] * f + rng.uniform(-0.5, 0.5), stem * f, z + lean[2] * f + rng.uniform(-0.5, 0.5))
            b = rng.uniform(0, 3.14)
            s = w * (0.22 if near else 0.44)
            m.card(c, (math.cos(b) * s, 0, math.sin(b) * s), (0, s, 0), BAMBOO, (0, 1, 0),
                   0.7 + 0.3 * min(f, 1.0))
    return m


def bush(near, rng):
    m = Mesh()
    w, h = SIZE[BUSH]
    crown(m, rng, BUSH, (0, h * (0.45 if near else 0.55), 0), w * 0.40, h * (0.42 if near else 0.3),
          30 if near else 7, w * (0.42 if near else 0.56), near)
    return m


def bare(near, rng):
    m = Mesh()
    w, h = SIZE[BARE]

    def grow(base, direction, length, radius, depth):
        end = add(base, mul(direction, length))
        m.limb(base, end, radius, radius * 0.62, 6 if depth > 1 and near else 3, BARK)
        if not depth:
            if near:
                for b in (0.0, 1.5708):
                    s = length * 1.5
                    m.card(add(end, mul(direction, s * 0.3)), (math.cos(b) * s, 0, math.sin(b) * s), (0, s, 0),
                           TWIGS, (0, 1, 0), 0.9)
            return
        for k in range(3):
            a = k * 2.0944 + rng.uniform(-0.5, 0.5) + depth
            d = norm((direction[0] + math.cos(a) * 0.75, direction[1] + rng.uniform(-0.1, 0.35),
                      direction[2] + math.sin(a) * 0.75))
            grow(end, d, length * 0.74, radius * 0.6, depth - 1)

    m.limb((0, -0.2, 0), (0, h * 0.34, 0), w * 0.055, w * 0.04, 8 if near else 4, BARK)
    grow((0, h * 0.34, 0), (0, 1, 0), h * 0.22, w * 0.038, 2 if near else 1)
    if not near:
        for b in (0.0, 1.5708):
            m.card((0, h * 0.72, 0), (math.cos(b) * w * 0.7, 0, math.sin(b) * w * 0.7), (0, h * 0.5, 0), TWIGS,
                   (0, 1, 0), 0.9)
    return m


def model(kind, near):
    rng = random.Random(kind * 31 + 7)
    if kind in (PINE, CEDAR, SNOWPINE):
        return conifer(kind, near, rng)
    if kind in (OAK, MAPLE, SAKURA):
        return broadleaf(kind, near, rng)
    if kind == PALM:
        return palm(near, rng)
    if kind == BAMBOO:
        return bamboo(near, rng)
    if kind == BUSH:
        return bush(near, rng)
    return bare(near, rng)


# ------------------------------------------------------- pictures (far) --

def picture(kind, mesh):
    """Orthographic view of the detailed model along z, lit from above left."""
    w, h = SIZE[kind]
    big_w, big_h = PICT_W * 2, PICT_H * 2
    colour = np.zeros((big_h, big_w, 4), dtype=np.float32)
    depth = np.full((big_h, big_w), -1e9, dtype=np.float32)
    light = norm((-0.4, 0.8, 0.45))
    tex = atlas.astype(np.float32)
    for i in range(0, len(mesh.tris), 3):
        t = mesh.tris[i:i + 3]
        xs = np.array([(p[0][0] / (w * 1.1) + 0.5) * big_w for p in t])
        ys = np.array([p[0][1] / (h * 1.02) * big_h for p in t])
        x0, x1 = max(int(xs.min()), 0), min(int(xs.max()) + 1, big_w - 1)
        y0, y1 = max(int(ys.min()), 0), min(int(ys.max()) + 1, big_h - 1)
        area = (xs[1] - xs[0]) * (ys[2] - ys[0]) - (xs[2] - xs[0]) * (ys[1] - ys[0])
        if x1 < x0 or y1 < y0 or abs(area) < 1e-6:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        b1 = ((gx - xs[0]) * (ys[2] - ys[0]) - (xs[2] - xs[0]) * (gy - ys[0])) / area
        b2 = ((xs[1] - xs[0]) * (gy - ys[0]) - (gx - xs[0]) * (ys[1] - ys[0])) / area
        b0 = 1 - b1 - b2
        inside = (b0 >= -1e-4) & (b1 >= -1e-4) & (b2 >= -1e-4)
        if not inside.any():
            continue
        z = b0 * t[0][0][2] + b1 * t[1][0][2] + b2 * t[2][0][2]
        u = b0 * t[0][1][0] + b1 * t[1][1][0] + b2 * t[2][1][0]
        v = b0 * t[0][1][1] + b1 * t[1][1][1] + b2 * t[2][1][1]
        sample = tex[np.clip((v * H).astype(int), 0, H - 1), np.clip((u * W).astype(int), 0, W - 1)]
        lit = 0.62 + 0.55 * max(0.0, sum(t[0][2][k] * light[k] for k in range(3)))
        shade = (b0 * t[0][3] + b1 * t[1][3] + b2 * t[2][3]) * lit
        win = inside & (sample[..., 3] > 112) & (z > depth[y0:y1 + 1, x0:x1 + 1])
        sub_colour = colour[y0:y1 + 1, x0:x1 + 1]
        sub_colour[win, :3] = np.clip(sample[..., :3] * shade[..., None], 0, 255)[win]
        sub_colour[win, 3] = 255
        depth[y0:y1 + 1, x0:x1 + 1][win] = z[win]
    # half size, coverage weighted
    a = colour[..., 3:4] / 255
    pre = (colour[..., :3] * a).reshape(PICT_H, 2, PICT_W, 2, 3).sum((1, 3))
    cover = a.reshape(PICT_H, 2, PICT_W, 2, 1).sum((1, 3))
    out = np.zeros((PICT_H, PICT_W, 4), dtype=np.uint8)
    mean = pre.sum((0, 1)) / max(cover.sum(), 1)
    out[..., :3] = np.where(cover > 0, pre / np.maximum(cover, 1e-6), mean)
    rs = np.random.RandomState(kind + 40)
    out[..., 3] = np.where(cover[..., 0] >= 2, rs.randint(150, 256, (PICT_H, PICT_W)), 0)
    x, y = 512 + (kind % 5) * PICT_W, (kind // 5) * PICT_H
    atlas[y:y + PICT_H, x:x + PICT_W] = out


def vertices(kind, mesh):
    w, h = SIZE[kind]
    data = bytearray()
    for pos, t, n, s in mesh.tris:
        n = norm(n)
        c = max(0, min(255, int(round(s * 255))))
        data += struct.pack("<fffhhbbbbBBBB", pos[0] / w, pos[1] / h, pos[2] / w, int(round(t[0] * 512)),
                            int(round(t[1] * 512)), int(n[0] * 127), int(n[1] * 127), int(n[2] * 127), 127,
                            c, c, c, 255)
    return bytes(data)


def main(out):
    paint()
    blobs, table, total = [], [], 0
    for kind in range(KINDS):
        near = model(kind, True)
        picture(kind, near)
        for mesh in (near, model(kind, False)):
            blob = vertices(kind, mesh)
            count = len(blob) // 24
            table.append((total, count))
            total += count
            blobs.append(blob)
    with open(out, "wb") as f:
        f.write(struct.pack("<4sIIIII", b"F3TR", 1, W, H, KINDS, total))
        for start, count in table:
            f.write(struct.pack("<II", start, count))
        for blob in blobs:
            f.write(blob)
        f.write(atlas.tobytes())
    print("models:", [c for _, c in table], "vertices", total, "bytes", os.path.getsize(out))
    if len(sys.argv) > 2:
        from PIL import Image
        Image.fromarray(atlas[::-1].copy(), "RGBA").save(sys.argv[2])


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "romfs/trees.f3a")
