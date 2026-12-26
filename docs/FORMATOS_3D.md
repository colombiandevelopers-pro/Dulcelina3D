# 3D Formats and MDL3 Pipeline

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

This document implements the plan from `docs/modelos 3d soportados.txt`:

- **Runtime (MOTOR3D / PS1 / DOS):** only loads `modelo.bin` (`MDL3` format).
  There is no JSON, text parsing, or decompression at runtime.
- **PC Tool (`mw_conv.py`):** imports the recommended standard formats and
  writes the quantized binary.
- **Zero `malloc`:** the `.mdl` is read once into `mw_arena` and interpreted
  via casts.

```text
 glTF 2.0 (.gltf/.glb) ─┐
 Wavefront .obj ────────┤
 Quake 2 .md2 ──────────┼──> tools/mw_conv.py ──> assets/*.mdl
 Quake 3 .md3 ──────────┤        (PC, offline)      (MDL3 binary)
 IQM .iqm ──────────────┘                                │
                                                         v
                                      mw_arena + mw_model_bind/mw_model_draw
```

## 1. Input Formats

| Format | Use in MOTOR3D | What the converter does |
|---|---|---|
| **glTF 2.0** `.gltf` / `.glb` | Primary standard: static meshes, hierarchies, and skeletal animation. | Reads nodes, meshes, `POSITION`, `TEXCOORD_0`, `JOINTS_0`, `WEIGHTS_0`, `skins`, and animation channels; bakes frames. |
| **Wavefront OBJ** `.obj` | Static props, architectural pieces, mesh tests. | Triangulates faces, reads `v`/`vt`; ignores `mtl`, normals, and groups. |
| **Quake 2 MD2** `.md2` | Characters with vertex animation. | Reads all compressed frames, the skin UV table, and converts Z-up to Y-up. |
| **Quake 3 MD3** `.md3` | Characters and props with surfaces and frames. | Merges surfaces, reads frames, per-surface int16 vertices/UVs, and converts Z-up to Y-up. |
| **IQM** `.iqm` | Characters with rigid bones and skeletal animation. | Reads bones, poses, animations, and weights; applies skinning and bakes frames. |

**Intentionally unsupported:** FBX (`.fbx`) and Collada (`.dae`). They require
huge SDKs/parsers. In Blender, export to **glTF** or **IQM** and convert with
this tool.

### Coordinate Conversion

- OBJ, glTF, and GLB already use **Y up**.
- MD2 and MD3 use **Z up**; the converter applies `(x, y, z) -> (x, z, -y)`.
- The default scale for MD2/MD3 is `0.0254` (1 Quake unit ≈ 1 inch). It can be
  changed with `--scale`.
- OBJ flips V by default (bottom-left origin). glTF does not. IQM does (OpenGL
  convention). Can be forced with `--flip-v` / `--no-flip-v`.

## 2. MDL3 Binary Format

### 2.1 Corrections Relative to the Original Document

The original models document contained three size/formula errors that have been
corrected in the implementation (the format concept remains the same):

| Item | Document | Implementation |
|---|---|---|
| Magic | `0x4D444C33` ("MDL3" in little-endian) | `0x334C444D`, which on disk **is** `4D 44 4C 33` (`"MDL3"`). The old value is still accepted when reading. |
| Header | 48 bytes | **56 bytes** (its actual fields total 56). |
| Triangle | 16 bytes | **20 bytes**: 3 indices + flags + 3 U UVs + 3 V UVs, all UVs `int16`. |
| Scale | `pos_fx = vert.x * scale >> 16` | `local_fx = vert.x * scale`, with `scale` already expressed as a 16.16 step per quantized unit (relative to pivot). |
| UV | 12.4 (1/16 texel) | Same: `value 16 = 1 texel`. |

Why 20 bytes: the document wanted **per-triangle** UVs (for seams without
duplicating animated vertices) plus `flags`; 3 indices (6) + flags/pad (2) + U
(6) + V (6) = 20.

### 2.2 Layout

All offsets are multiples of 4 and measured from the start of the file.

