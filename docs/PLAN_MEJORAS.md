# MOTOR3D — Improvement and Optimization Plan

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

> Review of the current tree (`src/`, `Makefile`, `Makefile.dos`, `docs/`) to
> decide what to improve, what to optimize, and in what order. Complements
> [`ROADMAP.md`](ROADMAP.md): here the focus is the actual state of the code and
> the shortest path to a playable game on 32/64-bit consoles.
>
> **Update (December 2026 — Retro PS1/N64/maintainability round):**
> - **Big-endian MDL3 (N64):** `mw_model_swap_endian()` in `mw_model.c` and
>   `--endian big|little` in `tools/mw_conv.py` (verified with byte-for-byte
>   roundtrip in `--modeltest`).
> - **Compact 8 KB save (PS1 memory card):** `mw_stream_save_mem()` /
>   `mw_stream_load_mem()` (`MW_SAVE_COMPACT_MAX = 8192`) in `mw_stream.c`,
>   serializing only dirty records + extra block + CRC (verified in
>   `--streamtest`).
> - **Winding normalization:** `--fix-winding` in `tools/mw_conv.py` (BFS by
>   connected components; orients closed meshes outward and marks `TWO_SIDED`
>   on open/non-manifold meshes).
> - **PS1 Ordering Table and RAM budget:** `src/platform/ps1/mw_ps1_ot.*` and
>   optional `POLY_F3`/`POLY_FT3` + billboards GPU backend
>   `src/platform/ps1/mw_ps1_gpu.*` (`-DMW_PS1_USE_GPU=1`) plus base SPU driver
>   `src/platform/ps1/mw_audio_ps1.*` integrated in `Makefile.ps1` (builds
>   `build/ps1/motor3d.exe` and `build/ps1_gpu/motor3d.exe` with PSn00bSDK, 0
>   warnings) and `--memreport` command in `mw3d_headless.exe`.
> - **Nintendo 64, Sega Saturn, and Sega Dreamcast ports:**
>   - `src/platform/n64/main_n64.c` + `Makefile.n64` (`libdragon`,
>     `mips64-elf-gcc -mabi=o64` + `n64tool`): generates the ROM
>     `build/n64/dulcelina.z64` (**816 KB**, exit 0).
>   - `src/platform/saturn/main_saturn.c` + `Makefile.saturn`
>     (`sh2eb-elf-gcc -m2 -mb`): compiles all 35 SH-2 objects (exit 0, 0
>     warnings).
>   - `src/platform/dreamcast/main_dc.c` + `Makefile.dc`
>     (`sh-elf-gcc -m4-single-only -ml`): compiles all 35 SH-4 objects (exit 0,
>     0 warnings).
>   - `mw_platform.h`, `mw_file.c`, and `mw_profile.c` updated for
>     `MW_PLATFORM_N64`, `MW_PLATFORM_SATURN`, and `MW_PLATFORM_DREAMCAST`.
> - **Backface culling on consoles:** `mw_model_set_backface_cull()` enabled by
>   default on `MW_PLATFORM_LOW_MEM` (DOS/PS1) after regenerating `.mdl` assets
>   (`world/*.mdl`, `trooper.mdl`, `br_ambulance.mdl`) with `--fix-winding`.

---

## 1. Diagnosis

### 1.1 What is healthy

- Compiles cleanly with `-Wall -Wextra` (verified with a forced rebuild of
  `headless` on MinGW-w64 GCC 15.2): no warnings and no `TODO/FIXME` in `src/`.
- Deterministic and portable core: C99, 16.16 fixed-point, no runtime `malloc`,
  no `float` outside platform backends.
- Bounded and known memory (arenas + static pools), little-endian v3 save
  format with CRC and backward compatibility.
- Very complete functional foundation for the goal: world streaming, planets,
  portals, RPG, town, dungeon, quest, UI, audio, and a test suite.
- Excellent documentation (`README`, `ARQUITECTURA`, `CAPACIDADES`, `ROADMAP`,
  `STREAMING`, `RPG`, `MAZMORRAS`, `PAQUETES`, `FORMATOS_3D`).

### 1.2 Gaps by impact

