#!/usr/bin/env python3
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""
gen_world_models.py - genera mallas OBJ simples para el mundo vivo y las
convierte a MDL3 con los slots de textura procedurales del motor.

Modelos: casa, coche, avion, barco. Las personas usan trooper.mdl y las
furgonetas/ambulancias reutilizan br_ambulance.mdl.
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "models", "world")

# Slot de textura procedural (mw_texture.h)
TEX_HOUSE = 4   # WALL_A
TEX_CAR = 11    # MODEL
TEX_PLANE = 9   # SNOW
TEX_BOAT = 5    # WALL_B


def fmt(v):
    return ("%.4f" % v).rstrip("0").rstrip(".")


def box(verts, uvs, faces, x0, y0, z0, x1, y1, z1, uv=1.0):
    base = len(verts)
    pts = [
        (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1),
        (x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1),
    ]
    verts.extend(pts)
    quads = [
        (0, 1, 2, 3),  # bottom
        (4, 7, 6, 5),  # top
        (0, 4, 5, 1),  # front
        (1, 5, 6, 2),  # right
        (2, 6, 7, 3),  # back
        (3, 7, 4, 0),  # left
    ]
    for q in quads:
        uv0 = len(uvs)
        uvs.extend([(0.0, 0.0), (uv, 0.0), (uv, uv), (0.0, uv)])
        faces.append(tuple((base + q[i], uv0 + i) for i in range(4)))


def box_uv(verts, uvs, faces, x0, y0, z0, x1, y1, z1, uv=1.0):
    box(verts, uvs, faces, x0, y0, z0, x1, y1, z1, uv)


def pyramid(verts, uvs, faces, cx, y0, cz, sx, sz, h, uv=1.0):
    base = len(verts)
    verts.extend([
        (cx - sx, y0, cz - sz), (cx + sx, y0, cz - sz),
        (cx + sx, y0, cz + sz), (cx - sx, y0, cz + sz),
        (cx, y0 + h, cz),
    ])
    # caras laterales
    for a, b in ((0, 1), (1, 2), (2, 3), (3, 0)):
        uv0 = len(uvs)
        uvs.extend([(0.0, 0.0), (uv, 0.0), (uv * 0.5, uv)])
        faces.append(((base + a, uv0), (base + b, uv0 + 1), (base + 4, uv0 + 2)))
    # base
    uv0 = len(uvs)
    uvs.extend([(0.0, 0.0), (uv, 0.0), (uv, uv), (0.0, uv)])
    faces.append(((base + 0, uv0), (base + 3, uv0 + 1),
                  (base + 2, uv0 + 2), (base + 1, uv0 + 3)))


def write_obj(path, verts, uvs, faces):
    with open(path, "w", encoding="utf-8") as fh:
        fh.write("# generado por tools/gen_world_models.py\n")
        for v in verts:
            fh.write("v %s %s %s\n" % (fmt(v[0]), fmt(v[1]), fmt(v[2])))
        for t in uvs:
            fh.write("vt %s %s\n" % (fmt(t[0]), fmt(t[1])))
        for face in faces:
            fh.write("f " + " ".join("%d/%d" % (vi + 1, ti + 1) for vi, ti in face) + "\n")


def make_house():
    v, t, f = [], [], []
    box_uv(v, t, f, -4, 0, -3, 4, 5, 3)
    pyramid(v, t, f, 0, 5, 0, 4.4, 3.4, 2.2)
    return v, t, f


def make_car():
    v, t, f = [], [], []
    # Eje largo en Z: +Z es la direccion de avance en mw_model_pose.yaw.
    # (Antes estaba en X y el coche quedaba atravesado en la carretera.)
    box_uv(v, t, f, -1.0, 0.35, -2.0, 1.0, 1.25, 2.0)
    box_uv(v, t, f, -0.9, 1.25, -1.0, 0.9, 2.0, 1.0)
    return v, t, f


def make_plane():
    v, t, f = [], [], []
    box_uv(v, t, f, -0.55, 0.0, -3.2, 0.55, 1.1, 3.2)   # fuselaje
    box_uv(v, t, f, -4.2, 0.35, -0.7, 4.2, 0.55, 0.7)   # alas
    box_uv(v, t, f, -1.6, 0.45, -2.7, 1.6, 0.65, -2.0)  # cola
    box_uv(v, t, f, -0.15, 0.6, -3.0, 0.15, 2.0, -2.4)  # deriva
    return v, t, f


def make_boat():
    v, t, f = [], [], []
    box_uv(v, t, f, -1.6, 0.0, -3.6, 1.6, 1.0, 3.6)     # casco
    box_uv(v, t, f, -0.9, 1.0, -1.6, 0.9, 2.0, 1.0)     # cabina
    box_uv(v, t, f, -1.4, 1.0, 2.0, 1.4, 1.3, 3.2)      # proa
    return v, t, f


def main():
    os.makedirs(OUT, exist_ok=True)
    models = [
        ("house", make_house, TEX_HOUSE),
        ("car", make_car, TEX_CAR),
        ("plane", make_plane, TEX_PLANE),
        ("boat", make_boat, TEX_BOAT),
    ]
    py = sys.executable
    conv = os.path.join(ROOT, "tools", "mw_conv.py")
    for name, fn, tex in models:
        v, t, f = fn()
        obj = os.path.join(OUT, name + ".obj")
        mdl = os.path.join(OUT, name + ".mdl")
        write_obj(obj, v, t, f)
        print("+ %s -> %s (tex %d)" % (obj, mdl, tex))
        subprocess.run([py, conv, obj, "-o", mdl, "--tex", str(tex),
                        "--tex-size", "64", "--no-anim", "--fix-winding"],
                       check=True)

    print("OK: modelos del mundo vivo generados")


if __name__ == "__main__":
    main()