| Offset | Block | Size |
|---:|---|---:|
| 0 | `mw_mdl_header` | 56 |
| `off_tris` | `mw_mdl_tri[num_tris]` | 20 × triangles |
| `off_frames` | `mw_mdl_frame[num_frames]` | 16 × frames |
| `off_verts` | `mw_mdl_vert[num_frames × num_verts]` | 8 × vertices |

### 2.3 Header (56 bytes)

```c
typedef struct {
    u32 magic;          /* 0x334C444D = "MDL3" */
    u16 version;        /* 1 */
    u16 flags;          /* KEYFRAMES / BONES / COLORKEY */

    u16 num_verts;      /* vertices per frame */
    u16 num_tris;
    u16 num_frames;     /* >= 1 */
    u16 num_bones;

    u8  tex_id;         /* engine texture index */
    u8  pad0[3];

    s32 scale[3];       /* 16.16 step per axis: pos_fx = q * scale */
    s32 origin[3];      /* center/pivot 16.16 */

    u32 off_tris;
    u32 off_frames;
    u32 off_verts;
} mw_mdl_header;
```

### 2.4 Triangle (20 bytes)

```c
typedef struct {
    u16 v[3];           /* indices 0..num_verts-1 */
    u8  flags;          /* 1 double-sided, 2 no fog, 4 per-tri texture */
    u8  pad;            /* if flags & 4: texture index */
    s16 u[3];           /* U in 1/16 texel */
    s16 v_tex[3];       /* V in 1/16 texel */
} mw_mdl_tri;
```

Flag `4` (`MW_MDL_TRI_TEX`) enables **multi-material without changing triangle
size**: `pad` stores the texture index for that triangle. If unset,
`header.tex_id` is used. Thus an MD3 with multiple surfaces/textures is drawn
from a single `MDL3` block and `mw_model_draw` selects the texture per
triangle.

### 2.5 Frame and Vertex

```c
typedef struct {
    s16 bmin[3];        /* frame AABB in quantized units */
    s16 bmax[3];
    u32 first_vert;     /* index into global vertex array */
} mw_mdl_frame;         /* 16 bytes */

typedef struct {
    s16 x, y, z;        /* quantized position */
    u8  light;          /* baked lighting 0..15 */
    u8  bone_id;        /* rigid bone (weapons/parts) */
} mw_mdl_vert;          /* 8 bytes */
```

The local position (relative to the pivot) and world position are reconstructed
as:

```c
local_fx = (int32_t)vert[axis] * header.scale[axis];
world_fx = pose.pos[axis] + (R * local)[axis];
```

`header.origin` stores the pivot/center in the model's original space (useful
for tools and for reconstructing the absolute position). The converter centers
the model on its AABB or uses `--pivot`, chooses for each axis the smallest
step that keeps `|vert| <= 32767`, and leaves vertices relative to that pivot.
This utilizes the full `int16` range and preserves sub-millimeter precision.

### 2.6 Animation

`num_frames = 1` is a static model. For vertex animation (MD2, MD3, or baked
glTF/IQM), each frame has `num_verts` consecutive vertices and
`first_vert = frame * num_verts`. Bones are not evaluated at runtime: the
converter bakes each frame's pose and fills `bone_id` with the dominant bone
for future rigid attachments.

### 2.7 External `MWTX` Textures

`tools/mw_texgen.py` converts PCX/JPG/PNG/BMP into an indexed binary:

```text
offset 0  : "MWTX"
offset 4  : u16 version (1)
offset 6  : u16 flags (bit 0 = masked)
offset 8  : u16 width   (power of 2, 8..256)
offset 10 : u16 height  (power of 2, 8..256)
offset 12 : u32 data_size (width * height)
offset 16 : u8  pixels[data_size]  (engine palette indices)
```

The image is downscaled with a box filter (PCX) or System.Drawing (JPG/PNG) and
quantized to the fixed 256-color palette. The runtime loads it into an
`MW_TEX_*` slot with `mw_texture_load_mwtex()`; software samples it as 8bpp and
OpenGL uploads it to RGBA using the same palette (matching look in both
backends). Scene 3 uses:

