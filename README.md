# Dulcelina 3d engine (C99)

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](LICENSE)

Initial architecture for an retro 3D engine, designed for
modern desktop and 32/64-bit consoles (PS1 as the hardware floor). It is based
on the design notes in `documentos/motor3d diseño inicial.txt`: fixed-point
math, static memory, software rasterizer, ramped cell-based world,
sectors/portals, billboards, and a graphics HAL.

**Status:** builds and runs on **Windows x64** and **MS-DOS (32-bit)** with
four playable demos, the desktop living world, and the large streaming world.
On desktop there is a **hardware OpenGL 3.3 backend** (shaders + instancing,
with 1.1 and software fallbacks):

1. **Procedural island** — cell-based terrain with 4 corner heights, animated
   sea, billboard trees, fog, and physics with gravity and jumping.
2. **Portals/Sectors** — three rooms connected by portals with recursive convex
   clipping (occlusion culling at no GPU cost).
3. **Mini-planet system** — three walkable spheres with mountains, sea, and
   craters. The active planet is always kept at the origin (0,0,0); when
   switching planets with `R`, the universe is **rebased** (floating origin)
   and the others appear in the sky. Walk in a straight line, complete a full
   lap, and return to the beacon. With `F` you take off into **6DOF free
   flight**, travel between the three spheres, and land with `Space` or `F`: a
   0.9 s transition brings the camera down to the surface, rebases the origin
   to the new planet, and returns control on foot.
4. **3D model gallery (MDL3)** — zero-copy binary loading, `int16` vertices,
   per-triangle UVs at 1/16 texel precision, keyframes, baked lighting,
   external `.mwtex` textures, and static arena allocation. The gallery
   includes `demo.mdl`, `trooper.mdl` (MD2 + PCX), and `br_ambulance.mdl` (MD3 +
   5 JPG textures), converted from **glTF 2.0 (.gltf/.glb), OBJ, MD2, MD3, and
   IQM** via `tools/mw_conv.py`; the runtime never parses those formats. See
   [`docs/FORMATOS_3D.md`](docs/FORMATOS_3D.md).
5. **Desktop living world** — town with a ring road, 11 houses, 8 cars/vans
   following a route, 12 walking people, 3 boats on the sea, a circling
   airplane, and a volcano with smoke/lava. All built with MDL3 models; the
   hardware path uses **instancing** and a **water shader** with an underwater
   effect, particles, and fog.
6. **Large planets** — the desktop system uses radii 120/90/150 with a
   384-patch cache; MS-DOS keeps 30/24/34 to conserve memory and speed.
7. **Daggerfall-style streaming world** — procedural terrain with no fixed
   limit: a 36-chunk LRU cache keeps only the window around the player, with
   incremental generation, prefetching, LOD, and skirts. Positions use **64-bit
   global coordinates** (`mw_worldpos`) and the origin is rebased whenever
   crossing a chunk boundary. Per-chunk state (visits, beacons, chests, NPCs,
   and enemies) persists and is saved in a **little-endian v3 binary with CRC**.
8. **RPG vertical slice** — health, stamina, gold, potions, weapon, XP, levels,
   and loot; NPC dialogue; persistent enemies and melee combat; death with
   respawn at a beacon; inventory/status on `I`, and RPG state saved as an extra
   block in the v3 save file.
9. **Towns and interiors** — deterministic town of 7 houses around the plaza,
   MDL3 models, collision, walkable doors, and an interior rendered with
   sectors/portals. Inside there is a merchant with dialogue who sells potions;
   exiting with `H` returns outside.
10. **Modular dungeons** — deterministic dungeon with 5–7 rooms per floor on a
    3×3 grid, connected by corridors and portals, with walkable-rectangle
    collision, chests, indoor enemies, spike traps, a locked door requiring a
    key, and two floors linked by stairs. Each floor has a boss; defeating it
    completes the elder's quest. Enter with `H`, loot/attack/open with `H`/`F`,
    and exit with `H`; chests, enemies, doors, keys, traps, bosses, active
    floor, and quest state all persist in the save file.
11. **Mouse UI, quests, and audio** — dialogue and inventory menus with
    clickable buttons, hover highlighting, and click-to-close automap and quest
    journal. Procedural sound effects (footsteps, hits, loot, doors, potions,
    level-up, and magic) and background music, mixed with `waveOut` on Win32;
    `N` mutes or unmutes.
12. **Project Editor 2.0** — `build/motor3d_editor.exe`: live engine preview
    for all 5 types (streaming, planets, dungeon, town, and interior),
    interactive camera (drag/scroll), validation, duplication, PPM export, and
    a `.bat` launcher that reproduces the project's seed, lighting, weather,
    and camera (`--seed`, `--light`, `--weather`, `--yaw`, `--pitch`, `--floor`,
    `--inside-kind`). See [`docs/PLAN_RONDA_9.md`](docs/PLAN_RONDA_9.md).

13. **Cube-sphere planet of 6 islands (v2.1)** — scene 6: the 6 faces of a
    cube-sphere are 6 island-continents with climates driven by 3D latitude
    (temperate, desert, jungle, forest, glacial tundra, and icy fjords). The
    whole logical planet fits in **48 KB** (6×64×64 cells of 2 bytes) with a
    24-entry adjacency LUT, equiangular projection (260 B LUT), 3D noise in a
    4 KB table, global rivers carved by greedy descent, a static pool of 16
    chunks with `s16` meshes, amortized streaming (1 chunk/frame), seam-free
    LOD, animated water and foam, hash-placed vegetation, a recycled fauna
    pool (fish, birds, critters), a continuous 3D camera with no snaps when
    crossing edges, and an orbital view of the whole globe. Walk, swim, or
    sail with either the **software rasterizer** or **OpenGL 3.3**. See
    [`docs/CUBO_ESFERA.md`](docs/CUBO_ESFERA.md).

Backend selection is automatic: OpenGL 3.3 (shaders + instancing) →
OpenGL 1.1 → software rasterizer. `--renderer` lets you force one.

