# MOTOR3D — Roadmap Toward a Daggerfall-Style Engine

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

> Goal: turn the current codebase into a **32-bit, 8 bpp open-world 3D engine**
> capable of *streaming* vast terrains, running on DOS and retro consoles, and
> serving multiple genres through swappable game modules.
>
> Functional reference: **Daggerfall**. Technical reference: budget of
> **DOS (486/Pentium, 8–16 MB)** and **PS1 (2 MB main RAM)**.
>
> This is not a Daggerfall clone: it is a foundation for open-world games with
> retro aesthetics and constraints.

---

## 1. Design Principles

1. **Engine ≠ game.** The engine provides rendering, world, streaming, entities,
   physics, audio, UI, scripting, and saving. RPG rules, combat, magic, and
   quests live in a game module.
2. **Data > code.** Weapons, NPCs, quests, dialogues, maps, and rooms should be
   defined in files, not by recompiling C.
3. **Non-resident world.** Only a window around the player is kept in RAM; the
   rest is generated or loaded on demand.
4. **Fixed budget.** Every system has a memory and frame-time limit. No runtime
   `malloc` and no unpredictable growth.
5. **Determinism.** Same seed + same actions = same world. Required for tests,
   saves, and ports.
6. **8 bpp and fixed-point first.** The software renderer is the reference;
   console backends must be able to reuse the same logic.
7. **Authorable content.** Without an editor and asset pipeline, no large world
   is possible.
8. **Ports via HAL.** Win32, DOS, PS1, Saturn, N64, or Dreamcast must not put
   platform code into `world/` or `game/`.

---

## 2. Target Budgets

### 2.1 Platforms

| Tier | Reference | RAM | Display | Target |
|---|---|---|---|---|
| Low DOS | 486DX2/66 – Pentium 100 | 8–16 MB | VGA 320×200 8bpp | 15–20 FPS |
| Recommended DOS | Pentium 133–233 | 16–32 MB | VGA 320×200 8bpp | 25–30 FPS |
| PS1 | R3000A 33 MHz | 2 MB + 1 MB VRAM | 320×240 8bpp/15bpp | 20–30 FPS |
| Saturn | 2× SH-2 | 2 MB + VRAM | 320×224 | 20 FPS |
| N64 | R4300i | 4 MB + RSP/RDP | 320×240 | 20–30 FPS |
| Windows | Modern PC | — | 320×200 scaled | 60 FPS and dev tool |

### 2.2 Frame

Budget for 20 FPS (50 ms):

| System | Budget |
|---|---|
| Render (transform, clip, rasterize) | 32–35 ms |
| Simulation and physics | 5 ms |
| Streaming/chunk generation | 4 ms |
| Audio | 2 ms |
| UI/HUD | 1–2 ms |
| Headroom | 6–8 ms |

For 30 FPS (33 ms), draw distance, prop count, and internal resolution are
reduced; the game must stay playable, not just "prettier."

### 2.3 Memory

Resident RAM target:

| Block | DOS | PS1 |
|---|---:|---:|
| Code + stack + state | 512 KB | 384 KB |
| Framebuffer + z-buffer | 192 KB | 128 KB |
| Textures/sprites | 256–512 KB | VRAM |
| Terrain cache | 512 KB–1 MB | 384–512 KB |
| Entities and objects | 256–512 KB | 192–256 KB |
| Audio | 128–256 KB | 64–128 KB |
| UI, fonts, maps | 32–64 KB | 32–64 KB |
| Headroom | 25% | 25% |

The total must fit comfortably inside 8 MB (DOS) and 2 MB (PS1). The engine must
be able to report peak memory at any time.

---

## 3. Current State and Primary Gap

### 3.1 What already works

- 8bpp software rasterizer with z-buffer, fog, clipping, and regions.
- Deterministic 16.16 fixed-point and static memory.
- Cell-based terrain, sectors/portals, and spherical quadtree.
- **Procedural terrain streaming** (`mw_stream`): s64 global coordinates,
  origin rebasing, LRU chunk cache, incremental generation, LOD, persistent
  entities, and CRC-checked saves.
- **RPG vertical slice** (`mw_rpg`): stats, loot, dialogue, enemies, combat, and
  state saved in the extra block.
- **Towns and interiors**: deterministic town, MDL3 houses, 6 townsfolk with
  daily routines, doors, and an interior inn via portals.
