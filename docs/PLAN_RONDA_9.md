# MOTOR3D — Round 9: Rasterizer, Instance Culling, and Editor 2.0

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

Review of the engine and the project editor (December 2026). The plan was
executed in full: all phases F0–F4 are closed, with benchmark, automated tests,
MS-DOS build with `-Werror`, and visual GUI checks.

## 1. Review and Findings

### 1.1 Engine

| # | Finding | Evidence | Impact |
|---|---|---|---|
| M1 | Texture was fetched and shaded **before** the z-test | `mw_render.c` `raster_tri`: `tpix[...]`, `mw_shade_lut`, fog, and then `if (z > zrow[x])` | Fetch + shading + fog were spent on pixels discarded by the z-buffer. In scene 3, 1,321,585 of 5,072,532 pixels are rejected (26%); in scene 5, 1,215,520. |
| M2 | Mipmap level was recomputed on every scanline | `raster_tri`: `while (mag >= 2<<16)` loop inside the row loop | Texture gradient is constant per triangle: repeated work on every span. |
| M3 | Per-pixel division by 15 when global light ≠ 15 | `ti = ti * g_light / 15` in the inner loop | Cost in interiors/night/torch scenes; avoidable with a 16-entry lookup table. |
| M4 | Full fog and zero fog followed the general path | `drow[x & 7] < thr` and per-pixel `rem/thr` updates | Under full fog neither texture nor light is needed; with `fog = 0` no dithering is needed. |
| M5 | Model instances were not sphere-culled | `mw_model_draw_instances` iterated every instance and transformed its vertices | Models behind the camera or outside the frustum paid for vertices, clipping, and draw calls. |
| M6 | Profile did not distinguish rejected pixels from actual texels | `mw_profile` only had `ztested` and `written` | Could not measure how much early z-test saved. |

### 1.2 Editor

| # | Finding | Evidence | Effect |
|---|---|---|---|
| E1 | Town had no preview | `ed_render_preview` returned an error for `type=town` | 4 of 5 types previewable. |
| E2 | Preview was static and partial | `yaw/pitch` ignored in dungeon/interior; torch added after drawing (cleared on the next `mw_render_begin`) | Did not reflect the project; dark interiors with no torch. |
| E3 | `.bat` and PREVIEW ignored project fields | `ed_write_bat` only wrote `k_types[type].launch` | Seed, weather, hour, and camera from the project never reached the engine. |
| E4 | R/B colors swapped in the GUI | `g_rgb` is RGB but painted with a 24 bpp `BI_RGB` DIB (expects BGR) | Blue sky appeared orange in the preview. |
| E5 | Negative pitch shown as unsigned | `SetDlgItemInt(..., FALSE)` with `-40` showed `4294967256` | Unreadable pitch field and confusing editing. |
| E6 | Fragile parser | 160 B `fgets`, `\n` only (CRLF left `\r` in names), no range checks | Corrupted or unvalidated names/values. |
| E7 | No interactive editing or utilities | no live preview, no drag/wheel, no duplicate/export, no `--validate/--args/--duplicate` | Manual workflow and no real render tests. |
| E8 | Minimal `selftest` | single-project roundtrip only | Did not cover parser, ranges, arguments, or rendering all 5 types. |

### 1.3 Opportunities deferred for now

- **Model backface culling:** analysis of current MDL3 assets shows mixed
  windings (for example `demo.mdl`: 32 positive and 100 negative triangles; the
  ambulance has only 188 of 1,362 triangles in closed components). Enabling
  global culling would leave holes. Requires normalizing winding per connected
  component in `mw_conv.py` and regenerating assets; left for the next round.
- **Per-model transformed vertex cache:** useful for models with many triangles
  and few vertices; postponed until after measuring the new profile.

## 2. Executed Plan

### F0 — Baseline and measurement
- [x] Prior benchmark (`scripts/bench.ps1 -Out build/bench_before_r9.csv`) and
  reference captures for all 6 scenes.
- [x] New `pixels_zrejected` and `pixels_texels` counters in `mw_profile.*`,
  reset, and `--bench` CSV output.

