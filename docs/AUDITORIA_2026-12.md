# Math and Rendering Audit (December 2026)

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

Engine review focusing on math, formulas, orientation, movement, rendering
calculations, examples/CLI, and performance. Each finding includes code
evidence and an associated action. Execution status is updated at the end of
the document.

## 1. Findings and Root Causes

### Critical (Broken Visible Functionality)

| # | Finding | Evidence | Effect |
|---|---|---|---|
| C1 | `mw_vec3_length` and `fx_dist2d/3d` overflow beyond ~181 units | `mw_math.c` and `mw_fixed.c` truncate the 16.16 square to `fx` (32 bits) before `fx_sqrt` | `flight_nearest` discards distant planets (HUD `ALT 10000`), flight does not see the planet (example `docs/img` for `--flight --up --down --run`), `mw_planet_render` confuses distant planets with nearby ones (wrong LOD/fog/props), `planet_actors_render` draws actors from distant planets, `mw_planet_player_home_distance` fails on the opposite side |
| C2 | `fx_round` rounds negatives incorrectly | `(v + FX_HALF) >> 16` rounds -1.5 to -1 | HUD/negative values biased toward +infinity |
| C3 | OpenGL instancing matrix built incorrectly | `instance_matrix` in `mw_gl.c`: columns 0/1/2 mixed (`r10/r12/r22` in the wrong rows) | Instanced models rotated backward or sheared (houses, cars, boats, plane) in scenes 4/5 |
| C4 | Unsafe projection multiplication order | `fx_mul(v->x, focal)` before dividing by `z` | Overflows if `|x| > 256 u` even when `x/z` is on screen (large geometry near the edge, distant planets, future streaming world) |
| C5 | OpenGL fog does not match software | `setup_fog()` uses fixed linear fog (scene 2: 1..8 u; scene 5: off); ignores `vertex.fog` | In GL, distant planets vanish (everything beyond distance >8 is fog-colored), the active planet is washed out, streaming has no fog, and the horizon looks harsh |
| C6 | Planet culling overflows s32 | `mw_planet.c` `render_node`: `dotc + rcam < r2 - 12` with `dotc`, `rcam` in `fx`; also `mw_vec3_dot` truncates to `fx` on distant planets (`150 u * 870 u = 130500 u²`) | Planet 3 (radius 150) drew no terrain (sum > 32767 units²) and distant planet culling was erratic; fixed with `dot_wide` and s64 comparison |

### Medium (Math / Geometry / Optimization)

| # | Finding | Evidence | Effect |
|---|---|---|---|
| M1 | Planetary sea projected onto the patch's tangent plane | `mw_planet.c` `emit_patch` | Cracks/steps between water patches at different LODs; should be projected onto the sphere of radius `R + sea` |
| M2 | Planetary quadtree: 3D noise per internal node every frame | `render_node` calls `mw_planet_height` 4 times per node | On distant planets (coarse LOD), replaced with a noise-free geometric bound (+6 u margin), eliminating ~48 noise evaluations per frame and planet. On the active planet the conservative noise-free bound was tested but showed no measurable gain (~2% more triangles, same time), so the real bound is kept (leaves are already cached) |
| M10 | `make tests` failed to link | `Makefile`: `test_render.exe` omitted `mw_file.c` and `mw_profile.c` | Link error (`mw_file_open_read`, `mw_profile_global`); added |
| M3 | `mw_camera_view` recomputes basis (sine/cosine) on every call | `mw_render.c` | Repeated per terrain cell, planet node, chunk, and entity; the basis is now cached in `mw_render_begin` |
| M4 | Side clip planes use fixed `MW_FOCAL` | `emit_view_poly` | Changing `cam.focal` causes the 3D frustum and projection to mismatch |
| M5 | `mw_fb_rect` checks bounds pixel by pixel | `mw_render.c` | Unnecessarily expensive HUD/UI clipping |
| M6 | Living-world people jump every 256 u | `mw_living.c` uses `FX(256)` instead of the route perimeter (320 u) | Visible teleport on the ring; also trees only avoid two of the four roads |
| M7 | `update_fly` does not normalize 3-axis movement | `mw_app.c` | Diagonal free flight (forward+up) is faster than single-axis |
| M8 | Planetary ambulance wobble almost frozen | `mw_app.c` passes seconds as if they were angle units | Zigzag depends on phase rather than time |
| M9 | OpenGL `setup_fog` ignores per-vertex `fog` and water shader does not apply scene fog | `mw_gl.c` | Water has no fog in scenes 0/2/5; shader does not disable stencil when drawing water |

### Examples / CLI / Documentation