| Slot | File |
|---:|---|
| 12 | `assets/models/trooper/trooper.mwtex` |
| 13 | `assets/models/br_ambulance/br_flashers.mwtex` |
| 14 | `assets/models/br_ambulance/br_ambutires.mwtex` |
| 15 | `assets/models/br_ambulance/br_ambulance2.mwtex` |
| 16 | `assets/models/br_ambulance/br_ambulance1.mwtex` |
| 17 | `assets/models/br_ambulance/br_ambuwindows.mwtex` |

`--size 128` is the recommended size: converter UVs scale with
`--tex-size 128`. The assets in `demo.mdl` continue to use procedural texture
11.

## 3. Using `mw_conv.py`

```powershell
# glTF / GLB
python tools/mw_conv.py assets/models/robot.glb -o assets/models/robot.mdl --tex 11

# glTF with a specific animation, sampled at 15 fps
python tools/mw_conv.py personaje.gltf -o personaje.mdl --anim Walk --fps 15

# Static (no animation)
python tools/mw_conv.py personaje.glb -o personaje.mdl --no-anim

# OBJ
python tools/mw_conv.py props/silla.obj -o assets/models/silla.mdl --tex 11

# MD2 / MD3 (Quake scale -> world)
python tools/mw_conv.py enemigo.md2 -o enemigo.mdl --tex 12 --tex-size 128 --scale 0.0254
python tools/mw_conv.py arma.md3 -o arma.mdl --tex 16 --tex-size 128 --scale 0.0254 \
    --tex-map assets/models/arma/textures.json

# External texture
python tools/mw_texgen.py assets/models/mi_textura.jpg -o mi_textura.mwtex --size 128

# IQM
python tools/mw_conv.py npc.iqm -o npc.mdl --tex 11 --anim Idle
```

Main options:

| Option | Description |
|---|---|
| `-o`, `--output` | `.mdl` output (default: same path with `.mdl` extension). |
| `--format` | force `obj`, `gltf`, `glb`, `md2`, `md3`, or `iqm`. |
| `--tex N` | engine texture index (0..255). Default 11 (`MW_TEX_MODEL`). |
| `--tex-map JSON` | map `{"name_without_extension": index}` for multi-material MD3. |
| `--tex-size N` | texture size for normalized UVs (default 64). |
| `--scale S` | input units -> world units. |
| `--pivot x,y,z` | pivot in input units (otherwise AABB center). |
| `--keep-origin` | do not recenter; keep the file's origin. |
| `--light 0..15` | baked per-vertex lighting (default 15). |
| `--fps N` | sampling rate for glTF animations (default 15). |
| `--max-frames N` | frame limit (0 = all). |
| `--anim NAME` | glTF/IQM animation by name; `all` for all. |
| `--no-anim` | export only the static/bind pose. |
| `--flip-v` / `--no-flip-v` | explicit V coordinate control. |

The converter prints a summary with frames, vertices, triangles, size, and the
scale/origin used.

## 4. Runtime

`src/render/mw_model.h` and `mw_model.c` implement loading and drawing:

```c
#include "mw_model.h"

static u8 model_mem[96 * 1024];
static mw_arena model_arena;
static mw_model_asset model;

mw_arena_init(&model_arena, model_mem, sizeof(model_mem));
if (!mw_model_load_file(&model, &model_arena, "assets/models/demo.mdl"))
    /* no model: the scene keeps running */;

mw_model_pose pose;
pose.pos = mw_vec3_make(FX(0), FX(0), FX(0));
pose.yaw = 512;
pose.pitch = 0;
pose.roll = 0;
pose.scale = FX_ONE;

/* frame, pose, global shade, fog, texture (-1 = header texture) */
mw_model_draw(&model, 0, &pose, 15, 0, -1);
```

- `mw_model_bind()` validates magic, version, counts, alignment, and that all
  blocks fit inside the file before exposing pointers.