### F1 — Software rasterizer (no visual changes)
- [x] Z-test before texture/shading on the opaque path.
- [x] Per-span fast paths: full fog (no texture or light), no fog (no
  threshold/dithering), and dithered fog (early z-test).
- [x] Mipmap level chosen once per triangle (keeps `mip_samples` counting per
  span).
- [x] `g_light_lut[16]` table for global light; no per-pixel division.
- [x] General path preserved for masked and transparent textures
  (billboards/water) so their dithering does not change.

### F2 — Model instance culling
- [x] `mw_render_sphere_visible(x,y,z,radius,max_dist)`: conservative test
  against near, side planes, and optional distance.
- [x] `mw_model.c`: local bounding sphere per frame; `mw_model_draw` and the
  software fallback of `mw_model_draw_instances` skip instances outside the
  frustum before transforming vertices.
- [x] Tests in `--modeltest`: behind camera, outside frustum, and visible.

### F3 — Project arguments in the Win32 engine
- [x] `mw_app_set_seed(u32)` before scene init: affects streaming world, town,
  dungeons, and the seeds of all 3 planets.
- [x] `mw_app_set_view(yaw,pitch)` for initial orientation.
- [x] New flags in `main_win32.c`: `--seed N`, `--yaw N`, `--pitch N`,
  `--inside-kind 0|1` (house/inn). Kept `--light`, `--weather`, `--floor`,
  `--town`, `--dungeon`, `--inside`.