- **Two-floor dungeon**: rooms, corridors, portals, stairs, boss, traps, keys,
  locked door, and persistent state in the extra block.
- **Quest and journal** (`mw_quest`): elder → boss → reward chain, modal journal
  (`J`), and portable serialization.
- **Mouse UI and procedural audio**: buttons in dialogue/inventory/journal,
  click-to-close map, mixed SFX and music on Win32, PC speaker on DOS.
- Billboards, HUD, abstract input, and basic physics.
- Floating origin in the planetary system.
- Multi-platform Win32/DOS/headless HAL.
- Automated tests and reproducible captures.

### 3.2 The biggest gap: coordinates

`fx` is a 32-bit integer with 16 fractional bits:

```text
range ≈ ±32768 units
```

If 1 unit ≈ 1 meter, the continuous world is limited to roughly **±32 km**. For
vast terrains that is not enough.

Recommended solution (implemented in `mw_stream` as `mw_worldpos` + per-chunk
rebasing, with 64-bit global noise):

```c
typedef struct {
    int32_t tile_x, tile_y, tile_z;  /* global tile coordinates */
    fx local_x, local_y, local_z;    /* position inside the tile */
} mw_worldpos;
```

- A tile can measure 256 or 512 units.
- Rendering and physics work in small local coordinates.
- When moving far from the origin, it rebases (`floating origin`), reusing the
  idea that already works in `mw_system`.
- Saves store `tile + local`, not a huge `fx`.
- 64-bit operations are avoided in hot loops.

### 3.3 Other gaps

| Area | Current State | Missing |
|---|---|---|
| World | 9 fixed chunks (island) + procedural `mw_stream` | Regions, async loading from pack |
| Interiors | Portals and sectors + inn/house + two-floor dungeon | PVS and animated doors |
| Assets | Procedural textures + MDL3/MWTX + MWPK pack with RLE | LZSS, sprites, fonts, and sounds from pack |
| Characters | Simple billboards + 6 townsfolk with routine | Directional sprites, animation |
| Gameplay | RPG vertical slice + chained quest | Full inventory, factions, crime |
| Data | C code | Data formats, scripts, external quests |
| Saving | `MW3D.SAV` v3 with CRC and extra block | Full game state, cross-platform portable format |
| UI | HUD, automap, buttons, modal journal | Full menus and interactive map |
| Audio | SFX + music mixed on Win32; PC speaker beeps on DOS | Sound Blaster/AdLib and music on DOS/consoles |
| Tools | Capture scripts | Editor, map compiler, pipeline |
| Ports | Win32/DOS | PS1, Saturn, N64, Dreamcast |

---

## 4. Target Architecture

```text
src/
├── core/          # fx, math, arena, noise, random, profile
├── render/        # rasterizer, palette, textures, sprites, sky
├── world/         # worldpos, regions, chunks, terrain, collision
├── stream/        # LRU cache, prefetch, persistent deltas
├── entity/        # pool, components, spatial hash, triggers
├── physics/       # controller, collision, gravity, water
├── audio/         # mixer, tracker/SFX, HAL
├── ui/            # fonts, menus, mouse, inventory
├── script/        # bytecode VM and events
├── save/          # versioned serialization
├── engine/        # loop, resources, configuration, game
└── platform/
    ├── win32/
    ├── dos/
    ├── ps1/
    └── headless/

games/
├── daggerfall_like/   # RPG rules, stats, magic, quests
├── island_demo/
├── portal_demo/
└── planet_demo/
```

The current demos (`island`, `portals`, `planets`) must move out of the core
and into `games/`. `mw_app.c` should remain a thin startup and module-selection
layer.

### 4.1 World hierarchy

Proposal:

- **Cell**: unit of collision and height (1 unit).
- **Chunk**: 64×64 cells.
- **Region**: 32×32 chunks (≈ 2×2 km).
- **Global tile**: 256–512 units for `mw_worldpos`.
- **World**: any number of tiles.

A `terrain_provider` decides where each chunk comes from:

- precomputed heightmap,
- deterministic procedural generation,
- imported map data,
- or a mix (procedural base + saved deltas).

The engine should not know whether the world is an island, a planet, or a
continent.

---

## 5. Phased Roadmap

Durations are rough estimates for one person, excluding art, music, and content
production. Order matters more than dates.

