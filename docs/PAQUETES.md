# MWPK Asset Packages

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

Binary format for bundling engine assets into a single file. The reader
lives in `src/core/mw_pack.c` and the packing tool in `tools/mw_pack.py`.

## 1. Structure

Everything is little-endian.

```text
header (16 bytes)
  u32 magic        "MWPK" (0x4B50574D when read as u32)
  u16 version      1
  u16 count        number of entries (1..4096)
  u32 data_offset  start of data
  u32 reserved     0

entries (32 bytes each, after the header)
  char name[16]    ASCII name, NUL included
  u32  offset      start of data within the pack
  u32  size        stored bytes
  u32  raw_size    bytes after decompression
  u8   type        0 data, 1 model, 2 texture, 3 audio, 4 font
  u8   flags       bit 0 = RLE, bit 1 = LZSS (mutually exclusive)
  u16  reserved    0

data (4-byte aligned)
```

The reader validates that the table fits inside the file, that each entry does
not run past the buffer, that `raw_size` is non-zero, that `size <= raw_size`,
and that an uncompressed entry has `size == raw_size`. It returns pointers into
the original buffer: it does not allocate memory.

## 2. Compression

Only used when it reduces size, and an entry uses RLE **or** LZSS, never both.

### RLE (flag 1)

```text
byte != 0        literal
00 00            single literal zero
00 n v           repeats v n times (n = 1..255)
```

### LZSS (flag 2)

4,095-byte window and length 3..18 against the already-decoded output:

```text
8-bit flag + 8 tokens
bit 1            literal: 1 byte
bit 0            pair: 2 bytes
                 byte0 = low 8 bits of offset
                 byte1 = (high 4 bits of offset << 4) | (length - 3)
```

Flag bits are consumed from most significant to least significant. Overlapping
matches (offset smaller than length) are allowed, which is useful for runs.

Both decoders are bounded by destination capacity and require the output to
measure exactly `raw_size`; a truncated stream, an invalid offset, or
insufficient capacity return 0 and do not write out of bounds.

## 3. Usage

```powershell
# Pack (entry name = uppercase basename)
python tools/mw_pack.py build/assets.mwpk --rle assets/models/demo.mdl
python tools/mw_pack.py build/assets.mwpk --lzss assets/models/demo.mdl

# Validate and list
python tools/mw_pack.py build/assets.mwpk --list

# Load in the engine (desktop or headless)
build/motor3d.exe --scene 3 --pack build/assets.mwpk
```

The platform owns the pack buffer (`mw_pack_load_file`) and registers it with
`mw_pack_set_global`. `mw_model_load_file` checks the global pack first by path
and case-insensitive basename; if it does not find the entry, it falls back to
the filesystem. This lets the same game run with loose assets during
development or packed assets in distribution.

On DOS the pack is not loaded by default: the executable keeps `DEMO.MDL` as a
loose file and the reader compiles without reserving the 512 KB buffer.

## 4. Tests

```powershell
build/mw3d_headless.exe --packtest
```

Verifies opening, exact and basename lookup, raw reads, RLE, LZSS (roundtrip
with a reference encoder), small destination buffer, corrupted magic, truncated
streams, RLE+LZSS flags, and an empty pack.