| # | Finding | Evidence | Effect |
|---|---|---|---|
| E1 | Documented flags missing on Win32 | `main_win32.c` does not parse `--town`, `--light`, `--torch`, `--weather` | README commands for GL captures do not behave as documented |
| E2 | `freecam` is not reset when entering scenes 0/2 from other scenes | `mw_app_set_scene` / switching with Tab | Residual free-camera state |
| E3 | `planet_dist_clamped` duplicates a workaround that is no longer needed | `mw_app.c` | Unnecessary and misleading workaround for C1 |
| E4 | Documentation with conflicting figures (cache 192/384) | `ARQUITECTURA.md` | Confusion; aligned with code |

## 2. Remediation Plan

### Phase A — Math and Rendering
- [x] A1. `mw_fixed`: `isqrt_u64`, `fx_sqrt_d2`, fix `fx_dist2d/3d` (without changing results for small distances), fix `fx_round`; `mw_vec3_length` uses `fx_sqrt_d2`; removed `planet_dist_clamped`.
- [x] A2. `mw_render`: 64-bit projection `(x*focal)/z` (no overflow); cached camera basis reused by `mw_camera_view`/`mw_render_project_region`; side planes derived from `cam.focal`; `mw_fb_rect` clipped once.
- [x] A3. `mw_gl.c`: fixed `instance_matrix` (columns 0/1/2 and Ry·Rx·Rz order) to match `model_rot_build`; per-vertex fog using `glFogCoordfEXT`/`glFogCoordf` with proper scene colors; water shader with per-vertex scene fog attribute and stencil disabled when drawing water.
- [x] A4. `mw_planet.c`: per-vertex spherical water; conservative noise-free radius only for distant planets; s64 horizon culling (`dot_wide`), also fixes the radius-150 planet; culling/sides using `cam.focal`; cached camera basis.
- [x] A5. `mw_living.c`: people use the real perimeter (320 u); trees kept off all four roads. `mw_app.c`: 3-axis normalization in `update_fly`, ambulance wobble in angle units.
- [x] A6. `main_win32.c`: added `--town`, `--light`, `--torch`, `--weather`; reset `freecam` on scene switch.

### Phase B — Validation and Documentation
- [x] B1. Expanded `--selftest`: negative rounding, distances >181 in 2D/3D/normalize, distant geometry projection (no overflow), and radius-150 planet with visible terrain.
- [x] B2. Compiled with `WERROR=1` (headless, 3 Win32 executables, editor, test_render); `make test`, `make tests`, `make convtest` OK. Before/after captures reviewed: planet software/OpenGL, flight, living world, streaming.
- [x] B3. Benchmark run and `tests/bench_golden.txt` updated; `scripts/bench.ps1 -Check` OK.
- [x] B4. Documentation updated (`README.md`, `ARQUITECTURA.md`, `PLAN_MEJORAS.md`, this file).

## 3. Acceptance Criteria
- `--scene 2 --flight --up --down --run --frames 80` shows the planet (not an empty sky) and the HUD reports the nearest planet with a coherent altitude.
- The planetary system draws all three planets completely, with coarse LOD for distant ones.
- OpenGL captures of scenes 2, 4, and 5 match software (undistorted houses/cars, atmospheric and streaming fog present).
- All tests pass, the benchmark is stable and reproducible, and there are no warnings with `-Werror`.
- Documentation reflects the actual state.

## 4. Execution Status and Results

All phases A and B are complete.

### Visual Verification

- **Software flight** (`--scene 2 --flight --up --down --run --frames 80`):
  previously the HUD showed `CERCANO P0 ALT 10000` and an empty sky; now it
  shows the nearest planet with a coherent altitude and visible surface.
- **Planet 3 (radius 150)** (`--scene 2 --cycle 2`): previously the screen was
  black (culling overflowed in s32); now it renders terrain and sea.
- **OpenGL scene 2**: previously the entire surface was washed out by the fixed
  1..8 u fog; now fog is per-vertex and matches software (horizon, sea,
  ambulances, and trooper visible).
- **OpenGL scenes 4/5**: the fixed instancing matrix preserves the orientation
  of houses/cars/boats/plane; per-vertex streaming and water fog match
  software.
- **Living world**: people walk the full ring (320 u) with no jump, and trees
  no longer appear on the right/bottom roads.

### Automated Tests

- `--selftest`: OK (includes new checks for negative rounding, distances
  >181 u, distant projection without overflow, and radius-150 planet).
- `make test` (17 tests), `make tests` (palette/quad/room), `make convtest`:
  OK with `WERROR=1`.
- `make all`, `make editor`: compile cleanly with `WERROR=1`.

### Updated Performance Baseline

Windows x64, software 320×200, 60 frames/scene (`tests/bench_golden.txt`):