### M0 — Separate engine and game (1 week)

**Goal:** stop having a hardcoded demo and prepare the budget.

Deliverables:

- `mw_game` interface (init, update, render, save, config).
- Move island, portals, and planets to `games/`.
- `mw_profile` and per-subsystem memory counter.
- Deterministic RNG separated from noise.
- Input replay for tests.

Acceptance criteria:

- Existing demos (island, portals, planets, and models) still work.
- `mw_app.c` contains no genre-specific rules.
- Win32, DOS, and headless compile with the same module.

### M1 — Asset pipeline (2–3 weeks)

**Current state:** pipeline foundation implemented: `MWPK` format with index,
types, 4-byte alignment, and simple RLE; validated `mw_pack` reader;
`tools/mw_pack.py` tool to pack and list; model loading from pack with priority
over the filesystem and `--pack` flag on desktop/headless. Still missing: LZSS,
loaders for textures/sprites/fonts/sounds from pack, manifest/budget verifier,
and the PNG→texture pipeline.

**Goal:** content comes from files, not code.

Deliverables:

- `MWPK` pack format: index, types, alignment, and simple compression
  (RLE/LZSS).
- Loading of 8bpp textures, sprites, fonts, and sounds.
- Asset manifest and budget verifier.
- Tools:
  - `tools/png2tex.py` (PNG → 8bpp + palette),
  - `tools/pack.py` (packing),
  - `tools/font2bin.py`.
- Procedural fallback for current demos.

Acceptance criteria:

- Island and planet textures load from a pack.
- The executable does not contain embedded fonts or textures.
- The game runs on DOS and Windows with the same pack.

### M2 — Complete platform HAL (2 weeks)

**Current state:** Win32 has keyboard, mouse in UI, SFX and music mixed via
`waveOut`, and saving to disk. DOS uses PC speaker for effects (`PIT channel
2`); still missing Sound Blaster/AdLib, `INT 33h` mouse, and a common save
format across platforms.

**Goal:** the engine does not depend on a specific platform.

Deliverables:

- HAL for files, clock, input, mouse, audio, and saving.
- DOS: Sound Blaster/AdLib, `INT 33h` mouse, optional Mode X.
- Windows: simple audio and disk saves.
- `mw_save` interface with versioned format.

Acceptance criteria:

- The same save game loads and saves on Win32 and DOS.
- A test sound plays in DOSBox and Windows.
- The mouse works in menus.

### M3 — Vast world and streaming (3–4 weeks)

**Current state:** foundation implemented in `mw_stream`: s64 global coordinates
with rebasing, fixed LRU cache, incremental generation with prefetch, LOD with
skirts, persistence of visits/beacons/items/NPCs, fast travel, v2 save with CRC,
and automap. Still remaining: async loading from disk, regions, and more
content/NPCs. See [`STREAMING.md`](STREAMING.md).

**Goal:** solve the core problem: huge terrain without loading all of it.

Deliverables:

- `mw_worldpos` with global tile + local coordinates.
- System of regions, chunks, and cells.
- Generic `terrain_provider`.
- LRU chunk cache with memory budget.
- Ring prefetch around the camera.
- Incremental generation with per-frame limit.
- Delta persistence: modified height, objects, doors, state.
- Terrain LOD, skirts, and horizon mesh.
- Generalized origin rebasing.
- Height-sampling and grid collision.

Acceptance criteria:

- Traverse 10,000 units with no leaks and stable memory.
- No visible seams between chunks.
- The player can cross a region boundary and return: state persists.
- Save/load preserves deltas and global position.
- On DOS, streaming takes no more than 4 ms/frame.

### M4 — Cities, interiors, and dungeons (3–4 weeks)

**Current state:** deterministic town with MDL3 houses, collision, 6 townsfolk
with daily routines, and an interior inn; modular two-floor dungeon with
corridors, portals, stairs, chests, enemies, spike traps, locked door, and
persistent boss. Still missing: animated doors, NPC pathfinding, and large
cities. See [`ASENTAMIENTOS.md`](ASENTAMIENTOS.md) and
[`MAZMORRAS.md`](MAZMORRAS.md).

**Goal:** the world is not just terrain.

Deliverables:

- Reusable prefab/block format.
- Doors, portals, and exterior/interior transitions.
- Occlusion and PVS for interiors and cities.
- Block-based dungeon generator.
- Automap.
- Placement of cities and points of interest on the terrain.