![Procedural island](docs/img/01_isla.png)
![Portals](docs/img/03_portal_a.png)
![Planetary system](docs/img/08_planeta.png)
![Another active planet](docs/img/12_sistema_b.png)
![Full lap](docs/img/10_planeta_retorno.png)
![Interplanetary flight](docs/img/13_vuelo.png)
![MDL3 model converted from OBJ](docs/img/15_modelo.png)
![Model gallery with textures and OpenGL](docs/img/16_galeria_gl.png)
![Living world with OpenGL, instancing, and water shader](docs/img/17_mundo_vivo_gl.png)
![Living world with the software rasterizer](docs/img/18_mundo_vivo_sw.png)
![Underwater mode with fog and water shader](docs/img/19_underwater.png)
![Streaming world: large terrain with trees and chunks](docs/img/20_streaming.png)
![Automap of chunks and beacons](docs/img/21_streaming_map.png)
![Long journey with loads/unloads and global coordinates](docs/img/22_streaming_travel.png)
![Inventory and RPG stats](docs/img/23_inventory.png)
![Dialogue with a merchant](docs/img/24_dialog.png)
![Raider enemy and combat HUD](docs/img/25_enemy.png)
![Town house with doorway](docs/img/26_town.png)
![Inn interior with merchant](docs/img/27_interior.png)
![Modular dungeon with rooms and portals](docs/img/28_dungeon.png)
![Enemy and chest in a dungeon room](docs/img/29_dungeon_enemy.png)
![Town with OpenGL 3.3 and instancing](docs/img/30_town_gl.png)
![Dungeon with OpenGL 3.3 and regions/stencil](docs/img/31_dungeon_gl.png)
![Inventory with mouse buttons in OpenGL](docs/img/32_ui_inventory_gl.png)
![Dialogue with mouse buttons in OpenGL](docs/img/33_ui_dialog_gl.png)
![Dungeon with keys, traps, and locked door](docs/img/34_dungeon_features_gl.png)
![Locked door in OpenGL](docs/img/35_dungeon_door_gl.png)
![Collectible key in a room](docs/img/36_dungeon_key_gl.png)
![Spike trap and enemy](docs/img/37_dungeon_trap_gl.png)
![Dungeon boss with its own health bar](docs/img/38_dungeon_boss_gl.png)
![Staircase between dungeon floors](docs/img/39_dungeon_stairs_gl.png)
![Lower crypt with its own boss](docs/img/40_dungeon_crypt_gl.png)
![Quest journal with reward](docs/img/41_quest_log_gl.png)
![Town villager with daily routine](docs/img/42_town_npc_gl.png)
![Dialogue with the plaza elder](docs/img/43_town_npc_dialog_gl.png)
![Pause menu with mouse](docs/img/44_pause_menu_gl.png)
![Cube-sphere planet with the software rasterizer](docs/img/45_cubo_esfera_sw.png)
![Cube-sphere planet with OpenGL 3.3](docs/img/46_cubo_esfera_gl.png)
![Orbital view of the cube-sphere planet (software)](docs/img/47_cubo_orbita_sw.png)
![Orbital view of the cube-sphere planet (OpenGL)](docs/img/48_cubo_orbita_gl.png)
![Sailing in front of an island (OpenGL)](docs/img/49_cubo_costa_gl.png)
![Right face: desert and savanna (OpenGL)](docs/img/50_cubo_desierto_gl.png)
![Back face: tropical jungle (OpenGL)](docs/img/51_cubo_selva_gl.png)
![Top face: snow and tundra (OpenGL)](docs/img/52_cubo_nieve_gl.png)

## Validation

| Platform | Compiler / runtime | Status |
|---|---|---|
| Windows x64 | MinGW-w64 GCC 15.2 | ✅ 320×200 software, ~53 FPS, ~2,000 triangles |
| Windows x64 + OpenGL | MinGW-w64 GCC 15.2 / WGL | ✅ GL 3.3 compatibility: shaders, instancing, water, and HUD |
| Model gallery | Windows x64 / OpenGL / software | ✅ demo + trooper (MD2) + ambulance (MD3, 5 textures) |
| Living world | Windows x64 / OpenGL / software | ✅ houses, cars, people, boats, airplane, volcano, and particles |
| Streaming world | Windows x64 / headless | ✅ s64, rebase, 10,000 u, entities, v3 save with CRC |
| Cube-sphere planet (6 islands) | Windows x64 / headless | ✅ 48 KB map, 16-chunk pool, full lap, SW + OpenGL, parity 2.92 / 0.00 % |
| RPG vertical slice | Windows x64 / headless | ✅ chained quest, loot, dialogue, combat, and persistence |
| Mouse UI | Windows x64 | ✅ buttons in dialogue/inventory/journal and map close |
| Procedural audio | Windows x64 / MS-DOS | ✅ SFX and music with waveOut; PC speaker beeps on DOS; mute with `N` |
| Towns and interiors | Windows x64 / headless | ✅ houses, villager routines, collision, doors, and saving |
| Modular dungeons | Windows x64 / headless | ✅ two floors, stairs, boss, chests, traps, locked doors, and persistence |
| Desktop OpenGL path | Windows x64 | ✅ instanced houses, interiors, and dungeons with stencil |
| Large planet | Windows x64 / headless | ✅ radii 120/90/150; full lap in 6470 frames |
| MS-DOS (DJGPP i586, 32-bit) | DJGPP GCC 12.2 + CWSDPMI | ✅ VGA Mode 13h, 320×200, 40–53 FPS in DOSBox Pure |
| Mini-planet | Windows / headless | ✅ full lap: 754 u traveled, returned within 2 u of start |
| Planet system | Windows x64 / MS-DOS | ✅ 3 bodies, active body rebased to origin, and `R` to switch |
| Flight and landing | Windows / MS-DOS / headless | ✅ takeoff, 6DOF flight, 0.9 s descent, and rebase to target planet |
| MDL3 models | Windows / MS-DOS / headless | ✅ arena loading, keyframes, 1/16 UVs, textures, and zero-copy draw |
| PC converter | Python 3 | ✅ glTF/GLB, OBJ, MD2, MD3, and IQM -> MDL3 |
| PS1 (PSn00bSDK) | mipsel-none-elf GCC 12.3 | ✅ ~1.17 MB PS-EXE; software→VRAM bring-up; GPU backend 🔜 |
| Dreamcast / N64 | KallistiOS / libdragon | 🔜 same HAL API, backend pending |
| Vulkan | MinGW-w64 + Vulkan headers (`VKINC`) | ⚙️ optional: `mingw32-make VULKAN=1`; builds software + OpenGL only by default |

Tested on real (emulated) MS-DOS with DOSBox Pure via RetroArch:

![MS-DOS](docs/img/06_dos_isla.png)
![Planetary system in MS-DOS](docs/img/11_dos_planeta.png)
![Flight in MS-DOS](docs/img/14_dos_vuelo.png)

## Build and Run

The project uses the shared toolchain installed on this machine. Paths can be
overridden (`MINGW=...`, `DJGPP=...`).

### Windows x64

