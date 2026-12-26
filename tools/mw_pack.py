#!/usr/bin/env python3
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""
mw_pack.py - empaqueta assets en un MWPK para MOTOR3D.

Formato (little-endian):
  cabecera 16 bytes: "MWPK", u16 version, u16 count, u32 data_off, u32 reserved
  entrada 32 bytes: char name[16], u32 offset, u32 size, u32 raw_size,
                    u8 type, u8 flags, u16 reserved
  datos alineados a 4 bytes.

Compresion opcional (flags excluyentes):
  RLE  (1): byte != 0 literal; 00 00 = cero literal; 00 n v = repite v n.
  LZSS (2): bandera de 8 bits + 8 tokens. Bit 1 = literal (1 byte);
            bit 0 = pareja de 2 bytes: offset 12 bits (ventana 4095) y
            longitud 4 bits + 3 (3..18) contra la salida ya decodificada.

Uso:
  python tools/mw_pack.py build/assets.mwpk assets/models/demo.mdl
  python tools/mw_pack.py build/assets.mwpk --rle assets/models/*.mdl
  python tools/mw_pack.py build/assets.mwpk --lzss assets/models/*.mdl
  python tools/mw_pack.py build/assets.mwpk --list build/assets.mwpk
"""
import argparse
import glob
import os
import struct
import sys

MAGIC = 0x4B50574D      # "MWPK" en little-endian
VERSION = 1
NAME_SIZE = 16
HEADER_SIZE = 16
ENTRY_SIZE = 32
FLAG_RLE = 1
FLAG_LZSS = 2

TYPE_BY_EXT = {
    ".mdl": 1,
    ".mwtex": 2,
    ".wav": 3,
    ".fnt": 4,
}


def rle_encode(data):
    out = bytearray()
    n = len(data)
    i = 0
    while i < n:
        b = data[i]
        run = 1
        while i + run < n and data[i + run] == b and run < 255:
            run += 1
        if b == 0:
            if run == 1:
                out += b"\x00\x00"
            else:
                out += bytes((0, run, 0))
        else:
            out += bytes((b,)) * run
        i += run
    return bytes(out)


def rle_decode(data, raw_size):
    out = bytearray()
    i = 0
    while i < len(data):
        b = data[i]
        i += 1
        if b:
            out.append(b)
            continue
        if i >= len(data):
            raise ValueError("RLE truncado")
        n = data[i]
        i += 1
        if n == 0:
            out.append(0)
        else:
            if i >= len(data):
                raise ValueError("RLE truncado")
            out += bytes((data[i],)) * n
            i += 1
    if len(out) != raw_size:
        raise ValueError("RLE: tamano %d != %d" % (len(out), raw_size))
    return bytes(out)


def lzss_encode(data):
    """LZSS greedy con ventana 4095 y longitud 3..18."""
    out = bytearray()
    n = len(data)
    window = 4095
    min_len, max_len = 3, 18
    head = {}
    prev = [-1] * n
    flags_pos = 0
    bits = 0
    i = 0

    while i < n:
        if bits == 0:
            flags_pos = len(out)
            out.append(0)
            bits = 8

        best_len = 0
        best_off = 0
        if i + min_len <= n:
            cand = head.get(data[i:i + min_len], -1)
            tries = 0
            limit = min(max_len, n - i)
            while cand >= 0 and i - cand <= window and tries < 64:
                l = min_len
                while l < limit and data[cand + l] == data[i + l]:
                    l += 1
                if l > best_len:
                    best_len = l
                    best_off = i - cand
                    if l == limit:
                        break
                cand = prev[cand]
                tries += 1

        if best_len >= min_len:
            out.append(best_off & 0xFF)
            out.append((((best_off >> 8) & 0x0F) << 4) | (best_len - min_len))
            end = i + best_len
            while i < end:
                if i + min_len <= n:
                    key = data[i:i + min_len]
                    prev[i] = head.get(key, -1)
                    head[key] = i
                i += 1
        else:
            out[flags_pos] |= 1 << (bits - 1)
            out.append(data[i])
            if i + min_len <= n:
                key = data[i:i + min_len]
                prev[i] = head.get(key, -1)
                head[key] = i
            i += 1

        bits -= 1

    return bytes(out)


def lzss_decode(data, raw_size):
    out = bytearray()
    i = 0
    bits = 0
    flags = 0
    while i < len(data) and len(out) < raw_size:
        if bits == 0:
            flags = data[i]
            i += 1
            bits = 8
        if flags & 0x80:
            if i >= len(data):
                raise ValueError("LZSS truncado")
            out.append(data[i])
            i += 1
        else:
            if i + 1 >= len(data):
                raise ValueError("LZSS truncado")
            off = data[i] | ((data[i + 1] & 0xF0) << 4)
            length = (data[i + 1] & 0x0F) + 3
            i += 2
            if off == 0 or off > len(out):
                raise ValueError("LZSS offset invalido")
            for _ in range(length):
                out.append(out[-off])
        flags = (flags << 1) & 0xFF
        bits -= 1
    if len(out) != raw_size:
        raise ValueError("LZSS: tamano %d != %d" % (len(out), raw_size))
    return bytes(out)


def entry_name(path):
    name = os.path.basename(path).upper()
    if len(name) > NAME_SIZE - 1:
        name = name[:NAME_SIZE - 1]
    return name.encode("ascii", "replace")


def build(paths, out_path, method):
    entries = []
    blobs = []
    for path in paths:
        with open(path, "rb") as f:
            raw = f.read()
        if method == "rle":
            stored, flags = rle_encode(raw), FLAG_RLE
        elif method == "lzss":
            stored, flags = lzss_encode(raw), FLAG_LZSS
        else:
            stored, flags = raw, 0
        if flags and len(stored) >= len(raw):
            stored, flags = raw, 0
        ext = os.path.splitext(path)[1].lower()
        entries.append((entry_name(path), len(stored), len(raw),
                        TYPE_BY_EXT.get(ext, 0), flags))
        blobs.append(stored)
        print("%-16s raw %6d  stored %6d  %s" % (
            entry_name(path).decode("ascii", "replace"), len(raw), len(stored),
            "RLE" if flags == FLAG_RLE else ("LZSS" if flags == FLAG_LZSS else "-")))

    data_off = HEADER_SIZE + ENTRY_SIZE * len(entries)
    offset = data_off
    table = bytearray()
    payload = bytearray()
    for (name, size, raw_size, type_, flags), blob in zip(entries, blobs):
        pad = (-offset) % 4
        payload += b"\x00" * pad
        offset += pad
        table += struct.pack("<16sIIIBBH", name, offset, size, raw_size,
                             type_, flags, 0)
        payload += blob
        offset += len(blob)

    with open(out_path, "wb") as f:
        f.write(struct.pack("<IHHII", MAGIC, VERSION, len(entries), data_off, 0))
        f.write(table)
        f.write(payload)
    print("escrito %s (%d entradas, %d bytes)" % (
        out_path, len(entries), data_off + len(payload)))


def list_pack(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < HEADER_SIZE:
        raise ValueError("pack truncado")
    magic, version, count, data_off, _ = struct.unpack_from("<IHHII", data, 0)
    if magic != MAGIC or version != VERSION:
        raise ValueError("no es un MWPK version 1")
    print("%s: %d entradas, datos en %d" % (path, count, data_off))
    for i in range(count):
        off = HEADER_SIZE + i * ENTRY_SIZE
        name, eoff, size, raw, type_, flags, _ = struct.unpack_from(
            "<16sIIIBBH", data, off)
        name = name.split(b"\x00", 1)[0].decode("ascii", "replace")
        label = ("RLE" if flags & FLAG_RLE else
                 ("LZSS" if flags & FLAG_LZSS else "-"))
        print("  %-16s tipo %d  %6d -> %6d  %s" % (
            name, type_, size, raw, label))
        stored = data[eoff:eoff + size]
        if flags & FLAG_RLE:
            rle_decode(stored, raw)
        elif flags & FLAG_LZSS:
            lzss_decode(stored, raw)
        elif len(stored) != raw:
            raise ValueError("entrada %s truncada" % name)


def main(argv):
    ap = argparse.ArgumentParser(
        description="Empaqueta assets en un MWPK para MOTOR3D.")
    ap.add_argument("pack", help="archivo .mwpk de salida (o de entrada con --list)")
    ap.add_argument("files", nargs="*", help="assets a empaquetar")
    group = ap.add_mutually_exclusive_group()
    group.add_argument("--rle", action="store_true",
                       help="comprime con RLE si reduce")
    group.add_argument("--lzss", action="store_true",
                       help="comprime con LZSS si reduce")
    ap.add_argument("--list", action="store_true", help="lista y valida un pack")
    args = ap.parse_args(argv)

    if args.list:
        list_pack(args.pack)
        return 0

    paths = []
    for pattern in args.files:
        matched = glob.glob(pattern)
        paths.extend(matched if matched else [pattern])
    if not paths:
        ap.error("faltan assets")

    for path in paths:
        if not os.path.isfile(path):
            ap.error("no existe %s" % path)

    method = "rle" if args.rle else ("lzss" if args.lzss else None)
    build(paths, args.pack, method)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
