# Large World with Streaming (`mw_stream`)

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

This document describes the engine's open-world layer: enormous maps without
loading the entire terrain, 64-bit global coordinates, deterministic generation,
persistent per-zone entities, fast travel, and portable saves.

The goal is not to render more polygons, but to **keep memory cost constant**
while the player traverses the world. The renderer, physics, and textures are
the same ones used by the rest of the engine.

---

## 1. What Is Implemented

| System | Status |
|---|---|
| Procedural terrain, 64 u per chunk | ✅ |
| Global coordinates `mw_worldpos` (s64 16.16) | ✅ |
| Origin rebase per chunk (world without practical limit) | ✅ |
| Noise with 64-bit global coordinates | ✅ |
| Fixed-memory LRU chunk cache | ✅ |
| Incremental loading + opportunistic prefetch | ✅ |
| Terrain LOD and skirts on chunk edges | ✅ |
| Persistent state: visits, beacons, items, NPCs, and enemies | ✅ |
| Billboard chests, NPCs, and enemies per chunk | ✅ |
| Melee combat and basic inventory/stats | ✅ |
| Interact (`H`), attack (`F`), and fast travel (`T`) | ✅ |
| Automap of visited chunks (`M`) | ✅ |
| Little-endian v3 save/load with RPG block and CRC | ✅ |
| Player physics on top of streaming | ✅ |
| Playable scene (scene 5) and autotests | ✅ |
| Asynchronous loading from disk / threads | 🔜 |
| NPCs with routines, branching dialogue, and pathfinding | 🔜 |
| Full inventory/equipment and advanced trading | 🔜 |
| Modular cities and dungeons | 🔜 |

Files:

```text
src/world/mw_stream.h      interface and per-platform configuration
src/world/mw_stream.c      world, cache, entities, persistence, save/load
src/render/mw_texture.c    procedural textures for chest, NPC, rock, and enemy
src/game/mw_physics.*      height callback for arbitrary worlds
src/game/mw_rpg.*          RPG state, loot, dialogue, and serialization
src/game/mw_app.c          scene 5, rebase, HUD, combat, automap, and keys
src/platform/headless/...  --streamtest and --streamflow
```

---

## 2. Global Coordinates and Rebase

A 32-bit `fx` only covers ±32,000 units. For a large world, two spaces are
separated:

```c
typedef struct { s64 x, z; } mw_worldpos;   // global, 64-bit 16.16
```

- Simulation, physics, and rendering use **local coordinates** `fx`, inside a
  chunk (0..63 u). They are small and fast.
- `mw_stream` stores `base_cx, base_cz`: the global chunk corresponding to
  local coordinate 0.
- When crossing a chunk boundary, the game **rebases**: it subtracts 64 u (or
  multiples) from the player/camera and adds the same offset to the base. The
  global world does not change.

```text
global = base_cx * 64 u + local
local  = global - base_cx * 64 u
```

Terrain is sampled with `mw_stream_sample_wide(s64 x, s64 z, seed)`, a
value-noise + FBM function that operates on 64-bit lattice indices. Thus the
world is continuous even when traveling millions of units: there is no
repetition or seams when rebasing.

```c
mw_worldpos w = mw_stream_worldpos(&mundo, x_local, z_local);
mw_stream_rebase(&mundo, nuevo_base_cx, nuevo_base_cz);
```

Scene 5 rebases at every chunk boundary. The coordinates shown on the HUD and
those saved to disk are global.

---

## 3. World Hierarchy

```text
cell   = 2 x 2 units              (mw_cell, 4 heights and per-vertex light)
chunk  = 32 x 32 cells = 64x64 u  (mw_stream_chunk)
window = (2*RADIUS+1)^2 chunks    (RADIUS=2 on desktop)
```

- **Cell**: four corner heights in 8.8, base texture, water flags, and 4 light
  levels.
- **Chunk**: 32×32 cell grid, up to 32 props, 4 items, 3 NPCs, and 3
  deterministic enemies. Generated when entering the window and evicted when
  leaving.