```powershell
# from D:\proyectos\motor3D
powershell -File scripts/build_windows.ps1

.\build\motor3d.exe                 # demo with 960x600 window and OpenGL
.\build\motor3d_planeta.exe         # dedicated mini-planet system executable
.\build\motor3d_archi.exe           # cube-sphere planet of 6 islands (scene 6)
.\build\motor3d_archi.exe --renderer sw   # same scene with the software rasterizer
.\build\motor3d_archi.exe --renderer gl   # same scene with OpenGL 3.3 (hardware)
.\build\motor3d_modelos.exe         # textured model gallery (OpenGL)
.\build\motor3d.exe --scene 4       # living world: town, traffic, sea, and volcano
.\build\motor3d.exe --scene 5       # large world with streaming and saving
.\build\motor3d.exe --renderer sw   # force the software rasterizer
.\build\motor3d_modelos.exe --renderer sw
.\build\motor3d_modelos.exe --shot build\galeria.ppm --frames 60
.\build\motor3d.exe --scene 4 --shot build\mundo_vivo.ppm --frames 90
.\build\motor3d.exe --scene 5 --shot build\streaming.ppm --frames 120
.\build\motor3d.exe --scene 5 --town --shot build\town_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --town --npcfocus 0 --shot build\npc_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --dungeon --shot build\dungeon_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --dungeon --floor 1 --shot build\cripta_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --focus boss --shot build\boss_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --focus stairs --shot build\stairs_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --inv --shot build\inv_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --talk --shot build\dialogo_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --quest --journal --shot build\diario_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --mute   # start with audio muted
.\build\mw3d_headless.exe --selftest
.\build\mw3d_headless.exe --modeltest
.\build\mw3d_headless.exe --streamtest
.\build\mw3d_headless.exe --rpgtest
.\build\mw3d_headless.exe --questtest
.\build\mw3d_headless.exe --audiotest
.\build\mw3d_headless.exe --towntest
.\build\mw3d_headless.exe --dungeontest
.\build\mw3d_headless.exe --streamflow
.\build\mw3d_headless.exe --planettest
.\build\mw3d_headless.exe --cachetest
.\build\mw3d_headless.exe --systemtest
.\build\mw3d_headless.exe --flighttest
.\build\mw3d_headless.exe --architest
.\build\mw3d_headless.exe --archiflow
.\build\mw3d_headless.exe --archimap
.\build\mw3d_headless.exe --scene 6 --frames 24 --render-each --out build\cubo_sw.ppm
.\build\mw3d_headless.exe --scene 6 --cam 0,25,96,2048,-140 --frames 8 --out build\cubo_orbita.ppm
.\build\mw3d_headless.exe --scene 1 --out build\shot_portal.ppm --cam -8,2,-4,721,0
.\build\mw3d_headless.exe --scene 2 --out build\planeta.ppm
.\build\mw3d_headless.exe --scene 3 --out build\modelo.ppm
.\build\mw3d_headless.exe --scene 3 --model assets\models\mi_modelo.mdl --out build\mi_modelo.ppm
.\build\mw3d_headless.exe --scene 5 --player --frames 600 --forward --run --out build\streaming.ppm
.\build\mw3d_headless.exe --scene 5 --player --map --mark --out build\streaming_mapa.ppm
.\build\mw3d_headless.exe --scene 5 --player --frames 180 --inv --out build\inventario.ppm
.\build\mw3d_headless.exe --scene 5 --player --frames 180 --talk --out build\dialogo.ppm
.\build\mw3d_headless.exe --scene 5 --player --enemy --frames 60 --out build\enemigo.ppm
.\build\mw3d_headless.exe --scene 5 --player --town --frames 60 --out build\poblado.ppm
.\build\mw3d_headless.exe --scene 5 --player --inside --frames 60 --out build\interior.ppm
.\build\mw3d_headless.exe --scene 5 --player --dungeon --frames 60 --out build\mazmorra.ppm
```

The desktop renderer is chosen with `--renderer gl|opengl|sw|software`
(defaults to trying OpenGL and falling back to software if no context is
available). `--vsync 0` disables vertical sync, and `--shot ruta.ppm --frames N`
captures the framebuffer (including the HUD) and exits: this is useful for
validating the hardware backend without relying on screen captures.
`--fixedstep` fixes `dt = 1/60 s` (matching headless) so screenshots are
reproducible across backends. `--renderer vulkan` uses Vulkan only if the
executable was built with `mingw32-make VULKAN=1`; otherwise it warns and uses
OpenGL. `--underwater` places the camera beneath the sea in scene 4 to test the
underwater fog/tint. In scene 5, `--inside`, `--dungeon`, `--inv`, `--talk`,
and `--quest` start directly in the inn, the dungeon, the inventory, a
dialogue, or with the quest accepted; `--floor 0|1` chooses the floor,
`--focus door|key|trap|boss|stairs` focuses on a dungeon feature, `--npcfocus N`
places the camera in front of a villager, `--pause` opens the pause menu,
`--mute` disables audio, `--light N` forces the global light level (0..15) of
the day/night cycle, `--torch N` adjusts the player's torch, and
`--weather clear|rain|snow` chooses the weather. For editor projects:
`--seed N` sets the seed (world/town/dungeon/planets), `--yaw N` and `--pitch N`
set the initial camera orientation, and `--inside-kind 0|1` chooses house or
inn with `--inside`. For capture and parity tooling, `--cam x,y,z,yaw,pitch`
teleports the free camera (e.g. `--cam 0,25,96,2048,-140` for the orbital
view) and, in scene 6, `--archi face,u,v,yaw[,pitch]` places the player on a
grid cell of a face.

The **map editor** is what `build/motor3d_editor.exe` opens by default. A map
(`maps/*.mwmap`, text format `MWMAP 1`) consists of rooms (sectors), portals
between adjacent rooms, and objects (start, exit, chests, enemies, boss, keys,
doors, traps, stairs, lights, NPCs):

- 2D floor plan on the left: `R` draws rooms by dragging, `P` creates a portal
  with a click on a shared wall, `O` places the object selected on the toolbar,
  and `V` selects, moves, and resizes with handles. Mouse wheel = zoom, right
  button = pan or context menu, double-click = move the 3D camera there.
- Live 3D view at top right (drag = look, wheel or W/S = move forward) and a
  properties panel with textures, sizes, and heights.
- Undo/redo (`Ctrl+Z`/`Ctrl+Y`, 100 steps), duplicate (`Ctrl+D`), grid snap
  (`G`), live map validation, and unsaved-changes prompt. `F1` shows the quick
  guide.
- **Archivo > Importar ejemplo** (File > Import example) loads the demo maps:
  scene 1 portals, house, inn, and both dungeon floors. The first time they are
  also written to `maps/ejemplo_*.mwmap`. Opening a dungeon or interior
  `.mwproj` converts it into a map.
- `F5` (Test) opens the map in the engine: `build\motor3d.exe --map maps\x.mwmap`.

