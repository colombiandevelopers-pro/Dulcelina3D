#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""Genera assets/models/demo.obj: un robot low-poly de demostracion.

No forma parte del runtime: es solo contenido de ejemplo para probar el
pipeline OBJ -> MDL3 -> MOTOR3D.
"""

import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "models", "demo.obj")

BOXES = [
    # (centro x,y,z, tamano x,y,z, nombre)
    (0.0, 0.125, 0.05, 0.55, 0.25, 0.95, "pie_izq"),
    (0.0, 0.125, 0.05, 0.55, 0.25, 0.95, "pie_der"),
    (0.0, 1.55, 0.0, 1.15, 0.45, 0.75, "pelvis"),
    (0.0, 2.3, 0.0, 1.40, 1.05, 0.80, "torso"),
    (0.0, 3.15, 0.0, 0.80, 0.70, 0.80, "cabeza"),
    (0.0, 3.18, 0.42, 0.58, 0.18, 0.05, "visor"),
    (-1.00, 2.35, 0.0, 0.35, 1.00, 0.35, "brazo_izq"),
    (1.00, 2.35, 0.0, 0.35, 1.00, 0.35, "brazo_der"),
    (-0.38, 0.78, 0.0, 0.45, 1.10, 0.45, "pierna_izq"),
    (0.38, 0.78, 0.0, 0.45, 1.10, 0.45, "pierna_der"),
    (0.0, 3.62, 0.0, 0.08, 0.22, 0.08, "antena"),
]


def box(cx, cy, cz, sx, sy, sz):
    hx, hy, hz = sx * 0.5, sy * 0.5, sz * 0.5
    pts = [
        (cx - hx, cy - hy, cz - hz),
        (cx + hx, cy - hy, cz - hz),
        (cx + hx, cy + hy, cz - hz),
        (cx - hx, cy + hy, cz - hz),
        (cx - hx, cy - hy, cz + hz),
        (cx + hx, cy - hy, cz + hz),
        (cx + hx, cy + hy, cz + hz),
        (cx - hx, cy + hy, cz + hz),
    ]
    faces = [
        (1, 2, 3, 4), (5, 8, 7, 6), (1, 5, 6, 2),
        (2, 6, 7, 3), (3, 7, 8, 4), (4, 8, 5, 1),
    ]
    return pts, faces


def main():
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    lines = ["# demo robot low-poly para MOTOR3D", "o robot"]
    base = 0
    all_faces = []
    for k, (cx, cy, cz, sx, sy, sz, name) in enumerate(BOXES):
        pts, faces = box(cx, cy, cz, sx, sy, sz)
        # Los dos pies y las dos piernas comparten forma pero no posicion.
        if name == "pie_der":
            pts = [(x + 0.38, y, z) for (x, y, z) in pts]
        elif name == "pie_izq":
            pts = [(x - 0.38, y, z) for (x, y, z) in pts]
        for x, y, z in pts:
            lines.append("v %.4f %.4f %.4f" % (x, y, z))
        for f in faces:
            all_faces.append(tuple(base + i for i in f))
        base += len(pts)

    lines += ["vt 0.02 0.02", "vt 0.98 0.02", "vt 0.98 0.98", "vt 0.02 0.98"]
    for f in all_faces:
        lines.append("f %d/1 %d/2 %d/3 %d/4" % f)

    with open(OUT, "w", encoding="ascii", newline="\n") as fh:
        fh.write("\n".join(lines) + "\n")
    print("escrito", OUT)


if __name__ == "__main__":
    main()