| # | Gap | Evidence | Impact |
|---|---|---|---|
| 1 | No performance or per-subsystem memory metrics | only `mw_arena_peak`; no time/overdraw counters | High: cannot optimize without measuring |
| 2 | Rasterizer with 64-bit divisions in the hot loop | `mw_render.c`: `fx_div` per scanline in `edge_sample`, 5 divisions per span, fog division per pixel | High: dominant cost on 486/PS1 |
| 3 | Camera basis recomputed per vertex | `mw_camera_view` → `view_of_dir` → `camera_basis` (sin/cos) for every triangle vertex | High and easy to fix |
| 4 | No fast acceptance of triangles inside portal region | `emit_view_poly` clips against all edges even if the triangle is completely inside | Medium |
| 5 | Monolithic `mw_app.c` (3,430 lines) | demos, HUD, scenes, UI, and saving in one file | High for maintainability |
| 6 | No file/save HAL | `fopen/fread/fwrite` in `mw_stream.c`, `mw_model.c`, `mw_texture.c`, `mw_pack.c` | High for ports (CD, memory card, N64) |
| 7 | No console backend | PS1/Saturn/N64/Dreamcast: HAL ready, backend pending | High: this is the project goal |
| 8 | No asset endianness policy | MDL3 is cast zero-copy; N64 is big-endian | High for N64 |
| 9 | Save too large for PS1 memory card | 1,024 records × 64 B on desktop; one PS1 block is 8 KB | High for PS1 |
| 10 | Coarse collision | rectangles/AABB, no sweeping, no spatial hash; interiors lack wall collision | Medium |
| 11 | Limited AI and NPCs | enemies by proximity, townsfolk by interpolation, no pathfinding | Medium |
| 12 | Animation without runtime skeleton | baked keyframes; `bone_id` reserved | Medium |
| 13 | No scripting or external data | missions/NPCs hardcoded in C | Medium |
| 14 | Incomplete asset pipeline | MWPK with RLE; only models are loaded from the pack | Medium |
| 15 | No authoring tools | no editor or map compiler | Medium |
| 16 | Manual and monolithic tests | everything in `main_headless.c` (1,489 lines); no fuzz or regression hashes | Medium |
| 17 | No build profiling | fixed `-O2`; no LTO/PGO; no size map | Low/Medium |
| 18 | Streaming memory can be improved | `mw_cell` = 14 B; 36 slots | Low/Medium |
| 19 | Limited DOS audio | PC speaker; no SB/AdLib or music | Medium |
| 20 | No version control detected in tree | environment without git | Low, but recommended |

---

## 2. Plan Principles

1. **Measure before touching**: no optimization enters without a reproducible
   benchmark and a comparison against the baseline.
2. **Platform first, then content**: the PS1 port constrains the budget for
   everything else.
3. **Do not break the reference**: the software rasterizer and determinism tests
   remain the source of truth; console backends must produce the same logic.
4. **One thing at a time**: do not mix optimization, refactoring, and features
   in the same change.
5. **The game does not live in the engine**: rules, quests, and data move out of
   `game/` into modules and external files.

---

## 3. Phases

### F0 — Measure and harden (P0, ~1 week)

**Goal:** baseline for performance, memory, and visual regression.

Work:

- `mw_profile`: per-frame and per-subsystem counters (render, simulation,
  streaming, audio, UI): ticks, triangles, spans, shaded pixels, pixels passing
  z-test and written (overdraw), divisions, peak memory.
- `--bench` in headless: fixed scenes (island, planets, streaming, dungeon,
  town) and CSV output to compare across versions/platforms.
- Deterministic input replay (same seed + same actions = same frame) for tests
  and bug reproduction.
- Hashes of PPM captures (`make regress`) to detect unintended visual changes.
- Development build with ASan/UBSan on Windows and minimal fuzzing for the MDL3,
  MWTX, MWPK, and v3 save loaders (corrupt data must not overflow or hang).
- Baseline table in this document: FPS and ms per subsystem on Windows and
  DOSBox.

**Acceptance:** one command outputs the metrics; every subsequent change is
compared against that baseline; loaders survive truncated/random inputs.

---

### F1 — Optimize the rasterizer and overdraw (P0, ~2–3 weeks)

**Goal:** lower the per-triangle/per-pixel cost in the software renderer, which
is the common denominator for DOS and PS1.

Work, ordered by cost/benefit:

1. **Cache camera basis once per frame** (`mw_render_begin`) and use it in
   `mw_camera_view`/`view_of_dir`. Eliminates 4 sine lookups and ~6
   multiplications per vertex.
2. **Per-triangle attribute gradients**: with affine mapping `du/dx`, `dv/dx`,
   `dshade/dx`, `dfog/dx`, and `d(1/z)/dx` are constant per triangle. Replaces
   the 5 divisions per span with a single calculation per triangle.
3. **Incremental edge stepping (DDA)**: eliminates `fx_div` per scanline in
   `edge_sample`; interpolates edges with additions.
4. **Incremental fog threshold per span**: pulls the
   `fg * 64 / (15 * FX_ONE)` division out of the per-pixel loop.
5. **Pointer indexing**: walk framebuffer rows and z-buffer with incremental
   pointers instead of `y * MW_SCREEN_W + x`; precomputed row dither.
6. **Fast triangle acceptance** against the convex region: if the bbox or all 3
   vertices are inside, skip Sutherland–Hodgman clipping.
7. **Region-based z-buffer clear** (or sky as the clear value) instead of
   always clearing 128 KB.
8. **Overdraw**: measure first; then sort opaques front-to-back so the z-buffer
   rejects more, and evaluate a software span buffer/OT if it still hurts.
9. Optional: perspective-correct mapping as a quality option (PS1 intentionally
   uses affine; keep it as the default).

**Acceptance:** identical images (apart from documented dithering differences),
~25–40% fewer cycles per frame in the DOSBox benchmark, no regressions in
`make test`.

---

### F2 — Architecture: engine/game and platform HAL (P0, ~2 weeks)

**Goal:** allow the same code to compile for Win32, DOS, PS1, Dreamcast, and
N64 without pulling platform code into `world/` or `game/`.

Work:

- `mw_game` interface (`init`, `update`, `render`, `save`, `config`) and move
  demos into `games/` (M0 in the roadmap). `mw_app.c` becomes a thin startup
  layer.
- `mw_platform` with HAL for **file** (open/read/write/seek), **time**,
  **input**, **audio**, **save**, and **pack**. Remove `stdio` from `render/`,
  `world/`, and `game/`.
- Per-platform profiles in `mw_config`/headers: resolution, streaming slots,
  model arena, active features, memory limits.
- **Endianness policy**: MDL3/MWTX are zero-copy blocks; for N64 (big-endian)
  decide whether the converter emits a big-endian variant or the loader performs
  a byte-swap pass. Saves are already little-endian field by field, and MWPK
  already reads multibyte fields in an endian-safe manner.
- Split `main_headless.c` into test modules (`tests/`) and `mw_app.c` into
  scene/UI modules.
- Optional `-Werror`, `static_assert` for memory budgets and struct sizes.
- Version control + local CI script (`scripts/ci.ps1`): Windows build, DOS
  build, `make test`, `make regress`, benchmarks.

**Acceptance:** `render/`, `world/`, and `game/` do not open files directly;
all tests keep passing; DOS and Windows binaries share the game logic.

---

### F3 — PS1 Port (P1, ~4–6 weeks)

**Goal:** first real console, and the one with the tightest budget (2 MB, no
z-buffer, 33 MHz R3000A).

Work:

- Video backend: ordering table, textured polygon and sprite primitives, double
  buffering, 320×240, 8bpp/4bpp textures with CLUT in VRAM.
- Transformation with GTE (matches current fixed-point), projection, and
  culling.
- Input over SIO, timer, CD-ROM, and **memory card** for saving.
- PS1 budget profile: 9 streaming slots (like DOS), 128–256 records, ~96–128 KB
  model arena, no z-buffer (OT), SPU audio.
- **Compact save**: one memory card block is 8 KB; the current save does not
  fit. Design a delta/RLE format over valid records or a validated multi-block
  save.
- Streaming from CD if MWPK is placed on the disc image.
- Audio: ADPCM/SPU or short sound effects.
- Validation in emulator (DuckStation / PCSX-Redux) and, if available, real
  hardware.

**Acceptance:** playable demo (island + town + dungeon) at 20 FPS in emulator,
memory card save/load, zero dynamic allocation at runtime.

---

### F4 — Gameplay and content (P1, ~4–6 weeks)