The **project editor** (`motor3d_editor.exe --projects`, or the *Proyectos...*
button in the map editor) has a Win32 GUI with a live preview of all 5 types
(drag = orbit, wheel = zoom, export PPM, duplicate, `.bat` with the project's
parameters) and a CLI mode:

```powershell
build\motor3d_editor.exe --selftest
build\motor3d_editor.exe --list
build\motor3d_editor.exe --create town mi_pueblo 4242
build\motor3d_editor.exe --args projects\mi_pueblo.mwproj
build\motor3d_editor.exe --validate projects\mi_pueblo.mwproj
build\motor3d_editor.exe --render projects\mi_pueblo.mwproj build\mi_pueblo.ppm
build\motor3d_editor.exe --duplicate mi_pueblo mi_pueblo_2
build\motor3d_editor.exe --delete mi_pueblo
build\motor3d_editor.exe maps\mi_mapa.mwmap            # open a map
build\motor3d_editor.exe --map-export-examples maps     # write the example maps
build\motor3d_editor.exe --map-validate maps\mi_mapa.mwmap
build\motor3d_editor.exe --map-render maps\mi_mapa.mwmap build\mapa.ppm [x z yaw [pitch]]
build\motor3d_editor.exe --gui-test build\gui.bmp       # UI test
```

The **desktop build uses hardware acceleration** by default: OpenGL 3.3 with
shaders, instancing, and stencil. Town houses are drawn with
`glDrawArraysInstanced`, and interiors/dungeons use the GL backend's
stencil-based region clipping. `--renderer sw` remains available for validating
the reference rasterizer or running on machines without a GL context.

Scene 3 is a gallery: it loads all textured models in `assets/models`
(`demo.mdl`, `trooper.mdl`, `br_ambulance.mdl`) and lays them out on a grid.
Scene 4 is the living world: it also loads `assets/models/world/*.mdl` (house,
car, airplane, boat) and uses `trooper`/`ambulance` as pedestrians and vans.
The model arena size is 1.5 MB on desktop (96 KB on MS-DOS, where only
`DEMO.MDL` is loaded). Scene 5 is the streaming world: procedural terrain of
64 u per chunk, billboard trees and rocks, chests, NPCs with dialogue,
persistent enemies, a town with houses and villagers on daily routines, an inn
interior, and a two-floor dungeon with a boss, automap, fast travel, quest,
journal, combat, and inventory; it requires no external assets except the house
model. HUD coordinates are 64-bit global coordinates, and the origin is rebased
at every chunk boundary.
Scene 6 is the cube-sphere planet: six island-continents generated in fixed
point from one 48 KB logical map, streamed into a static 16-chunk mesh pool,
walkable on foot, swimmable and sail-able, with a continuous 3D camera, LOD
stitching, animated water/foam, deterministic props and fauna, and an orbital
view when the free camera climbs above 24 u. It runs unchanged on the software
rasterizer and on the OpenGL 3.3 backend (see `docs/CUBO_ESFERA.md`).

### 3D Formats and Textures (PC Converter)

The runtime only reads `MDL3` binaries and `MWTX` textures. Conversion is done
offline:

```powershell
mingw32-make models        # demo + trooper + ambulance + living world + textures
mingw32-make convtest      # tests with synthetic OBJ/glTF/GLB/MD2/MD3/IQM
python tools/mw_conv.py mi_modelo.glb -o assets/models/mi_modelo.mdl --tex 11
python tools/mw_conv.py personaje.md2 --scale 0.0254 --anim Walk --tex 12 --tex-size 128
python tools/mw_texgen.py textura.jpg -o assets/models/textura.mwtex --size 128
python tools/mw_conv.py arma.md3 --tex-map assets/models/arma/textures.json
```

`mw_texgen.py` downscales the image and quantizes it to the engine's fixed
palette, producing an 8bpp indexed texture used by both the software rasterizer
and the OpenGL backend (which uploads it as RGBA). For MD3 files with multiple
materials, `--tex-map` takes a JSON `{ "name_without_extension": texture_index }`
and the converter tags each triangle with its texture (flag `4` + `pad` byte).
Full details are in [`docs/FORMATOS_3D.md`](docs/FORMATOS_3D.md).

### MS-DOS (DJGPP 32-bit)

```powershell
powershell -File scripts/build_dos.ps1

# Output:
#   build/dos/MW3D.EXE       -> interactive demo (VGA 13h)
#   build/dos/MW3DSHOT.EXE   -> selftest, writes SHOT.PPM and exits
#   build/dos/CWSDPMI.EXE    -> DPMI host
#   build/dos/MW3D.conf      -> DOSBox / DOSBox Pure template
#   build/dos/PLANETA.conf   -> boot straight into the planetary system
#   build/dos/FLIGHT.conf    -> flight selftest, writes FLIGHT.PPM
#   build/dos/DEMO.MDL       -> MDL3 model for scene 3
```

In DOSBox / DOSBox Pure: load `build/dos/MW3D.conf` (`autoexec` mounts the
folder as `C:` and launches `MW3D.EXE`). You can also run the `.EXE` directly
on real DOS; the DJGPP stub loads `CWSDPMI.EXE` if it sits next to the
executable (or run `CWSDPMI` beforehand). To start on the planet:

```powershell
# edit MW3D.conf or run from the DOS prompt
C> MW3D.EXE -scene 2
```

> `mount C .` uses the process working directory. If you launch RetroArch
> manually, `cd` into `build/dos` first (or use `scripts/build_dos.ps1` and the
> `.conf` `autoexec`):
>
> ```powershell
> cd D:\proyectos\motor3D\build\dos
> C:\RetroArch-Win64\retroarch.exe -L C:\RetroArch-Win64\cores\dosbox_pure_libretro.dll MW3D.conf
> ```
>
> `MW3DSHOT.conf` does the same with `MW3DSHOT.EXE`, which writes `SHOT.PPM`
> and exits: it serves as an automated test of the DOS renderer. `FLIGHT.conf`
> launches that selftest in scene 2, enters flight, climbs, and looks down for
> 80 frames, writing `FLIGHT.PPM` (used for `docs/img/14_dos_vuelo.png`).

### PlayStation 1 (PSn00bSDK)

```powershell
mingw32-make -f Makefile.ps1
# Output: build/ps1/motor3d.exe (PS-EXE)
```

The first PS1 milestone reuses the engine's software rasterizer and uploads the
8bpp framebuffer to VRAM as a double-buffered 15bpp image; the controller maps
to `mw_input`. The file backend uses BIOS calls (`open/read/lseek/close`) for
CD-ROM and memory card. The ordering-table GPU backend, full memory card
saving, and SPU audio are still pending. The SDK path can be overridden with
`PSXSDK=...`.

### Tests

