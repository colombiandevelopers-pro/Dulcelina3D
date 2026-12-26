#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""
mw_conv.py - Conversor offline de modelos 3D a MDL3 (modelo.bin) de MOTOR3D.

Formatos de entrada (los recomendados en docs/modelos 3d soportados.txt):
  - glTF 2.0  .gltf / .glb   (mallas, jerarquia y animacion esqueletica)
  - Wavefront .obj           (props estaticos)
  - Quake 2   .md2           (animacion por vertices / keyframes)
  - Quake 3   .md3           (superficies + frames)
  - IQM       .iqm           (huesos rigidos + animacion)

La salida es el binario crudo que carga MOTOR3D en runtime:
  - vertices int16 cuantizados,
  - UV por triangulo en 1/16 de texel (12.4),
  - keyframes por vertices,
  - alineacion de 4 bytes y sin ningun parseo en runtime.

Uso:
  python tools/mw_conv.py modelo.glb -o assets/models/demo.mdl --tex 11
  python tools/mw_conv.py player.md2 --scale 0.0254 --tex 11
  python tools/mw_conv.py escena.gltf --anim Walk --fps 15

El motor NO lee estos formatos en runtime. Este script es la herramienta CLI
de PC (mw_conv) descrita en el documento.
"""

import argparse
import base64
import bisect
import json
import math
import os
import struct
import sys
import urllib.parse

# ---------------------------------------------------------------------------
# Formato MDL3
# ---------------------------------------------------------------------------
MAGIC = 0x334C444D            # "MDL3" en little-endian
VERSION = 1
FLAG_KEYFRAMES = 1 << 0
FLAG_BONES = 1 << 1
FLAG_COLORKEY = 1 << 2

HEADER_SIZE = 56
TRI_SIZE = 20
FRAME_SIZE = 16
VERT_SIZE = 8

MW_TEX_MODEL = 11             # enum MW_TEX_MODEL de mw_texture.h
MAX_U16 = 0xFFFF
MAX_I16 = 32767

DEFAULT_SCALE = {
    "obj": 1.0,
    "gltf": 1.0,
    "glb": 1.0,
    "md2": 0.0254,            # 1 unidad Quake = 1 pulgada
    "md3": 0.0254,
    "iqm": 1.0,
}
DEFAULT_FLIP_V = {
    "obj": True,              # OBJ usa origen abajo-izquierda
    "gltf": False,            # glTF usa origen arriba-izquierda
    "glb": False,
    "md2": False,             # st en texeles, origen arriba-izquierda
    "md3": False,
    "iqm": True,              # convencion OpenGL (abajo-izquierda)
}


class ConvertError(Exception):
    pass


def check(cond, msg):
    if not cond:
        raise ConvertError(msg)


def read_file(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError as e:
        raise ConvertError("no puedo leer %s: %s" % (path, e))


# ---------------------------------------------------------------------------
# Matrices / cuaterniones (para glTF e IQM)
# ---------------------------------------------------------------------------
def mat_identity():
    return [1.0, 0.0, 0.0, 0.0,
            0.0, 1.0, 0.0, 0.0,
            0.0, 0.0, 1.0, 0.0,
            0.0, 0.0, 0.0, 1.0]


def mat_mul(a, b):
    """Column-major 4x4: out = a * b."""
    out = [0.0] * 16
    for col in range(4):
        for row in range(4):
            s = 0.0
            for k in range(4):
                s += a[k * 4 + row] * b[col * 4 + k]
            out[col * 4 + row] = s
    return out


def mat_point(m, p):
    x, y, z = p
    return (m[0] * x + m[4] * y + m[8] * z + m[12],
            m[1] * x + m[5] * y + m[9] * z + m[13],
            m[2] * x + m[6] * y + m[10] * z + m[14])


def quat_normalize(q):
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w)
    if n < 1e-12:
        return (0.0, 0.0, 0.0, 1.0)
    return (x / n, y / n, z / n, w / n)


def quat_matrix(q):
    x, y, z, w = quat_normalize(q)
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    xw, yw, zw = x * w, y * w, z * w
    return [1.0 - 2.0 * (yy + zz), 2.0 * (xy + zw), 2.0 * (xz - yw), 0.0,
            2.0 * (xy - zw), 1.0 - 2.0 * (xx + zz), 2.0 * (yz + xw), 0.0,
            2.0 * (xz + yw), 2.0 * (yz - xw), 1.0 - 2.0 * (xx + yy), 0.0,
            0.0, 0.0, 0.0, 1.0]


def trs_matrix(t, r, s):
    m = quat_matrix(r)
    m[0] *= s[0]
    m[1] *= s[0]
    m[2] *= s[0]
    m[4] *= s[1]
    m[5] *= s[1]
    m[6] *= s[1]
    m[8] *= s[2]
    m[9] *= s[2]
    m[10] *= s[2]
    m[12] = t[0]
    m[13] = t[1]
    m[14] = t[2]
    return m


def vec_lerp(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(len(a)))


def quat_nlerp(a, b, t):
    d = sum(a[i] * b[i] for i in range(4))
    if d < 0.0:
        b = tuple(-v for v in b)
    return quat_normalize(vec_lerp(a, b, t))


# ---------------------------------------------------------------------------
# Estructura comun
# ---------------------------------------------------------------------------
class ModelData(object):
    def __init__(self):
        self.frames = []          # list[list[(x,y,z)]]
        self.tris = []            # list[(i,j,k, uv0, uv1, uv2)]
        self.tex_ids = []         # opcional: textura por triangulo
        self.joints = 0
        self.bone_ids = []        # por vertice (indice de hueso dominante)

    def finalize(self):
        if not self.frames:
            self.frames = [[]]
        n = len(self.frames[0])
        for fr in self.frames:
            check(len(fr) == n,
                  "los frames no tienen el mismo numero de vertices")
        if not self.bone_ids:
            self.bone_ids = [0] * n
        check(len(self.bone_ids) == n, "bone_ids inconsistente")
        if self.tex_ids:
            check(len(self.tex_ids) == len(self.tris),
                  "tex_ids debe tener un valor por triangulo")
        for i, j, k, _u0, _u1, _u2 in self.tris:
            check(0 <= i < n and 0 <= j < n and 0 <= k < n,
                  "indice de triangulo fuera de rango")
        return self


def add_tris_from_polygon(model, idxs, uvs):
    for i in range(1, len(idxs) - 1):
        model.tris.append((idxs[0], idxs[i], idxs[i + 1],
                           uvs[0], uvs[i], uvs[i + 1]))


# ---------------------------------------------------------------------------
# Wavefront OBJ
# ---------------------------------------------------------------------------
def load_obj(path, args):
    text = read_file(path).decode("utf-8", "replace")
    verts = []
    uvs = []
    model = ModelData()

    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        tag = parts[0]
        if tag == "v" and len(parts) >= 4:
            verts.append((float(parts[1]), float(parts[2]), float(parts[3])))
        elif tag == "vt" and len(parts) >= 3:
            uvs.append((float(parts[1]), float(parts[2])))
        elif tag == "f" and len(parts) >= 4:
            corners = []
            for tok in parts[1:]:
                bits = tok.split("/")
                vi = int(bits[0])
                vi = (len(verts) + vi) if vi < 0 else (vi - 1)
                check(0 <= vi < len(verts), "indice de vertice OBJ invalido")
                ti = -1
                if len(bits) > 1 and bits[1]:
                    ti = int(bits[1])
                    ti = (len(uvs) + ti) if ti < 0 else (ti - 1)
                if 0 <= ti < len(uvs):
                    uv = uvs[ti]
                    if args.flip_v:
                        uv = (uv[0], 1.0 - uv[1])
                    uv = (uv[0] * args.tex_size, uv[1] * args.tex_size)
                else:
                    uv = (0.0, 0.0)
                corners.append((vi, uv))
            # OBJ separa posiciones/UV; el runtime guarda UV por triangulo,
            # asi que compartir solo la posicion es suficiente.
            idxs = [c[0] for c in corners]
            uvs_c = [c[1] for c in corners]
            add_tris_from_polygon(model, idxs, uvs_c)
    check(model.tris, "OBJ sin caras")
    model.frames = [verts]
    model.bone_ids = [0] * len(verts)
    # Reindexar posiciones duplicadas no es necesario; OBJ puede compartirlas.
    return model.finalize()


# ---------------------------------------------------------------------------
# glTF 2.0 / GLB
# ---------------------------------------------------------------------------
_COMP = {
    5120: ("b", 1, 127.0),
    5121: ("B", 1, 255.0),
    5122: ("h", 2, 32767.0),
    5123: ("H", 2, 65535.0),
    5125: ("I", 4, None),
    5126: ("f", 4, None),
}
_NCOMP = {
    "SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4,
    "MAT2": 4, "MAT3": 9, "MAT4": 16,
}


def _decode_data_uri(uri):
    head, _, payload = uri.partition(",")
    if ";base64" in head:
        return base64.b64decode(payload)
    return urllib.parse.unquote_to_bytes(payload)


def load_gltf_buffers(path, gltf, glb_bin):
    base_dir = os.path.dirname(os.path.abspath(path))
    buffers = []
    for b in gltf.get("buffers", []):
        uri = b.get("uri")
        if uri is None:
            if glb_bin is None:
                raise ConvertError("buffer glTF sin uri y sin chunk BIN")
            buffers.append(glb_bin)
        elif uri.startswith("data:"):
            buffers.append(_decode_data_uri(uri))
        else:
            filename = urllib.parse.unquote(uri)
            if not os.path.isabs(filename):
                filename = os.path.join(base_dir, filename)
            buffers.append(read_file(filename))
    return buffers


def read_accessor(gltf, buffers, index):
    a = gltf["accessors"][index]
    ncomp = _NCOMP[a["type"]]
    fmt, size, norm = _COMP[a["componentType"]]
    count = a["count"]
    stride = None
    base = 0
    data = None

    if "bufferView" in a:
        bv = gltf["bufferViews"][a["bufferView"]]
        data = buffers[bv.get("buffer", 0)]
        base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = bv.get("byteStride")
        if stride is None:
            stride = ncomp * size
    else:
        stride = ncomp * size

    if data is None:
        values = [tuple([0] * ncomp) for _ in range(count)]
    else:
        values = []
        unpack = "<" + fmt * ncomp
        for i in range(count):
            raw = struct.unpack_from(unpack, data, base + i * stride)
            if a.get("normalized") and norm:
                if fmt in ("b", "h"):
                    raw = tuple(max(-1.0, v / norm) for v in raw)
                else:
                    raw = tuple(v / norm for v in raw)
            values.append(raw)

    sparse = a.get("sparse")
    if sparse:
        sp_count = sparse["count"]
        ibv = gltf["bufferViews"][sparse["indices"]["bufferView"]]
        idata = buffers[ibv.get("buffer", 0)]
        ioff = ibv.get("byteOffset", 0) + sparse["indices"].get("byteOffset", 0)
        ifmt, isize, _ = _COMP[sparse["indices"]["componentType"]]
        sidx = [struct.unpack_from("<" + ifmt, idata, ioff + i * isize)[0]
                for i in range(sp_count)]
        vbv = gltf["bufferViews"][sparse["values"]["bufferView"]]
        vdata = buffers[vbv.get("buffer", 0)]
        voff = vbv.get("byteOffset", 0) + sparse["values"].get("byteOffset", 0)
        unpack = "<" + fmt * ncomp
        for n, si in enumerate(sidx):
            raw = struct.unpack_from(unpack, vdata, voff + n * ncomp * size)
            if a.get("normalized") and norm:
                if fmt in ("b", "h"):
                    raw = tuple(max(-1.0, v / norm) for v in raw)
                else:
                    raw = tuple(v / norm for v in raw)
            values[si] = raw

    if a["type"] == "SCALAR":
        return [v[0] for v in values]
    return values


def gltf_primitive_indices(prim, count, gltf, buffers):
    if "indices" in prim:
        idx = read_accessor(gltf, buffers, prim["indices"])
    else:
        idx = list(range(count))

    mode = prim.get("mode", 4)
    tris = []
    if mode == 4:      # TRIANGLES
        for i in range(0, len(idx) - 2, 3):
            tris.append((idx[i], idx[i + 1], idx[i + 2]))
    elif mode == 5:    # TRIANGLE_STRIP
        for i in range(len(idx) - 2):
            if i & 1:
                tris.append((idx[i + 1], idx[i], idx[i + 2]))
            else:
                tris.append((idx[i], idx[i + 1], idx[i + 2]))
    elif mode == 6:    # TRIANGLE_FAN
        for i in range(1, len(idx) - 1):
            tris.append((idx[0], idx[i], idx[i + 1]))
    else:
        raise ConvertError("modo de primitiva glTF no soportado: %d" % mode)

    out = []
    for i, j, k in tris:
        if 0 <= i < count and 0 <= j < count and 0 <= k < count:
            out.append((i, j, k))
    return out


def _gltf_node_base(node):
    if "matrix" in node:
        return None, list(node["matrix"])
    t = list(node.get("translation", [0.0, 0.0, 0.0]))
    r = list(node.get("rotation", [0.0, 0.0, 0.0, 1.0]))
    s = list(node.get("scale", [1.0, 1.0, 1.0]))
    return (t, r, s), None


def _compute_globals(nodes, parents, trs, matrices):
    cache = {}

    def calc(i, depth=0):
        check(depth <= len(nodes), "glTF: ciclo en la jerarquia de nodos")
        if i in cache:
            return cache[i]
        if parents[i] >= 0:
            local = matrices[i]
            parent = calc(parents[i], depth + 1)
            m = mat_mul(parent, local)
        else:
            m = matrices[i]
        cache[i] = m
        return m

    for i in range(len(nodes)):
        calc(i)
    return [cache[i] for i in range(len(nodes))]


def _anim_channel_values(gltf, buffers, sampler):
    times = read_accessor(gltf, buffers, sampler["input"])
    vals = read_accessor(gltf, buffers, sampler["output"])
    interp = sampler.get("interpolation", "LINEAR")
    if interp == "CUBICSPLINE":
        # values: [in-tangent, value, out-tangent] por key. Usamos el valor.
        vals = [vals[i] for i in range(1, len(vals), 3)]
        interp = "LINEAR"
    return times, vals, interp


def _sample_channel(times, vals, interp, t, is_quat):
    if not times:
        return None
    if len(times) == 1 or t <= times[0]:
        return vals[0]
    if t >= times[-1]:
        return vals[-1]
    i = bisect.bisect_right(times, t) - 1
    if i >= len(times) - 1:
        return vals[-1]
    span = times[i + 1] - times[i]
    u = 0.0 if span <= 1e-12 else (t - times[i]) / span
    if interp == "STEP":
        return vals[i]
    if is_quat:
        return quat_nlerp(vals[i], vals[i + 1], u)
    return vec_lerp(vals[i], vals[i + 1], u)


def load_gltf(path, args):
    data = read_file(path)
    glb_bin = None
    if data[:4] == b"glTF":
        magic, version, length = struct.unpack_from("<4sII", data, 0)
        check(magic == b"glTF" and version == 2, "GLB no es glTF 2.0")
        off = 12
        json_chunk = None
        while off + 8 <= min(length, len(data)):
            clen, ctype = struct.unpack_from("<II", data, off)
            chunk = data[off + 8:off + 8 + clen]
            if ctype == 0x4E4F534A:
                json_chunk = chunk
            elif ctype == 0x004E4942:
                glb_bin = chunk
            off += 8 + clen
        check(json_chunk is not None, "GLB sin chunk JSON")
        json_text = json_chunk.rstrip(b"\0 \t\r\n").decode("utf-8")
        gltf = json.loads(json_text)
    else:
        try:
            gltf = json.loads(data.decode("utf-8"))
        except (ValueError, UnicodeDecodeError) as e:
            raise ConvertError("JSON glTF invalido: %s" % e)

    buffers = load_gltf_buffers(path, gltf, glb_bin)
    nodes = gltf.get("nodes", [])
    check(nodes, "glTF sin nodos")

    parents = [-1] * len(nodes)
    for i, n in enumerate(nodes):
        for c in n.get("children", []):
            check(0 <= c < len(nodes), "hijo glTF fuera de rango")
            parents[c] = i

    base_trs = []
    base_matrix = []
    for n in nodes:
        trs, m = _gltf_node_base(n)
        base_trs.append(trs)
        base_matrix.append(m)

    # Animaciones seleccionables.
    anims = gltf.get("animations", [])
    selected_channels = []
    anim_name = None
    if not args.no_anim and anims:
        if args.anim is None:
            selected = anims[:1]
            anim_name = anims[0].get("name", "anim0")
        elif args.anim.lower() == "all":
            selected = anims
            anim_name = "all"
        else:
            selected = [a for a in anims if a.get("name") == args.anim]
            if not selected:
                names = ", ".join(a.get("name", "?") for a in anims)
                raise ConvertError("animacion '%s' no encontrada (%s)"
                                   % (args.anim, names))
            anim_name = args.anim
        for a in selected:
            for ch in a.get("channels", []):
                selected_channels.append((a, ch))

    # Items de dibujo: una lista estable para todos los frames.
    items = []
    total_verts = 0
    for node_index, node in enumerate(nodes):
        if "mesh" not in node:
            continue
        mesh = gltf["meshes"][node["mesh"]]
        skin = None
        if "skin" in node:
            skin = gltf["skins"][node["skin"]]
        for prim in mesh.get("primitives", []):
            attrs = prim.get("attributes", {})
            if "POSITION" not in attrs:
                continue
            pos_idx = attrs["POSITION"]
            pos = read_accessor(gltf, buffers, pos_idx)
            count = len(pos)

            uv = [(0.0, 0.0)] * count
            if "TEXCOORD_0" in attrs:
                raw_uv = read_accessor(gltf, buffers, attrs["TEXCOORD_0"])
                uv = []
                for u, v in raw_uv:
                    if args.flip_v:
                        v = 1.0 - v
                    uv.append((u * args.tex_size, v * args.tex_size))

            joints = None
            weights = None
            if skin is not None:
                if "JOINTS_0" in attrs:
                    joints = read_accessor(gltf, buffers, attrs["JOINTS_0"])
                if "WEIGHTS_0" in attrs:
                    weights = read_accessor(gltf, buffers, attrs["WEIGHTS_0"])

            prim_tris = gltf_primitive_indices(prim, count, gltf, buffers)
            tri_uv = [(uv[i], uv[j], uv[k]) for (i, j, k) in prim_tris]

            bone_ids = [0] * count
            if joints is not None:
                for vi, js in enumerate(joints):
                    if weights is not None and vi < len(weights):
                        ws = weights[vi]
                        best = max(range(len(js)), key=lambda q: ws[q])
                    else:
                        best = 0
                    bone_ids[vi] = min(255, int(js[best]))

            items.append({
                "node": node_index,
                "pos": pos,
                "count": count,
                "tris": prim_tris,
                "tri_uv": tri_uv,
                "uv": uv,
                "skin": skin,
                "joints": joints,
                "weights": weights,
                "bone_ids": bone_ids,
                "base": total_verts,
            })
            total_verts += count

    check(items, "glTF sin primitivas con POSITION")

    # Rango temporal.
    times_out = [0.0]
    channels = []
    for anim, ch in selected_channels:
        target = ch.get("target", {})
        if target.get("path") not in ("translation", "rotation", "scale"):
            continue
        sampler = anim["samplers"][ch["sampler"]]
        times, vals, interp = _anim_channel_values(gltf, buffers, sampler)
        if not times:
            continue
        channels.append((target["node"], target["path"], times, vals, interp))

    if channels:
        t0 = min(ch[2][0] for ch in channels)
        t1 = max(ch[2][-1] for ch in channels)
        fps = max(1.0, float(args.fps))
        if t1 <= t0:
            times_out = [t0]
        else:
            n = int(math.floor((t1 - t0) * fps + 1e-9)) + 1
            times_out = [t0 + i / fps for i in range(n)]
            if times_out[-1] < t1 - 1e-6:
                times_out.append(t1)
        if args.max_frames > 0 and len(times_out) > args.max_frames:
            times_out = times_out[:args.max_frames]

    model = ModelData()
    if channels:
        model.joints = max((len(s["joints"]) for s in
                            (gltf["skins"] if gltf.get("skins") else [])),
                           default=0)

    skin_cache = {}
    for t in times_out:
        trs = []
        mats = []
        for i, node in enumerate(nodes):
            if base_trs[i] is not None:
                a, b, c = base_trs[i]
                trs.append((list(a), list(b), list(c)))
                mats.append(None)
            else:
                trs.append(None)
                mats.append(list(base_matrix[i]))

        if channels:
            for node_index, path, times, vals, interp in channels:
                check(0 <= node_index < len(nodes),
                      "canal de animacion con nodo invalido")
                value = _sample_channel(times, vals, interp, t,
                                        path == "rotation")
                if value is None:
                    continue
                if trs[node_index] is None:
                    # Nodo con matriz: no se puede animar sin descomponer.
                    continue
                tt, rr, ss = trs[node_index]
                if path == "translation":
                    tt[:] = value
                elif path == "rotation":
                    rr[:] = value
                else:
                    ss[:] = value

        for i in range(len(nodes)):
            if mats[i] is None:
                tt, rr, ss = trs[i]
                mats[i] = trs_matrix(tt, rr, ss)
        globals_ = _compute_globals(nodes, parents, trs, mats)

        skin_cache.clear()
        frame_positions = []
        for item in items:
            if item["skin"] is not None:
                sid = id(item["skin"])
                if sid not in skin_cache:
                    joints_nodes = item["skin"]["joints"]
                    ibm = None
                    if "inverseBindMatrices" in item["skin"]:
                        ibm = read_accessor(gltf, buffers,
                                            item["skin"]["inverseBindMatrices"])
                    if ibm is None:
                        ibm = [mat_identity() for _ in joints_nodes]
                    jm = [mat_mul(globals_[n], ibm[q])
                          for q, n in enumerate(joints_nodes)]
                    skin_cache[sid] = jm
                jm = skin_cache[sid]
                js = item["joints"]
                ws = item["weights"]
                for vi, p in enumerate(item["pos"]):
                    if js is None:
                        frame_positions.append(p)
                        continue
                    j4 = js[vi]
                    w4 = ws[vi] if ws is not None else (1.0, 0.0, 0.0, 0.0)
                    total = sum(max(0.0, w) for w in w4)
                    if total <= 1e-9:
                        frame_positions.append(p)
                        continue
                    acc = [0.0, 0.0, 0.0]
                    for q in range(4):
                        w = max(0.0, w4[q]) / total
                        if w <= 1e-9:
                            continue
                        joint = int(j4[q])
                        if 0 <= joint < len(jm):
                            tp = mat_point(jm[joint], p)
                            acc[0] += tp[0] * w
                            acc[1] += tp[1] * w
                            acc[2] += tp[2] * w
                    frame_positions.append(tuple(acc))
            else:
                m = globals_[item["node"]]
                for p in item["pos"]:
                    frame_positions.append(mat_point(m, p))
        model.frames.append(frame_positions)

    # Triangulos: indices locales del item + base en el bloque de vertices.
    for item in items:
        base = item["base"]
        for (i, j, k), uvs in zip(item["tris"], item["tri_uv"]):
            model.tris.append((base + i, base + j, base + k,
                               uvs[0], uvs[1], uvs[2]))
    for item in items:
        model.bone_ids.extend(item["bone_ids"])

    if anim_name:
        sys.stderr.write("glTF: animacion '%s', %d frames a %g fps\n"
                         % (anim_name, len(times_out), args.fps))
    return model.finalize()


# ---------------------------------------------------------------------------
# Quake 2 MD2
# ---------------------------------------------------------------------------
def load_md2(path, args):
    data = read_file(path)
    check(len(data) >= 68, "MD2 demasiado corto")
    vals = struct.unpack_from("<17i", data, 0)
    (ident, version, skin_w, skin_h, frame_size, num_skins, num_verts,
     num_st, num_tris, num_glcmds, num_frames, ofs_skins, ofs_st,
     ofs_tris, ofs_frames, ofs_glcmds, ofs_end) = vals
    check(ident == 0x32504449, "MD2: identificador invalido")
    check(version == 8, "MD2: version no soportada (%d)" % version)
    check(num_verts > 0 and num_tris > 0 and num_frames > 0,
          "MD2: conteos invalidos")
    if skin_w <= 0:
        skin_w = args.tex_size
    if skin_h <= 0:
        skin_h = args.tex_size

    st = []
    for i in range(num_st):
        s, t = struct.unpack_from("<2h", data, ofs_st + i * 4)
        st.append((s / float(skin_w) * args.tex_size,
                   t / float(skin_h) * args.tex_size))

    tri_idx = []
    for i in range(num_tris):
        a, b, c, s0, s1, s2 = struct.unpack_from("<6h", data, ofs_tris + i * 12)
        tri_idx.append((a, b, c, s0, s1, s2))

    if frame_size <= 0:
        frame_size = 40 + 4 * num_verts
    frames = []
    for f in range(num_frames):
        base = ofs_frames + f * frame_size
        check(base + 40 + 4 * num_verts <= len(data),
              "MD2: frame %d truncado" % f)
        sx, sy, sz, tx, ty, tz = struct.unpack_from("<6f", data, base)
        pos = []
        for v in range(num_verts):
            x, y, z, _n = struct.unpack_from("<4B", data,
                                             base + 40 + v * 4)
            qx = x * sx + tx
            qy = y * sy + ty
            qz = z * sz + tz
            # Quake (Z arriba) -> MOTOR3D (Y arriba).
            pos.append((qx, qz, -qy))
        frames.append(pos)

    model = ModelData()
    model.frames = frames
    for a, b, c, s0, s1, s2 in tri_idx:
        check(0 <= a < num_verts and 0 <= b < num_verts and 0 <= c < num_verts,
              "MD2: triangulo con indice invalido")
        check(0 <= s0 < len(st) and 0 <= s1 < len(st) and 0 <= s2 < len(st),
              "MD2: triangulo con UV invalida")
        model.tris.append((a, b, c, st[s0], st[s1], st[s2]))
    model.bone_ids = [0] * num_verts
    return model.finalize()


# ---------------------------------------------------------------------------
# Quake 3 MD3
# ---------------------------------------------------------------------------
def _basename_no_ext(path):
    base = path.replace("\\", "/").rstrip("/").split("/")[-1]
    return os.path.splitext(base)[0].lower()


def _tex_slot_for_shader(shader, args):
    mapping = getattr(args, "tex_map", None) or {}
    if shader:
        key = _basename_no_ext(shader)
        if key in mapping:
            return int(mapping[key]) & 0xFF
        low = shader.replace("\\", "/").lower()
        if low in mapping:
            return int(mapping[low]) & 0xFF
    return int(args.tex) & 0xFF


def load_md3(path, args):
    data = read_file(path)
    check(len(data) >= 108, "MD3 demasiado corto")
    ident, version, name, flags, num_frames, num_tags, num_surfaces, \
        num_skins, ofs_frames, ofs_tags, ofs_surfaces, ofs_eof = \
        struct.unpack_from("<4si64s9i", data, 0)
    check(ident == b"IDP3", "MD3: identificador invalido")
    check(version == 15, "MD3: version no soportada (%d)" % version)
    check(num_frames > 0 and num_surfaces > 0, "MD3: conteos invalidos")

    def read_cstr(off, n):
        if off < 0 or off + n > len(data):
            return ""
        return data[off:off + n].split(b"\0", 1)[0].decode("utf-8", "replace")

    def score_candidate(off, relative, shoff, trioff, stoff, voff,
                        snum_verts, snum_tris, nframes, snum_shaders):
        score = 0
        if snum_shaders > 0 and shoff >= 0:
            cand = off + shoff if relative else shoff
            name = read_cstr(cand, 64)
            if name and all(32 <= ord(c) < 127 for c in name):
                score += 1
                if "." in name:
                    score += 2
                if "/" in name or "\\" in name:
                    score += 1
        # Triangulos: indices validos.
        tro = off + trioff if relative else trioff
        if 0 <= tro and tro + snum_tris * 12 <= len(data):
            ok = True
            for i in range(min(snum_tris, 8)):
                a, b, c = struct.unpack_from("<3i", data, tro + i * 12)
                if not (0 <= a < snum_verts and 0 <= b < snum_verts and
                        0 <= c < snum_verts):
                    ok = False
                    break
            score += 3 if ok else 0
        # UVs: rango plausible.
        sto = off + stoff if relative else stoff
        if 0 <= sto and sto + snum_verts * 8 <= len(data):
            vals = struct.unpack_from("<%df" % (min(snum_verts, 32) * 2),
                                      data, sto)
            if all(abs(v) <= 4096.0 for v in vals):
                score += 2
                if any(abs(v) > 1e-6 for v in vals):
                    score += 1
        # Vertices: bloque dentro del archivo.
        vo = off + voff if relative else voff
        if 0 <= vo and vo + nframes * snum_verts * 8 <= len(data):
            score += 2
        return score

    frames_origin = []
    for f in range(num_frames):
        base = ofs_frames + f * 56
        check(base + 56 <= len(data), "MD3: frame truncado")
        local_origin = struct.unpack_from("<3f", data, base + 24)
        frames_origin.append(local_origin)

    surfaces = []
    off = ofs_surfaces
    for s in range(num_surfaces):
        check(off + 108 <= len(data), "MD3: superficie truncada")
        (sident, sname, sflags, snum_frames, snum_shaders, snum_verts,
         snum_tris, sofs_tris, sofs_shaders, sofs_st, sofs_verts,
         sofs_end) = struct.unpack_from("<4s64s10i", data, off)
        check(sident == b"IDP3", "MD3: superficie con identificador invalido")
        check(snum_verts > 0 and snum_tris > 0,
              "MD3: superficie sin geometria")
        check(snum_frames >= num_frames,
              "MD3: superficie con menos frames que el modelo")

        # Este MD3 y el sintetico usan convenciones distintas (offsets
        # relativos a la superficie vs. absolutos). Se puntua cada una.
        score_rel = score_candidate(off, True, sofs_shaders, sofs_tris,
                                    sofs_st, sofs_verts, snum_verts,
                                    snum_tris, num_frames, snum_shaders)
        score_abs = score_candidate(off, False, sofs_shaders, sofs_tris,
                                    sofs_st, sofs_verts, snum_verts,
                                    snum_tris, num_frames, snum_shaders)
        relative = score_rel >= score_abs

        def resolve(rel):
            cand = off + rel if relative else rel
            check(0 <= cand and cand <= len(data),
                  "MD3: offset fuera de rango")
            return cand

        shader = ""
        if snum_shaders > 0 and sofs_shaders:
            shader = read_cstr(resolve(sofs_shaders), 64)

        st_off = resolve(sofs_st)
        tri_off = resolve(sofs_tris)
        vert_off = resolve(sofs_verts)
        check(tri_off + snum_tris * 12 <= len(data), "MD3: triangulos fuera")
        check(st_off + snum_verts * 8 <= len(data), "MD3: UV fuera")
        check(vert_off + num_frames * snum_verts * 8 <= len(data),
              "MD3: vertices fuera")

        st = []
        for i in range(snum_verts):
            u, v = struct.unpack_from("<2f", data, st_off + i * 8)
            st.append((u, v))
        # MD3 estandar: UV normalizadas 0..1. Algunos exportadores ya
        # escriben texeles; se detecta por el rango.
        if st and max(max(abs(u), abs(v)) for u, v in st) <= 1.5:
            scale_uv = float(args.tex_size)
            st = [(u * scale_uv, v * scale_uv) for u, v in st]

        tris = []
        for i in range(snum_tris):
            a, b, c = struct.unpack_from("<3i", data, tri_off + i * 12)
            tris.append((a, b, c))

        surf_verts = []
        for f in range(num_frames):
            base = vert_off + f * snum_verts * 8
            pos = []
            ox, oy, oz = frames_origin[f]
            for v in range(snum_verts):
                x, y, z = struct.unpack_from("<3h", data, base + v * 8)
                # Quake (Z arriba) -> MOTOR3D (Y arriba).
                pos.append((x + ox, z + oz, -(y + oy)))
            surf_verts.append(pos)
        surfaces.append((snum_verts, snum_tris, tris, st, surf_verts, shader))
        if sofs_end:
            # sofs_end puede ser relativo a la superficie o absoluto.
            rel_end = off + sofs_end
            abs_end = sofs_end
            if rel_end < len(data) and data[rel_end:rel_end + 4] == b"IDP3":
                off = rel_end
            elif abs_end < len(data) and data[abs_end:abs_end + 4] == b"IDP3":
                off = abs_end
            elif rel_end == len(data):
                off = rel_end
            elif abs_end == len(data):
                off = abs_end
            else:
                off = rel_end
        else:
            break
        if off >= len(data):
            break

    # Algunos MD3 guardan los vertices escalados (p. ej. x64) para conservar
    # precision; las cotas de frame son las reales. Se detecta el factor.
    raw_min = [1e30, 1e30, 1e30]
    raw_max = [-1e30, -1e30, -1e30]
    for snum_verts, _snum_tris, _tris, _st, surf_verts, _sh in surfaces:
        for p in surf_verts[0]:
            raw_min[0] = min(raw_min[0], p[0]); raw_max[0] = max(raw_max[0], p[0])
            raw_min[1] = min(raw_min[1], p[1]); raw_max[1] = max(raw_max[1], p[1])
            raw_min[2] = min(raw_min[2], p[2]); raw_max[2] = max(raw_max[2], p[2])
    hdr_min = struct.unpack_from("<3f", data, ofs_frames)
    hdr_max = struct.unpack_from("<3f", data, ofs_frames + 12)
    hdr_ranges = (hdr_max[0] - hdr_min[0], hdr_max[1] - hdr_min[1],
                  hdr_max[2] - hdr_min[2])
    raw_ranges = (raw_max[0] - raw_min[0], raw_max[1] - raw_min[1],
                  raw_max[2] - raw_min[2])
    # surf_verts esta en (x, z_quake, -y_quake); los rangos del frame estan
    # en (x, y_quake, z_quake).
    axis_scale = [1.0, 1.0, 1.0]
    pairs = ((0, 0), (1, 2), (2, 1))
    for conv_axis, hdr_axis in pairs:
        if raw_ranges[conv_axis] > 1e-6 and hdr_ranges[hdr_axis] > 1e-6:
            factor = raw_ranges[conv_axis] / hdr_ranges[hdr_axis]
            rounded = round(factor)
            if (factor >= 8.0 and abs(factor - rounded) < factor * 0.01 and
                    rounded > 0 and (rounded & (rounded - 1)) == 0):
                axis_scale[conv_axis] = 1.0 / factor
    if axis_scale != [1.0, 1.0, 1.0]:
        for si, surf in enumerate(surfaces):
            snum_verts, snum_tris, tris, st, surf_verts, shader = surf
            scaled = []
            for fr in surf_verts:
                scaled.append([(p[0] * axis_scale[0], p[1] * axis_scale[1],
                                p[2] * axis_scale[2]) for p in fr])
            surfaces[si] = (snum_verts, snum_tris, tris, st, scaled, shader)


    total_verts = sum(s[0] for s in surfaces)
    frames = []
    for f in range(num_frames):
        pos = []
        for snum_verts, _snum_tris, _tris, _st, surf_verts, _sh in surfaces:
            pos.extend(surf_verts[f])
        frames.append(pos)

    model = ModelData()
    model.frames = frames
    base = 0
    per_tri_tex = []
    for snum_verts, snum_tris, tris, st, _surf_verts, shader in surfaces:
        slot = _tex_slot_for_shader(shader, args)
        for a, b, c in tris:
            check(0 <= a < snum_verts and 0 <= b < snum_verts and
                  0 <= c < snum_verts, "MD3: indice de triangulo invalido")
            model.tris.append((base + a, base + b, base + c,
                               st[a], st[b], st[c]))
            per_tri_tex.append(slot)
        base += snum_verts
    if any(t != (args.tex & 0xFF) for t in per_tri_tex):
        model.tex_ids = per_tri_tex
    model.bone_ids = [0] * total_verts
    return model.finalize()


# ---------------------------------------------------------------------------
# IQM (Inter-Quake Model)
# ---------------------------------------------------------------------------
_IQM_FORMATS = {
    0: ("b", 1), 1: ("B", 1), 2: ("h", 2), 3: ("H", 2),
    4: ("i", 4), 5: ("I", 4), 6: ("e", 2), 7: ("f", 4), 8: ("d", 8),
}


def load_iqm(path, args):
    data = read_file(path)
    check(len(data) >= 124, "IQM demasiado corto")
    vals = struct.unpack_from("<16s27I", data, 0)
    magic = vals[0].split(b"\0", 1)[0]
    check(magic == b"INTERQUAKEMODEL", "IQM: magic invalido")
    (version, filesize, flags, num_text, ofs_text, num_meshes, ofs_meshes,
     num_vertexarrays, num_vertexes, ofs_vertexarrays, num_triangles,
     ofs_triangles, ofs_adjacency, num_joints, ofs_joints, num_poses,
     ofs_poses, num_anims, ofs_anims, num_frames, num_framechannels,
     ofs_frames, ofs_bounds, num_comment, ofs_comment, num_extensions,
     ofs_extensions) = vals[1:]
    check(version == 2, "IQM: version no soportada (%d)" % version)
    check(num_vertexes > 0 and num_meshes > 0 and num_triangles > 0,
          "IQM: conteos invalidos")

    arrays = {}
    for i in range(num_vertexarrays):
        atype, aflags, afmt, asize, aoff = struct.unpack_from(
            "<5I", data, ofs_vertexarrays + i * 20)
        arrays[atype] = (afmt, asize, aoff)

    def read_array(atype):
        if atype not in arrays:
            return None
        afmt, asize, aoff = arrays[atype]
        check(afmt in _IQM_FORMATS, "IQM: formato de vertex array invalido")
        fmt, fsize = _IQM_FORMATS[afmt]
        out = []
        unpack = "<" + fmt * asize
        for i in range(num_vertexes):
            out.append(struct.unpack_from(unpack, data,
                                          aoff + i * asize * fsize))
        return out

    positions = read_array(0)
    texcoords = read_array(1)
    blend_idx = read_array(4)
    blend_w = read_array(5)
    check(positions is not None, "IQM: falta POSITION")

    meshes = []
    for i in range(num_meshes):
        mname, material, first_v, num_v, first_t, num_t = struct.unpack_from(
            "<6I", data, ofs_meshes + i * 24)
        meshes.append((first_v, num_v, first_t, num_t))

    tris_all = []
    for i in range(num_triangles):
        tris_all.append(struct.unpack_from("<3I", data,
                                           ofs_triangles + i * 12))

    joints = []
    for i in range(num_joints):
        jname, parent, tx, ty, tz, qx, qy, qz, qw, sx, sy, sz = \
            struct.unpack_from("<Ii3f4f3f", data, ofs_joints + i * 48)
        joints.append((parent, (tx, ty, tz), (qx, qy, qz, qw), (sx, sy, sz)))

    poses = []
    for i in range(num_poses):
        posevals = struct.unpack_from("<iI10f10f", data, ofs_poses + i * 88)
        poses.append(posevals)

    anims = []
    for i in range(num_anims):
        aname, first_frame, aframes, framerate, aflags = struct.unpack_from(
            "<IIIfI", data, ofs_anims + i * 20)
        # name es un offset al string table.
        text = data[ofs_text:ofs_text + num_text] if num_text else b""
        sname = ""
        if text and aname < len(text):
            sname = text[aname:].split(b"\0", 1)[0].decode("utf-8", "replace")
        anims.append((sname, first_frame, aframes, framerate, aflags))

    raw_frames = []
    if num_frames and num_framechannels:
        raw_frames = list(struct.unpack_from(
            "<%dH" % (num_frames * num_framechannels), data, ofs_frames))

    # Mapear indices globales de IQM a un bloque compacto de salida.
    mapping = {}
    out_global = []
    uv = []
    bone = []
    for first_v, num_v, first_t, num_t in meshes:
        for gi in range(first_v, first_v + num_v):
            if gi not in mapping:
                mapping[gi] = len(out_global)
                out_global.append(gi)
                if texcoords is not None and gi < len(texcoords):
                    u, v = texcoords[gi]
                    if args.flip_v:
                        v = 1.0 - v
                    uv.append((u * args.tex_size, v * args.tex_size))
                else:
                    uv.append((0.0, 0.0))
                if blend_idx is not None and gi < len(blend_idx):
                    bone.append(min(255, int(blend_idx[gi][0])))
                else:
                    bone.append(0)

    model_tris = []
    for first_v, num_v, first_t, num_t in meshes:
        for i in range(first_t, first_t + num_t):
            check(0 <= i < len(tris_all), "IQM: triangulo fuera de rango")
            gi = tris_all[i]
            for g in gi:
                if g not in mapping:
                    mapping[g] = len(out_global)
                    out_global.append(g)
                    uv.append((0.0, 0.0))
                    bone.append(0)
            a, b, c = (mapping[gi[0]], mapping[gi[1]], mapping[gi[2]])
            model_tris.append((a, b, c, uv[a], uv[b], uv[c]))

    # Seleccion de animacion.
    selected_anim = None
    if not args.no_anim and anims:
        if args.anim is None:
            selected_anim = anims[0]
        else:
            for a in anims:
                if a[0] == args.anim:
                    selected_anim = a
                    break
            if selected_anim is None:
                names = ", ".join(a[0] for a in anims)
                raise ConvertError("animacion IQM '%s' no encontrada (%s)"
                                   % (args.anim, names))

    model = ModelData()
    model.joints = num_poses if num_poses else num_joints

    def decode_pose_frame(frame_index):
        raw = raw_frames[frame_index * num_framechannels:
                          (frame_index + 1) * num_framechannels]
        locals_ = []
        p = 0
        for pose in poses:
            parent = pose[0]
            mask = pose[1]
            offset = pose[2:12]
            scale = pose[12:22]
            trs = list(offset)
            for c in range(10):
                if mask & (1 << c):
                    check(p < len(raw), "IQM: frame truncado")
                    trs[c] = offset[c] + raw[p] * scale[c]
                    p += 1
            locals_.append((parent, tuple(trs[0:3]), tuple(trs[3:7]),
                            tuple(trs[7:10])))
        return locals_

    def globals_from_locals(locals_):
        cache = {}

        def calc(i, depth=0):
            check(depth <= len(locals_), "IQM: ciclo en la jerarquia de poses")
            if i in cache:
                return cache[i]
            parent, t, r, s = locals_[i]
            local = trs_matrix(t, r, s)
            if parent >= 0:
                check(parent < len(locals_), "IQM: padre de pose invalido")
                cache[i] = mat_mul(calc(parent, depth + 1), local)
            else:
                cache[i] = local
            return cache[i]

        for i in range(len(locals_)):
            calc(i)
        return [cache[i] for i in range(len(locals_))]

    frames_to_emit = [None]
    if selected_anim is not None:
        _name, first_frame, count, _fps, _aflags = selected_anim
        count = min(count, max(0, num_frames - first_frame))
        frames_to_emit = list(range(first_frame, first_frame + count))
        if args.max_frames > 0:
            frames_to_emit = frames_to_emit[:args.max_frames]
        if not frames_to_emit:
            check(first_frame < num_frames, "IQM: animacion sin frames validos")
            frames_to_emit = [first_frame]

    for fi in frames_to_emit:
        if fi is None:
            mat_globals = None
        else:
            locals_ = decode_pose_frame(fi)
            mat_globals = globals_from_locals(locals_)

        pos = []
        for oi, gi in enumerate(out_global):
            p = positions[gi]
            if mat_globals is not None and blend_idx is not None:
                js = blend_idx[gi]
                ws = blend_w[gi] if blend_w is not None else (255, 0, 0, 0)
                total = float(sum(ws))
                if total <= 0.0:
                    total = 255.0
                    ws = (255, 0, 0, 0)
                acc = [0.0, 0.0, 0.0]
                for q in range(4):
                    w = ws[q] / total
                    if w <= 0.0:
                        continue
                    joint = int(js[q])
                    if 0 <= joint < len(mat_globals):
                        tp = mat_point(mat_globals[joint], p)
                        acc[0] += tp[0] * w
                        acc[1] += tp[1] * w
                        acc[2] += tp[2] * w
                pos.append(tuple(acc))
            else:
                pos.append(tuple(p))
        model.frames.append(pos)

    model.tris = model_tris
    model.bone_ids = bone
    if selected_anim is not None:
        sys.stderr.write("IQM: animacion '%s', %d frames\n"
                         % (selected_anim[0], len(model.frames)))
    return model.finalize()


# ---------------------------------------------------------------------------
# Cuantizacion y escritura MDL3
# ---------------------------------------------------------------------------
def quantize_model(model, args):
    frames = model.frames
    num_frames = len(frames)
    num_verts = len(frames[0])
    check(num_verts > 0, "el modelo no tiene vertices")
    check(len(model.tris) > 0, "el modelo no tiene triangulos")
    check(num_frames <= MAX_U16, "demasiados frames (max %d)" % MAX_U16)
    check(num_verts <= MAX_U16, "demasiados vertices por frame")
    check(len(model.tris) <= MAX_U16, "demasiados triangulos")

    scale = float(args.scale)
    check(scale > 0.0, "--scale debe ser > 0")

    # Aplicar escala global.
    scaled = [[(p[0] * scale, p[1] * scale, p[2] * scale) for p in fr]
              for fr in frames]

    if args.pivot is not None:
        origin = tuple(v * scale for v in args.pivot)
    elif args.keep_origin:
        origin = (0.0, 0.0, 0.0)
    else:
        mn = [min(p[i] for fr in scaled for p in fr) for i in range(3)]
        mx = [max(p[i] for fr in scaled for p in fr) for i in range(3)]
        origin = tuple((mn[i] + mx[i]) * 0.5 for i in range(3))

    origin_fx = [int(math.floor(v * 65536.0 + 0.5)) for v in origin]
    for v in origin_fx:
        check(-0x80000000 <= v <= 0x7FFFFFFF,
              "origen fuera de rango 16.16 (modelo demasiado grande)")

    # Escala de cuantizacion por eje.
    qscale = []
    for axis in range(3):
        maxabs = 0.0
        for fr in scaled:
            for p in fr:
                d = abs(p[axis] - origin[axis])
                if d > maxabs:
                    maxabs = d
        if maxabs <= 0.0:
            q = 65536
        else:
            q = int(math.ceil(maxabs * 65536.0 / MAX_I16))
            if q < 1:
                q = 1
        check(q <= 0x7FFFFFFF, "modelo demasiado grande para int16")
        qscale.append(q)

    qframes = []
    for fr in scaled:
        qf = []
        for p in fr:
            q = []
            for axis in range(3):
                v = (p[axis] - origin[axis]) * 65536.0 / qscale[axis]
                iv = int(math.floor(v + 0.5))
                if iv > MAX_I16:
                    iv = MAX_I16
                elif iv < -MAX_I16:
                    iv = -MAX_I16
                q.append(iv)
            qf.append(tuple(q))
        qframes.append(qf)

    # UV 12.4. Se conserva el teselado (puede exceder 0..tex_size).
    qtris = []
    for ti, (i, j, k, uv0, uv1, uv2) in enumerate(model.tris):
        uvs = []
        for u, v in (uv0, uv1, uv2):
            iu = int(math.floor(u * 16.0 + 0.5))
            iv = int(math.floor(v * 16.0 + 0.5))
            iu = max(-32768, min(32767, iu))
            iv = max(-32768, min(32767, iv))
            uvs.append((iu, iv))
        flags = 0
        tex_slot = 0
        if model.tex_ids:
            tex_slot = int(model.tex_ids[ti]) & 0xFF
            if tex_slot != (int(args.tex) & 0xFF):
                flags |= 4          # MW_MDL_TRI_TEX
        qtris.append((i, j, k, flags, tex_slot, uvs))

    return qframes, qtris, origin_fx, qscale


def normalize_winding(qframes, qtris):
    """Normaliza el winding por componentes conexas (BFS).

    Para componentes cerrados (todas las aristas compartidas por exactamente
    2 triangulos), asegura volumen firmado positivo (normales hacia afuera).
    Para componentes abiertos/no-manifold, marca MW_MDL_TRI_TWO_SIDED (bit 0)
    para evitar agujeros al activar backface culling.
    """
    from collections import defaultdict, deque

    verts = qframes[0]
    tris = [[t[0], t[1], t[2], t[3], t[4], list(t[5])] for t in qtris]
    edge_map = defaultdict(list)

    for ti, t in enumerate(tris):
        i, j, k = t[0], t[1], t[2]
        for a, b in ((i, j), (j, k), (k, i)):
            key = (a, b) if a < b else (b, a)
            edge_map[key].append((ti, a, b))

    visited = [False] * len(tris)
    flipped = 0
    closed_comps = 0
    open_comps = 0

    for start in range(len(tris)):
        if visited[start]:
            continue
        comp = []
        queue = deque([start])
        visited[start] = True
        while queue:
            cur = queue.popleft()
            comp.append(cur)
            ci, cj, ck = tris[cur][0], tris[cur][1], tris[cur][2]
            for a, b in ((ci, cj), (cj, ck), (ck, ci)):
                key = (a, b) if a < b else (b, a)
                inc = edge_map[key]
                if len(inc) != 2:
                    continue
                for nti, na, nb in inc:
                    if nti == cur or visited[nti]:
                        continue
                    # Si la arista compartida tiene la misma direccion en ambos
                    # triangulos, invertimos el vecino.
                    # Nota: buscamos la direccion actual de 'key' en tris[nti].
                    ni, nj, nk = tris[nti][0], tris[nti][1], tris[nti][2]
                    same_dir = False
                    for ea, eb in ((ni, nj), (nj, nk), (nk, ni)):
                        if ea == a and eb == b:
                            same_dir = True
                            break
                    if same_dir:
                        tris[nti][1], tris[nti][2] = tris[nti][2], tris[nti][1]
                        tris[nti][5][1], tris[nti][5][2] = (
                            tris[nti][5][2], tris[nti][5][1])
                        flipped += 1
                    visited[nti] = True
                    queue.append(nti)

        is_closed = True
        for ti in comp:
            ci, cj, ck = tris[ti][0], tris[ti][1], tris[ti][2]
            for a, b in ((ci, cj), (cj, ck), (ck, ci)):
                key = (a, b) if a < b else (b, a)
                if len(edge_map[key]) != 2:
                    is_closed = False
                    break
            if not is_closed:
                break

        if is_closed:
            closed_comps += 1
            vol6 = 0
            for ti in comp:
                v0 = verts[tris[ti][0]]
                v1 = verts[tris[ti][1]]
                v2 = verts[tris[ti][2]]
                cx = v1[1] * v2[2] - v1[2] * v2[1]
                cy = v1[2] * v2[0] - v1[0] * v2[2]
                cz = v1[0] * v2[1] - v1[1] * v2[0]
                vol6 += v0[0] * cx + v0[1] * cy + v0[2] * cz
            if vol6 < 0:
                for ti in comp:
                    tris[ti][1], tris[ti][2] = tris[ti][2], tris[ti][1]
                    tris[ti][5][1], tris[ti][5][2] = (
                        tris[ti][5][2], tris[ti][5][1])
                    flipped += 1
        else:
            open_comps += 1
            for ti in comp:
                tris[ti][3] |= 1  # MW_MDL_TRI_TWO_SIDED

    out = [(t[0], t[1], t[2], t[3], t[4], t[5]) for t in tris]
    return out, {
        "flipped": flipped,
        "closed_components": closed_comps,
        "open_components": open_comps,
    }


def write_mdl(path, qframes, qtris, origin_fx, qscale, joints, bone_ids,
              args):
    num_frames = len(qframes)
    num_verts = len(qframes[0])
    num_tris = len(qtris)
    num_bones = min(joints, MAX_U16)
    flags = 0
    if num_frames > 1:
        flags |= FLAG_KEYFRAMES
    if num_bones > 0:
        flags |= FLAG_BONES

    off_tris = HEADER_SIZE
    off_frames = off_tris + num_tris * TRI_SIZE
    off_verts = off_frames + num_frames * FRAME_SIZE
    total = off_verts + num_frames * num_verts * VERT_SIZE

    ep = ">" if getattr(args, "endian", "little") == "big" else "<"
    buf = bytearray(total)
    header = struct.pack(ep + "IHHHHHHB3x",
                         MAGIC, VERSION, flags, num_verts, num_tris,
                         num_frames, num_bones, args.tex & 0xFF)
    header += struct.pack(ep + "3i", *qscale)
    header += struct.pack(ep + "3i", *origin_fx)
    header += struct.pack(ep + "3I", off_tris, off_frames, off_verts)
    check(len(header) == HEADER_SIZE, "cabecera interna mal formada")
    buf[0:HEADER_SIZE] = header

    off = off_tris
    for i, j, k, tflags, tex_slot, uvs in qtris:
        struct.pack_into(ep + "HHHBBhhhhhh", buf, off,
                         i, j, k, tflags, tex_slot,
                         uvs[0][0], uvs[1][0], uvs[2][0],
                         uvs[0][1], uvs[1][1], uvs[2][1])
        off += TRI_SIZE

    for f, qf in enumerate(qframes):
        mn = [min(p[a] for p in qf) for a in range(3)]
        mx = [max(p[a] for p in qf) for a in range(3)]
        struct.pack_into(ep + "hhh hhh I", buf, off_frames + f * FRAME_SIZE,
                         mn[0], mn[1], mn[2], mx[0], mx[1], mx[2],
                         f * num_verts)

    off = off_verts
    for f, qf in enumerate(qframes):
        for vi, p in enumerate(qf):
            light = max(0, min(15, int(args.light)))
            bone = 0
            if bone_ids is not None and vi < len(bone_ids):
                bone = min(255, int(bone_ids[vi]))
            struct.pack_into(ep + "hhhBB", buf, off, p[0], p[1], p[2],
                             light, bone)
            off += VERT_SIZE

    with open(path, "wb") as fh:
        fh.write(buf)

    return {
        "frames": num_frames,
        "verts": num_verts,
        "tris": num_tris,
        "bones": num_bones,
        "bytes": total,
    }


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
def parse_pivot(text):
    if text is None:
        return None
    parts = text.replace(";", ",").split(",")
    check(len(parts) == 3, "--pivot espera x,y,z")
    return tuple(float(p) for p in parts)


def main(argv=None):
    p = argparse.ArgumentParser(
        description="Convierte modelos 3D estandar a MDL3 (modelo.bin) "
                    "para MOTOR3D.")
    p.add_argument("input", help="archivo .gltf/.glb/.obj/.md2/.md3/.iqm")
    p.add_argument("-o", "--output", help="salida .mdl (por defecto: entrada.mdl)")
    p.add_argument("--format", choices=["obj", "gltf", "glb", "md2", "md3", "iqm"],
                   help="forzar formato (por defecto: extension)")
    p.add_argument("--tex", type=int, default=MW_TEX_MODEL,
                   help="indice de textura del motor (0..255, por defecto %d)"
                        % MW_TEX_MODEL)
    p.add_argument("--tex-map", default=None,
                   help="JSON {nombre_sin_extension: indice_textura} para MD3 "
                        "con varios materiales")
    p.add_argument("--tex-size", type=float, default=64.0,
                   help="tamano de textura para UV normalizadas (defecto 64)")
    p.add_argument("--scale", type=float, default=None,
                   help="escala de unidades de entrada a unidades de mundo")
    p.add_argument("--pivot", default=None,
                   help="pivote x,y,z en unidades de entrada (defecto: centro)")
    p.add_argument("--keep-origin", action="store_true",
                   help="no centrar: usar el origen del archivo")
    p.add_argument("--light", type=int, default=15,
                   help="iluminacion horneada 0..15 (defecto 15)")
    p.add_argument("--fps", type=float, default=15.0,
                   help="muestreo de animaciones glTF (defecto 15)")
    p.add_argument("--max-frames", type=int, default=0,
                   help="limite de frames de animacion (0 = todos)")
    p.add_argument("--anim", default=None,
                   help="nombre de animacion glTF/IQM, o 'all' (defecto: primera)")
    p.add_argument("--no-anim", action="store_true",
                   help="exportar solo la pose estatica")
    p.add_argument("--flip-v", dest="flip_v", action="store_true",
                   help="invertir coordenada V")
    p.add_argument("--no-flip-v", dest="flip_v", action="store_false",
                   help="no invertir coordenada V")
    p.set_defaults(flip_v=None)
    p.add_argument("--endian", choices=["little", "big"], default="little",
                   help="orden de bytes de salida MDL3 (little para PC/PS1/DOS, "
                        "big para N64)")
    p.add_argument("--fix-winding", action="store_true",
                   help="normalizar winding por componentes conexas y reportar "
                        "mallas cerradas/abiertas")
    p.add_argument("-q", "--quiet", action="store_true")

    args = p.parse_args(argv)

    ext = (args.format or os.path.splitext(args.input)[1].lstrip(".")).lower()
    if ext not in ("obj", "gltf", "glb", "md2", "md3", "iqm"):
        raise ConvertError(
            "formato '%s' no soportado. Use OBJ, glTF/GLB, MD2, MD3 o IQM "
            "(FBX/Collada deben exportarse desde Blender)." % ext)

    check(args.tex_size > 0, "--tex-size debe ser > 0")
    check(0 <= args.tex <= 255, "--tex debe estar en 0..255")
    check(0 <= args.light <= 15, "--light debe estar en 0..15")

    if args.scale is None:
        args.scale = DEFAULT_SCALE[ext]
    if args.flip_v is None:
        args.flip_v = DEFAULT_FLIP_V[ext]
    args.pivot = parse_pivot(args.pivot)

    tex_map_path = args.tex_map
    args.tex_map = {}
    if tex_map_path:
        with open(tex_map_path, "r", encoding="utf-8") as fh:
            raw_map = json.load(fh)
        check(isinstance(raw_map, dict), "--tex-map debe ser un objeto JSON")
        args.tex_map = {str(k).lower(): int(v) for k, v in raw_map.items()}
        for slot in args.tex_map.values():
            check(0 <= slot <= 255, "indice de textura fuera de 0..255")

    if not args.output:
        args.output = os.path.splitext(args.input)[0] + ".mdl"

    try:
        if ext == "obj":
            model = load_obj(args.input, args)
        elif ext in ("gltf", "glb"):
            model = load_gltf(args.input, args)
        elif ext == "md2":
            model = load_md2(args.input, args)
        elif ext == "md3":
            model = load_md3(args.input, args)
        else:
            model = load_iqm(args.input, args)

        qframes, qtris, origin_fx, qscale = quantize_model(model, args)
        winding_stats = None
        if args.fix_winding:
            qtris, winding_stats = normalize_winding(qframes, qtris)
        stats = write_mdl(args.output, qframes, qtris, origin_fx, qscale,
                          model.joints, model.bone_ids, args)
    except ConvertError as e:
        sys.stderr.write("mw_conv: %s\n" % e)
        return 1
    except (OSError, struct.error, ValueError, KeyError, IndexError) as e:
        sys.stderr.write("mw_conv: error procesando %s: %s\n" % (args.input, e))
        return 1

    if not args.quiet:
        print("mw_conv: %s -> %s" % (args.input, args.output))
        print("  frames=%d verts=%d tris=%d bones=%d bytes=%d"
              % (stats["frames"], stats["verts"], stats["tris"],
                 stats["bones"], stats["bytes"]))
        print("  escala=(%d,%d,%d) origen16.16=(%d,%d,%d)"
              % (qscale[0], qscale[1], qscale[2],
                 origin_fx[0], origin_fx[1], origin_fx[2]))
        if winding_stats is not None:
            print("  winding: flipped=%d closed=%d open=%d"
                  % (winding_stats["flipped"],
                     winding_stats["closed_components"],
                     winding_stats["open_components"]))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except ConvertError as exc:
        sys.stderr.write("mw_conv: %s\n" % exc)
        sys.exit(1)