**Goal:** make the world feel alive and complete the game loop.

Work:

- Collision: swept capsule/AABB against terrain, walls, and objects; spatial
  hash for queries; fine collision in interiors.
- AI: state machine, perception, grid/portal-graph pathfinding, per-entity
  persistence for NPCs and enemies.
- Character animation: rigid bone parts or software vertex skinning;
  directional sprites.
- RPG: full inventory/equipment, shops, magic, branching dialogue, factions,
  consequences.
- Animated doors, more dungeon variants, and boss variants.
- Quest/NPC data moved out of C (links into F5).

**Acceptance:** full loop town → quest → dungeon → reward → save; 50 NPCs in
town without dropping below 20 FPS on DOS.

---

### F5 — Data, scripting, and tools (P2, ~4–6 weeks)

**Goal:** create content without recompiling.

Work:

- Small, deterministic bytecode VM with events (`on_enter`, `on_use`, `on_tick`,
  `on_dialogue`).
- Data formats for NPCs, items, dialogues, quests, and factions, with a
  validator that fails cleanly on invalid data.
- Desktop editor (Dear ImGui) and map compiler/exporter.
- Asset pipeline: LZSS in addition to RLE, textures/sprites/fonts/sounds in
  MWPK, manifest, and budget verifier.
- Text localization.

**Acceptance:** a complete quest and NPC authored purely from data; the game
detects invalid data without crashing.

---

### F6 — Visual scale, audio, and other ports (P2, ongoing)

- Render: per-vertex point light, day/night cycle, weather, dithered
  semi-transparent water, distant horizon ring, entity LOD, mipmaps, and texture
  paging.
- Audio: mixer with more voices, sample-based tracker, Sound Blaster/AdLib on
  DOS, SPU on PS1.
- Ports after PS1: Dreamcast (KallistiOS/GLdc) → N64 (libdragon) → Saturn last.
  Vulkan on desktop is optional and blocks nothing.

---

## 4. Quick Wins (low effort, high return)

| Action | Where | Expected Gain |
|---|---|---|
| Cache camera basis per frame | `mw_render.c` | High (per vertex) |
| Affine gradients per triangle | `mw_render.c` | High |
| Edge DDA | `mw_render.c` | High |
| Fog division out of pixel loop | `mw_render.c` | Medium/High |
| Fast triangle↔region acceptance | `mw_render.c` | Medium |
| `-flto` and PGO in PC release | `Makefile` | 5–15% |
| Compact `mw_cell` 14→12 B | `mw_terrain.h` | ~14% streaming cache |
| Sort MDL3 triangles by texture at conversion time | `tools/mw_conv.py` | Fewer texture switches |
| Pre-clip in `mw_fb_rect`/HUD | `mw_render.c` | Low/Medium |
| Budget `static_assert`s | several | Prevents regressions |

---

## 5. Recommended Order

```text
F0 (measure) ──► F1 (rasterizer) ──► F2 (architecture/HAL) ──► F3 (PS1)
                                                     │
                                                     ├──► F4 (gameplay)
                                                     └──► F5 (data/tools)
                                                                │
                                                                └──► F6 (visual/audio/ports)
```

Rules:

- Do not start the PS1 port without F0 and F2: without metrics and HAL the work
  multiplies.
- Do not add large content before F5: without data and tools it becomes
  unmaintainable.
- F4 and F5 can overlap with F3 if enough hands are available, but do not mix
  them in the same change.

---

## 6. Risks and Mitigations

| Risk | Mitigation |
|---|---|
| Scope creep | One phase at a time; acceptance criteria written before starting |
| PS1 memory (2 MB) | PS1 profile with DOS-level budgets; `static_assert` and peak counter |
| No z-buffer on PS1 | Depth-sorted OT; opaques before transparents; portals by sector order |
| Overdraw in software | Measure in F0; LOD, aggressive fog, front-to-back order, and occlusion |
| N64 endianness | Explicit policy in F2 and asset variant or load-time swap |
| Memory card saves | Compact validated format in F3 |
| Content and authoring | Editor + validator in F5 before producing a large world |
| Performance regressions | F0 baseline in CI |
| Emulator-only testing | Seek real hardware once a backend is stable |

---

## 7. What Not to Do Right Now