- **Window**: chunks required around the player. The cache has more slots than
  the window to absorb movement.

Local coordinates:

- `cell = x >> 17` (2 units),
- `local chunk = x >> 22` (64 units),
- `global = base + local`.

---

## 4. Deterministic Generation

`mw_stream_sample_wide` combines:

1. 4-octave FBM at scale 34 u (continent),
2. value noise at scale 9 u (detail),
3. 3-octave FBM at scale 260 u (mountains and basins).

Height is clamped to [-26, +54]. Texture is chosen by height and slope: sand,
grass, rock, or snow. Water is flagged if any corner falls below
`MW_SEA_LEVEL`.

**Seamless chunk borders**: each chunk computes a shared 33×33 vertex grid in
global coordinates. The right edge of chunk A and the left edge of chunk B are
sampled at the same point and quantized identically.

**Determinism after eviction**: heights are stored in 8.8. When a chunk is not
loaded, `mw_stream_height_at` samples the global corners and quantizes them to
8.8 before interpolating. Height does not change after unloading/regenerating.

---

## 5. Chunk Cache

```c
typedef struct {
    s64 cx, cz;       // GLOBAL chunk coordinates
    u32 stamp;        // LRU
    u8  valid;
    mw_stream_chunk chunk;
} mw_stream_slot;
```

Rules:

1. `mw_stream_update(x,z)` computes the player's global chunk.
2. It traverses the required ring from inside out (radius 2).
3. If the chunk is resident, it updates its LRU timestamp.
4. Otherwise, it takes a free slot or evicts the LRU slot outside the ring.
5. It generates at most `MW_STREAM_LOAD_BUDGET` chunks per call.
6. If **free slots** remain, it prefetches part of the next ring. This is not
   forced when the cache is full to avoid reload thrashing.

Budgets:

| Parameter | Desktop | MS-DOS |
|---|---:|---:|
| Visible radius (`RADIUS`) | 2 (25 chunks) | 1 (9 chunks) |
| Cache slots | 36 | 9 |
| New chunks per frame | 4 | 1 |
| Fog (start/end) | 30 / 80 u | 26 / 58 u |
| Coarse LOD starts at | 40 u | 30 u |
| Persistent records | 1,024 | 256 |
| Props per chunk | 32 | 12 |
| Items / NPCs / enemies per chunk | 4 / 3 / 3 | 4 / 3 / 3 |
| Approx. cache RAM | ~529 KB | ~132 KB |
| Record RAM | 64 KB | 16 KB |

The cache does not grow with the world: it is a static array inside
`mw_stream`.

---

## 6. Persistent Entities

Each chunk deterministically generates:

- **items** (`mw_stream_item`): chests and relics placed on land,
- **NPCs** (`mw_stream_npc`): villagers strolling around their home position,
- **enemies** (`mw_stream_enemy`): raiders patrolling their camp and attacking
  the player when nearby.

The persistent record stores state bitmasks:

```c
typedef struct {
    s64 cx, cz;             // global chunk
    u32 visits;
    u8  valid, mark_count;
    u32 item_mask;          // bit i = item i collected
    u32 npc_mask;           // bit i = NPC i greeted
    u32 enemy_mask;         // bit i = enemy i defeated
    mw_stream_mark marks[4];
} mw_stream_record;
```

- `H` picks up the nearest item or opens dialogue with the nearest NPC.
- `F` attacks the nearest enemy within range.
- A collected item disappears and **does not return** after
  unloading/regenerating.
- A defeated enemy does not respawn (persistent bitmask).
- If the table fills up, only records without beacons, items, NPCs, or enemies
  with saved state are evicted. Player state takes priority.

The game layer (`mw_rpg`) turns that state into a vertical slice: gold,
potions, weapon, XP, levels, health, stamina, dialogue, and combat. Its data
travels as an extra block inside the v3 save (40 bytes).

### 6.1 Basic Combat