- `mw_model_load_file()` performs a single read into `mw_arena`.
- `mw_model_bounds()` returns the frame AABB relative to the pivot, for
  grounding the model or culling.
- The rasterizer receives normal `mw_render_tri` triangles; there is no
  special pipeline and geometry is not duplicated.

### 4.1 Living-World Models

`tools/gen_world_models.py` generates low-poly OBJ meshes (`house`, `car`,
`plane`, `boat`) in `assets/models/world/` and converts them to MDL3 using the
engine's procedural textures (wall, model, snow, and wall B). The living world
uses those MDL3 models plus `trooper.mdl` (pedestrians) and `br_ambulance.mdl`
(vans). Road, sea, volcano, and particle geometry is procedural, not MDL3.

Runtime orientation convention:

- `mw_model_pose.yaw = 0` makes the model face local **+Z**. Cars, boats
  (bow), plane (nose), and houses follow this convention.
- Quake models (`trooper.mdl` from MD2 and `br_ambulance.mdl` from MD3) face
  local **+X**; `planet_model_draw()` handles them with `front_x = 1`, and
  `mw_living.c` subtracts 90° (`L_YAW_FRONT_X`) from their heading `yaw`.
- Pose scale is applied after `q * step` (`mw_model.c`); 16.16 header steps are
  very small integers (1, 2, 5...) and must not be premultiplied with `fx_mul`.

## 5. Demo and Tests

Scene **3** (`Tab` to "MODELOS 3D (MDL3)") is a **gallery**: it loads
`demo.mdl`, `trooper.mdl`, and `br_ambulance.mdl` into a shared arena, arranges
them on a grid, rotates/animates them, and displays names, triangles, and
textures on the HUD. The dedicated executable `motor3d_modelos.exe` starts
directly in this scene using OpenGL.

```powershell
# Regenerate all models and textures (demo + trooper + ambulance)
mingw32-make models

# Runtime tests (synthetic 2-frame model, bind, and invalid data rejection)
build/mw3d_headless.exe --modeltest

# Converter tests with synthetic OBJ/glTF/GLB/MD2/MD3/IQM files
python tools/test_mw_conv.py
# or
mingw32-make convtest

# Gallery capture (software)
build/mw3d_headless.exe --scene 3 --out build/shots/15_modelo.ppm

# Gallery capture with the OpenGL backend
build/motor3d_modelos.exe --shot build/shots/galeria_gl.ppm --frames 60

# View an arbitrary MDL3 in the models scene
build/mw3d_headless.exe --scene 3 --model assets/models/mi_modelo.mdl \
    --out build/mi_modelo.ppm
```

On MS-DOS, `mingw32-make -f Makefile.dos` copies `demo.mdl` as
`build/dos/DEMO.MDL`; `MW3D.EXE` looks for it in the current directory. The
desktop gallery and `.mwtex` textures are not loaded on DOS. To load another
file: `MW3D.EXE -scene 3 -model OTRO.MDL`.

## 6. Current Limitations

- The runtime supports **multiple textures per triangle** (flag 4 + `pad`), but
  does not store materials/normals: lighting is baked per vertex.
- `.mwtex` textures are quantized to the engine's fixed palette (PS1 style);
  there are no full-color textures in the software rasterizer. OpenGL uses the
  same palette to keep visuals consistent.
- MD3: relative/absolute offsets and x16/x32/x64 scaled vertices are accepted.
  The factor is inferred from the frame bounds; if an exporter writes
  inconsistent bounds, the file may need rescaling.
- glTF: `LINEAR`, `STEP`, and `CUBICSPLINE` are supported (each key's value is
  used, without tangents). Morph targets and materials are not imported. All
  mesh nodes in the file are traversed (no specific scene is selected).
- IQM: animations are baked into frames; the skeleton is not retained at
  runtime.
- The format uses `u16` for vertices per frame, triangles, and frames (max.
  65535 each). The typical budget for a PS1 character (300 vertices × 20 frames
  + 450 triangles) takes ~58 KB (header 56 B, frames 320 B, triangles 9,000 B,
  and vertices 48,000 B).
