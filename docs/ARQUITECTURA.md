# MOTOR3D Architecture

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

Technical document for the core implemented in `src/`. It explains the design decisions,
interfaces, and how to connect each platform without touching game logic.

---

## 1. Goals and Constraints

The starting point is the document `documentos/motor3d diseño inicial.txt`:

- Pure C99, with no external dependencies in the core.
- Mandatory **16.16** fixed-point arithmetic (PS1/Saturn lack an FPU; N64 avoids floats).
- **No `malloc` at runtime**: static pools and arena.
- Hybrid world: **cells with ramps** (exteriors) + **sectors/portals**
  (interiors), both on top of the same HAL.
- Software rendering on PC/DOS and hardware-accelerated on consoles.
- Hardware floor: PS1 (2 MB RAM, no Z-buffer, OT sorting).
- 32-bit and 64-bit desktop: MS-DOS (DJGPP, i586) and Windows x64.

This first release implements phases 1–3 in full and part of phase 4 of the
roadmap (entities, physics, billboards, MDL3 models), with four executable
demos (island, portals, planetary system with free flight and landing, and a
viewer for models converted from glTF/OBJ/MD2/MD3/IQM).

---

## 2. Layers and Dependencies

```
                    ┌──────────────────────────────┐
                    │  platform/ (Win32, DOS, ...)  │  window, VGA, keyboard, clock
                    └──────────────┬───────────────┘
                                   │ mw_input, mw_app
┌──────────────────────────────────▼──────────────────────────────────────┐
│ game/     mw_app · mw_rpg · mw_town · mw_interior · mw_physics · mw_entity │
├─────────────────────────────────────────────────────────────────────────┤
│ world/    mw_terrain · mw_stream · mw_portal · mw_planet · mw_system       │
├─────────────────────────────────────────────────────────────────────────┤
│ render/   mw_render (HAL + rasterizer) · mw_model (MDL3) ·              │
│           mw_palette · mw_texture · mw_font                             │
├─────────────────────────────────────────────────────────────────────────┤
│ core/     mw_fixed · mw_math · mw_arena · mw_noise · mw_audio · mw_pack ·     │
│           mw_file · mw_profile · mw_platform · mw_endian · mw_config        │
└─────────────────────────────────────────────────────────────────────────┘
```

Dependency rule: `core` knows nothing; `render` knows `core`; `world` knows
`core` and `render`; `game` knows everything except the platform; `platform`
only calls `mw_app`, `mw_input`, and `mw_audio` (installs the sound sink).

All engine state is static (BSS). There are no dynamic allocations during a
frame.

---

## 3. Math Core

### 3.1 Fixed Point

`fx` = `int32_t` with 16 fractional bits (`FX_ONE = 65536`).

| Operation | Implementation |
|---|---|
| `fx_mul(a,b)` | `(int64_t)a*b / 65536` |
| `fx_div(a,b)` | `((int64_t)a << 16) / b` |
| `fx_sqrt` | integer square root over `(uint64_t)v << 16` |
| `fx_sqrt_d2` | integer square root of an s64 square in 16.16 (distances >181 u) |
| `fx_round` | round to nearest, half away from zero (symmetric on negatives) |
| `fx_sin/cos` | 4096-step Q15 table in ROM (offline) |

Overflow precautions:

- Coordinate and matrix products are always computed in `int64_t`.
- Screen vertices are clipped against the frustum before projecting, so `x/z`
  stays bounded and projection cannot overflow.
- Convex regions are compared using coordinates scaled down to 8.8 so cross
  products fit in `int64_t`.

### 3.2 Angles

One full turn = **4096** units. `fx_sin(a)` indexes the table with `a & 4095`
and `fx_cos(a) = fx_sin(a + 1024)`.

The table (`src/core/mw_sintab.h`) is a **4096-entry Q15 table generated
offline** by `tools/gen_sintab.py` and stored in ROM (8 KB). Advantages:

- zero runtime initialization (does not stall startup on DOS),
- no FPU or compiler dependency,
- verified accuracy: `sin²+cos² = 1 ± 1 ulp` (the table saturates at 32767,
  so the maximum is 65534 in 16.16, an error of 1/65536).

A runtime CORDIC was tested earlier; on DJGPP/DOSBox initialization could hang,
so it was replaced with a static table, which is more reliable and faster.

### 3.3 Vectors and Matrices

`mw_math.h` provides column-major `mw_vec3` and `mw_mat4` (OpenGL-compatible),
with identity, translation, rotations, perspective, and point transformation.
The rasterizer uses an optimized path (camera rotation + projection) instead
of a full 4×4 matrix per vertex.

Convention: **Y up**, **Z forward**, yaw 0 looks toward +Z, positive pitch
looks up. Right-handed camera basis with `right = (cos(yaw), 0, -sin(yaw))`.

### 3.4 Noise

`mw_noise` implements integer 2D and 3D value noise with
`mw_hash2_u32`/`mw_hash3_u32` hashes, cubic smoothing, and FBM up to 6 octaves.
It is deterministic across platforms and is used for flat terrain, spherical
terrain (seamless), clouds, and prop scatter.

---

## 4. Static Memory

- `mw_arena`: bump allocator over a given buffer, with alignment and peak usage
  tracking. Reserved for level/asset streaming when the loader is added.
- Fixed pools: `mw_entity_pool` (256 entities), `mw_world` (9 chunks),
  `mw_portal_world` (16 sectors / 32 portals), framebuffer (64 KB), z-buffer
  (128 KB).
