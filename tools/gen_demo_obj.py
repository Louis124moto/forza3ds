#!/usr/bin/env python3
"""Generates the demonstration body in models/demo/cars/demo-coupe/.
Original geometry, public domain (CC0). Run: python3 tools/gen_demo_obj.py"""
import math, os, sys

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "models", "demo", "cars", "demo-coupe")
os.makedirs(out, exist_ok=True)

verts = []
faces = []  # (material, [indices])

def vert(p):
    verts.append(p)
    return len(verts)

def sub(a, b): return (a[0]-b[0], a[1]-b[1], a[2]-b[2])
def cross(a, b): return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])
def dot(a, b): return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]

def face(mat, idx, centre=None, outward=None):
    """Adds a face wound counter-clockwise seen from outside: away from
    "centre" of a convex piece, or along the "outward" direction."""
    pts = [verts[i-1] for i in idx]
    n = (0.0, 0.0, 0.0)
    for k in range(1, len(pts)-1):
        c = cross(sub(pts[k], pts[0]), sub(pts[k+1], pts[0]))
        n = (n[0]+c[0], n[1]+c[1], n[2]+c[2])
    mid = tuple(sum(p[a] for p in pts)/len(pts) for a in range(3))
    ref = outward if outward else sub(mid, centre)
    if dot(n, ref) < 0:
        idx = idx[::-1]
    faces.append((mat, idx))

def lerp(a, b, t): return a + (b-a)*t

def piece(points):
    """Piecewise linear function through (z, value) points."""
    def f(z):
        if z <= points[0][0]: return points[0][1]
        for (z0, v0), (z1, v1) in zip(points, points[1:]):
            if z <= z1:
                return lerp(v0, v1, (z-z0)/(z1-z0))
        return points[-1][1]
    return f

# ---- lower body: a lofted shell, nose and tail rounded --------------------
top = piece([(-2.10, 0.70), (-1.55, 0.88), (-0.9, 0.90), (0.9, 0.90), (1.45, 0.80), (2.10, 0.58)])
half = lambda z: 0.90 - 0.20*(abs(z)/2.1)**3 - (0.05 if abs(z) > 1.95 else 0.0)
zs = [-2.10, -2.04, -1.85, -1.5, -1.1, -0.6, 0.0, 0.6, 1.1, 1.5, 1.85, 2.04, 2.10]

def ring(z):
    w, t = half(z), top(z)
    r = 0.12 if abs(z) < 2.0 else 0.06
    return [(-w*0.78, 0.0, z), (-w, 0.14, z), (-w, t-0.14, z), (-w*0.82, t, z),
            (w*0.82, t, z), (w, t-0.14, z), (w, 0.14, z), (w*0.78, 0.0, z)]

rings = [[vert(p) for p in ring(z)] for z in zs]
centre = (0.0, 0.45, 0.0)
for a, b in zip(rings, rings[1:]):
    for k in range(8):
        k2 = (k+1) % 8
        mat = "Carrosserie_peinture" if k != 0 else "Dessous_plastique"
        face(mat, [a[k], a[k2], b[k2], b[k]], centre=centre)
face("Pare-chocs_plastique", rings[0][::-1], outward=(0, 0, -1))
face("Pare-chocs_plastique", rings[-1], outward=(0, 0, 1))

# ---- glasshouse -------------------------------------------------------------
def cab(z, base, roof, wb, wr):
    return [(-wb, base, z), (-wr, roof-0.12, z), (-wr*0.80, roof, z), (wr*0.80, roof, z),
            (wr, roof-0.12, z), (wb, base, z)]

stations = [(-1.12, 0.89, 0.89, 0.80, 0.80), (-0.72, 0.90, 1.30, 0.80, 0.66),
            (0.22, 0.90, 1.30, 0.80, 0.66), (0.78, 0.89, 0.89, 0.80, 0.80)]
