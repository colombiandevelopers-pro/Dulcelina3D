# RPG Vertical Slice (`mw_rpg`)

> **Project:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **License:** GNU General Public License, version 2 (GPL-2.0) — see [`LICENSE`](../LICENSE)

Phase 2 on top of the streaming world: a playable slice with stats,
basic inventory, dialogue, enemies, and combat. It is not yet a full RPG, but
it turns the persistent world into a game loop.

---

## 1. What's included

| System | Status |
|---|---|
| Health, stamina, level, XP, and gold | ✅ |
| Potions, weapon (fists/dagger/sword), keys, and relics | ✅ |
| Deterministic chest loot | ✅ |
| NPC dialogue (4 types, lines, and potion purchase) | ✅ |
| Persistent enemies per chunk | ✅ |
| Melee combat with cooldown and stamina | ✅ |
| Periodic damage from nearby enemies | ✅ |
| Death and respawn at the nearest beacon | ✅ |
| Save/load of RPG state (v3 extra block) | ✅ |
| Full inventory/equipment, quests, factions | 🔜 |
| Daily routines, pathfinding, and branching dialogue | 🔜 |

Files:

```text
src/game/mw_rpg.h/.c       state, loot, leveling, dialogue, and serialization
src/world/mw_stream.*      items, NPCs, enemies, attack, and threat
src/game/mw_app.c          HUD, panels, controls, and combat
```

---

## 2. Scene 5 controls

| Key | Action |
|---|---|
| `WASD` | walk |
| arrow keys | look |
| `Shift` | run |
| `Space` | jump |
| `G` | place persistent beacon |
| `H` | pick up item / talk to NPC |
| `F` | attack |
| `I` | inventory / stats |
| `U` | use potion |
| `1` `2` `3` | dialogue options |
| mouse | click dialogue/inventory buttons and close the automap |
| `N` | mute/unmute audio |
| `M` | automap |
| `T` | fast travel to the nearest beacon |
| `F5` / `F9` | save / load |
| `F1` | free camera |

In scene 2, `F` still toggles flight/landing; attacking only exists in
scene 5.

---

## 3. Stats and loot

```c
typedef struct {
    s32 hp, hp_max;
    s32 stamina, stamina_max;
    s32 gold;
    s32 xp;
    s32 level;
    u8  potions;
    u8  weapon;      // 0 fists, 1 dagger, 2 sword
    u8  keys;
    u8  relics;
    u32 kills;
    u32 talks;
} mw_rpg;
```

Starting values: 100 health, 100 stamina, 20 gold, 2 potions, and fists.

Chests generate a deterministic type based on the chunk:

- **gold** (approx. 55%),
- **potion** (25%),
- **weapon** (12.5%): upgrades weapon by one tier; if already a sword, grants gold and XP,
- **relic** (12.5%): gold, XP, and counter.

`mw_rpg_attack_damage` = `4 + weapon*4 + level/2`. Each attack costs 10
stamina and has a 0.55 s cooldown. Stamina regenerates at 15/s.

Leveling up: threshold `level * 100` XP; +10 max health, +5 max stamina, and
full refill on level up.

---

## 4. Dialogue

Pressing `H` on an NPC (if no item is in front) opens a panel with:

```text
NOMBRE   ORO X   POCIONES Y
<deterministic line based on type, seed, and page>
[1] RUMOR   [2] COMPRAR POCIÓN   [3] ADIOS
```

- Types: villager, merchant, guard, and elder.
- `1` advances the line (page).
- `2` buys a potion for 10 gold (or shows that there is not enough gold).
- `3` closes.
- All three buttons accept **mouse clicks** and highlight on hover.
- The NPC is marked as visited in its chunk (persistent bitmask).
- There is no dialogue tree or quests: this is a foundation to hook them up later.

---

## 5. Combat and death

- Each chunk spawns up to 3 deterministic bandits on land.
- They are drawn as billboards with their own texture.
- `mw_stream_enemy_threat` counts alive enemies within 2.5 u. If there are
  any, the player takes damage every second.
- `mw_stream_attack` defeats the nearest alive enemy within 3 u. The enemy is
  marked in `enemy_mask` and does not respawn.
- On defeat: +gold, +XP, and kill counter. A notice is shown on level up.
- On death: the player respawns at the nearest beacon (if one exists), with
  half health and half gold.

Enemy damage is `3 + 2 * threats` per second. It is simple and readable; there
is no blocking, dodging, or attack animation.

---

## 6. Persistence

The RPG state is serialized in **40 little-endian bytes**:

```text
0  hp (s32)       4  hp_max        8  stamina    12 stamina_max
16 gold           20 xp            24 level
28 potions        29 weapon        30 keys       31 relics
32 kills (u32)    36 talks (u32)
```

It is stored as the `extra` block of the `mw_stream` v3 save:

- `mw_stream_save_ext(s, pose, extra, extra_size, path)`
- `mw_stream_load_ext(s, pose, extra, extra_cap, &extra_size, path)`

The CRC covers records **and** extra. Loading restores the world, global pose,
entity masks, and player stats.

The `mw_stream_save/load` methods without extra still exist for world tests
and saves without RPG state (0-byte block).

---

## 7. Test suite

```text
[rpgtest] estado, botin, niveles, muerte y serializacion
[rpgtest] OK (0 fallos)
[streamtest] ... (incluye ataque y máscara de enemigo)
[streamflow] ... RPG: oro 10, pociones 3
```

`--rpgtest` tests loot, leveling, potion use, death, respawn, and
serialization. `--audiotest` covers events and mute. `--streamtest` adds
enemies and the extra block. `--streamflow` buys a potion with a mouse click,
saves, spends gold, loads, and verifies that the RPG state is restored.

---

## 8. Limitations and next phase

1. **Full inventory**: item list, weight, equipment, shops, and trading with
   variable prices.
2. **Branching dialogue and quests**: option tree, conditions, factions,
   reputation, and persistent consequences.
3. **AI**: perception, chasing, pathfinding, fleeing, and groups; today enemies
   wander and attack by proximity.
4. **Animation**: directional sprites and attack/death states.
5. **Mouse UI**: dialogue/inventory buttons and map closing work with clicks;
   full menus, drag-and-drop, and journal are missing.
6. **Cities and dungeons**: prefabs, interiors, and persistent doors.
7. **Audio**: procedural SFX exist on Win32; ambience, music, and audio on
   DOS/consoles are missing.