- The planetary system **has no persistent mesh**: three seeds, spawns,
  beacons, and ~200 props per planet (~7.2 KB total) and a **shared fixed LRU
  cache of 384 patches** on desktop (192 on DOS, ~120 KB) that avoids
  regenerating 3D noise every frame.
- Textures: 11 buffers of 64×64 (32×64 for tree and beacon) generated at
  startup.
- No fragmentation: total size is bounded and known at link time.

On PS1, the 2 MB budget requires scaling down: a 32×32 chunk with 12–16-byte
cells takes ~16 KB; 9 chunks take ~147 KB; textures and framebuffer add
another ~250 KB. The design leaves headroom to lower `MW_RENDER_RADIUS`, the
number of resident chunks, and the resolution.

---

## 5. Cell World (`mw_terrain`)

### 5.1 Cell

```c
typedef struct {
    s16 h[4];      // 4 corner heights in 8.8
    u8  tex;       // base texture
    u8  flags;     // water, solid...
    u8  light[4];  // baked light per vertex
} mw_cell;
```

- 4 heights per cell = true ramps, hills, and natural terrain.
- Heights in **8.8** (±128 unit range) to save RAM; converted to 16.16 when
  rendering.
- Chunks of 32×32 cells. The demo world is 3×3 chunks = 96×96 cells of 2 units
  (192×192 m).
- `mw_world_height_at` bilinearly interpolates the 4 corners: it is the basis
  for physics (player feet) and scatter.

### 5.2 Generation

`mw_terrain_sample` combines:

- 4-octave FBM (continent),
- high-frequency detail noise,
- radial island mask (fades to sea at the edge).

The per-cell texture is selected by average height and slope (sand, grass,
rock). Per-vertex light is computed from slope and relative height.

### 5.3 Rendering

For each cell within `MW_RENDER_RADIUS`:

1. Cheap culling: distance to fog + camera-space position against the frustum
   (with a one-cell margin).
2. Two triangles with UVs at 32 texels/unit (one cell = 64 px = one full
   texture, seamless).
3. Per-vertex shading and distance fog.
4. If any vertex is below sea level, a water quad is emitted at `y = 0` with
   UVs animated by `tick`.

Vegetation is generated deterministically with `mw_hash2_u32` and stored in the
entity pool (color-keyed billboards).

### 5.4 Streaming: Large World (`mw_stream`)

The fixed `mw_terrain` world (3×3 chunks) is kept for the island demo. For
large maps, `mw_stream` was added, independent of the renderer:

- **32×32-cell chunks (64×64 u)** generated procedurally and kept in a **fixed-slot
  LRU cache** (36 on desktop, 9 on DOS). The mandatory window is radius 2 chunks
  (25) on desktop and radius 1 (9) on DOS.
- **Global coordinates**: `mw_worldpos` stores the position in s64 16.16. The
  simulation uses local coordinates and the origin is rebased whenever crossing
  a chunk boundary. Terrain noise (`mw_stream_sample_wide`) uses s64 indices,
  so the world is continuous beyond ±32,000 units.
- **Incremental loading**: at most `MW_STREAM_LOAD_BUDGET` new chunks per frame
  (4 / 1), inside-out, with opportunistic prefetch when slots are free.
- **Seamless**: each chunk samples a 33×33 vertex grid in global coordinates
  and shares corners with its neighbors.
- **Cache determinism**: procedural height is quantized the same way (8.8) as
  loaded cells, so evicting and regenerating a chunk produces the exact same
  terrain. `mw_stream_height_at` backs physics via callback
  (`mw_player_update_ground`).
- **LOD**: beyond 40 u (30 on DOS), 2×2-cell quads with edge skirts are
  emitted. Fog at 80 u (58 on DOS) defines the cutoff distance.
- **Persistence**: each chunk record stores visits, up to 4 beacons, collected
  chest mask, greeted NPC mask, and defeated enemy mask. Evicting a chunk does
  not lose state. The automap (`M`), interaction (`H`), attack (`F`), and fast
  travel (`T`) use these records.
- **Saving**: `MW3D.SAV` v3 little-endian field by field, with s64 global
  position, seed, pose, records, extra block (RPG + dungeon), and FNV-1a CRC.
  Loading validates everything before applying and clears the cache to
  regenerate around the player.
- **Constant memory**: ~529 KB cache and 64 KB records on desktop, ~132 KB +
  16 KB on DOS; does not grow as you travel.
- **RPG vertical slice** (`mw_rpg`, `src/game/mw_rpg.*`): health, stamina, gold,
  potions, weapon, XP/levels, loot, dialogue with 4 NPC types, combat, and
  respawning. Its state (40 bytes) travels as an extra block in the v3 save.
  See [`RPG.md`](RPG.md).

Full details (structs, budgets, save format, tests, and limitations) are in
[`STREAMING.md`](STREAMING.md). The RPG layer (stats, loot, dialogue, combat,
and extra block) is in [`RPG.md`](RPG.md).

### 5.5 Settlements and Interiors (`mw_town`, `mw_interior`)

- `mw_town` generates 7 buildings in a ring around the spawn, with positions
  and doors in **s64 global coordinates**. Rendering converts them to local
  coordinates and draws `house.mdl`; collision is a radius per building.
- `mw_interior` builds a room with `mw_portal_world` (floor, ceiling, four
  walls), a merchant, and an exit door.
- Pressing `H` near a door enters; inside, `H` talks to the merchant or exits.
  Saving inside uses the exterior pose and loading places the player outside.
- Limitations: a single interior template, no fine wall collision. See
  [`ASENTAMIENTOS.md`](ASENTAMIENTOS.md).
