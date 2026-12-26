# MOTOR3D Capabilities

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

Complete catalog of what the engine implements today, how it is used, and what
remains pending. It serves as a quick reference for playing, testing, and
continuing development.

---

## 1. Platforms and Executables

| Platform | Executables | Status |
|---|---|---|
| Windows x64 (MinGW-w64) | `build/motor3d.exe`, `motor3d_planeta.exe`, `motor3d_modelos.exe` | ✅ Hardware OpenGL with software fallback |
| Windows headless | `build/mw3d_headless.exe` | ✅ PPM captures and full test suite |
| 32-bit MS-DOS (DJGPP) | `build/dos/MW3D.EXE`, `MW3DSHOT.EXE` | ✅ VGA 13h, BIOS keyboard, and PC speaker effects; 4 scenes |
| PS1 (PSn00bSDK) | `build/ps1/motor3d.exe` | ✅ ~1.17 MB PS-EXE: software→VRAM bring-up, pad, and game loop; GPU backend 🔜 |
| Dreamcast / N64 | — | 🔜 HAL ready, backend pending |
| Vulkan | `--renderer vk` | 🔜 accepted as alias and uses OpenGL |

- Desktop window: **960×600** (320×200 framebuffer scaled ×3).
- The desktop executable uses **OpenGL 3.3 compatibility** by default
  (shaders + instancing). If no context is available, it falls back to OpenGL
  1.1 or the software rasterizer.
- `--renderer sw` forces the reference software rasterizer.

---

## 2. Core (`src/core`)

- **16.16 fixed-point** (`fx`, `s32`/`s64`) throughout the runtime: no `float`
  or `double` in the engine.
- Trigonometry using a 4096-entry Q15 lookup table generated offline.
- Vectors, matrices, distances, integer square root, and angle utilities.
- **Static arena** and fixed memory pools; no `malloc` during the frame.
- 2D/3D value noise and integer FBM, deterministic across platforms.
- Deterministic RNG for world, loot, enemies, and dialogue.
- **Audio**: event queue, mute, and per-platform sink.
- **File HAL** (`mw_file`): stdio backend on PC/DOS and null backend on PS1;
  a platform installs CD-ROM or memory card via `mw_file_set_backend()`.
- **Profiling** (`mw_profile`): per-subsystem timing and counters for spans,
  shaded/z-tested/written pixels; `--bench` and hash regression.
- **Platform profiles** (`mw_platform.h`): Win32/DOS/PS1 and
  `MW_PLATFORM_LOW_MEM` for console budgets.
- **Endianness** (`mw_endian.h`): detection, swap, and little-endian readers;
  zero-copy MDL3 requires host endianness.
- **MWPK asset package** (`mw_pack`): validated header, entry table, exact and
  case-insensitive path/basename lookup, and bounded RLE with size verification.
  The platform supplies the buffer and can register it globally: loaders query
  it before the filesystem.

---

## 3. Rendering (`src/render` + `src/platform/win32/mw_gl.c`)

### 8bpp Software Rasterizer

- Indexed 320×200 framebuffer with a 256-color palette (14 ramps × 16).
- 16-bit 1/z Z-buffer, ordered-dithering fog, and color-key transparency.
- Frustum clipping, convex screen-space clipping, clip regions, and polygon
  subdivision to correct affine texture warping.
- Sky, animated water, billboards, and HUD composited over the framebuffer.
- **Global light 0..15** for the day/night cycle (`mw_render_set_light`), also
  applied on hardware backends.
- **Semitransparent water** using 50% dithering in software (no z-write); water
  retains z-testing against opaque geometry.
- **Software mipmaps** with gradient-based selection (disabled in low-memory
  profiles) and a **distant horizon** in the streaming world.
- **Weather**: rain/snow with a fixed billboard pool (`--weather`).
- **Per-vertex point lights** (max. 4): radius, intensity, and additive
  shading; the player's torch activates indoors, in dungeons, and at night. No
  shadows or per-pixel lights.