Acceptance criteria:

- Enter and exit a city without reloading the whole scene.
- A 20-room dungeon runs at 20 FPS on DOS.
- Doors and object states are saved.

### M5 — Scale and atmosphere rendering (2–3 weeks)

**Goal:** make the large world look good and fit within budget.

Deliverables:

- Per-vertex lighting / low-resolution lightmap.
- Day/night cycle and simple weather.
- Animated water and cheap foam.
- Directional sprites for characters and objects.
- LOD for objects and props.
- Texture paging and simple mipmaps.
- Sky, clouds, and distant horizon.
- Culling: frustum, portals, PVS/occluders, and fog distance.

Acceptance criteria:

- City with 100 buildings and 20 NPCs at 20 FPS on DOS.
- Dungeon with torches at 20 FPS.
- The horizon does not reveal the world edge.

### M6 — Entities, physics, and generic controller (2–3 weeks)

**Goal:** allow the engine to serve more than one genre.

Deliverables:

- Entity pool with components: transform, render, collider, controller,
  inventory, stats, AI, script.
- Spatial hash for collisions and queries.
- Capsule/AABB collision against terrain and static geometry.
- Walk, run, jump, swim, and fly controller.
- Triggers and volumes.
- Generic event system.

Acceptance criteria:

- An FPS example and an adventure example use the same engine.
- The RPG module is not required to compile.
- An entity can be added without touching the renderer.

### M7 — Data, scripting, and UI (3–4 weeks)

**Current state:** mouse buttons exist in dialogue/inventory and click-enabled
automap; still missing full menus, journal, localization, and the scripting VM.

**Goal:** create content without recompiling.

Deliverables:

- Small, deterministic bytecode VM.
- Events: `on_enter`, `on_use`, `on_tick`, `on_dialogue`.
- Data formats for NPCs, items, dialogues, quests, and factions.
- Mouse UI: menus, inventory, map, journal, dialogue.
- Fonts and localization.
- Data validators.

Acceptance criteria:

- A complete quest and NPC are created purely from data.
- The game detects invalid data without crashing.
- The UI works at 320×200 with keyboard and mouse.

### M8 — NPCs, navigation, and AI (3–4 weeks)

**Goal:** make the world alive.

Deliverables:

- Daily routines and schedules.
- Navigation in interiors and cities.
- Grid/portal-graph pathfinding.
- Perception, combat, and fleeing.
- Crowd LOD: full logic nearby, simplified at distance.
- Persistent NPC state.

Acceptance criteria:

- 50 NPCs in a town at 20 FPS.
- An NPC changes routine and can be followed.
- When leaving and returning, the NPC retains its state.

### M9 — Daggerfall-style RPG layer (4–6 weeks)

**Current state:** basic vertical slice in `mw_rpg`: stats, loot, dialogue,
enemies, combat, and persistence. Still missing full inventory/equipment, quests,
factions, magic, and crime. See [`RPG.md`](RPG.md).

**Goal:** build the "game" on top of the engine, not inside it.

Deliverables:

- Attributes, skills, and levels.
- Inventory, equipment, weight, money, and shops.
- Melee and ranged combat.
- Magic, spells, and enchantments.
- Factions, reputation, and dialogue.
- Quests, rumors, and consequences.
- Crime, guards, and justice.
- Fast travel, horses, and boats.
- Diseases, vampires, and werewolves (optional).

Acceptance criteria:

- Playable loop: town → quest → dungeon → reward → save.
- The engine still compiles without this layer.

### M10 — Ports and optimization (ongoing)

**Goal:** run the same game on DOS and consoles.

Deliverables:

- PS1 backend with ordering table, no z-buffer, and CD streaming.
- Saturn, N64, or Dreamcast backend by priority.
- Mode X and page flipping on DOS.
- Hot routines in assembly if needed.
- CD streaming and memory cards on consoles.
- Per-platform memory profiles.

Acceptance criteria:

- A playable demo in a PS1 emulator.
- No dynamic allocation at runtime.
- Game logic does not change across platforms.

### M11 — Tools and content (parallel from M2)

**Goal:** create a large world without editing binaries by hand.

Deliverables:

- Terrain and region editor.
- Prefab, city, and dungeon editor.
- Entity, NPC, item, and quest editor.
- Map compiler and validator.
- Collision, LOD, and budget viewer.
- Asset exporter.