```powershell
mingw32-make test          # selftest + model + fuzz + lap + cache + system + flight + stream + rpg + audio + town + dungeon
mingw32-make tests         # quad/room/palette -> build/shots/test_*.ppm
mingw32-make convtest      # converter: OBJ/glTF/GLB/MD2/MD3/IQM -> MDL3
mingw32-make gltest        # gallery capture with the OpenGL backend
mingw32-make bench         # performance baseline + hash regression
mingw32-make editor        # project editor (Win32 GUI + CLI mode)
mingw32-make editortest    # editor selftest: 5 real previews, parser, args, PPM
powershell -File scripts/ci.ps1   # build + tests + regression + SW/GL parity + DOS build
powershell -File scripts/parity.ps1 -Report   # SW vs OpenGL parity without failing
```

`scripts/parity.ps1` captures scenes 0, 2, 3, 4, and 5 with `--renderer sw` and
`--renderer gl` (`--fixedstep`, same frames), strips the HUD, downscales 4×4 to
cancel out 8 bpp dithering, and compares with `tools/parity_check.py`. Images
and diffs go to `build/parity/` (`tools/ppm_strip_png.py` joins them into a
PNG). It requires a window and OpenGL; on a machine without a GPU use
`ci.ps1 -SkipParity`.

Water follows the same model on both backends: the software rasterizer defers
it (`mw_render_set_defer` / `mw_render_end`) and draws it after opaque geometry
with 50% dithered blending; the OpenGL water shader uses the same palette
texture × `shade`, 0.5 alpha, and per-vertex fog. Underwater, GL keeps its own
shading.

The selftest covers: 16.16 arithmetic, symmetric rounding (negative `fx_round`),
square roots and long distances (>181 u) in 2D/3D and normalization,
trigonometric identities, static arena, deterministic noise, world generation,
convex region intersection (portals), matrices, overflow-free projection of
distant geometry, and rendering of a radius-150 planet.
The **planet test** simulates 6470 frames of walking and running: it verifies
that a full lap is completed (`laps=1`) and that the player returns to the
start (`home < 5 u`). The **cache test** renders several frames on the planet
and verifies cache hits. The **flight test** takes off, starts the descent, and
simulates the full transition until returning to on-foot mode with the target
planet active. The **rpg test** tests loot, levels, potions, death, respawn,
and serialization. The **audio test** verifies events, mute, sink, and
discarding invalid effects. The **town test** checks the deterministic town,
doors, entering a building, exiting, and saving inside. The **dungeon test**
checks the modular layout, portals, collision, chests, enemies, locked doors,
traps, state serialization, and saving inside the dungeon. The **stream test**
loads the chunk window, travels 10,000 units, rebases the origin by one million
chunks, verifies global terrain continuity, collects items, talks to NPCs,
defeats enemies, confirms everything persists after unloading and returning,
tests fast travel, and validates the v3 save with extra block and CRC. The
**stream flow** uses real scene 5: beacon with `G`, buying in dialogue via
mouse click, saving with `F5`, fast travel with `T`, teleporting, and loading
with `F9`, checking both global position and RPG state.

```text
[rpgtest] state, loot, levels, death, and serialization
[rpgtest] OK (0 failures)
[audiotest] events, mute, and audio sink
[audiotest] OK (0 failures)
[towntest] town, doors, interior, and saving
[towntest] OK (0 failures)
[dungeontest] layout, chests, enemies, doors, keys, traps, and saving
[dungeontest] OK (0 failures)
PLANET TEST: laps=1 traveled=754 circ=754 home=2
PLANET TEST: OK (full lap, returned to start)
CACHE TEST: hits=287 misses=41
CACHE TEST: OK (reuses patches across frames)
SYSTEM TEST: active 0->1->2 rebases 0->1->2
SYSTEM TEST: active centers (0,0,0) (0,0,0) (0,0,0)
SYSTEM TEST: OK (active planet rebased to origin)
FLIGHT TEST: flying=1 landing=1 frames=55 done=1
FLIGHT TEST: OK (takeoff, descent, and landing)
[streamtest] large world + streaming + persistence
  chunks=36/36 loads=36 unloads=0 visited=36
  after travel: chunks=36 loads=435 unloads=399 visited=435
  render tri=5870
[streamtest] OK (0 failures)
[streamflow] scene 5: beacon, save, travel, and load
  saved at world (-192,0), loaded at (-192,0)
  RPG: gold 10, potions 3
[streamflow] OK (scene save/load)
```

`tests/vgatest.c` is a minimal VGA Mode 13h + `nearptr` test used to validate
the DOS backend on hardware/emulator.

## Controls

| Key | Action |
|---|---|
| `W A S D` | move / fly |
| Arrow keys | turn and look |
| `Shift` | run / flight turbo |
| `Space` | jump (on foot) / land (in flight) |
| `Q` / `E` | move up / down (portals and flight) |
| `F` | enter flight (on foot) / land (in flight) |
| `R` | switch active planet (on foot only) |
| `G` | place persistent beacon (streaming world) |
| `H` | interact: item, NPC, door, key, chest, or exit |
| `F` | attack (streaming world) |
| `I` | inventory / RPG status (streaming world) |
| `J` | quest journal (streaming world) |
| `U` | use potion (streaming world) |
| `1` `2` `3` | dialogue options (streaming world) |
| Mouse | click dialogue/inventory buttons and close automap or journal |
| `N` | toggle audio mute (game starts muted) |
| `M` | open/close automap (streaming world) |
| `T` | fast travel to the nearest beacon (streaming world) |
| `F5` / `F9` | save / load game (streaming world) |
| `Tab` | cycle scenes (island → portals → planets → models → living world → streaming → cube-sphere planet) |
| `F1` | free flight (flat scenes) |
| `Esc` | quit (in scene 5, toggles the pause menu) |

In the **model gallery** (`Tab` to “MODELOS 3D (MDL3)”), the three textured
models are displayed on a grid, rotating and animating. `WASD` and the arrow
keys move the free camera; `Tab` switches scenes and `Esc` quits.

In the **living world** (`Tab` to “MUNDO VIVO”), the camera flies over a town
with a ring road. Cars/vans drive along the route, people walk along the
sidewalk, boats sail on the sea, the airplane circles overhead, and the volcano
emits smoke and lava. Descending below sea level (`Q`/`E` or flying) activates
the underwater fog/tint. Models are drawn with **instancing** in OpenGL 3.3 and
fall back to per-model draws on software/GL1.

In the **planetary system**: walk with `WASD`, turn with the arrow keys, `R`
switches the active planet (and rebases the origin), and the beacon marks the
start. When you complete a full lap, `¡VUELTA COMPLETA!` appears and the
counter increments. The HUD shows the active planet, progress, distance to the
start, and rebase count.