- `mw_dungeon` generates a modular dungeon: 5–7 rooms on a 3×3 grid, corridors,
  portals, walkable-rectangle collision, chests, enemies, spike traps, and a
  locked door requiring a key. It is entered from a ruin in the settlement; `F`
  attacks, `H` loots, picks up the key, opens the door, or exits. All state is
  serialized into a 48-byte extra block (with v1 24-byte compatibility). On
  desktop it renders with the OpenGL backend (regions/stencil) and houses use
  instancing. See [`MAZMORRAS.md`](MAZMORRAS.md).

---

## 6. Sectors and Portals (`mw_portal`)

### 6.1 Model

```c
typedef struct {
    fx minx,miny,minz, maxx,maxy,maxz; // sector box
    u8 tex_floor, tex_ceil, tex_wall[4];
    s8 portal[4];                      // portal per wall or -1
} mw_sector;

typedef struct {
    u8 a, b;          // connected sectors
    u8 wall_a, wall_b;
    fx u0,u1,v0,v1;   // opening in local wall coordinates
} mw_portal;
```

Walls with a portal are constructed from **4 rectangles** around the opening
(left, right, bottom, top), so the opening is real and the neighboring sector
is visible through it.

### 6.2 Recursive Rendering

`mw_portal_world_render`:

1. Finds the sector containing the camera.
2. `render_sector` draws the sector geometry **clipped to the current convex
   region** (initially the full screen).
3. For each portal on a wall facing the camera:
   - projects its 4 corners to screen space (3D near clip),
   - builds a convex region from the projected polygon,
   - intersects it with the current region,
   - if area remains, enters the neighboring sector with that region and
     depth + 1.
4. Revisiting sectors already on the current branch is avoided, and recursion
   depth is capped (`MW_PORTAL_DEPTH = 6`).

Geometry clipping is **exact 2D clipping against a convex polygon**
(Sutherland–Hodgman + triangle fan), not a simple AABB. This prevents the
neighboring sector from drawing over the walls surrounding the portal.

Region intersection is also a convex clip; `mw_region_intersect` rejects by
bounding box and then clips edge by edge.

### 6.3 Geometry

- Floor and ceiling subdivided into 2×2-unit patches.
- Walls subdivided into 2×2-unit patches.
- Subdivision is **mandatory** with affine mapping: a 10×5-unit quad with a
  single texture would "swim" excessively. With 2-unit patches the warp is the
  classic PS1 look and does not break visual readability.

### 6.4 Lighting

Each wall has a fixed light level by orientation; floor and ceiling use
separate levels. The next step is per-vertex point lighting (flashlight,
gunfire) added into `light[]` within a cell radius.

---

## 6.5 Spherical Mini Planets (Closed Curvature)

The third demo implements worlds with **closed curvature**: a spherical planet
of radius 30 units on DOS and 120 on desktop, where the player walks in a
straight line, completes a lap, and returns to the starting point.

The surface is traversed with a **quadtree** over the 6 faces of a cube-sphere
(the spherical equivalent of an octree: the planet is a surface, not a
volume). No mesh is stored: RAM does not depend on the radius.

### 6.5.1 Cube-Sphere Quadtree with LOD (No Mesh in RAM)

There is no persistent planet mesh. Each frame:

1. The 6 faces of the cube-sphere are traversed as a **quadtree**.
2. A node is discarded if:
   - it lies behind the horizon (`dot(C, cam) + r·|cam| < R²`),
   - it is farther than the **automatic fog end**,
   - its bounding sphere is outside the frustum.
   Horizon culling (`dot(C, cam) + r·|cam| < R²`) and distances are computed in
   64 bits (`dot_wide`): in 32 bits the radius-150 planet was culled entirely
   and distant planets overflowed.
3. If the node's projected radius exceeds `MW_PLANET_PATCH_MIN_PX` (≈38 px) and
   maximum depth has not been reached, it subdivides into 4 children. Distant
   planets use a geometric bound without noise (+6 u margin); the active one
   uses the actual bound of its 4 corners.
4. Leaves generate a procedural `4×4` quad grid sampling `mw_planet_height(dir)`
   (3D FBM), with a global budget of 6,000 triangles. A small angular
   **overlap** is added to hide T-junctions between levels.
5. Each vertex carries sun shading; distance fog is recomputed per patch and is
   not cached. The sea surface projects each vertex onto the `R + sea` sphere
   along its radial direction, keeping water continuous across patches of
   different LOD.
6. Each leaf's geometry is deterministic for `(body, face, depth, ix, iy)` and
   is stored in an **LRU cache of 384 patches** (~240 KB on desktop, 192/~120 KB
   on DOS), indexed by `body_id` so it is shared across planets. The first
   frame builds ~135 patches for the active planet plus coarse patches for the
   distant ones; subsequent frames reuse 100% when the camera is still and ~98%
   while moving. Free slots are always preferred over LRU eviction (avoids
   cyclic *thrashing*).

Fog is computed from the planet's actual horizon:

```text
horizon   ≈ sqrt(2·R·h + h²)      (h = camera altitude)
fog_end   = horizon·1.05 + 3
fog_start = fog_end·0.20
```

`fog_end` is also the cutoff distance: farther nodes are neither processed nor
generated. The fog (atmospheric blue) hides LOD transitions and the draw
distance edge. The result:

- **Constant RAM**: the mesh is not stored; only a fixed LRU cache of 384
  patches on desktop (192 on DOS, ~120 KB; shared), seeds, spawns, and ~200
  props per planet.
- Planet size can be increased without touching memory; only the number of
  visible patches changes, capped by the budget.
- In the demo, ~2,600–3,100 triangles/frame are drawn (detailed active planet
  plus the other two at coarse LOD; previously, with a fixed mesh, ~100 visible
  but 375 KB of BSS).