Acceptance criteria:

- Create a region, a city, and a quest from the editor.
- Run it on DOS and PS1 without touching C.

### M12 — Daggerfall-style vertical slice (6–8 weeks)

**Goal:** prove the engine can sustain a real game.

Minimum content:

- 2×2 km region with coastline, hills, and a town.
- 20–30 NPCs with routines and dialogue.
- One 15–20 room dungeon.
- Inventory, combat, and one school of magic.
- One quest with reward and consequence.
- Save/load, map, and fast travel.
- Music and sound effects.
- DOS version at 20 FPS and PS1 version in emulator.

Acceptance criteria:

- 30–60 minutes of gameplay with no crashes or leaks.
- Stable memory after entering and exiting multiple times.
- Save, quit, load, and continue in the exact same state.

---

## 6. Dependencies and Order

```text
M0 → M1 → M2 → M3 → M4 → M5 → M6 → M7 → M8 → M9 → M12
                    │
                    └→ M10 (ports, after stabilizing M3)
          M11 (tools, in parallel from M2)
```

Rules:

- Do not start the PS1 port until M3 (streaming) is stable.
- Do not build the RPG layer until M6 (entities) and M7 (data) exist.
- Do not produce large content until M11 has an editor and validator.
- Keep Windows/headless as the fast iteration platform; DOS as the reality
  check; PS1 as the extreme-budget test.

---

## 7. Recommended First Work Block

If starting tomorrow, do this before adding more visible features:

1. **M0:** split `mw_app` into engine + game modules.
2. Add per-subsystem memory and timing counters.
3. Introduce `mw_worldpos` and convert camera/player to local coordinates.
4. Implement the first `terrain_provider` with chunks and LRU cache.
5. Measure: memory, generation time, FPS, and cache hits.
6. Repeat the test on DOS, not just Windows.

That block answers the project's key question: **can the engine sustain a large
world on retro hardware?** Everything else builds on top of it.

---

## 8. Engine Acceptance Metrics

| Metric | Target |
|---|---|
| Resident memory | < 4 MB on 8 MB DOS; < 1.5 MB on PS1 |
| Peak memory | known and with no per-frame growth |
| Minimum FPS | 20 FPS in the reference scene |
| Streaming | < 4 ms/frame; cache hit rate > 95% |
| Chunk generation | < 2 ms average on DOS |
| Saving | < 2 s and < 512 KB for a region |
| Determinism | identical state with same seed and inputs |
| Soak test | 1 hour of traversal without leaks or corruption |
| Ports | same logic on Win32, DOS, and PS1 |

---

## 9. Main Risks

1. **Scope creep.** Trying to build Morrowind/Skyrim before finishing the slice.
2. **Content.** A large world without tools becomes unmaintainable.
3. **Coordinate range.** Solve it early with `mw_worldpos`.
4. **Streaming stutter.** Per-frame budget and prefetch, not full generation
   when crossing a boundary.
5. **Pixel overdraw.** The software renderer hurts with overdraw; use occlusion,
   LOD, and aggressive fog.
6. **Memory on DOS/PS1.** Static pools, budgets, and continuous profiling.
7. **Save format.** Versioned and compatible across platforms.
8. **8bpp art.** Palette and sprites require art direction, not just code.

---

## 10. What Not to Do Yet

- 3D models with complex skeletal animation.
- Shaders, per-pixel lights, or dynamic shadows.
- Ragdoll-style physics objects.
- Multiplayer.
- Infinite world with no authored points of interest.
- Modding or advanced editor before the vertical slice.
- Port to 8-bit consoles: the target is 32 bits.
- Cloning all of Daggerfall; build a playable slice first.

---

## 11. Definition of "Engine Done" for This Roadmap

The engine will be ready to support a Daggerfall-like game when it can:

- traverse continuous terrain spanning several kilometers with stable memory;
- enter and exit cities and dungeons without reloading everything;
- load assets, audio, and data from packs;
- save and restore the full state;
- run NPCs with data-defined routines and quests;
- run on DOS and PS1 with the same game logic;
- provide an editor to create regions, prefabs, and quests;
- maintain 20 FPS on the reference hardware.

That is the realistic goal. A full Morrowind or Skyrim falls outside this
roadmap; it would be a different engine, a different budget, and a different
team.
