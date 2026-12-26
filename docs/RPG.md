# Vertical slice RPG (`mw_rpg`)

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Fase 2 sobre el mundo streaming: una rebanada jugable con estadísticas,
inventario básico, diálogo, enemigos y combate. No es aún un RPG completo, pero
convierte el mundo persistente en un bucle de juego.

---

## 1. Qué incluye

| Sistema | Estado |
|---|---|
| Vida, aguante, nivel, XP y oro | ✅ |
| Pociones, arma (puños/daga/espada), llaves y reliquias | ✅ |
| Botín determinista de cofres | ✅ |
| Diálogo con NPCs (4 tipos, líneas y compra de pociones) | ✅ |
| Enemigos persistentes por chunk | ✅ |
| Combate cuerpo a cuerpo con enfriamiento y aguante | ✅ |
| Daño periódico de enemigos cercanos | ✅ |
| Muerte y reaparición en la baliza más cercana | ✅ |
| Guardado/carga del estado RPG (bloque extra v3) | ✅ |
| Inventario/equipo completo, quests, facciones | 🔜 |
| Rutinas diarias, pathfinding y diálogo ramificado | 🔜 |

Ficheros:

```text
src/game/mw_rpg.h/.c       estado, botín, niveles, diálogo y serialización
src/world/mw_stream.*      objetos, NPCs, enemigos, ataque y amenaza
src/game/mw_app.c          HUD, paneles, controles y combate
```

---

## 2. Controles de la escena 5

| Tecla | Acción |
|---|---|
| `WASD` | andar |
| flechas | mirar |
| `Shift` | correr |
| `Espacio` | saltar |
| `G` | colocar baliza persistente |
| `H` | recoger objeto / hablar con NPC |
| `F` | atacar |
| `I` | inventario / estado |
| `U` | usar poción |
| `1` `2` `3` | opciones de diálogo |
| ratón | clic en botones de diálogo/inventario y cerrar la automapa |
| `N` | silenciar/reactivar sonido |
| `M` | automapa |
| `T` | viaje rápido a la baliza más cercana |
| `F5` / `F9` | guardar / cargar |
| `F1` | cámara libre |

En la escena 2, `F` sigue siendo el vuelo/aterrizaje; el ataque solo existe en
la escena 5.

---

## 3. Estadísticas y botín

```c
typedef struct {
    s32 hp, hp_max;
    s32 stamina, stamina_max;
    s32 gold;
    s32 xp;
    s32 level;
    u8  potions;
    u8  weapon;      // 0 puños, 1 daga, 2 espada
    u8  keys;
    u8  relics;
    u32 kills;
    u32 talks;
} mw_rpg;
```

Valores iniciales: 100 de vida, 100 de aguante, 20 de oro, 2 pociones y puños.

Los cofres generan un tipo determinista a partir del chunk:

- **oro** (55 % aprox.),
- **poción** (25 %),
- **arma** (12,5 %): sube el arma un nivel; si ya es espada, da oro y XP,
- **reliquia** (12,5 %): oro, XP y contador.

`mw_rpg_attack_damage` = `4 + arma*4 + nivel/2`. Cada ataque cuesta 10 de
aguante y tiene un enfriamiento de 0,55 s. El aguante se regenera a 15/s.

Subir de nivel: umbral `nivel * 100` de XP; +10 vida máxima, +5 aguante máximo y
relleno al subir.

---

## 4. Diálogo

`H` sobre un NPC (si no hay objeto delante) abre un panel con:

```text
NOMBRE   ORO X   POCIONES Y
<línea determinista según tipo, semilla y página>
[1] RUMOR   [2] COMPRAR POCIÓN   [3] ADIOS
```

- Tipos: aldeano, mercader, guardia y anciano.
- `1` avanza la línea (página).
- `2` compra una poción por 10 de oro (o muestra que no hay oro).
- `3` cierra.
- Los tres botones aceptan **clic de ratón** y se resaltan al pasar el cursor.
- El NPC queda marcado como visitado en su chunk (máscara persistente).
- No hay árbol de diálogo ni quests: es una base para conectarlas después.

---

## 5. Combate y muerte

- Cada chunk genera hasta 3 salteadores deterministas en tierra.
- Se dibujan como billboards con textura propia.
- `mw_stream_enemy_threat` cuenta los enemigos vivos a menos de 2,5 u. Si hay
  alguno, el jugador recibe daño cada segundo.
- `mw_stream_attack` derrota al enemigo vivo más cercano dentro de 3 u. El
  enemigo queda marcado en `enemy_mask` y no reaparece.
- Al derrotar: +oro, +XP y contador de bajas. Al subir de nivel se muestra aviso.
- Al morir: el jugador reaparece en la baliza más cercana (si existe), con la
  mitad de vida y la mitad de oro.

El daño del enemigo es `3 + 2 * amenazas` por segundo. Es simple y legible; no
hay bloqueo, esquiva ni animación de ataque.

---

## 6. Persistencia

El estado RPG se serializa en **40 bytes little-endian**:

```text
0  hp (s32)       4  hp_max        8  stamina    12 stamina_max
16 gold           20 xp            24 level
28 potions        29 weapon        30 keys       31 relics
32 kills (u32)    36 talks (u32)
```

Se guarda como bloque `extra` del guardado v3 de `mw_stream`:

- `mw_stream_save_ext(s, pose, extra, extra_size, path)`
- `mw_stream_load_ext(s, pose, extra, extra_cap, &extra_size, path)`

El CRC cubre registros **y** extra. Al cargar se restauran mundo, pose global,
máscaras de entidades y estadísticas del jugador.

Los métodos `mw_stream_save/load` sin extra siguen existiendo para pruebas del
mundo y guardados sin RPG (bloque de tamaño 0).

---

## 7. Serie de pruebas

```text
[rpgtest] estado, botin, niveles, muerte y serializacion
[rpgtest] OK (0 fallos)
[streamtest] ... (incluye ataque y máscara de enemigo)
[streamflow] ... RPG: oro 10, pociones 3
```

`--rpgtest` prueba botín, niveles, uso de poción, muerte, reaparición y
serialización. `--audiotest` cubre los eventos y el mute. `--streamtest` añade
enemigos y bloque extra. `--streamflow` compra una poción con clic de ratón,
guarda, gasta oro, carga y comprueba que el estado RPG se restaura.

---

## 8. Limitaciones y siguiente fase

1. **Inventario completo**: lista de objetos, peso, equipo, tiendas y comercio
   con precios variables.
2. **Diálogo ramificado y quests**: árbol de opciones, condiciones, facciones,
   reputación y consecuencias persistentes.
3. **IA**: percepción, persecución, pathfinding, huida y grupos; hoy los
   enemigos pasean y atacan por proximidad.
4. **Animación**: sprites direccionales y estados de ataque/muerte.
5. **UI con ratón**: hay botones en diálogo/inventario y cierre de mapa con
   clic; faltan menús completos, arrastre y diario.
6. **Ciudades y mazmorras**: prefabs, interiores y puertas persistentes.
7. **Audio**: hay SFX procedurales en Win32; faltan ambiente, música y audio
   en DOS/consolas.