- Vulkan (the HAL allows it; it does not help the retro target).
- Complex skeletal animation, ragdolls, or physics objects.
- Multiplayer.
- Ports to 8-bit consoles.
- More demo scenes before measuring and refactoring.
- Editor before defining data formats.
- A full Daggerfall: vertical slice first.

---

## 8. Success Metrics

| Metric | Target |
|---|---|
| FPS in reference scene | ≥ 20 on emulated PS1; ≥ 25 on DOS; 60 on Windows |
| Time per subsystem | known and stable per frame |
| Peak memory | < 1.5 MB on PS1; < 4 MB on 8 MB DOS |
| Overdraw | measured and trending down |
| Determinism | identical hashes with same seed and inputs |
| Loaders | 0 failures under corrupt-input fuzzing |
| Ports | same logic on Win32, DOS, and PS1 with no `#ifdef` in `game/` |
| Content | one quest and one NPC created without recompiling |

---

## 9. Execution Status (Round 1)

### 9.1 F0 — Measure (in progress, foundation ready)

Done:

- `src/core/mw_profile.*`: per-subsystem timing and render counters (spans,
  shaded pixels, z-tested and written pixels).
- Counters in the rasterizer (`mw_render.c`).
- `--bench` in headless: renders each frame, prints CSV and the FNV-1a hash of
  the framebuffer; high-resolution QPC clock on Windows.
- `scripts/bench.ps1` with `-Check` / `-UpdateGolden` and
  `tests/bench_golden.txt` for visual regression.
- `--fuzztest`: truncated/corrupt MDL3 and truncated/corrupt v3 save without
  overflowing or hanging.
- `make bench` and `scripts/ci.ps1` (build + tests + regression + DOS).

Pending:

- Baseline run executed in DOSBox (only Windows x64 is available here).
- Fine-grained timing for streaming/audio/UI and full input replay.
- ASan/UBSan build (MinGW does not ship it by default in this environment).

### 9.2 Performance Baseline

Windows x64, software rasterizer, 320×200, 60 frames per scene. Times vary ±10%
across runs; counters and hashes are deterministic. Not directly comparable to
DOS/PS1.

| Scene | Before F1 (µs/frame) | After F1 (µs/frame) | Improvement |
|---|---:|---:|---:|
| 0 island | 983 | 759 | −23% |
| 1 portals | 376 | 250 | −33% |
| 2 planets | 442 | 387 | −12% |
| 3 models | 832 | 574 | −31% |
| 4 living world | 1,089 | 935 | −14% |
| 5 streaming/RPG | 1,663 | 1,317 | −21% |

In scene 5 measured overdraw is 1.46× (the highest). On DOS/PS1 the F1 gain
should be larger because 64-bit divisions are eliminated, which cost dozens of
cycles there.

### 9.3 F1 — Rasterizer (core completed)

Done:

- Camera basis cached once per frame (previously: per vertex).
- Per-triangle plane gradient for u, v, shade, fog, and 1/z: 5 divisions per
  attribute per triangle instead of 5 per span.
- Edge stepping with DDA: no division per scanline.
- Incremental fog threshold per span: no division per pixel.
- Row pointers for framebuffer, z-buffer, and dither.
- Fast accept/reject of triangles against the convex portal region (scene 1
  dropped from 20,940 to 13,500 draw calls).

Verification: coverage counters within ±0.04% of the previous renderer;
0.07–1.9% of pixels differ (texture/shading rounding on edges). Hashes in
`tests/bench_golden.txt` were updated.

Pending: region-based z-buffer clear, front-to-back order for overdraw, and
DOSBox benchmark run.

### 9.4 F2 — Architecture (in progress)

Done:

- `mw_file`: file HAL with stdio backend on PC/DOS and null backend on PS1
  (where libc does not expose `FILE`); CD-ROM or memory card backends are
  installed with `mw_file_set_backend`.
- Migrated to the HAL: `mw_pack`, `mw_model`, `mw_texture`, and v3 save in
  `mw_stream`.
- `mw_platform.h`: detection of Win32/DOS/PS1 and `MW_PLATFORM_LOW_MEM` profile
  (replaces scattered `#ifdef __DJGPP__`).
- `mw_endian.h`: endianness detection, swap helpers, and LE readers. Documented
  policy: MDL3 is zero-copy and requires host endianness; saves, MWPK, and MWTX
  are already portable.