### 6.5.2 Camera with Local Basis

To walk on a sphere, "up" changes with position. `mw_camera` includes an
explicit basis:

```c
struct mw_camera {
    fx x, y, z;
    s32 yaw, pitch;       // flat-world cameras
    fx focal;
    mw_vec3 right, up, fwd; // local basis (custom = 1)
    u8 custom, space;
};
```

`mw_camera_view` transforms using this basis; flat scenes build the same basis
from yaw/pitch, so the render pipeline does not change. `space = 1` enables a
procedural starfield sky with a projected sun.

### 6.5.3 Player on the Sphere

`mw_planet_player` stores `pos`, `up` (radial normal), `heading` (tangent), and
a radial jump offset.

- **Movement**: `delta = heading·fwd + right·strafe`, with
  `right = normalize(cross(up, heading))`.
- **Re-anchoring**: `up = normalize(pos - center)`, `pos = center + up·(R+h(up)+jump)`.
- **Parallel transport**: after moving, `heading` is projected onto the new
  tangent plane and normalized. Walking straight traces a geodesic (great
  circle) and, after `2πR`, returns exactly to the start.
- **Jump/gravity**: `jump` is height above the surface; gravity points toward
  the center.
- **Laps**: `traveled` accumulates distance walked; crossing `2πR·(laps+1)`
  increments the counter and displays `¡VUELTA COMPLETA!`. `home_distance` (3D
  distance to the starting point) is shown on the HUD.

The start beacon is a 3D post made of two crossed quads, placed a few meters
in front of the spawn so it is visible from the first frame; upon completing a
lap the player passes right next to it and `home ≈ 0`.

### 6.5.4 Automated Validation

`mw3d_headless --planettest` simulates 6,470 frames walking forward + running:

```text
PLANET TEST: laps=1 traveled=754 circ=754 home=2
PLANET TEST: OK (vuelta completa, regreso al inicio)
```

That is: a full circumference (754 u) is traveled and the player returns within
2 u of the starting point, with no teleports or camera tricks.

The patch cache is validated separately with `--cachetest`, which renders
several frames and verifies reuse:

```text
CACHE TEST: hits=287 misses=41
CACHE TEST: OK (reutiliza parches entre frames)
```

### 6.5.5 Limitations

- The cache is fixed-size (384 patches on desktop, 192 on DOS): if the planet
  grows very large or LOD requests more patches than the cache holds, evictions
  will occur. The triangle budget (6,000) bounds the visible set.
- No water, no prop collision (trees are billboards).
- Billboards orient toward the camera on screen; near the horizon their "up"
  does not match the local normal exactly.
- On MS-DOS, the cached quadtree runs at ~35 FPS with one planet and ~32 FPS
  with the three-body system; the fixed island renderer remains around 40–53
  FPS.

---

## 6.6 Planetary System and Floating Origin (`mw_system`)

The planetary scene is a **three-body system** at fixed relative positions:

```c
typedef struct {
    mw_planet planets[3];
    mw_vec3 rel[3];     // relative positions in the system
    int active;         // planet the player is walking on
    int rebases;        // number of times the origin has been rebased
} mw_system;
```

### 6.6.1 Origin Rebasing

`mw_system_set_active`:

1. Switches the active planet.
2. Repositions centers: `center[i] = rel[i] - rel[active]`.
3. Places the active planet at **(0,0,0)** and the others around it.
4. Clears the patch cache and respawns the player on the active surface.
5. Increments `rebases` (shown on the HUD).

This keeps local player and camera coordinates small (~planet radius) even as
the system grows. When switching planets the universe is re-expressed relative
to the new origin; no offsets accumulate.

### 6.6.2 Shared Per-Body Cache

The global cache is indexed by `body_id` in addition to face/level/ix/iy. The
active planet and the two distant ones share the 384 desktop entries (192 on
DOS). When rebasing, `mw_planet_cache_clear()` is called to avoid mixing
patches from old configurations and first-frame *thrashing*.

### 6.6.3 Near/Far Rendering

Each planet chooses its mode based on camera altitude above its surface:

- **Near** (`alt < 35`): fog from the actual horizon, props, and beacon. The
  threshold is wide so descent and atmospheric transition already show surface
  detail before touchdown.
- **Far**: no fog, no props/beacon, coarse-LOD quadtree (one leaf per face at
  ~160–220 u). The full sphere is still visible with texture and sun shading.

The camera is always on the active planet, so only it enters "near" mode; the
others appear as bodies in the sky. The global sun direction was chosen so that
the neighboring planet in the initial view is illuminated.

### 6.6.4 Controls and HUD

- `R`: switches the active planet (and rebases the origin) **on foot only**.
- `F`: enters flight from the ground or initiates landing while in flight.
- `Space`: jumps on foot or lands in flight (equivalent to `F`).
- The HUD displays `PLANETA n/3`, lap progress, laps, distance to start,
  rebases, and the control hint. In flight it shows speed, nearest planet, and
  altitude; during descent, the destination planet.
- Each planet's start beacon is inherited from `mw_planet`.

### 6.6.5 Free Flight and Landing (`mw_app`)

Flight lives in `mw_app` and reuses the free-basis camera already used by
portals (`mw_camera_set_basis`), without adding state to the spherical player:

```c
int flying, landing;
mw_vec3 ship_pos, ship_fwd, ship_up;
mw_vec3 l_from_pos, l_to_pos, l_from_up, l_to_up, l_from_fwd, l_to_fwd;
fx landing_t;
```