Press `F` to take off. In flight, `WASD` moves the ship, `Q`/`E` ascends and
descends, the arrow keys orient the ship in 6DOF, and `Shift` enables turbo.
The HUD displays speed, nearest planet, and altitude above its surface. If
altitude is below 8 u, `Space` or `F` starts landing; otherwise it warns with
`ACERQUESE A UN PLANETA` (move closer to a planet). Over 0.9 s the camera
interpolates position and basis (smoothstep), the origin is rebased to the
target planet, and you respawn on foot.

In the **streaming world** (`Tab` to “MUNDO STREAMING”), you walk across
procedural terrain spanning thousands of units. The cache keeps 36 chunks (9 on
MS-DOS) around the player and loads/unloads as you move; the HUD shows resident
chunks, loads, unloads, global position, visited chunks, beacons, and items, as
well as health, stamina, gold, potions, and weapon. `G` places a beacon, `H`
picks up a chest or opens an NPC dialogue, `F` attacks, `I` opens the
inventory/status, `U` uses a potion, `M` opens the automap, `T` travels to the
nearest beacon, and `F5`/`F9` save and load `MW3D.SAV`. The origin is rebased
when crossing each chunk, and memory usage does not grow as you travel. The
player starts in a plaza surrounded by houses: `H` near a door enters the
house/inn; once inside, `H` talks to the merchant or exits. Six villagers walk
around town according to the time of day (home, market, plaza, and stroll);
the elder in the plaza offers the boss quest (`1`/`2`/`3` or click). Near the
plaza there is a ruin: `H` enters a two-floor dungeon with chests, enemies,
traps, key, door, and boss; the staircase in the key room descends to the
crypt. `J` opens the quest journal, and `F5`/`F9` also save/load the boss and
active floor. Saving indoors stores the exterior position. Dialogues, the
inventory, and the journal accept mouse clicks on their buttons (with hover
highlighting), and clicking closes the automap; `N` mutes SFX and music.

In the **cube-sphere planet** (scene 6, `Tab` or `motor3d_archi.exe`), `WASD`
walks on land, wades rivers, and swims/sails the ocean (`Shift` runs on land
and sails faster on water; `Space` jumps on land); the arrow keys turn and
look with a continuous 3D camera that never snaps when crossing a cube edge.
`F1` toggles the free camera: near the surface it streams chunks around the
camera, and above 24 u over the sea it draws the whole globe from the logical
map. The HUD shows the current face, movement mode, chunk pool, builds, edge
crossings, altitude, biome, HD/LOD chunk counts, river cells, view radius,
and fog distance. `--renderer sw` and `--renderer gl` run the same example on
the software rasterizer and on OpenGL 3.3; `--archi face,u,v,yaw[,pitch]`
places the player and `--cam x,y,z,yaw,pitch` places the free camera (useful
for reproducible screenshots).

On MS-DOS, the keyboard is read via `bioskey()` (BIOS polling, includes
typematic repeat). No custom IRQ handlers are installed: this is more robust in
DOSBox and on real hardware.

## Project Structure

```
motor3D/
├── src/
│   ├── core/            # no OS dependencies
│   │   ├── mw_fixed.*   # 16.16 fixed-point, sqrt, distances
│   │   ├── mw_sintab.h  # 4096-entry Q15 sine table (generated offline)
│   │   ├── mw_math.*    # Vec3 / Mat4
│   │   ├── mw_arena.*   # static allocator
│   │   ├── mw_noise.*   # 2D/3D value noise + integer FBM
│   │   ├── mw_audio.*   # SFX events and mute (platform sink)
│   │   ├── mw_pack.*    # MWPK asset pack with RLE/LZSS
│   │   ├── mw_file.*    # file HAL (stdio / CD / memory card)
│   │   ├── mw_profile.* # render timings and counters (--bench)
│   │   ├── mw_platform.h# platform detection and memory profile
│   │   ├── mw_endian.h  # endianness and little-endian readers
│   │   └── mw_config.h
│   ├── render/          # HAL + 8bpp software rasterizer
│   │   ├── mw_render.*  # pipeline, clipping, z-buffer, regions, sky
│   │   ├── mw_model.*   # MDL3: arena loading, keyframes, and drawing
│   │   ├── mw_palette.* # 256-color palette + dithering + light LUT
│   │   ├── mw_texture.* # procedural textures (no external assets)
│   │   └── mw_font.*    # built-in 5x7 font
│   ├── world/
│   │   ├── mw_terrain.* # cells, chunks, ramps, sea, billboards
│   │   ├── mw_portal.*  # sectors, portals, recursive traversal
│   │   ├── mw_planet.*  # cube-sphere quadtree, 3D terrain, beacon
│   │   ├── mw_system.*  # 3 planets + floating origin
│   │   ├── mw_living.*  # town, traffic, sea, volcano, and routes
│   │   ├── mw_stream.*  # large world, LRU cache, persistence, and saving
│   │   └── mw_archi.*   # cube-sphere planet: 48 KB map, chunk pool, fauna
│   ├── game/
│   │   ├── mw_app.*     # demos, camera, HUD
│   │   ├── mw_particles.* # billboard smoke/lava
│   │   ├── mw_physics.* # gravity, jump, bilinear height
│   │   ├── mw_planet_player.* # walking on a sphere (parallel transport)
│   │   ├── mw_rpg.*     # stats, inventory, loot, dialogue, levels
│   │   ├── mw_town.*    # deterministic town and doors
│   │   ├── mw_interior.* # sector/portal inn and house
│   │   ├── mw_dungeon.* # modular room/portal dungeon
│   │   ├── mw_script.*  # bytecode VM for triggers/events
│   │   ├── mw_nav.*     # A* grid for NPCs
│   │   ├── mw_weather.* # billboard rain/snow
│   │   ├── mw_entity.*  # static pool + billboards
│   │   └── mw_input.*   # abstract actions
│   └── platform/
│       ├── win32/       # Win32 window + OpenGL (WGL) + winmm audio
│       ├── dos/         # VGA 13h, DAC palette, BIOS keyboard, uclock
│       ├── ps1/         # PSn00bSDK: GPU/pad, BIOS files
│       ├── editor/      # Win32 project editor
│       └── headless/    # PPM rendering + selftest
├── assets/models/       # demo + trooper + ambulance + world/ (houses, cars...)
├── dist/dos/            # DOS runtime templates
├── docs/
│   ├── CAPACIDADES.md   # full catalog of features and controls
│   ├── ARQUITECTURA.md  # detailed design and porting guide
│   ├── FORMATOS_3D.md   # MDL3/MWTX pipeline and format converter
│   ├── STREAMING.md     # large world, chunk cache, and saving
│   ├── RPG.md           # stats, loot, dialogue, combat, and RPG saving
│   ├── ASENTAMIENTOS.md # towns, houses, doors, and interiors
│   ├── MAZMORRAS.md     # modular dungeon, portals, and chests
│   └── img/             # screenshots
├── scripts/             # builds and captures
├── tools/               # mw_conv, mw_texgen, gen_world_models, and tests
├── tests/               # rasterizer, VGA, trig, and PPM analyzer tests
├── Makefile             # Windows x64
└── Makefile.dos         # MS-DOS (DJGPP)
```