- Enemies are billboards with their own texture and sinusoidal patrol motion.
- `mw_stream_enemy_threat` counts living enemies within 2.5 u; if any are in
  range, the player takes periodic damage.
- `mw_stream_attack` defeats the nearest living enemy within 3 u and sets its
  persistent bit.
- Each attack costs stamina and has a cooldown; stamina regenerates.
- Upon death, the player respawns at the nearest beacon with half health and
  half gold.
- Chest loot is deterministic: gold, potion, weapon, or relic.

---

## 7. Fast Travel and Automap

- `G` places a persistent beacon in the current chunk.
- `T` searches for the nearest beacon in **global coordinates**, shifts the
  origin to the destination chunk, and teleports the player. It works even if
  the beacon is millions of units away.
- `M` opens the automap: gray = visited chunk, orange = beacon, cyan = chunk
  with used items/NPCs, white = player. The map is centered on the current
  global chunk.

---

## 8. Save / Load v3

File: `MW3D.SAV` in the working directory (`F5` saves, `F9` loads).

```text
fixed header (64 bytes, little-endian)
  0  magic  "MW3S" (u32)
  4  version 3 (u16)
  6  header_size 64 (u16)
  8  record_size 64 (u32)
 12  seed (u32)
 16  tick (u32)
 20  player y (fx)
 24  yaw (s32)
 28  pitch (s32)
 32  global x (s64, 16.16)
 40  global z (s64, 16.16)
 48  record_count (u32)
 52  payload_size (u32) = records*64 + extra
 56  payload_crc FNV-1a (u32)
 60  extra_size (u32)   // RPG block, 0..4096

records (64 bytes each)
  cx, cz (s64), visits (u32), valid + mark_count,
  item_mask, npc_mask, enemy_mask (u32),
  4 beacons (x,z u16 + type + flags), padding

extra (optional)
  40 bytes of mw_rpg (hp, stamina, gold, XP, level, potions, weapon...)
  +48 bytes of mw_dungeon ('D', version 2, chests, enemies, doors,
    keys, and traps)
```

Features:

- **Little-endian and field-by-field**: independent of compiler padding.
- **Versioned**: unknown versions are rejected.
- **CRC**: covers records and extra block; a single corrupt byte invalidates
  the load.
- **Defensive validation**: record count, size, beacons, coordinates, and
  maximum extra size.
- Loading clears the chunk cache, restores seed, records, global pose, and RPG
  state, and places the origin at the player's chunk.
- Global position is preserved even if the player traveled far beyond the range
  of `fx`.

Automated test:

```text
[rpgtest] estado, botin, niveles, muerte y serializacion
[rpgtest] OK (0 fallos)
[audiotest] eventos, mute y sink de audio
[audiotest] OK (0 fallos)
[streamtest] mundo grande + streaming + persistencia
  chunks=36/36 cargas=36 descargas=0 visitados=36
  tras viaje: chunks=36 cargas=435 descargas=399 visitados=435
  render tri=5870
[streamtest] OK (0 fallos)
[streamflow] escena 5: baliza, guardado, viaje y carga
  guardado en mundo (-192,0), cargado en (-192,0)
  RPG: oro 10, pociones 3
[streamflow] OK (guardado/carga de la escena)
```

`--rpgtest` tests loot, levels, potions, death, and serialization.
`--audiotest` tests events, mute, the sink, and invalid effects. `--towntest`
tests the town, doors, and interiors. `--dungeontest` tests the dungeon, its
chests/enemies, and persistence. `--streamtest` tests the module: 10,000 u
travel, rebasing across one million chunks, terrain continuity, persistent
items/NPCs/enemies, fast travel, save/load with extra block, and CRC rejection
of a corrupt file. `--streamflow` tests real scene 5 with `G`, `F5`, `T`, `F9`,
and buying a potion via mouse click.

---

## 9. Rendering and LOD

For each resident chunk:

1. Slots from a previous origin (after fast travel/load) are discarded.
2. **Sphere culling** against frustum and fog distance.
3. **LOD**: beyond `MW_STREAM_LOD_DIST`, 2×2-cell quads are used.
4. Coarse-LOD chunks emit **vertical skirts** along all four edges to hide
   cracks against neighboring fine-LOD chunks.