- **Takeoff**: `mw_app_enter_flight` takes the current basis (on foot or free
  camera), places the ship 6 u above eye height (≈7.7 u above the surface), and
  enables `flying`.
- **Flight**: `WASD` translates, `Q`/`E` moves up/down, arrow keys apply
  yaw/pitch to the ship basis. Base speed is 30 u/s, turbo 70 u/s with `Shift`;
  combined axes normalize the step (0.707 / 0.577). Each frame the position is
  clamped against the three spheres so it cannot clip through the surface.
- **Nearest planet**: `flight_nearest` iterates over the three centers and
  computes `gap = |pos - center| - surface_radius(dir)`, storing index,
  altitude, and direction. The HUD uses this result.
- **Landing**: `mw_app_start_landing` only accepts if `gap <= 8 u`; otherwise
  it displays `ACERQUESE A UN PLANETA`. With the target locked, it saves the
  source and target vectors (position, `up`, and tangent `fwd`) and starts a
  0.9 s timer.
- **Transition**: each frame advances `t` and applies smoothstep (`3t² - 2t³`)
  to position and basis. Upon reaching 1 it calls `mw_system_set_active`, places
  the player with `mw_planet_player_place` (which projects heading onto the
  tangent plane), and returns to on-foot mode. Rebasing puts the new planet at
  the origin and clears the patch cache.
- Rendering selects near/far by altitude, so the destination planet gains detail
  and fog during approach without switching scenes.

### 6.6.6 Automated Validation

`mw3d_headless --systemtest` switches planets twice and verifies that the
active one is always at the origin:

```text
SYSTEM TEST: active 0->1->2 rebases 0->1->2
SYSTEM TEST: centros activos (0,0,0) (0,0,0) (0,0,0)
SYSTEM TEST: OK (planeta activo rebasado al origen)
```

`mw3d_headless --flighttest` takes off, requests landing, and advances frames
until the transition completes; verifies it exits flight and returns to on-foot
mode:

```text
FLIGHT TEST: flying=1 landing=1 frames=55 done=1
FLIGHT TEST: OK (despegue, descenso y aterrizaje)
```

### 6.6.7 Limitations

- Flight is kinematic: no inertia, gravity, fuel, or combat.
- Landing requires `gap <= 8 u`; there is no automatic approach or autopilot,
  and the transition is visual (smoothstep), not physical.
- The atmosphere is a smooth descent with surface fog; there is no volumetric
  scattering, clouds, or reentry.
- No dynamic orbits; relative positions are static.
- Per-planet state (laps, props) is not preserved between visits: landing
  resets the player.

---

## 6.7 Living World and Particles

Scene 4 (`mw_living`) is a desktop town on a flat plain with a ring road of
radius 40 u, sea to the east, and a volcano on the coast.

- **Houses**: 11 static instances of `world/house.mdl`.
- **Cars**: 8 agents (6 cars, 2 vans/ambulances) driving around the ring;
  position/yaw is computed from accumulated distance.
- **People**: 12 instances of `trooper.mdl` walking along the inner sidewalk;
  they share the current animation frame.
- **Boats**: 3 instances of `world/boat.mdl` on a circular route at sea, with
  sine-wave bobbing.
- **Airplane**: `world/plane.mdl` flying a circle of radius 62 u at 26 u
  altitude.
- **Particles**: `mw_particles` keeps a static pool of 192 smoke/lava
  particles; the volcano emits every 0.12 s, lava falls under gravity, and
  smoke expands. Drawn as billboards, so they work in both software and GL.
- **Water**: the surface is a 6×16-cell plane with animated UVs; in GL 3.3 it
  is drawn with a shader (rippling UVs, depth/surface blending, specular
  highlight). If the camera drops below `sea_level`, underwater fog activates,
  the shader switches palette, and a blue overlay is composited (software:
  dithered tint).
- **Instancing**: entities call `mw_model_draw_instances()`. In GL 3.3 they are
  grouped by model/frame/texture, a mesh VBO is built, and they are drawn with
  `glDrawArraysInstanced` and a 4×4 matrix per instance; in software/GL1 it
  falls back to `mw_model_draw` per entity.

---



### 7.1 Interface

```c
void mw_render_begin(const mw_camera *cam);
void mw_render_set_region(const mw_region *r);
void mw_render_tri(const mw_vertex *a, const mw_vertex *b,
                   const mw_vertex *c, int texture);
void mw_render_billboard(fx x, fx y, fx z, fx w, fx h,
                         int texture, u8 shade, u8 fog);
int  mw_render_project_region(const mw_camera *cam, const mw_vertex *pts,
                              int n, const mw_region *base, mw_region *out);
```

A console backend only needs to implement these operations (or their
equivalents). The rest of the engine does not know whether it is drawing
pixels, PS1 quads, or PowerVR triangles.

On desktop, `mw_render_set_backend()` registers the hardware vtable
(OpenGL/WGL). The engine still computes cameras, regions, statistics, and the
HUD; the backend only receives primitives and the current convex clip region.
If no backend is set, everything goes through the software rasterizer.

`mw_camera` can use `yaw/pitch` (flat scenes) or an explicit `right/up/fwd`
basis (`custom = 1`) for planets and free cameras; `space = 1` selects the
starfield sky. The primitive pipeline is the same.

### 7.2 Per-Primitive Pipeline

1. **World → view**: translate by camera position and project onto
   `right/up/fwd` (derived from `-yaw` and `-pitch` in flat scenes).
2. **3D clipping**: near plane (`z >= 1.0`) + 4 side frustum planes derived
   from `cam.focal`.