- `static_assert` for `mw_cell` budget, `WERROR=1` in Makefiles,
  `scripts/ci.ps1`.

Pending: `mw_game` interface and splitting `mw_app.c`, splitting tests out of
`main_headless.c`, full platform profiles, and console file backends (CD/memory
card).

### 9.5 F3 — PS1 (first milestone)

Done:

- `Makefile.ps1` using the PSn00bSDK 0.24 toolchain, official flags (R3000A,
  soft-float, `-G8`, `$gp`-relative), and linking with `exe.ld`.
- `src/platform/ps1/main_ps1.c`: GPU/pad initialization, game loop, gamepad
  mapping to `mw_input`, presenting the engine's 8bpp framebuffer as a 15bpp
  image in double-buffered VRAM.
- PS1 memory profile via `MW_PLATFORM_LOW_MEM` (9 streaming slots, 256 records,
  1 model slot, 4 scenes).
- The PS1 ELF measures ~1.17 MB (text+data+bss): fits in the 2 MB of RAM.

Pending / blocked:

- GPU backend with ordering table (the current bring-up rasterizes in software
  on the PS1 CPU; it will be slow).
- Memory card saving (the current format does not fit in one 8 KB block).
- Asset loading from CD via `mw_file`.
- SPU audio.
- Emulator/hardware validation: the local environment boots the BIOS but does
  not run PS-EXEs or unlicensed discs (the SDK's official `hello` sample behaves
  the same), so visual execution remains pending.

### 9.11 Round 6

- **Water shader (GL):** two animated UV layers, vertex-shader waves, Fresnel
  toward the sky, specular highlight from the sun direction, and alpha blending
  (0.78; 0.92 underwater) with depth-write disabled. Fixed the UV attribute that
  was being sent with 3 components.
- **Planets with mountains, sea, and craters:** ridged crests for mountain
  ranges, 8 deterministic craters with bowl and rim, spherical sea level with a
  dithered water surface per patch, spawn/beacon on dry land, vegetation only on
  land, and player floating on the sea surface. `selftest` checks that sea and
  mountains exist and that water triangles are rendered; `--planettest` still
  completes a full circumnavigation.
- **Audio:** samples start muted (`mw_app_init`); the `N` key toggles sound
  (SFX and music).

### 9.12 Round 7

- **Audio truly muted:** muting was being lost because `mw_audio_init()` is
  called after `mw_app_init()` and set `g_muted = 0`. Now `mw_audio_init` starts
  muted by default via `MW_AUDIO_START_MUTED` (1); `N` enables audio.
  `--audiotest` checks the initial state.
- **Improved craters and mountains:** normalized radial profile `t = (d/r)^2`
  with parabolic bowl, raised rim, central peak on large craters, rim radius
  perturbed by detail noise, and blending with the terrain to "flatten"
  mountains inside the impact.
- **Shading from real normals:** leaves recompute terrain normals from neighbor
  differences and apply Gouraud shading against the sun, so slopes and crater
  walls read in 3D.
- **Height-and-slope splatting** to pick textures (sand below sea level, rock on
  slopes, snow on peaks, grass in valleys) instead of using patch latitude.
- Sea level tuned to −0.6 so visible oceans exist without drowning spawn:
  `selftest` samples 256 directions and finds both sea and mountains; it renders
  from above the sea and requires water triangles.

### 9.6 Out-of-phase fix

- OpenGL backend: billboards (trees, NPCs, chests) had inverted V compared to the
  software rasterizer; texture row 0 now maps to the top vertex, matching
  software.

### 9.7 Round 2: F4, F5, and F6 started

F5 — assets and scripting:

- **LZSS in MWPK** (flag 2): decoder in `mw_pack.c`, encoder in
  `tools/mw_pack.py --lzss`, validation of mutually exclusive flags, and
  roundtrip in `--packtest`. A 3,416 B model shrinks to 1,306 B (62%) and the
  scene renders the exact same hash from the LZSS pack as from the loose file.
- **Bytecode VM** (`mw_script`): stack, 256 B of data, events, relative jumps,
  `EMIT`, step limit, and rejection of invalid opcodes/underflow/out-of-range
  jumps. Tests in `--scripttest`.