5. Per cell/block: 2 triangles, UVs at 32 texels/unit, baked light, distance
   fog, and animated water if applicable.
6. Props, chests, NPCs, and enemies are drawn as billboards with the same fog.
   Defeated/collected entities are not drawn.
7. Persistent beacons are drawn from nearby records.

Typical desktop cost with the software rasterizer is ~3,000 to ~11,000
triangles per frame depending on the view; chunk generation is spread across
frames.

---

## 10. Game Integration

Physics does not know about `mw_stream`. It uses a height callback:

```c
typedef fx (*mw_ground_fn)(void *ctx, fx x, fx z);

void mw_player_update_ground(mw_player *p, const mw_input *in, s32 yaw,
                             fx dt, mw_ground_fn ground, void *ctx);
```

In scene 5:

```c
static fx stream_ground(void *ctx, fx x, fx z)
{
    (void)ctx;
    return mw_stream_height_at(&app.stream, x, z);
}

mw_player_update_ground(&app.splayer, in, app.cam.yaw, dt,
                        stream_ground, &app.stream);
stream_rebase_if_needed();      // keeps local coords inside a chunk
mw_stream_update(&app.stream, app.cam.x, app.cam.z);
```

Keys: `WASD` walk, arrow keys look, `Shift` run, `Space` jump, `G` beacon,
`H` use/pick up, `M` map, `T` fast travel, `F5` save, `F9` load, and `F1` free
camera.

---

## 11. Using It from Another Module

```c
static mw_stream mundo;

mw_stream_init(&mundo, 0xC0FFEEu);
mw_stream_update(&mundo, jugador.x, jugador.z);

fx h = mw_stream_height_at(&mundo, x, z);

mw_stream_render(&mundo, &cam, tick);

mw_stream_pose pose = { x, y, z, yaw, pitch, tick };
mw_stream_save(&mundo, &pose, "mundo.sav");
mw_stream_load(&mundo, &pose, "mundo.sav");

/* Interaction */
mw_stream_collect_item(&mundo, x, z);
mw_stream_talk_npc(&mundo, x, z);

/* Fast travel: may change the global base */
if (mw_stream_fast_travel(&mundo, x, z, &tx, &tz)) {
    jugador.x = tx;
    jugador.z = tz;
}
```

There is no `malloc`: `mw_stream` must live in static memory or in the game
arena. On desktop it uses ~529 KB for cache + ~64 KB for records; on DOS
~132 KB + ~16 KB.

---

## 12. Limitations and Next Steps

1. **True async loading**: generation is currently deterministic and budgeted,
   but runs on the main thread. A threaded queue or loading from a pack/CD is
   still needed.
2. **Richer entities**: full inventory/equipment, trading, branching dialogue,
   daily routines, and pathfinding (the current vertical slice uses counters
   and one bitmask per chunk).
3. **Creatures and combat**: enemies are static billboard raiders with short
   patrols; perception, chasing, directional animation, and attack variety are
   still needed.
4. **Cities and dungeons**: prefabs, interiors, doors, PVS, and
   exterior/interior transitions.
5. **Horizon LOD**: skirts hide nearby cracks; for longer distances, a
   low-resolution horizon ring is advisable.
6. **Shared save format**: v3 is already little-endian and field-by-field; it
   still needs validation against PS1/Dreamcast and a compression decision.
7. **DOS budget**: the module compiles and uses little RAM, but scene 5 is not
   exposed in the 4-scene DOS build. Enabling it requires trimming the model
   arena or streaming terrain from XMS/disk.

The RPG layer (stats, loot, dialogue, combat, and extra block) is documented in
[`RPG.md`](RPG.md). Towns, houses, doors, and interiors are in
[`ASENTAMIENTOS.md`](ASENTAMIENTOS.md), and the modular dungeon is in
[`MAZMORRAS.md`](MAZMORRAS.md).