c = [[vert(p) for p in cab(z, bs, rf, wb, wr)] for z, bs, rf, wb, wr in stations]
ccentre = (0.0, 1.05, -0.15)
for s, (a, b) in enumerate(zip(c, c[1:])):
    for k in range(5):
        if s == 1:
            mat = "Vitre_laterale" if k in (0, 4) else "Carrosserie_toit"
        else:
            mat = "Vitre_pare-brise"
        face(mat, [a[k], a[k+1], b[k+1], b[k]], centre=ccentre)
face("Vitre_pare-brise", c[0][::-1], outward=(0, 0, -1))
face("Vitre_pare-brise", c[-1], outward=(0, 0, 1))

# ---- lamps, bumper strips, mirrors ----------------------------------------
def quad(mat, z, x0, x1, y0, y1, sign):
    q = [vert((x0, y0, z)), vert((x1, y0, z)), vert((x1, y1, z)), vert((x0, y1, z))]
    face(mat, q, outward=(0, 0, sign))

for sx in (-1, 1):
    xa, xb = sorted((sx*0.40, sx*0.78))
    quad("Phare_avant", 2.112, xa, xb, 0.40, 0.52, 1)
    quad("Feu_arriere", -2.112, xa, xb, 0.52, 0.62, -1)

def box(mat, x0, y0, z0, x1, y1, z1):
    p = [vert((x, y, z)) for y in (y0, y1) for z in (z0, z1) for x in (x0, x1)]
    cen = ((x0+x1)/2, (y0+y1)/2, (z0+z1)/2)
    for q in ([0, 1, 3, 2], [4, 5, 7, 6], [0, 1, 5, 4], [2, 3, 7, 6], [0, 2, 6, 4], [1, 3, 7, 5]):
        face(mat, [p[i] for i in q], centre=cen)

box("Pare-chocs_plastique", -0.70, 0.02, 2.10, 0.70, 0.22, 2.16)
box("Pare-chocs_plastique", -0.70, 0.02, -2.16, 0.70, 0.22, -2.10)
for sx in (-1, 1):
    box("Retroviseur_plastique", min(sx*0.84, sx*0.98), 0.98, 0.50, max(sx*0.84, sx*0.98), 1.06, 0.62)

# ---- write -----------------------------------------------------------------
mtl = """# Matériaux de la carrosserie de démonstration (CC0)
newmtl Carrosserie_peinture
Kd 0.8 0.1 0.1
newmtl Carrosserie_toit
Kd 0.8 0.1 0.1
newmtl Vitre_laterale
Kd 0.04 0.07 0.10
newmtl Vitre_pare-brise
Kd 0.05 0.09 0.12
newmtl Dessous_plastique
Kd 0.08 0.08 0.09
newmtl Pare-chocs_plastique
Kd 0.10 0.10 0.11
newmtl Retroviseur_plastique
Kd 0.10 0.10 0.11
newmtl Phare_avant
Kd 1.0 0.96 0.80
newmtl Feu_arriere
Kd 0.9 0.08 0.06
"""
with open(os.path.join(out, "model.mtl"), "w") as f:
    f.write(mtl)
with open(os.path.join(out, "model.obj"), "w") as f:
    f.write("# Coupé de démonstration pour Forza3DS - géométrie originale, domaine public (CC0)\n"
            "# Carrosserie seule : les roues sont ajoutées par le jeu.\nmtllib model.mtl\n")
    for v in verts:
        f.write("v %.4f %.4f %.4f\n" % v)
    cur = None
    for mat, idx in faces:
        if mat != cur:
            f.write("usemtl %s\n" % mat)
            cur = mat
        f.write("f %s\n" % " ".join(str(i) for i in idx))
with open(os.path.join(out, "vehicle.cfg"), "w") as f:
    f.write("""# Coupé de démonstration (CC0)
id demo-coupe
name Coupe demo
forward +z
up y
scale 1.0
# Roues : écart du centre, position (avant +, arrière -)
wheel_front 0.78 1.30
wheel_rear 0.78 -1.30
wheel_radius 0.31
wheel_width 0.22
""")
print("%d sommets, %d faces" % (len(verts), len(faces)))