F4 — game:

- **A* navigation grid** (`mw_nav`, 32×32): 4-neighbor, deterministic
  tie-breaking, no malloc, and per-search stamp. Tests in `--navtest` (shortest
  path, wall detour, no route, determinism, bounds).

F6 — visual scale:

- **Global light and day/night cycle:** `mw_render_set_light(0..15)` applies to
  software and hardware backends; `mw_app` derives it from the world hour
  (`mw_town_hour`) and `--light N` forces it for captures and tests. By default
  at 09:00 light is 15, so visual regression does not change.

### 9.8 Round 3

- **F4:** A* connected to the dungeon. `mw_dungeon_update_enemies` builds a
  32×32 grid at 1.5 u (only when the player cell changes or every 60 frames),
  runs pathfinding with a staggered budget, and moves living enemies toward the
  player at 1.5 u/s while respecting walls, doors, and rooms. Verified in
  `--dungeontest`: an enemy reduces its distance to the room center.
- **F6:** 50% dithered semi-transparent water in the software rasterizer. Water
  passes the z-test without writing z so the seabed shows through; visual
  regression was updated and remains deterministic.
- **F6:** per-vertex point lights (max 4, radius and intensity). The player's
  torch lights interiors/dungeons and nighttime; `--torch N` toggles or tunes
  it. In the dungeon, `--torch 15` increases average capture luminance over
  `--torch 0` with the same geometry hash and identical coverage counters.

### 9.9 Round 4

- **F4:** extended RPG. Mana (`mana`/`mana_max`), armor 0..3 that reduces
  incoming damage, and a HEAL spell learned on level up; potions also restore
  mana. The inventory panel shows mana, armor, and spell, with a button/key to
  heal.
- **F4:** the new state travels in a 16 B extended block at the end of the save.
  Older saves omit it and still load with default values; the 40 B base block
  did not change. `--streamflow` verifies persistence of mana/armor/spell.
- **F4:** animated dungeon doors (~0.5 s slide) with persistent open state.
- **F3:** PS1 file backend over the BIOS (`open/read/lseek/close`), valid for
  CD-ROM and memory card, installed by `main_ps1` into `mw_file`.

### 9.10 Round 5: F6 and editor

- **Weather** (`mw_weather`): fixed pool of camera-relative, recycled drops
  with deterministic rain or snow. Procedural rain/flake textures and
  `--weather clear|rain|snow`. In scene 0 rain adds visible billboards and
  changes the hash while keeping all other counters unchanged.
- **Distant horizon:** 48-segment ring at the fog distance sampling global
  terrain (`mw_stream_sample_wide`) and drawing a vertical band fully in fog. It
  hides the world edge without fighting nearby chunks, which draw afterward and
  pass the z-test.
- **Software mipmaps:** 64→32→16→8 chain (2×2 mode by most frequent color),
  per-span selection based on texture gradient, and `mip0..mip3` counters in
  `--bench`. Low-memory profiles (DOS/PS1) keep a single level to save RAM.
- **Editor** (`build/motor3d_editor.exe`): native Win32 application using
  standard controls and no external dependencies. Lists `projects/*.mwproj`, lets
  you choose type (streaming world, planets, dungeon, town, interior), edit
  name/seed/radius/slots, create, load, save, delete, refresh, and launch a
  preview with `motor3d.exe`. Generates a `.bat` per project. CLI mode for
  automation and selftest.

Still pending: AI/pathfinding connected to NPCs, shops, and more magic;
external data and advanced visual editor; asset manifest; audio mixer and
tracker; Dreamcast/N64/Saturn ports. The PS1 GPU backend and memory card save
remain blocked on emulator validation.

### 9.13 Round 8: math and render audit (December 2026)

Full details in [`AUDITORIA_2026-12.md`](AUDITORIA_2026-12.md). Summary:

- **Long distances:** `fx_dist2d/3d` and `mw_vec3_length` truncated the square
  to `fx` and failed past ~181 u. New `fx_sqrt_d2` with 64-bit integer square
  root (bit-identical for short distances). Fixes `flight_nearest`,
  inter-planet flight, `planet_actors_render`, distance-to-start on the opposite
  hemisphere, and culling of distant planets.