| Scene | µs/frame (approx.) | Triangles/frame | Hash |
|---|---:|---:|---|
| 0 island | 785–796 | 2,077 | `988daee2` |
| 1 portals | 266–281 | 278 | `19e3c019` |
| 2 planets | 1465–1506 | 5,166 | `a7b9afc2` |
| 3 models | 600–693 | 2,188 | `ac5bfb62` |
| 4 living world | 914–1020 | 5,017 | `b01c8965` |
| 5 streaming | 944–995 | 1,497 | `d6e30bf4` |

(Final hashes after the model orientation/scale follow-up in section 5.)

Measurement notes:

- Scene 2 now includes the full distant planets and actors (trooper +
  ambulances: ~830 µs/frame of the total). Without assets, the planetary system
  alone costs ~655 µs/frame.
- Hashes for scenes 2, 4, and 5 changed due to intentional visual fixes
  (distant planets/spherical water, trees/people, etc.).
- Removing noise from internal nodes of the active planet with a conservative
  +4.7 u bound barely changed cost (~2% more triangles, same time) and was
  reverted; the noise-free bound is applied only to distant planets, where
  there is no visual or performance loss.

## 5. Follow-Up: Living-World Model Orientation and Scale

Specific review of scene 4 based on a capture where cars appeared sideways on
the road.

### 5.1 Findings

| # | Finding | Evidence | Effect |
|---|---|---|---|
| O1 | `car.mdl` was generated with its long axis on `X`, but `mw_model_pose.yaw=0` faces `+Z` | `tools/gen_world_models.py` `make_car()` (`x -2..2`, `z -1..1`); `ring_point()` returns the heading in `+Z` convention (`yaw=1024` = `+X`) | The car sat perpendicular to the road (top-down capture: car along `Z` on a road running along `X`) |
| O2 | `trooper.mdl` (MD2) and `br_ambulance.mdl` (MD3) face local `+X` (Quake convention), but `mw_living.c` passed the heading `yaw` directly | `planet_model_draw()` already uses `front_x=1` for these models; in `mw_living.c`, `draw_people()`/`draw_cars()` used `yaw` as-is | Pedestrians and vans moved sideways (rotated 90°) |
| O3 | Model scale truncated to 0/1 | `mw_model.c`: `sx = fx_mul(h->scale[0], p.scale)` with tiny header steps (`1`, `2`, `5` in 16.16) followed by `q * sx` | With `pose.scale < 1`, the ambulance (step 1) flattened to height/depth 0 and vanished; cars, houses, boats, and trooper were squashed or mis-scaled in software (instanced OpenGL used floats and was unaffected) |
| O4 | Absurd van scale | `draw_cars()` used `FX(0.55)` for the ambulance (1.4 × 0.74 × 0.58 u) | It ended up ~0.77 u long, smaller than a person (1.47 u) and a car (3.6 u) |

### 5.2 Fixes

- `tools/gen_world_models.py`: `make_car()` with long axis on `Z` (`+Z` =
  forward), preserving proportions. Regenerated `assets/models/world/car.obj`
  and `car.mdl` (all other models came out byte-for-byte identical).
- `src/world/mw_living.c`: constant `L_YAW_FRONT_X = -MW_QUARTER_TURN` applied
  to pedestrians (trooper) and vans (ambulance); cars, boats, plane, and houses
  continue to use the `+Z` heading `yaw`.
- `src/render/mw_model.c`: `model_point()` and `mw_model_bounds()` apply pose
  scale **after** `q * step` (`fx_mul(mx, pose->scale)`), without truncating
  the steps. This restores the real size of all scaled models in software.
- `src/world/mw_living.c`: van scale `0.55 → 2.6` (~3.6 u long, matching the
  car and trooper).
- `--modeltest`: new checks for `mw_model_bounds` with 0.5 scale in X/Y.

### 5.3 Verification

- Top-down software capture before/after: the car went from sideways to aligned
  with the road.
- Close-up ambulance capture: appears at proper size (cab in front) and drives
  forward; the trooper walks facing its direction of travel.
- OpenGL capture of scene 4: cars and vans aligned with the street.
- `make test` (17 tests) OK; `scripts/bench.ps1 -Check` OK with regenerated
  `tests/bench_golden.txt` (hashes for scenes 2, 3, 4, and 5 changed due to
  the corrected scale and orientation).

### Recommended Follow-Ups (Outside This Round)

- Backface triangle culling on software models (ambulances are the largest cost
  in scene 2: 1362 triangles per instance).
- Integrate `mw_model_draw_instances` for planetary actors as well.
- Higher-resolution horizon grid and LOD for distant models.
- DOS and PS1 build/validation on their respective toolchains (unavailable in
  this environment); the changes are portable C99 and add no dependencies.