### OpenGL Backend

- **OpenGL 3.3 compatibility** with shaders, VBOs, and **instancing**
  (`glDrawArraysInstanced` for town houses).
- Clip regions and portals using **stencil**.
- Water shader with animated UVs.
- Upload of procedural and model textures; 8bpp HUD as an RGBA overlay.
- Automatic fallback to OpenGL 1.1 and then to software.
- Captures with `--shot path.ppm --frames N`.

### Models and Textures

- **MDL3** format: validated header, `int16` vertices, per-triangle UVs,
  per-frame AABB, keyframe animation, and multiple textures per triangle.
- Loaded into a static arena with a single read; no runtime skeletons.
- Procedural 64×64 textures (32×64 for trees/beacons) and external `.mwtex`
  loading on desktop.
- Game-specific textures: floor, walls, ceiling, water, grass, sand, rock,
  snow, tree, beacon, chest, NPC, enemy, trap, door, key, and stairs.

---

## 4. World (`src/world`)

### Cell Terrain and Portals

- Cell-based world with 4 corner heights, implicit ramps, animated sea, and
  billboards.
- Convex sectors with portals, recursive traversal, and occlusion by projected
  region.
- Player physics with gravity, jumping, bilinear height sampling, and deep
  water blocking.

### Planetary System

- Three planets with radii 120/90/150 using a cube-sphere quadtree and LOD,
  mountains (ridges), spherical sea, craters with central peaks and irregular
  rims, Gouraud shading from terrain normals, and height/slope splatting.
- Shared LRU cache of 384 patches (~240 KB); 192 patches on DOS.
- Floating origin: the active planet stays at the origin and the rest are
  rebased when switching with `R`.
- 6DOF flight, turbo, and landing with a 0.9 s transition.

### Living World

- Town with a ring road, houses, cars, vans, people, boats, a circling plane,
  and a volcano with smoke/lava.
- MDL3 models and particles; instancing in OpenGL.

### Daggerfall-Style Streaming (`mw_stream`)

- Unbounded procedural terrain with 64×64-cell chunks.
- **Global s64 coordinates** (`mw_worldpos`) and rebase on each chunk crossing.
- LRU cache of **36 chunks** on desktop (**9 on DOS**), prefetch, incremental
  generation with a per-frame budget, LOD, and skirts.
- Per-chunk persistence: visits, beacons, items, NPCs, and enemies in a
  1,024-record table (256 on DOS).
- Fast travel to beacons, chunk automap, streaming HUD, and little-endian v3
  saves with FNV-1a CRC and extra block.

---

## 5. Gameplay and Vertical Slice (`src/game`)

### Scripting and Navigation

- **Bytecode VM** (`mw_script`): 32-value stack, 256 B data memory, events,
  relative jumps, `EMIT`, and deterministic step limit.
- **A* navigation** (`mw_nav`): 32×32 grid, 4 neighbors, stable tie-breaking,
  zero dynamic allocation.

### RPG (`mw_rpg`)

- Health, stamina, mana, gold, potions, weapon, armor, spell, XP, level, kills,
  conversations, keys, and relics.
- Deterministic loot: gold, potion, weapon, or relic.
- Weapons: fists, dagger, and sword; increasing damage and stamina cost.
- Leveling up with increased max health/stamina and refill.
- Death with respawn at a beacon and half health/gold.
- Dialogue with 4 NPC types: villager, merchant, guard, and elder.
- Buying potions for 10 gold and rumor pages.
- Inventory/stats with `I`; use potion with `U` or click, and heal with `1` or
  click (spends mana). Armor reduces damage and the spell is learned upon
  leveling up. Extra state travels at the end of the save file with backward
  compatibility.

### Town and Interiors (`mw_town`, `mw_interior`)

