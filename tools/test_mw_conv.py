#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""Pruebas del conversor mw_conv.py con modelos sinteticos.

Genera un ejemplo minimo de cada formato soportado (OBJ, glTF, GLB, MD2, MD3
e IQM), ejecuta el conversor y valida la cabecera y los datos MDL3.

Uso: python tools/test_mw_conv.py
"""

import base64
import json
import math
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONV = os.path.join(ROOT, "tools", "mw_conv.py")

MAGIC = 0x334C444D
VERSION = 1
HEADER_SIZE = 56
TRI_SIZE = 20
FRAME_SIZE = 16
VERT_SIZE = 8

_fails = 0


def check(cond, msg):
    global _fails
    if not cond:
        _fails += 1
        print("  [FALLO] %s" % msg)
    else:
        print("  ok: %s" % msg)


def run_conv(inp, out, *extra):
    cmd = [sys.executable, CONV, inp, "-o", out] + list(extra)
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError("mw_conv fallo:\n%s\n%s" % (proc.stdout, proc.stderr))
    return proc


def read_mdl(path):
    with open(path, "rb") as f:
        data = f.read()
    check(len(data) >= HEADER_SIZE, "tamano de cabecera")
    magic, version, flags, nv, nt, nf, nb, tex = struct.unpack_from(
        "<IHHHHHHB", data, 0)
    scale = struct.unpack_from("<3i", data, 20)
    origin = struct.unpack_from("<3i", data, 32)
    off_tris, off_frames, off_verts = struct.unpack_from("<3I", data, 44)

    check(magic == MAGIC, "magic MDL3")
    check(version == VERSION, "version")
    check(nv > 0 and nt > 0 and nf > 0, "conteos")
    check(off_tris % 4 == 0 and off_frames % 4 == 0 and off_verts % 4 == 0,
          "offsets alineados a 4")
    check(off_tris == HEADER_SIZE, "off_tris tras cabecera")
    check(off_frames == off_tris + nt * TRI_SIZE, "off_frames")
    check(off_verts == off_frames + nf * FRAME_SIZE, "off_verts")
    check(off_verts + nf * nv * VERT_SIZE <= len(data), "tamano total")

    tris = []
    for i in range(nt):
        vals = struct.unpack_from("<HHHBBhhhhhh", data, off_tris + i * TRI_SIZE)
        tris.append(vals)

    frames = []
    for f in range(nf):
        fr = struct.unpack_from("<hhh hhh I", data, off_frames + f * FRAME_SIZE)
        frames.append(fr)

    verts = []
    for f in range(nf):
        fr = []
        for i in range(nv):
            fr.append(struct.unpack_from(
                "<hhhBB", data, off_verts + (f * nv + i) * VERT_SIZE))
        verts.append(fr)

    return {
        "data": data, "flags": flags, "nv": nv, "nt": nt, "nf": nf,
        "nb": nb, "tex": tex, "scale": scale, "origin": origin,
        "tris": tris, "frames": frames, "verts": verts,
    }


def world_pos(m, f, vi):
    x, y, z, _l, _b = m["verts"][f][vi]
    return ((m["origin"][0] + x * m["scale"][0]) / 65536.0,
            (m["origin"][1] + y * m["scale"][1]) / 65536.0,
            (m["origin"][2] + z * m["scale"][2]) / 65536.0)


def near(a, b, eps=1e-3):
    return abs(a - b) <= eps


# ---------------------------------------------------------------------------
# OBJ
# ---------------------------------------------------------------------------
def test_obj(tmp):
    path = os.path.join(tmp, "cube.obj")
    out = os.path.join(tmp, "cube.mdl")
    lines = ["v -1 -1 -1", "v 1 -1 -1", "v 1 1 -1", "v -1 1 -1",
             "v -1 -1 1", "v 1 -1 1", "v 1 1 1", "v -1 1 1",
             "vt 0 0", "vt 1 0", "vt 1 1", "vt 0 1"]
    quads = [(1, 4, 3, 2), (5, 6, 7, 8), (1, 2, 6, 5),
             (2, 3, 7, 6), (3, 4, 8, 7), (4, 1, 5, 8)]
    for q in quads:
        lines.append("f %d/1 %d/2 %d/3 %d/4" % q)
    with open(path, "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")

    run_conv(path, out, "--scale", "1", "--tex", "11")
    m = read_mdl(out)
    print("[OBJ]")
    check(m["nv"] == 8, "8 vertices")
    check(m["nt"] == 12, "12 triangulos")
    check(m["nf"] == 1, "modelo estatico")
    check(m["nb"] == 0, "sin huesos")
    check(m["tex"] == 11, "textura")
    # UV 0..1 * 64 texeles * 16 = 0..1024
    us = [t[5] for t in m["tris"]] + [t[6] for t in m["tris"]] + \
         [t[7] for t in m["tris"]]
    vs = [t[8] for t in m["tris"]] + [t[9] for t in m["tris"]] + \
         [t[10] for t in m["tris"]]
    check(min(us) == 0 and max(us) == 1024, "UV U en 1/16")
    check(min(vs) == 0 and max(vs) == 1024, "UV V en 1/16")
    mn = [min(world_pos(m, 0, i)[a] for i in range(m["nv"])) for a in range(3)]
    mx = [max(world_pos(m, 0, i)[a] for i in range(m["nv"])) for a in range(3)]
    check(all(near(mn[a], -1.0) and near(mx[a], 1.0) for a in range(3)),
          "AABB del cubo")


# ---------------------------------------------------------------------------
# glTF helpers
# ---------------------------------------------------------------------------
def _pad4(b):
    return b + b"\0" * ((4 - len(b) % 4) % 4)


def _make_gltf(animated=False, glb=False):
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    uvs = [(0.0, 0.0), (1.0, 0.0), (0.0, 1.0)]
    idx = [0, 1, 2]

    pos_bin = b"".join(struct.pack("<3f", *p) for p in positions)
    uv_bin = b"".join(struct.pack("<2f", *p) for p in uvs)
    idx_bin = _pad4(b"".join(struct.pack("<H", i) for i in idx))

    blob = pos_bin + uv_bin + idx_bin
    views = [
        {"buffer": 0, "byteOffset": 0, "byteLength": len(pos_bin)},
        {"buffer": 0, "byteOffset": len(pos_bin), "byteLength": len(uv_bin)},
        {"buffer": 0, "byteOffset": len(pos_bin) + len(uv_bin),
         "byteLength": len(idx_bin)},
    ]
    accessors = [
        {"bufferView": 0, "componentType": 5126, "count": 3,
         "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"},
        {"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"},
    ]
    prim = {"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "indices": 2}
    node = {"mesh": 0, "translation": [10.0, 2.0, 0.0],
            "scale": [2.0, 2.0, 2.0]}
    if animated:
        node = {"mesh": 0}
        # tiempo 0..1 y traslacion 0..2 en X
        times = [0.0, 1.0]
        trans = [(0.0, 0.0, 0.0), (2.0, 0.0, 0.0)]
        t_bin = _pad4(b"".join(struct.pack("<f", t) for t in times))
        tr_bin = _pad4(b"".join(struct.pack("<3f", *p) for p in trans))
        t_off = len(blob)
        tr_off = t_off + len(t_bin)
        blob += t_bin + tr_bin
        views += [
            {"buffer": 0, "byteOffset": t_off, "byteLength": len(t_bin)},
            {"buffer": 0, "byteOffset": tr_off, "byteLength": len(tr_bin)},
        ]
        accessors += [
            {"bufferView": 3, "componentType": 5126, "count": 2,
             "type": "SCALAR", "min": [0.0], "max": [1.0]},
            {"bufferView": 4, "componentType": 5126, "count": 2, "type": "VEC3"},
        ]
        anim = {
            "name": "Walk",
            "samplers": [{"input": 3, "output": 4, "interpolation": "LINEAR"}],
            "channels": [{"sampler": 0, "target": {"node": 0,
                                                   "path": "translation"}}],
        }
        gltf_anims = [anim]
    else:
        gltf_anims = []

    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [node],
        "meshes": [{"primitives": [prim]}],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": views,
        "accessors": accessors,
    }
    if gltf_anims:
        gltf["animations"] = gltf_anims

    if not glb:
        gltf["buffers"][0]["uri"] = ("data:application/octet-stream;base64,"
                                     + base64.b64encode(blob).decode("ascii"))
        return json.dumps(gltf).encode("utf-8")

    json_raw = json.dumps(gltf).encode("utf-8")
    json_bytes = json_raw + b" " * ((4 - len(json_raw) % 4) % 4)
    bin_bytes = _pad4(blob)
    total = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
    out = bytearray()
    out += struct.pack("<4sII", b"glTF", 2, total)
    out += struct.pack("<II", len(json_bytes), 0x4E4F534A)
    out += json_bytes
    out += struct.pack("<II", len(bin_bytes), 0x004E4942)
    out += bin_bytes
    return bytes(out)


def _make_skinned_gltf():
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    uvs = [(0.0, 0.0), (1.0, 0.0), (0.0, 1.0)]
    joints = [(0, 0, 0, 0), (1, 0, 0, 0), (0, 0, 0, 0)]
    weights = [(255, 0, 0, 0), (255, 0, 0, 0), (255, 0, 0, 0)]
    times = [0.0, 1.0]
    trans = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0)]
    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]

    parts = []
    parts.append(b"".join(struct.pack("<3f", *p) for p in positions))
    parts.append(b"".join(struct.pack("<2f", *p) for p in uvs))
    parts.append(_pad4(b"".join(struct.pack("<H", i) for i in (0, 1, 2))))
    parts.append(b"".join(struct.pack("<4B", *p) for p in joints))
    parts.append(b"".join(struct.pack("<4B", *p) for p in weights))
    parts.append(b"".join(struct.pack("<f", t) for t in times))
    parts.append(b"".join(struct.pack("<3f", *p) for p in trans))
    parts.append(b"".join(struct.pack("<16f", *(ident if i == 0 else ident))
                          for i in range(2)))
    blob = b"".join(parts)
    offs = []
    o = 0
    for p in parts:
        offs.append(o)
        o += len(p)
    views = [{"buffer": 0, "byteOffset": offs[i], "byteLength": len(parts[i])}
             for i in range(len(parts))]
    accessors = [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"},
        {"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"},
        {"bufferView": 3, "componentType": 5121, "count": 3, "type": "VEC4"},
        {"bufferView": 4, "componentType": 5121, "count": 3, "type": "VEC4",
         "normalized": True},
        {"bufferView": 5, "componentType": 5126, "count": 2, "type": "SCALAR",
         "min": [0.0], "max": [1.0]},
        {"bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC3"},
        {"bufferView": 7, "componentType": 5126, "count": 2, "type": "MAT4"},
    ]
    prim = {"attributes": {"POSITION": 0, "TEXCOORD_0": 1,
                           "JOINTS_0": 3, "WEIGHTS_0": 4}, "indices": 2}
    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [
            {"mesh": 0, "skin": 0},
            {"children": [2]},
            {},
        ],
        "meshes": [{"primitives": [prim]}],
        "skins": [{"joints": [1, 2], "inverseBindMatrices": 7}],
        "animations": [{
            "name": "MoveBone",
            "samplers": [{"input": 5, "output": 6,
                          "interpolation": "LINEAR"}],
            "channels": [{"sampler": 0, "target": {"node": 2,
                                                   "path": "translation"}}],
        }],
        "buffers": [{
            "byteLength": len(blob),
            "uri": "data:application/octet-stream;base64,"
                   + base64.b64encode(blob).decode("ascii"),
        }],
        "bufferViews": views,
        "accessors": accessors,
    }
    return json.dumps(gltf).encode("utf-8")


def test_gltf(tmp):
    path = os.path.join(tmp, "tri.gltf")
    out = os.path.join(tmp, "tri.mdl")
    with open(path, "wb") as f:
        f.write(_make_gltf(glb=False))
    run_conv(path, out, "--tex", "11")
    m = read_mdl(out)
    print("[glTF]")
    check(m["nv"] == 3 and m["nt"] == 1 and m["nf"] == 1, "malla estatica")
    check(m["flags"] & 1 == 0, "sin flag de keyframes")
    check(near(m["origin"][0] / 65536.0, 11.0), "origen X centrado")
    check(near(m["origin"][1] / 65536.0, 3.0), "origen Y centrado")
    p0 = world_pos(m, 0, 0)
    p1 = world_pos(m, 0, 1)
    p2 = world_pos(m, 0, 2)
    check(near(p0[0], 10.0) and near(p1[0], 12.0) and near(p2[0], 10.0),
          "transformacion de nodo (X)")
    check(near(p0[1], 2.0) and near(p1[1], 2.0) and near(p2[1], 4.0),
          "transformacion de nodo (Y)")

    path = os.path.join(tmp, "tri.glb")
    out = os.path.join(tmp, "tri_glb.mdl")
    with open(path, "wb") as f:
        f.write(_make_gltf(glb=True))
    run_conv(path, out)
    m = read_mdl(out)
    check(m["nv"] == 3 and m["nt"] == 1, "GLB empaquetado")

    path = os.path.join(tmp, "walk.gltf")
    out = os.path.join(tmp, "walk.mdl")
    with open(path, "wb") as f:
        f.write(_make_gltf(animated=True))
    run_conv(path, out, "--fps", "2", "--no-flip-v")
    m = read_mdl(out)
    check(m["nf"] == 3, "animacion glTF muestreada a 2 fps")
    check(m["flags"] & 1 == 1, "flag de keyframes")
    x0 = world_pos(m, 0, 0)[0]
    x1 = world_pos(m, 1, 0)[0]
    x2 = world_pos(m, 2, 0)[0]
    check(x0 < x1 < x2, "interpolacion de traslacion")

    path = os.path.join(tmp, "skin.gltf")
    out = os.path.join(tmp, "skin.mdl")
    with open(path, "wb") as f:
        f.write(_make_skinned_gltf())
    run_conv(path, out, "--fps", "2", "--scale", "1")
    m = read_mdl(out)
    check(m["nf"] == 3, "animacion esqueletica glTF")
    check(m["nb"] == 2, "dos huesos")
    # El vertice 1 esta ligado al hueso animado; el 0 no.
    d0 = world_pos(m, 0, 1)[0] - world_pos(m, 0, 0)[0]
    d2 = world_pos(m, 2, 1)[0] - world_pos(m, 2, 0)[0]
    check(near(d0, 1.0, 1e-2) and near(d2, 2.0, 1e-2),
          "skin glTF aplicado por frame")


# ---------------------------------------------------------------------------
# MD2
# ---------------------------------------------------------------------------
def test_md2(tmp):
    path = os.path.join(tmp, "tri.md2")
    out = os.path.join(tmp, "tri_md2.mdl")
    num_verts, num_st, num_tris, num_frames = 3, 3, 1, 2
    frame_size = 40 + num_verts * 4
    ofs_st = 68
    ofs_tris = ofs_st + num_st * 4
    ofs_frames = ofs_tris + num_tris * 12
    ofs_end = ofs_frames + num_frames * frame_size
    data = bytearray(ofs_end)
    struct.pack_into("<17i", data, 0,
                     0x32504449, 8, 64, 64, frame_size, 0, num_verts,
                     num_st, num_tris, 0, num_frames, 0, ofs_st,
                     ofs_tris, ofs_frames, 0, ofs_end)
    struct.pack_into("<2h", data, ofs_st, 0, 0)
    struct.pack_into("<2h", data, ofs_st + 4, 64, 0)
    struct.pack_into("<2h", data, ofs_st + 8, 0, 64)
    struct.pack_into("<6h", data, ofs_tris, 0, 1, 2, 0, 1, 2)
    for f in range(num_frames):
        base = ofs_frames + f * frame_size
        struct.pack_into("<6f", data, base, 1, 1, 1, 0, 5 * f, 0)
        raw = [(0, 0, 0), (10, 0, 0), (0, 10, 0)]
        for v, p in enumerate(raw):
            struct.pack_into("<4B", data, base + 40 + v * 4,
                             p[0], p[1], p[2], 0)
    with open(path, "wb") as f:
        f.write(data)

    run_conv(path, out, "--scale", "1")
    m = read_mdl(out)
    print("[MD2]")
    check(m["nv"] == 3 and m["nt"] == 1 and m["nf"] == 2, "frames MD2")
    check(m["flags"] & 1 == 1, "keyframes")
    # Quake Z-up -> MOTOR3D Y-up: (x,z,-y)
    p = world_pos(m, 0, 1)
    check(near(p[0], 10.0) and near(p[1], 0.0) and near(p[2], 0.0),
          "conversion Z-up -> Y-up")
    p = world_pos(m, 1, 0)
    check(near(p[2], -5.0), "traslacion del segundo frame")


# ---------------------------------------------------------------------------
# MD3
# ---------------------------------------------------------------------------
def test_md3(tmp):
    path = os.path.join(tmp, "tri.md3")
    out = os.path.join(tmp, "tri_md3.mdl")
    ofs_frames = 108
    ofs_surfaces = ofs_frames + 56
    surf = ofs_surfaces
    ofs_st = surf + 108
    ofs_tris = ofs_st + 3 * 8
    ofs_verts = ofs_tris + 12
    end = ofs_verts + 3 * 8
    data = bytearray(end)

    struct.pack_into("<4si64s9i", data, 0, b"IDP3", 15, b"tri".ljust(64, b"\0"),
                     0, 1, 0, 1, 0, ofs_frames, 0, ofs_surfaces, end)
    struct.pack_into("<3f3f3ff16s", data, ofs_frames,
                     -10, -10, -10, 10, 10, 10, 0, 0, 0, 20,
                     b"frame0".ljust(16, b"\0"))
    struct.pack_into("<4s64s10i", data, surf, b"IDP3", b"surf".ljust(64, b"\0"),
                     0, 1, 0, 3, 1, ofs_tris, 0, ofs_st, ofs_verts, 0)
    struct.pack_into("<6f", data, ofs_st, 0, 0, 64, 0, 0, 64)
    struct.pack_into("<3i", data, ofs_tris, 0, 1, 2)
    raw = [(0, 0, 0), (10, 0, 0), (0, 10, 0)]
    for i, p in enumerate(raw):
        struct.pack_into("<3h2B", data, ofs_verts + i * 8,
                         p[0], p[1], p[2], 0, 0)
    with open(path, "wb") as f:
        f.write(data)

    run_conv(path, out, "--scale", "1")
    m = read_mdl(out)
    print("[MD3]")
    check(m["nv"] == 3 and m["nt"] == 1 and m["nf"] == 1, "superficie MD3")
    p = world_pos(m, 0, 1)
    check(near(p[0], 10.0) and near(p[1], 0.0) and near(p[2], 0.0),
          "conversion Z-up -> Y-up")
    check(m["tris"][0][5] == 0 and m["tris"][0][6] == 1024,
          "UV en texeles")


# ---------------------------------------------------------------------------
# IQM
# ---------------------------------------------------------------------------
def _iqm_pack(animated=False):
    text = b"\0"
    num_vertexes = 3
    # Layout secuencial con alineacion a 4.
    pos = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    uv = [(0.0, 0.0), (1.0, 0.0), (0.0, 1.0)]
    tris = [(0, 1, 2)]
    joints = []
    poses = []
    anims = []
    frames = b""
    num_frames = 0
    num_framechannels = 0

    if animated:
        # Un hueso raiz, una pose con traslacion X animada.
        joints = [(-1, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 1.0),
                   (1.0, 1.0, 1.0))]
        offset = [0.0] * 10
        scale = [0.0] * 10
        scale[0] = 0.01
        poses = [(-1, 1, offset, scale)]  # mask bit 0: traslacion X
        num_frames = 2
        num_framechannels = 1
        frames = struct.pack("<2H", 0, 100)
        anims = [(0, 0, 2, 10.0, 0)]

    # Construir secciones con offsets absolutos.
    ofs_text = 124
    ofs_meshes = (ofs_text + len(text) + 3) & ~3
    ofs_vertexarrays = ofs_meshes + 24
    n_arrays = 4 if animated else 2
    ofs_pos = ofs_vertexarrays + n_arrays * 20
    pos_bin = b"".join(struct.pack("<3f", *p) for p in pos)
    ofs_uv = ofs_pos + len(pos_bin)
    uv_bin = b"".join(struct.pack("<2f", *p) for p in uv)
    arrays = [
        (0, 0, 7, 3, ofs_pos),
        (1, 0, 7, 2, ofs_uv),
    ]
    data_after_uv = ofs_uv + len(uv_bin)
    if animated:
        blend_idx_bin = b"".join(struct.pack("<4B", 0, 0, 0, 0)
                                 for _ in range(num_vertexes))
        blend_w_bin = b"".join(struct.pack("<4B", 255, 0, 0, 0)
                               for _ in range(num_vertexes))
        ofs_bi = data_after_uv
        ofs_bw = ofs_bi + len(blend_idx_bin)
        arrays += [(4, 0, 1, 4, ofs_bi), (5, 0, 1, 4, ofs_bw)]
        data_after_uv = ofs_bw + len(blend_w_bin)

    ofs_tris = data_after_uv
    tri_bin = b"".join(struct.pack("<3I", *t) for t in tris)
    ofs_joints = ofs_tris + len(tri_bin)
    joint_bin = b"".join(
        struct.pack("<Ii3f4f3f", 0, parent, *(t + q + s))
        for parent, t, q, s in joints)
    ofs_poses = ofs_joints + len(joint_bin)
    pose_bin = b""
    for parent, mask, offset, scale in poses:
        pose_bin += struct.pack("<iI10f10f", parent, mask,
                                *(offset + scale))
    ofs_anims = ofs_poses + len(pose_bin)
    anim_bin = b"".join(struct.pack("<IIIfI", *a) for a in anims)
    ofs_frames = ofs_anims + len(anim_bin)
    end = ofs_frames + len(frames)

    out = bytearray(end)
    struct.pack_into("<16s27I", out, 0, b"INTERQUAKEMODEL\0", 2, end, 0,
                     len(text), ofs_text,
                     1, ofs_meshes,
                     n_arrays, num_vertexes, ofs_vertexarrays,
                     len(tris), ofs_tris, 0,
                     len(joints), ofs_joints,
                     len(poses), ofs_poses,
                     len(anims), ofs_anims,
                     num_frames, num_framechannels, ofs_frames, 0,
                     0, 0, 0, 0)
    out[ofs_text:ofs_text + len(text)] = text
    struct.pack_into("<6I", out, ofs_meshes, 0, 0, 0, num_vertexes, 0,
                     len(tris))
    for i, (atype, flags, fmt, size, off) in enumerate(arrays):
        struct.pack_into("<5I", out, ofs_vertexarrays + i * 20,
                         atype, flags, fmt, size, off)
    out[ofs_pos:ofs_pos + len(pos_bin)] = pos_bin
    out[ofs_uv:ofs_uv + len(uv_bin)] = uv_bin
    if animated:
        out[ofs_bi:ofs_bi + len(blend_idx_bin)] = blend_idx_bin
        out[ofs_bw:ofs_bw + len(blend_w_bin)] = blend_w_bin
    out[ofs_tris:ofs_tris + len(tri_bin)] = tri_bin
    out[ofs_joints:ofs_joints + len(joint_bin)] = joint_bin
    out[ofs_poses:ofs_poses + len(pose_bin)] = pose_bin
    out[ofs_anims:ofs_anims + len(anim_bin)] = anim_bin
    out[ofs_frames:ofs_frames + len(frames)] = frames
    return bytes(out)


def test_iqm(tmp):
    path = os.path.join(tmp, "tri.iqm")
    out = os.path.join(tmp, "tri_iqm.mdl")
    with open(path, "wb") as f:
        f.write(_iqm_pack(animated=False))
    run_conv(path, out, "--scale", "1")
    m = read_mdl(out)
    print("[IQM]")
    check(m["nv"] == 3 and m["nt"] == 1 and m["nf"] == 1, "IQM estatico")
    p = world_pos(m, 0, 1)
    check(near(p[0], 1.0), "posicion IQM")

    path = os.path.join(tmp, "anim.iqm")
    out = os.path.join(tmp, "anim_iqm.mdl")
    with open(path, "wb") as f:
        f.write(_iqm_pack(animated=True))
    run_conv(path, out, "--scale", "1")
    m = read_mdl(out)
    check(m["nf"] == 2, "frames IQM")
    check(m["flags"] & 1 == 1, "keyframes IQM")
    x0 = world_pos(m, 0, 0)[0]
    x1 = world_pos(m, 1, 0)[0]
    check(near(x1 - x0, 1.0, 1e-2), "canal de animacion IQM")


def main():
    with tempfile.TemporaryDirectory(prefix="mw_conv_test_") as tmp:
        test_obj(tmp)
        test_gltf(tmp)
        test_md2(tmp)
        test_md3(tmp)
        test_iqm(tmp)
    if _fails:
        print("CONV TEST: FALLO (%d)" % _fails)
        return 1
    print("CONV TEST: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