3. **Projection**: `sx = W/2 + (x·focal)/z`, `sy = H/2 − (y·focal)/z`, with the
   product computed in 64 bits before dividing to avoid overflowing with large
   coordinates. The camera basis is cached once per frame and `mw_camera_view`
   reuses it throughout the world (terrain, planets, streaming, entities).
4. **2D clipping** against the convex region (portal or screen).
5. **Rasterization** by scanlines with affine UV, shade, and fog interpolation.

The **z-buffer** stores `1/z` in 16 bits (linear in screen space, accurate for
depth). A z-buffer was chosen for the software backend for robustness
(terrain/water/billboards); PS1 would use an ordering table and depth sorting,
which the HAL allows implementing without changing the world code.

### 7.3 Shading and Fog

- `shade` 0..15 per vertex, interpolated.
- `mw_shade_lut[16][256]` shifts each color along its palette ramp.
- Fog via **8×8 ordered dithering** toward the horizon color (`MW_FOG_INDEX`),
  with a quadratic curve to keep the foreground clear.
- The sky can be a row-by-row gradient (flat scenes) or a 3D starfield with a
  projected sun (`space = 1`), used on the mini planet.

### 7.4 Palette and Textures

- 256 colors: 16 grays, 16 sky, 14 ramps × 16 shades.
- Procedural textures generated at startup (grass, sand, rock, water, brick,
  metal panel, ceiling, floor, tree), with no external assets.
- 5×7 font embedded in ROM (no system font loading).

### 7.5 Billboards

Vertical quad oriented to the camera in view space, with color-key (index 0).
Used for trees and vegetation; the same path works for particles, 2D enemies,
or grass.

---

## 8. Entities, Physics, and Input

### 8.1 Entities

Fixed pool of 256 entities (`mw_entity`), no malloc. The demo uses billboards;
the struct supports future components (position, velocity, render, AI) via
bitmask.

### 8.2 Physics

`mw_player_update`:

- yaw-relative movement (WASD),
- fixed-point gravity and jump,
- ground height by bilinear interpolation of the cell,
- movement blocked by deep water / world edge.

Interior mode is free flight (Q/E) for inspecting portals; wall collision is a
pending task (cylinder against sector planes).

`mw_planet_player` implements the spherical case: tangent movement, parallel
transport of heading, radial jump, and lap counter. Described in section 6.5.3.

### 8.3 Input

Backends only populate `u8 mw_keys[MW_KEY_COUNT]`; `mw_input_update` generates
abstract actions (`MW_ACT_FORWARD`, `MW_ACT_JUMP`, `MW_ACT_TOGGLE_SCENE` …).
Porting to console gamepads does not touch game logic.

- **Win32**: `WM_KEYDOWN`/`WM_KEYUP`; `WM_MOUSEMOVE` and buttons are converted
  to 320×200 framebuffer coordinates and passed in `mw_input` (`mouse_x`,
  `mouse_y`, `mouse_buttons`, `mouse_clicked`).
- **MS-DOS**: `bioskey()` (BIOS buffer polling, with typematic). An IRQ1 hook
  was discarded because DJGPP/DOSBox wrappers may execute the handler in
  contexts with an invalid DS; polling is stable.

### 8.4 Audio

`mw_audio` is platform-independent: it exposes sound effects (`MW_SFX_STEP`,
`ATTACK`, `HIT`, `HURT`, `LOOT`, `POTION`, `DOOR`, `LEVEL`, `MAGIC`), mute, and
test counters. The game only calls `mw_audio_play`; the platform installs a
*sink*.

- **Win32** (`mw_audio_win32.c`): synthesizes 8-bit mono 11025 Hz PCM WAVs in
  static buffers at startup and mixes SFX (8 voices) with procedural music into
  a 3-buffer `waveOut` ring. No audio assets or separate threads.
- **MS-DOS** (`main_dos.c`): maps each event to a PC speaker beep by
  programming the PIT (channel 2, mode 3) and turns it off after a few frames.
- **Headless**: test sink that only counts events.

The dialogue, inventory, journal, and pause UIs draw highlighted buttons and
consume clicks in `mw_app`; the automap and journal close on click. `Esc` opens
the pause menu in scene 5 (resume, save, load, quit).

---

## 9. Platform Backends

### 9.1 Windows (Implemented)

`src/platform/win32/main_win32.c`:

- 976×639 window, 960×600 client area (320×200 ×3),
- 8bpp → 32bpp framebuffer conversion via palette (LUT) and `SetDIBitsToDevice`,
- `QueryPerformanceCounter` clock at 60 Hz, `timeBeginPeriod(1)`,
- keyboard and mouse via Win32 messages (positions scaled to framebuffer),
- procedural audio with `winmm` (`mw_audio_win32.c`), SFX and music mixing, and
  mute with `N`,
- backend selection via `--renderer gl|sw` and capture via
  `--shot ruta.ppm --frames N`.

### 9.1.1 Hardware OpenGL Backend (`src/platform/win32/mw_gl.c`)

The `mw_render_backend` vtable decouples the engine from OpenGL:

```c
typedef struct mw_render_backend {
    void (*begin)(const mw_camera *cam);
    void (*set_region)(const mw_region *r);
    void (*tri)(const mw_vertex *, const mw_vertex *, const mw_vertex *,
                int texture, const mw_region *);
    void (*billboard)(fx, fx, fx, fx, fx, int, u8, u8, const mw_region *);
    void (*end)(void);
} mw_render_backend;
```

Decisions:

- **OpenGL 3.3 compatibility + 1.1 fallback**: context creation tries a 3.3
  compatibility profile via `wglCreateContextAttribsARB`; if it fails, it falls
  back to a classic WGL context. With 3.3, VBO/VAO/shaders/instancing are
  loaded; without it everything continues to work with fixed-function.
