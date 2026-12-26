# Modular Dungeons (`mw_dungeon`)

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

First block-generated dungeon on the engine: grid-based rooms,
corridors, portals, walkable-rectangle collision, entrance from the
settlement, chests, enemies, traps, and locked doors.

---

## 1. What's included

| System | Status |
|---|---|
| Deterministic 5–7 room layout on a 3×3 grid | ✅ |
| Corridors and portals between rooms | ✅ |
| Sector/portal rendering using the engine | ✅ |
| Walkable-rectangle collision | ✅ |
| Entrance from a ruin in the settlement | ✅ |
| Chests with loot and looted state | ✅ |
| Interior enemies and combat | ✅ |
| Single-use spike traps | ✅ |
| Locked door and collectible key | ✅ |
| Persistence for chests/enemies/doors/keys/traps | ✅ |
| Exit with `H` and saving using the exterior pose | ✅ |
| Multiple floors and stairs | 🔜 |

Files:

```text
src/game/mw_dungeon.h/.c   layout, sectors, portals, collision, chests,
                           enemies, doors, keys, and traps
src/game/mw_app.c          input, HUD, movement, interaction, and saving
src/render/mw_texture.c    procedural textures for trap, door, and key
docs/ASENTAMIENTOS.md      settlement, houses, and inn
```

---

## 2. Generation

- **3×3 cell grid**.
- Each room cell measures 12×12 u and cells are spaced 16 u apart: this leaves
  4 u corridors between rooms.
- It starts at the center cell and performs a **deterministic random walk**
  until there are 5, 6, or 7 rooms, always connected.
- Each room is an `mw_sector`; each corridor is as well.
- Portals are placed on the walls facing the corridor:
  - portal from room to corridor,
  - portal from corridor to the next room,
  - opening of 3 u wide by 3 u high.
- Rooms alternate `WALL_A`/`WALL_B`; corridors use the complementary
  texture.
- The entrance room has an exit door on the south wall.
- Every room except the entrance receives a chest.
- A **leaf room** of the tree is chosen as the treasure chamber and a
  **locked door** is placed in its access corridor.
- The **key** spawns in another accessible room, outside the locked branch.
- **Spike traps** are distributed across non-starting rooms (up to 8, at most
  one per room). Each trap deals 6–10 damage, disarms when stepped on,
  and does not trigger again.

---

## 3. Doors, keys, and traps

### Doors

- The door is represented by a thin barrier inside the corridor:
  - `axis = 0` blocks passage along X (horizontal corridor),
  - `axis = 1` blocks passage along Z (vertical corridor).
- While closed, `mw_dungeon_walkable` returns 0 in its rectangle.
- Pressing `H` within 2.4 u:
  - with at least one key, consumes one and opens the door,
  - without a key, displays `PUERTA CERRADA: NECESITAS UNA LLAVE`.
- Opening persists for the session and in save files.

### Keys

- The key is a golden billboard with its own texture.
- Pressing `H` within 2.2 u picks it up: increments `rpg.keys` and plays the
  loot sound.
- The key does not respawn in the same playthrough.

### Traps

- Spike plate rendered as a low billboard.
- Stepping within its radius (1.1 u) applies damage, triggers the damage flash,
  and disarms it.
- If the damage kills the player, they exit the dungeon and respawn at a
  beacon, just like with enemies.

---

## 4. Collision

Instead of fine collision against walls, the dungeon stores a list of
**walkable rectangles**:

- rectangle for each room,
- rectangle for each corridor.

The player moves with the normal controller; if the new position is not inside
any rectangle, it is reverted. Since corridors touch the room wall at the
portal opening, the player can cross them without passing through walls.

This is a cheap, deterministic solution suitable for 8 bpp and consoles. Fine
collision and rounded corners are left for a later phase.

---

## 5. Entrance, exit, and chests

- The settlement generates a **ruin** 38 u from the center (stone billboard).
- Pressing `H` near the ruin enters the dungeon.
- The exterior pose is saved; it is restored on exit.
- Inside:
  - `H` near the exit returns outside,
  - `H` near a locked door opens it if you have a key,
  - `H` near a key picks it up,
  - `H` near a chest loots it (gold/weapon/relic depending on index),
  - `F` attacks the nearest enemy (with cooldown and stamina cost),
  - nearby enemies damage the player,
  - spike traps deal damage when stepped on and disarm,
  - if the player falls, they exit the dungeon and respawn with half health/gold,
  - `I` inventory and `U` potion work,
  - the map and exterior combat are disabled.
- The HUD shows room count, looted chests, keys, and stats.

### Persistence

- Every entry uses the same layout (fixed seed per playthrough).
- Chests, enemies, doors, keys, and traps persist across the session.
- Save v3 adds a **48-byte** block after the RPG state:
  - magic `'D'`, version 2, counts for chests/enemies/doors/keys/traps,
  - bitmask of looted chests,
  - bitmask of alive enemies,
  - bitmask of open doors,
  - bitmask of collected keys,
  - bitmask of armed traps.
- Older **24-byte** saves (version 1: only chests and enemies) are accepted;
  the rest of the state is rebuilt from the deterministic layout.
- On load, the layout is rebuilt and the bitmasks are applied. The player
  spawns outside at the saved exterior pose.

---

## 6. Tests

```text
[dungeontest] layout, cofres, enemigos, puertas, llaves, trampas y guardado
[dungeontest] OK (0 fallos)
```

The test verifies:

1. Room, sector, and portal counts.
2. Layout determinism.
3. Start is walkable and outside is not walkable.
4. Existence of door, key, and traps.
5. Door blocking and opening.
6. Key detection and pickup.
7. Trap damage and disarming.
8. Exit and chest detection.
9. Chest looting and enemy defeat.
10. Serialization/deserialization of all state and v1 compatibility.
11. Entering the dungeon from scene 5.
12. Saving inside → loading outside and returning to the global pose.

Screenshots: `docs/img/28_dungeon.png`, `docs/img/29_dungeon_enemy.png`,
`docs/img/34_dungeon_features_gl.png`, `docs/img/35_dungeon_door_gl.png`,
`docs/img/36_dungeon_key_gl.png`, and `docs/img/37_dungeon_trap_gl.png`.

---

## 7. Limitations and next steps

1. **Stairs and multiple floors**; currently the dungeon is single-level.
2. **Bosses and enemy variety**, with directional animation.
3. **Prefab rooms** (library, crypt, treasury) and decoration.
4. **Animated doors** and multiple lock types.
5. **Torch lighting** and interior fog.
6. **Dungeon mini-map** and compass.
7. **Dungeon editor** and prefab export.