- **Rounding:** `fx_round` now rounds negatives properly.
- **Planetary culling:** horizon comparison in s64 (`dot_wide`); previously
  planet 3 (radius 150) was completely culled due to s32 overflow, and
  `mw_vec3_dot` overflowed on distant planets.
- **Render:** `(coord*focal)/z` projection in 64-bit (no overflow for
  coordinates >256 u); frustum planes derived from `cam.focal`; cached camera
  basis reused by `mw_camera_view`; `mw_fb_rect` clipped once; planetary water
  projected onto the sea sphere.
- **OpenGL:** fixed `instance_matrix` (houses/cars/boats/plane deformed or
  turned backwards); per-vertex fog via `glFogCoordfEXT`/`glFogCoordf` (distant
  planets visible and streaming fog consistent); water shader with per-vertex
  fog and no residual stencil.
- **Living world / app:** people traverse all 320 u of the ring (previously
  wrapped at 256); trees kept off the four roads; free flight normalized on all 3
  axes; ambulance wobble in angle units.
- **CLI/tests:** `--town`, `--light`, `--torch`, `--weather` in Win32;
  `make tests` links `mw_file.c` and `mw_profile.c`; `--selftest` adds negative
  rounding, distances >181, far projection, and radius-150 planet.
- **Benchmark:** `tests/bench_golden.txt` regenerated (hashes 2/3/4/5 changed
  due to intended visual fixes); `scripts/bench.ps1 -Check` OK.

### 9.14 Follow-up: living world model orientation and scale

- **Car sideways on the road:** `tools/gen_world_models.py` generated `car.mdl`
  with the long axis on `X`; `mw_model_pose.yaw` uses `+Z` as forward.
  `make_car()` now aligns the long axis along `Z` and `car.obj` / `car.mdl` were
  regenerated.
- **Trooper and ambulance rotated 90°:** these are Quake models facing local
  `+X`; `mw_living.c` applies `-MW_QUARTER_TURN` (`L_YAW_FRONT_X`) to
  pedestrians and vans.
- **Truncated model scale:** `model_point()`/`mw_model_bounds()` in `mw_model.c`
  multiplied header steps (1, 2, 5 in 16.16) by the pose scale using `fx_mul`
  before multiplying by the vertex, collapsing to 0/1 (the ambulance at scale
  0.55 disappeared). Pose scale is now applied after `q * step`. Regression test
  added to `--modeltest`.
- **Toy-sized vans:** ambulance scale changed from 0.55 (0.77 u) to 2.6 (~3.6 u
  long), matching cars and people.

### 9.15 Round 9: rasterizer, instance culling, and editor 2.0

Full details, measurements, and verification in
[`PLAN_RONDA_9.md`](PLAN_RONDA_9.md). Summary:

- **Software rasterizer:** z-test before texture/shading, per-span fast paths
  (full fog, no fog, dithered), mipmap chosen once per triangle, and global
  light lookup table without per-pixel division. Scenes 0–4 keep a
  **byte-for-byte identical** framebuffer; the benchmark drops between ~5% and
  ~25% depending on the scene.
- **Profile:** `pixels_zrejected` and `pixels_texels` counters in `--bench`.
- **Model instance culling:** `mw_render_sphere_visible` and per-frame bounding
  sphere; `mw_model_draw`/`mw_model_draw_instances` skip instances outside the
  frustum. Test in `--modeltest`. In scene 5, 4 off-camera triangles are culled
  per frame (only the HUD `TRI` counter changes).
- **Project arguments in Win32:** `--seed`, `--yaw`, `--pitch`,
  `--inside-kind`, and setters `mw_app_set_seed`/`mw_app_set_view` so the
  editor's `.bat` reproduces seed, light, weather, floor/kind, and camera.
- **Editor 2.0:** real previews for all 5 types (including town with streaming
  terrain, MDL3 houses, doors, and townsfolk), live preview while editing, drag
  to orbit, mouse wheel to zoom, center camera, duplicate, export PPM, range
  validation/clamping, robust CRLF parser, `distance` field, fixed BGR colors,
  signed pitch, DPI awareness, CLI `--validate/--args/--duplicate`, and
  `--selftest` with real renders.
- **CI:** `make editortest` and editor selftest inside `make test`; full
  `scripts/ci.ps1` (including MS-DOS build) passes with `WERROR=1`.