- **Matrices**: the view uses a `right/up/fwd` basis and `glFrustum`; the
  engine camera looks toward **+Z**, so the third row of the modelview matrix
  is `-fwd` (OpenGL expects the camera looking toward `-Z`).
- **Textures**: 8bpp buffers (procedural and `.mwtex`) are converted to RGBA
  using `mw_pal_rgb` and uploaded once per `generation`; `GL_NEAREST`
  filtering.
- **Portals**: the convex region is drawn into the **stencil buffer** with
  `GL_TRIANGLE_FAN`; geometry is drawn with `GL_EQUAL` against 1. This is the
  hardware equivalent of the software renderer's exact 2D clip.
- **Instancing**: `mw_model_draw_instances()` groups instances by model, frame,
  and texture; builds a mesh VBO (pos/UV/light) and draws with
  `glDrawArraysInstanced` using a 4×4 matrix per instance. Animation is grouped
  by frame (pedestrians share the current frame), and the rest falls back to
  `mw_model_draw` per instance.
- **Water shader**: triangles with `MW_TEX_WATER` are collected and drawn last
  with a shader that scrolls UVs with `uTime`, blends depth/surface colors, and
  applies fog. If the shader fails to compile, it falls back to the
  fixed-function path with animated UVs.
- **Underwater**: if the camera drops below sea level, fog switches to dark
  blue, the water shader switches palette, and a translucent blue overlay is
  composited over the 3D scene (HUD stays on top). In software, a dithered tint
  is applied to the framebuffer.
- **HUD**: the 8bpp framebuffer is cleared to `MW_HUD_TRANSPARENT` (255); the
  HUD writes its normal colors and is composited as an RGBA texture with alpha
  0 at the transparent index. That keeps black HUD backgrounds opaque.
- **Fog**: per-vertex fog coordinate (`glFogCoordfEXT` or `glFogCoordf`, with
  fallback to linear distance fog if the extension is missing). The color comes
  from the horizon palette (`MW_FOG_SPACE` in the planetary scene,
  `MW_FOG_INDEX` elsewhere) and level 0..15 is the same `vertex.fog` the engine
  computes for software; water interpolates it in its shader. Underwater keeps
  teal distance fog from 0.5–18 u.
- **Sky**: vertex-colored gradient using the same horizon computed from
  `pitch`; in space, deterministic stars and the sun are drawn.
- **Stateless engine**: `world/`, `game/`, and `render/` do not include
  `windows.h` or `GL/gl.h`. A Vulkan backend can implement the same vtable and
  the same instancing contract (`mw_model_set_instance_backend`).

### 9.2 MS-DOS (Implemented)

`src/platform/dos/main_dos.c`:

- VGA Mode 13h (320×200×256) via BIOS `int 10h` through DPMI,
- 6-bit palette in the DAC registers (`0x3C8/0x3C9`),
- linear framebuffer at `0xA0000` with `__djgpp_nearptr_enable()` + `memcpy`,
- `bioskey()` keyboard, `uclock()` clock,
- `MW3DSHOT.EXE` writes `SHOT.PPM` and exits, for automated validation.

### 9.3 PS1 (Next)

- Keep `mw_render` for transform and clipping.
- Replace rasterization with emitting `POLY_FT4`/`POLY_F3` to the OT.
- Sort by `1/z` (or by sector distance) because there is no Z-buffer.
- 4/8bpp textures with CLUT; the asset generator must convert the palette.
- Geometry is already subdivided (2 units) to mitigate native affine mapping.
- Sea and billboards can use hardware semitransparency.

### 9.4 Dreamcast (Next)

- KallistiOS + GLdc or the PowerVR2 API.
- `mw_render_tri` → `glVertex`/`glTexCoord` with fixed pipeline.
- Real Z-buffer; the software z-buffer can be disabled.
- VQ/CLUT textures converted by tool.

### 9.5 N64 (Next)

- libdragon (RDP): group by texture to avoid saturating TMEM (4 KB).
- 32×32 or 64×64 textures in CI4/CI8 formats.
- Core and world remain unchanged.

### 9.6 Saturn (Future)

- VDP1 draws quads; convert triangle pairs into quads where possible.
- Dual SH-2: the second CPU can handle animation or collision (out of scope for
  this release).

---

## 10. Formats and Tools (Implemented)

The original document insists on **raw binary** for consoles:

- `modelo.bin` (`MDL3`): **implemented**. 56-byte header, quantized `int16`
  vertices, per-triangle UVs in 1/16 texel units, vertex keyframes, rigid
  `bone_id`, 4-byte alignment, and zero-copy read from `mw_arena`
  (`src/render/mw_model.*`). The triangle's `pad` byte is the texture index
  when `flags & 4` (multi-material).
- PC converter `tools/mw_conv.py`: **implemented**. Imports glTF 2.0
  (`.gltf`/`.glb`, with hierarchy, skinning, and animations), OBJ, MD2, MD3,
  and IQM. The runtime does not read any of those formats. MD3 accepts relative
  or absolute offsets, normalized or texel UVs, and x16/x32/x64 vertex scale
  detected from frame bounds.
- External textures `tools/mw_texgen.py` → `.mwtex`: 8bpp indexed quantized to
  the engine palette (128×128 or 256×256 power of 2). Loaded into `MW_TEX_*`
  slots and shared by software and OpenGL.
- Model gallery: `assets/models/demo.mdl`, `trooper.mdl` (MD2 + PCX), and
  `br_ambulance.mdl` (MD3 + 5 JPG) with `textures.json` for multi-material.