### F4 — Editor 2.0
- [x] New `distance` field in `MWPROJ 1` (backward compatible with older files:
  defaults to the type's value if missing). `yaw/pitch/distance` have per-type
  defaults.
- [x] Validation/normalization (`ed_project_clamp`): clean name, ranges for
  radius/slots/variant/weather/hour/yaw/pitch/distance; adjustment notice on
  save.
- [x] Robust parser: 512 B lines, CRLF/CR/LF, whitespace, unknown keys ignored,
  mandatory `MWPROJ` header.
- [x] Preview for all **5 types**, including town: walkable clearing search,
  streaming terrain, MDL3 houses (`house.mdl`), doors, and townsfolk by hour,
  weather only outdoors.
- [x] Single launch-argument builder (`ed_launch_args`) for `.bat`, PREVIEW,
  `--args`, and `--validate`; `--create` validates the type. In town with the
  default camera, `--yaw/--pitch` are omitted to preserve the engine's initial
  framing.
- [x] GUI: timer-driven live preview (`EN_CHANGE` / combos), drag to rotate
  yaw/pitch, wheel to zoom/distance, CENTER CAMERA, DUPLICATE, EXPORT PPM,
  delete with confirmation, help, and status with tris/ms.
- [x] Visual fixes: 32 bpp DIB (`g_dib`) for accurate colors,
  `SetProcessDPIAware()`, signed pitch, buttons reorganized into 3 columns.
- [x] CLI: `--list`, `--create`, `--delete`, `--duplicate`, `--validate`,
  `--args`, `--render`, `--selftest`.
- [x] Expanded `--selftest`: roundtrip of all 5 types, CRLF/legacy
  compatibility, invalid header rejection, range clamping, per-type arguments,
  real deterministic render of all 5 types, seed dependence in stream/town, and
  PPM export.
- [x] `Makefile`: `make editortest`; `make test` builds and runs the editor
  selftest.

## 3. Results

### 3.1 Software benchmark (Windows x64, 320×200, 60 frames/scene)

`us_render` per frame; baseline measured before the changes and median of 3
subsequent runs (typical variation ±10%). Timing is non-deterministic; counters
and hashes are deterministic.

| Scene | Before (µs/frame) | After (µs/frame) | Change | zreject/60f | texels/60f | Hash |
|---|---:|---:|---:|---:|---:|---|
| 0 island | 797 | 754 | −5.4% | 39,240 | 3,234,180 | `988daee2` (same) |
| 1 portals | 264 | 222 | −15.9% | 1,740 | 3,830,280 | `19e3c019` (same) |
| 2 planets | 1,531 | 1,445 | −5.6% | 543,987 | 3,214,890 | `a7b9afc2` (same) |
| 3 models | 677 | 636 | −6.1% | 1,321,585 | 3,750,947 | `ac5bfb62` (same) |
| 4 living world | 1,016 | 759 | −25.3% | 193,825 | 2,401,182 | `b01c8965` (same) |
| 5 streaming | 931 | 790 | −15.1% | 1,215,520 | 4,360,511 | `9146801e` (HUD changed) |

- Scenes 0–4 have a **byte-for-byte identical** framebuffer compared to before
  the round (verified with `bench_scene*.ppm` captures): the fast path
  reproduces the exact previous dithering and rounding.
- In scene 5 the only visual change is 17 pixels of HUD text: `TRI 1517` →
  `TRI 1513` because instance culling discards 4 off-camera triangles per frame
  (89,807 → 89,567 triangles across 60 frames). The rest of the image is
  identical.
- `pixels_texels` measures actual fetches: in scene 3 it drops to 3,750,947 vs.
  5,072,532 shaded pixels; in scene 5, 4,360,511 vs. 6,536,292.
  `tests/bench_golden.txt` is updated and `bench.ps1 -Check` passes.
- Scene 4 benefits mainly from early z-test on models; in the bench's panoramic
  camera all instances are in front, so its triangle count does not change.
  Instance culling shows up in-game when turning or looking away; it is covered
  by `--modeltest` and scene 5.

### 3.2 Automated verification

- `WERROR=1 make -B all headless editor`: no warnings.
- `make test`: 17 core tests + `modeltest` with culling + `editortest`; all OK.
- `make tests`: palette/quad/room OK. `python tools/test_mw_conv.py`: OK.
- `powershell -File scripts/ci.ps1` with `WERROR=1`: CI OK, including
  benchmark/visual regression and MS-DOS build (DJGPP, `MW3D.EXE` and
  `MW3DSHOT.EXE`).
- `build/motor3d_editor.exe --selftest`: 5 real previews (stream 1613 tris,
  planet 2389, dungeon 130, town 3754, interior 222), determinism, seed, and PPM
  OK.

### 3.3 Manual verification

- Editor GUI captured on Windows: complete layout, accurate colors, town
  preview, drag (yaw `0` → `3656`, pitch `-340` → `-445` with updated preview),
  seed change with automatic refresh, and CENTER CAMERA restoring the view (3752
  tris).
- Win32 engine with editor arguments: `--scene 5 --town --seed 4242 --light 15
  ...`, `--scene 5 --inside --inside-kind 0 --seed 77`, `--scene 5 --dungeon
  --floor 1 --seed 99`, and `--scene 2 --seed 777` produce valid captures;
  `--inside-kind 0` shows `INTERIOR: CASA`.

## 4. Modified Files

- `src/render/mw_render.c/.h`: optimized rasterizer, counters, and
  `mw_render_sphere_visible`.
- `src/render/mw_model.c`: bounding sphere and model/instance culling.
- `src/core/mw_profile.c/.h`: `pixels_zrejected` and `pixels_texels` counters.
- `src/game/mw_app.c/.h`: `mw_app_set_seed`, `mw_app_set_view`.
- `src/platform/win32/main_win32.c`: `--seed`, `--yaw`, `--pitch`,
  `--inside-kind`.
- `src/platform/headless/main_headless.c`: extended `--bench` and culling test
  in `--modeltest`.
- `src/platform/editor/main_editor.c`: complete editor 2.0.
- `Makefile`: `editortest` and editor selftest inside `test`.
- `tests/bench_golden.txt`: updated baseline.

## 5. Recommended Next Steps

1. Normalize winding per connected component in `mw_conv.py` (mark `TWO_SIDED`
   only on open surfaces) and enable backface culling in `mw_model.c`; re-measure
   with `--bench`.
2. Cache transformed vertices per instance for models with more triangles than
   vertices (ambulance, trooper).
3. Editor: undo/redo, place entities/doors/prefabs on the map, zoom buttons, and
   export arguments to a text file.
4. Carry the new counters over to the DOS/PS1 profile and repeat the baseline in
   DOSBox once an automated bench harness is available.