## Technical Features

- **Pure C99**, no external dependencies in the core (only `stdint.h`).
- **16.16 fixed-point** throughout the runtime; 64-bit integers for
  intermediate products. No `float` or `double` in the engine.
- **4096-unit full-circle angles**, 4096-step Q15 sine table generated offline
  and stored in ROM (8 KB): no runtime initialization or FPU required.
- **Software rasterizer** with:
  - **affine** texture mapping (intentional PS1-style wobble),
  - 16-bit **1/z z-buffer**,
  - per-vertex **Gouraud shading** (4-bit),
  - **8×8 ordered-dithering fog**,
  - frustum clipping and **convex screen-space clipping**,
  - color-key billboards.
- **256-color palette** generated at runtime, 14 ramps × 16 shades.
- **Cell-based world** of 32×32 cells per chunk, 4 heights per cell (ramps),
  UV-animated water, deterministic vegetation scatter.
- **Sectors + portals** with convex region intersection and bounded recursion;
  walls are split around openings.
- **Planet system with floating origin**: three bodies at relative positions;
  the active one stays at (0,0,0) and switching with `R` rebases the entire
  system. The patch cache is indexed per body; distant planets render with
  coarse LOD and without props or fog.
- **Free flight and landing**: `F` takes off with a 6DOF basis (independent
  position, forward, and up), `WASD` + `Q/E` translate, arrow keys orient, and
  `Shift` engages turbo. `flight_nearest` computes altitude and the nearest
  planet; if within 8 u, `Space`/`F` starts a 0.9 s smoothstep descent that
  rebases the origin to the destination and returns control on foot.
- **Spherical mini-planets with procedural LOD**: 6 cube-sphere faces traversed
  as a quadtree (the spherical equivalent of an octree, since the world is a
  surface); leaves generate grids with 3D noise, mountain ridges, craters with
  a central peak, real normals for shading, and a spherical sea, stored in a
  **384-patch LRU cache** (~240 KB on desktop, 192/~120 KB on DOS) reused
  across frames. **No persistent mesh**: RAM stays constant even as the planet
  grows. Camera uses a local basis, the player parallel-transports their
  heading, starry sky, sun, and **automatic horizon fog** that hides LOD
  transitions and defines the cutoff distance (patches beyond it are skipped).
- **MDL3 model loader**: raw binary with validated header, quantized `int16`
  vertices, per-triangle UVs at 1/16 texel, per-frame AABB, and keyframe
  animation. Loaded in a single `fread` into `mw_arena` and drawn with
  `mw_render_tri` with no copies or `malloc`. The PC converter imports glTF
  2.0/GLB, OBJ, MD2, MD3, and IQM (including glTF/IQM skinning).
- **Large streaming world** (`mw_stream`): deterministic procedural terrain of
  64 units per chunk, 36-slot LRU cache (9 on DOS) with incremental loading
  (`MW_STREAM_LOAD_BUDGET` chunks/frame), prefetching when slots are available,
  and terrain LOD starting at 40 units (2×2-cell quads) with skirts at chunk
  edges. Height is quantized to 8.8 inside the chunk so unloading and
  regenerating yields the exact same terrain. Global positions use **s64 16.16**
  (`mw_worldpos`) and 64-bit noise: the origin is rebased whenever crossing a
  chunk, removing the ±32,000 u limit of `fx`. Deterministic chests, NPCs, and
  enemies per chunk with persistent collected/greeted/defeated bitmasks.
  Visited chunks, beacons, items, NPCs, and enemies live in a table of 1,024
  records (256 on DOS); the v3 save file is little-endian field by field, with
  an FNV-1a CRC and extra block (RPG + dungeon). Fixed memory: ~529 KB cache on
  desktop (~132 KB on DOS) plus 64 KB / 16 KB for records.
- **RPG vertical slice** (`mw_rpg`): health, stamina, gold, potions, weapon,
  XP/levels, deterministic loot, dialogue with 4 NPC types, persistent enemies,
  melee combat, and beacon respawn. State serializes into 40 bytes and travels
  as an extra block in the v3 save file; the CRC covers records and extra data
  (including the 48-byte dungeon block).
- **Towns and interiors** (`mw_town`, `mw_interior`): deterministic town of 7
  houses in a ring around the plaza, global s64 positions, house MDL3 models,
  per-building collision, and walkable doors. The interior is a single room
  using sectors/portals with a merchant, exit via `H`, and saving that stores
  the exterior pose.
- **Modular dungeons** (`mw_dungeon`): deterministic layout of 5–7 rooms on a
  3×3 grid, corridors and portals, walkable-rectangle collision, chests, indoor
  enemies, spike traps, and a locked door with a key. Chests, enemies, doors,
  keys, and traps serialize into a 48-byte extra block; saving indoors stores
  the exterior pose.
- **Polygon subdivision** into 2×2-unit patches to control affine texture
  warping (necessary in large interiors).
- **No `malloc` at runtime**: static pools and buffers; an arena is available
  for level streaming.
- **Desktop hardware backend**: OpenGL 3.3 compatibility via WGL. `mw_render`
  exposes a vtable (`mw_render_set_backend`) and the backend draws the same
  triangles/billboards, applies portal regions via **stencil**, and composites
  the 8bpp HUD as a transparent overlay.
- **Instancing and shaders**: MDL3 models are drawn with VBOs and
  `glDrawArraysInstanced` (per-instance matrix); animations are grouped by
  frame. A **water shader** animates UVs, blends depth/surface, and applies fog;
  descending below sea level activates **underwater mode** (fog and overlay).
  Everything falls back to fixed-function/software if GL 3.3 is unavailable.
- **Particles**: static pool of smoke/lava billboards with gravity, emitted
  from the living world's volcano.
- **Living world**: town with a ring road, houses, cars, people, boats,
  airplane, and volcano; models live in `assets/models/world/` and are
  generated by `tools/gen_world_models.py`.
- **Larger planets**: radii 120/90/150 on desktop and a 384-patch LRU cache; on
  DOS, 30/24/34 and 192 are kept to save memory.
- **HAL** `mw_render.h` ready to map to PS1 OT, PowerVR/GLdc on Dreamcast, N64
  RDP, or Saturn VDP1.

## Measured Performance

At 320×200, 8 bpp:

| Scene / environment | FPS |
|---|---|
| Procedural island, Windows x64 (GDI blit x3) | ~53 |
| Planetary system, Windows x64 (quadtree + fog + cache) | ~53 |
| Model gallery, Windows x64 + OpenGL | ~53 |
| Procedural island, Windows x64 + OpenGL | ~53 |
| Living world, Windows x64 + OpenGL 3.3 (instancing/water) | ~53 |
| Living world, software rasterizer 320x200 | ~54 |
| Streaming world, Windows x64 + software (≈4-11k triangles) | ~53 |
| Procedural island, DOSBox Pure `cycles=max` | ~40–53 |
| Planetary system, DOSBox Pure `cycles=max` (with cache) | ~32 |

The island draws ~1,900–2,100 triangles/frame; the planetary system
~2,600–3,100 (active planet detailed + two others with coarse LOD). There is no
persistent mesh: a **fixed 384-patch LRU cache** (~240 KB on desktop,
192/~120 KB on DOS, shared and indexed per body) plus ~2.4 KB of metadata per
planet is used. That is still less than the 375 KB of the previous fixed mesh,
and the radius can grow without increasing memory (the cache size is constant).

## Current Limitations

- Desktop audio mixes **procedural effects and music** (8-bit PCM WAV in memory
  via `waveOut`); there is no sample-based tracker or more than one track.
- On MS-DOS, events play as **PC speaker** beeps (PIT channel 2); Sound
  Blaster/AdLib support and music are missing.
- MDL3 models can use **multiple textures per triangle** (flag 4 + `pad` byte),
  but the skeleton is not preserved at runtime: animations are baked per frame
  and `bone_id` is reserved for rigid parts.
- The hardware backend is **OpenGL 3.3 compatibility** (with 1.1 and software
  fallbacks); **Vulkan** (`src/platform/win32/mw_vk.c`) is optional and
  experimental: it is only enabled with `mingw32-make VULKAN=1` and is not
  covered by the parity test. OpenGL fog uses per-vertex fog coordinates
  (`glFogCoordfEXT`) with the same 0..15 levels as the software rasterizer, but
  without 8×8 ordered dithering; portals use stencil instead of exact 2D
  polygon clipping.
- Hardware water uses a shader with animated UVs; in software it is an animated
  texture blended with 50% dithering (no z-write). Underwater mode is fog +
  tint, not physical scattering.
- There is no true water blending: it is dithering in software and a shader in
  OpenGL; the sea is generated per cell (stair-stepped shoreline).
- Software mipmaps are disabled on low-memory profiles (DOS/PS1) and weather
  uses fewer drops on those profiles; underwater fog/tint remains a color
  trick, not physical scattering.
- Interiors have no wall collision (flight mode for inspection).
- Portal culling uses the projected convex region, but does not clip geometry
  against 3D portal planes (it does exact 2D clipping).
- The streaming world uses s64 global positions and chunk rebasing, but
  generation is still procedural on the CPU and main thread: there is no async
  loading from disk/pack or threading. Chests, NPCs, and enemies are
  deterministic billboards with persistent bitmask state; the RPG is a vertical
  slice: there is a chained quest and journal, but no full inventory/equipment,
  factions, branching dialogue, or pathfinding. The six villagers follow daily
  routines via interpolation, without navigation. Enemies wander and attack by
  proximity. The town has house/inn templates and global per-building
  collision; interiors are a single room. The modular dungeon has two floors,
  rooms/corridors/portals, chests, enemies, traps, key, door, and boss with
  persistence; there are no animated doors or fine-grained collision. Collision
  is rectangle-based. Terrain LOD uses 2×2-cell quads and skirts along edges,
  without a far-horizon ring. On MS-DOS the scene is not reachable because the
  build keeps 4 scenes and a 2.5 MB model arena, though the module compiles with
  9 chunks and 256 records.
- There are per-vertex point lights and a global day/night light, but no
  shadows, per-pixel lighting, or volumetric fog.
- The planetary system uses a procedural quadtree with a **384-patch LRU
  cache** on desktop (192 on DOS/low-memory profile; ~240 KB / ~120 KB, shared
  per body): at rest it reuses 100% of patches after the first frame; while
  moving it stays around 98% hits. Flight is kinematic (no inertia or fuel),
  landing requires being within 8 u of the surface, and there is no water or
  prop collision; vegetation consists of billboards.
- The atmosphere transition is a smooth fade/descent, not a physical model: no
  volumetric scattering, clouds, or reentry overheating.
- On MS-DOS, the video mode is set via the BIOS (`int 10h`); very old hardware
  would benefit from a VESA backend for higher resolutions.

## Next Steps

1. True async chunk loading from disk/pack or on a background thread; today
   generation is procedural and spread by budget on the main thread.
2. Deeper RPG: full inventory/equipment, shops with prices, more quests,
   factions, branching dialogue, and NPC pathfinding.
3. Larger towns, animated doors, and more dungeon/boss variants.
4. Far-horizon ring and entity LOD; skirts only hide nearby cracks.
5. PS1 backend (PSn00bSDK, ordering table) and Dreamcast (KallistiOS/GLdc).
6. Per-vertex point lights and semitransparent water with dithering.
7. Project editor: undo/redo, visual entity placement, and `.bin` exporter
   (preview for all 5 types is already in `motor3d_editor.exe`).
8. Tracker music with samples, pitch variation, and a Sound Blaster/AdLib sink
   for DOS.
9. Bytecode VM for per-cell events/triggers.

The rasterizer optimization, instance culling, and editor 2.0 round (plan,
benchmark, and verification) is in [`docs/PLAN_RONDA_9.md`](docs/PLAN_RONDA_9.md).
The previous math and rendering audit (bugs fixed and optimizations) is in
[`docs/AUDITORIA_2026-12.md`](docs/AUDITORIA_2026-12.md).
Detailed design, design decisions, and the porting guide are in
[`docs/ARQUITECTURA.md`](docs/ARQUITECTURA.md). The complete catalog of
features, controls, and tests is in [`docs/CAPACIDADES.md`](docs/CAPACIDADES.md).
The 3D model format and format converter are in
[`docs/FORMATOS_3D.md`](docs/FORMATOS_3D.md).
Asset packs are in [`docs/PAQUETES.md`](docs/PAQUETES.md).
The large world, chunk cache, and saving are in
[`docs/STREAMING.md`](docs/STREAMING.md). The RPG phase (stats, loot,
dialogue, combat, and extra save block) is in [`docs/RPG.md`](docs/RPG.md).
Towns, houses, doors, and interiors are in
[`docs/ASENTAMIENTOS.md`](docs/ASENTAMIENTOS.md). The modular dungeon is in
[`docs/MAZMORRAS.md`](docs/MAZMORRAS.md).
