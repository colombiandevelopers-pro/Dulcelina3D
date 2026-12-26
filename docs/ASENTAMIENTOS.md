# Settlements and Interiors

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

Content phase on top of the streaming world: a deterministic settlement with
modeled houses, walkable doors, and an interior rendered with sectors/portals.
It is the first foundation for cities and dungeons.

---

## 1. What's included

| System | Status |
|---|---|
| Deterministic 7-building settlement | ✅ |
| Global s64 positions (survive rebasing) | ✅ |
| MDL3 house models and billboard door | ✅ |
| Collision with buildings | ✅ |
| Door entry/exit with `H` | ✅ |
| Sector/portal interior | ✅ |
| Merchant inside (dialogue and purchase) | ✅ |
| Saving while inside (uses exterior pose) | ✅ |
| House/inn interior | ✅ |
| Modular room-and-corridor dungeon | ✅ |
| Multiple interior templates and cities | 🔜 |
| NPCs with routines inside the city | 🔜 |
| Persistent doors and locks | 🔜 |

Files:

```text
src/game/mw_town.h/.c       settlement layout and doors
src/game/mw_interior.h/.c   room/inn with portal and merchant
src/game/mw_app.c           integration, collision, entry/exit, and HUD
assets/models/world/house.mdl
```

---

## 2. Settlement

- The center of the settlement is placed at the player's **spawn**: the terrain
  has already been validated as walkable and the player starts in the square.
- 7 buildings arranged in a ring (radius 20–21.5 u). The first is the **inn**;
  the rest are houses.
- Each building stores:
  - global `mw_worldpos` position,
  - global door point,
  - facing direction toward the square,
  - scale and type.
- Buildings are validated against `mw_stream_height_at`: if they fall in water
  or at an extreme elevation they are disabled.
- Seeding/rebasing does not affect the settlement: positions are global and the
  renderer converts them to local coordinates around the player.

### Rendering

- Drawn after the terrain using `mw_model_draw` and the model
  `assets/models/world/house.mdl`.
- `mw_model_bounds` snaps the base to the terrain height.
- Uses the streaming world's fog and distance culling (90 u).
- The door is marked with a wooden billboard (`MW_TEX_WALL_B`).
- If the model is unavailable, a wall billboard is used as a fallback.

### Collision

- Blocking radius of 3.4 u per building.
- The door is 4.4 u from the center, outside the collision radius.
- Player movement is reverted if they step into a building.

---

## 3. Doors and interiors

- Pressing `H` near a door enters the building's interior.
- The exterior pose (position, yaw, pitch) is saved and a 16×12×4.5 u room is
  built using the portal system.
- Inside:
  - a **merchant** in the back,
  - an exit door on the south wall,
  - simple collision against the room bounds,
  - walking movement with the same controller.
- `H`:
  - near the merchant → opens dialogue (buy potion with `2`),
  - near the exit → returns outside,
  - anywhere else → shows a notice.
- `I` inventory and `U` potion also work inside.
- The map and combat are disabled inside.

### Saving while inside

- `F5` saves the **exterior** pose (the one used to enter) and the RPG state.
- `F9` loads and places the player outside at that pose.
- The position inside the room is not saved; this is a known limitation.

---

## 4. HUD and controls

Outside:

```text
H USAR / ENTRAR    F ATACAR    I INVENTARIO    M MAPA    T VIAJE
```

Inside:

```text
INTERIOR: POSADA / CASA
H HABLAR / SALIR    I INVENTARIO    U POCIÓN    F5/F9 GUARDAR
```

Outside, the minimap marks the square's chunk with a sand-colored dot.

---

## 5. Tests

```text
[towntest] poblado, puertas, interior y guardado
[towntest] OK (0 fallos)
```

`--towntest` verifies:

1. Deterministic layout with the same seed.
2. Near and far door detection.
3. Entering a building and interior state.
4. Exiting with `H` and returning to the original global position.
5. Saving inside and loading: the player spawns outside at the saved pose.

Screenshots:

- `docs/img/26_town.png` — house with door.
- `docs/img/27_interior.png` — inn with merchant.

---

## 6. Limitations and next steps

1. **Deeper dungeons**: enemies, traps, and locked doors already exist;
   stairs, multiple floors, and bosses are still missing. See [`MAZMORRAS.md`](MAZMORRAS.md).
2. **More templates**: multi-room inn, blacksmith, temple, shop.
3. **Persistent city doors**: locks and open/closed state.
4. **City NPCs**: routines, navigation, contextual dialogue, and crowds.
5. **Interior collision**: currently limited to the room box; collision
   against walls/objects and stairs is still missing.
6. **Full interior saving**: save position inside, sector, and door/object
   state.
7. **Tools**: settlement and dungeon editor, prefab export.