- **7 deterministic houses** in a ring around spawn, using MDL3 models.
- **6 townsfolk** with daily routines: home, market, plaza, and stroll based
  on world time (one day lasts 12 real minutes and starts at 09:00).
- The elder remains in the plaza and offers the quest; merchant, guard, and
  villagers have contextual dialogue.
- Global building collision and walkable doorways.
- Inn/interior with sectors and portals, merchant, and exit with `H`.
- Saving indoors stores the exterior pose.

### Quests and Journal (`mw_quest`)

- Chained quest: talk to elder → accept → enter dungeon → defeat boss →
  return to collect gold and XP.
- States `NONE`, `ACTIVE`, `READY`, and `DONE`; reward cannot be claimed twice.
- Journal with `J`: title, status, objective, reward, and boss status.
- Portable 16-byte serialization inside the extra block.

### Dungeon (`mw_dungeon`)

- Deterministic layout of **5–7 rooms per floor** on a 3×3 grid, corridors, and
  portals.
- **Two floors** connected by stairs: upper floor and lower crypt, each with
  its own layout and persistent state.
- Collision using walkable rectangles with a safety margin.
- **Chests** with loot and looted state.
- **Interior enemies** with combat, proximity damage, and reward; A* chasing
  across the dungeon grid.
- **Boss** in the treasure chamber, with its own health, multiple visual phases,
  and reward; defeating it completes the quest.
- **Single-use spike traps**: 6–10 damage.
- **Locked door** on a leaf-room branch; the key spawns in another reachable
  room. `H` picks up the key and opens the door.
- Locked doors animate when opening (persistent state).
- `--focus door|key|trap|boss|stairs` positions the camera in front of the
  element for captures and debugging; `--floor 0|1` selects the floor.
- HUD showing floor, rooms, chests, keys, boss health, health, stamina, and
  gold.
- Persistent state: chests, enemies, doors, keys, traps, boss, and active
  floor.

---

## 6. Input and UI

- Abstract actions (`MW_ACT_*`) decoupled from keys.
- **Keyboard**: WASD, arrow keys, `Q`/`E`, `Shift`, `Space`, `F1`, `Tab`,
  `Esc`, `F`, `R`, `G`, `H`, `I`, `J`, `U`, `M`, `T`, `F5`, `F9`, `1`–`3`, `N`.
- **Mouse** on desktop:
  - position in framebuffer pixels,
  - left/right button,
  - clicking dialogue, inventory, journal, and pause buttons, with hover
    highlighting,
  - closing the automap and journal with a click.
- **Pause menu** (`Esc` in scene 5): continue, save, load, or quit; freezes
  the world while open and supports mouse navigation.
- Text HUD, health/stamina bars, contextual messages, and map markers.

---

## 7. Audio

- 9 procedural sound effects: footstep, attack, hit, damage, loot, potion,
  door, level up, and magic.
- Win32 backend: 8-bit mono 11025 Hz PCM WAV synthesis in static buffers,
  mixing in a 3-buffer ring via `waveOut`, and procedural background music
  (minor arpeggio with bass).
- Sound effects mix with the music; they no longer cut each other off.
- The game starts **muted**: `N` toggles audio (effects and music); `--mute`
  still forces a muted startup.
- MS-DOS: events map to PC speaker beeps via the PIT (channel 2); interactive
  mode plays them and turns them off when finished.
- Headless: the test sink counts events without hardware.
- A Sound Blaster/AdLib sink and music on DOS are not yet implemented.

---

## 8. Persistence

- Little-endian **v3** save with FNV-1a CRC in `MW3D.SAV`.
- Versioned header, streaming records, and extra block.
- Extra block:
  - **40 bytes** for RPG,
  - **48 bytes** for floor 0 dungeon (version 2),
  - **16 bytes** for quest,
  - **48 bytes** for floor 1 dungeon (version 2),
  - **1 byte** for active floor,
  - older 24-byte dungeon saves (version 1) and saves without quest or second
    floor data are accepted.