- `nivel.bin`: pending (direct dump of `mw_sector[]`, `mw_portal[]`, cells,
  and props).
- `textura.bin`: `.mwtex` covers indexed textures; console CLUT (PS1) is still
  missing.
- Editor: `build/motor3d_editor.exe` (native Win32, no dependencies) covers
  projects of all 5 types with live preview, interactive camera, CLI, and
  `.bat` output with real parameters; the `.bin` exporter and visual entity/
  prefab placement are pending. See [`PLAN_RONDA_9.md`](PLAN_RONDA_9.md).

The exact format, corrections to the original document, and converter usage are
in [`FORMATOS_3D.md`](FORMATOS_3D.md).

---

## 11. Testing and Validation

- `mw3d_headless --selftest`: arithmetic, trigonometry, arena, noise, world,
  convex regions, and matrices.
- `mw3d_headless --modeltest`: builds a synthetic 2-frame MDL3, validates bind,
  rejects bad magic/truncated input, and rasterizes the model.
- `python tools/test_mw_conv.py` (`make convtest`): generates synthetic
  OBJ/glTF/GLB/MD2/MD3/IQM files, runs the converter, and validates header,
  offsets, frames, UVs, skinning, and animations.
- `mw3d_headless --planettest`: 6,470 frames walking/running on the planet;
  verifies `laps=1` and return to start (`home < 5 u`).
- `mw3d_headless --cachetest`: renders 8 frames and requires cache hits
  (`CACHE TEST: OK`). While moving, hit rate is around 98%.
- `mw3d_headless --systemtest`: switches planets twice and verifies rebasing
  the active planet to the origin and the rebase counter.
- `mw3d_headless --flighttest`: takes off, starts landing, and verifies the
  transition finishes in on-foot mode (`FLIGHT TEST: OK`).
- `mw3d_headless --scene 2 --flight ... --out`: captures flight for docs
  (`docs/img/13_vuelo.png`).
- `FLIGHT.conf` on MS-DOS runs `MW3DSHOT.EXE -scene 2 -flight -up -down` and
  writes `FLIGHT.PPM` (`docs/img/14_dos_vuelo.png`).
- `tests/test_render.c`: front quad, room, and palette to PPM.
- `tests/vgatest.c`: minimal VGA Mode 13h + nearptr test for DOS.
- Windows captures: `build/shots/*.ppm` (headless) and Win32 window.
- MS-DOS captures: `MW3DSHOT.EXE` writes `SHOT.PPM`; the actual RetroArch
  framebuffer is also captured via network command (`SCREENSHOT`).

Results: 320×200, ~1,900–2,100 triangles on the island, ~2,600–3,100 in the
planetary system, ~53 FPS on Windows (GDI blit), ~40–53 FPS in DOSBox for the
island, and ~32 FPS for the planetary system with caching.

---

## 12. Risks and Open Decisions

| Topic | Current decision | Risk / next step |
|---|---|---|
| Depth | 16-bit 1/z z-buffer | PS1 lacks one: OT backend with sorting |
| Textures | affine, 8bpp, nearest | PS1 needs CLUT and subdivision (already done) |
| Water | opaque, animated UVs | semitransparent blending/dithering |
| Interior collision | free flight | cylinder vs planes/portals |
| Memory | static + arena | true chunk and asset streaming |
| Trigonometry | 4096-entry Q15 table in ROM | sufficient; no FPU or runtime init |
| Fog | 8×8 dither to sky color | tune ramp artistically |
| Models | MDL3 implemented (glTF/OBJ/MD2/MD3/IQM offline) | one texture per model; skeleton not resident |
| Levels | procedural demo | editor + raw binary |
| Audio | SFX + music mixed on Win32 (`waveOut`); PC speaker beeps on DOS | Sound Blaster/AdLib and music on DOS |
| Planet | procedural quadtree + LRU cache per body | cache sized to budget; screen-space error LOD |
| Planetary system | 3 bodies + active origin rebasing | 6DOF flight and 0.9 s landing transition; inertia/physical atmosphere pending |

---

## 13. Mapping to the Document Roadmap

| Phase | Status |
|---|---|
| 1. Math core and memory | ✅ implemented and tested |
| 2. World structure (cells + chunks + portals) | ✅ base implemented |
| 3. HAL and software prototype (PC/DOS) | ✅ implemented |
| 4. Physics, entities, billboards | ✅ base (terrain + sphere + MDL3 models); interior collision pending |
| 5. Tools and assets | 🟡 MDL3 converter, MWPK pack with RLE and reader; level editor and more loaders pending |
| 6. Ports to minimum consoles | 🔜 PS1, Dreamcast, N64 (HAL ready) |
| Planetary world | ✅ 3 bodies, quadtree LOD, fog, rebase, and flight/landing |
| Audio, scripting, dynamic lights | 🟡 SFX + music on Win32, PC speaker on DOS, and mouse UI; scripting and lights pending |

---

## 14. How to Add a Console Backend

1. Create `src/platform/<console>/main_<console>.c` with the main loop, input,
   and presentation.
2. Implement the HAL entry points (`begin`, `set_region`, `tri`, `billboard`,
   `project_region`) in a `backend_<console>.c` file reusing `mw_camera_view`
   to avoid duplicating math.
3. Leave `core/`, `world/`, and `game/` untouched.
4. Tune `mw_config.h` (resolution, render radius, fog, memory limits) per
   platform using `#ifdef`.
5. Validate with `--selftest` (on the host) and a capture/dump of the first
   frame.

The current separation already respects this boundary: the game and world do
not include Windows or DOS headers.