- Save/load with `F5`/`F9`; saving inside interiors or dungeons stores the
  exterior pose.
- Corrupt files are rejected via CRC and counter validation.

---

## 9. Tools and Assets

- `tools/mw_conv.py`: glTF/GLB, OBJ, MD2, MD3, and IQM → MDL3.
- `tools/mw_texgen.py`: image → 8bpp `.mwtex` texture with fixed palette.
- `tools/mw_pack.py`: packs assets into `.mwpk` (optional RLE or LZSS) and
  validates a pack with `--list`. Format documented in
  [`PAQUETES.md`](PAQUETES.md).
- `tools/build_model_assets.py`, `tools/gen_world_models.py`,
  `tools/gen_demo_model.py`, and `tools/ppm2png.py`.
- Included assets: demo, trooper, and ambulance models; houses and living-world
  props; `DEMO.MDL` for DOS.
- Build scripts for Windows and DOS in `scripts/`.
- **Project editor** (`build/motor3d_editor.exe`): native Win32 GUI with live
  preview of all 5 project types (streaming, planets, dungeon, town, and
  interior), interactive camera (drag = yaw/pitch, wheel = zoom), range
  validation, duplication, PPM export, and `.bat` generation with the project's
  actual flags (`--seed`, `--light`, `--weather`, `--yaw`, `--pitch`,
  `--floor`, `--inside-kind`). Fields: name, seed, radius, slots, variant,
  weather, time, yaw, pitch, and distance (`MWPROJ 1`, backward-compatible with
  older files). CLI: `--list`, `--create`, `--delete`, `--duplicate`,
  `--validate`, `--args`, `--render` (5 types), and `--selftest` (roundtrip,
  CRLF, ranges, arguments, deterministic renders, and PPM). Details in
  [`PLAN_RONDA_9.md`](PLAN_RONDA_9.md).

---

## 10. Build and Tests

```bat
mingw32-make -B all        :: desktop + planet + models
mingw32-make headless      :: captures and tests
mingw32-make test          :: full suite
mingw32-make -B -f Makefile.dos
```

Automated tests:

| Test | Coverage |
|---|---|
| `--selftest` | fixed-point, trigonometry, arena, noise, world, regions, and matrices |
| `--modeltest` | MDL3 header, triangles, frames, and vertices |
| `--fuzztest` | truncated/corrupt MDL3 and v3 save files without overflow |
| `--planettest` | full orbit and return to start |
| `--cachetest` | patch cache reuse |
| `--systemtest` | planet switching and origin rebase |
| `--flighttest` | takeoff, descent, and landing |
| `--streamtest` | streaming, 10,000 u travel, rebase, entities, and save/load |
| `--rpgtest` | stats, loot, levels, death, and serialization |
| `--questtest` | offer, boss, reward, anti-duplicate, and serialization |
| `--scripttest` | bytecode VM: stack, data, branches, loop, events, and limits |
| `--navtest` | A*: shortest path, detour, unreachable, determinism, and limits |
| `--audiotest` | events, mute, sink, and invalid effects |
| `--towntest` | town, resident routines, doors, interior, and save/load |
| `--dungeontest` | layout, stairs, boss, chests, doors, and save/load |
| `--streamflow` | real scene 5 with save, fast travel, load, and mouse click |
| `editor --selftest` | 5 project types, parser/CRLF, ranges, launch args, real previews, and PPM |

Useful commands:

```bat
build\motor3d.exe --scene 5
build\motor3d.exe --scene 5 --town --shot build\town_gl.ppm --frames 60
build\motor3d.exe --scene 5 --town --npcfocus 0 --shot build\npc_gl.ppm --frames 60
build\motor3d.exe --scene 5 --dungeon --shot build\dungeon_gl.ppm --frames 60
build\motor3d.exe --scene 5 --dungeon --floor 1 --shot build\cripta_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus door --shot build\door_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus key --shot build\key_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus trap --shot build\trap_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus boss --shot build\boss_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus stairs --shot build\stairs_gl.ppm --frames 60
build\motor3d.exe --scene 5 --inv --shot build\inv_gl.ppm --frames 60
build\motor3d.exe --scene 5 --talk --shot build\dialogo_gl.ppm --frames 60
build\motor3d.exe --scene 5 --quest --journal --shot build\diario_gl.ppm --frames 60
build\motor3d.exe --scene 5 --town --pause --shot build\pausa_gl.ppm --frames 60
python tools\mw_pack.py build\assets.mwpk --rle assets\models\demo.mdl
build\motor3d.exe --scene 3 --pack build\assets.mwpk
build\motor3d.exe --scene 5 --mute
build\mw3d_headless.exe --scene 5 --player --dungeon --frames 60 --out build\mazmorra.ppm

:: Win32: project seed/camera/kind (used by the editor and its .bat)
build\motor3d.exe --scene 5 --town --seed 4242 --light 15 --weather rain
build\motor3d.exe --scene 5 --inside --inside-kind 0 --seed 77 --yaw 512
build\motor3d.exe --scene 5 --dungeon --floor 1 --seed 99
build\motor3d.exe --scene 2 --seed 777

:: Editor (opens GUI if no command is passed)
build\motor3d_editor.exe --create town mi_pueblo 4242
build\motor3d_editor.exe --validate projects\mi_pueblo.mwproj
build\motor3d_editor.exe --args projects\mi_pueblo.mwproj
build\motor3d_editor.exe --duplicate mi_pueblo mi_pueblo_2
build\motor3d_editor.exe --render projects\mi_pueblo.mwproj build\mi_pueblo.ppm
build\motor3d_editor.exe --selftest
```

---

## 11. Controls

| Key | Action |
|---|---|
| `W A S D` | move / fly |
| Arrow keys | turn and look |
| `Shift` | run / turbo |
| `Space` | jump / land |
| `Q` / `E` | up / down (portals and flight) |
| `F` | fly/land; attack in scene 5 |
| `R` | switch active planet |
| `G` | place beacon |
| `H` | interact: item, NPC, door, key, chest, or exit |
| `I` | inventory / stats |
| `J` | quest journal |
| `U` | use potion |
| `1` `2` `3` | dialogue options |
| Mouse | dialogue/inventory/journal buttons; close automap or pause |
| `N` | mute/unmute audio |
| `M` | automap |
| `T` | fast travel to beacon |
| `F5` / `F9` | save / load |
| `Tab` | switch scene |
| `F1` | free-fly camera |
| `Esc` | quit; in scene 5 opens/closes the pause menu |

---

## 12. Known Limitations and Next Phases

- **Dungeons**: two floors and a boss are implemented; animated doors,
  enemy pathfinding, and more boss variants are still pending.
- **NPCs**: basic daily routines and contextual dialogue; pathfinding,
  perception, combat, and individual persistence are pending.
- **RPG**: full inventory/equipment, variable-price shops, magic, factions, and
  crime remain pending.
- **Streaming**: generation is procedural on the main thread with an
  incremental budget; there is no asynchronous loading from disk/pack.
- **Audio**: procedural music and mixing on Win32; PC speaker beeps on DOS;
  Sound Blaster/AdLib and music on DOS are pending.
- **UI**: full menus and an interactive map are pending; the journal and pause
  menu are already modal with mouse support.
- **Collision**: rectangles/boxes, without fine-grained wall or corner
  collision.
- **Ports**: PS1 has a compiled bring-up (software→VRAM, pad, memory profile);
  GPU backend with OT, memory card, CD, and SPU audio are pending. Dreamcast,
  N64, and Saturn remain pending; Vulkan is not compiled.

Technical design is in [`ARQUITECTURA.md`](ARQUITECTURA.md); per-subsystem
status is in [`ROADMAP.md`](ROADMAP.md).
