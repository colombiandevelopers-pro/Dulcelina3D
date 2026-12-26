# Mazmorras modulares (`mw_dungeon`)

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Primera mazmorra generada por bloques sobre el motor: salas en rejilla,
pasillos, portales, colisión por rectángulos transitables, entrada desde el
poblado, cofres, enemigos, trampas y puertas con llave.

---

## 1. Qué incluye

| Sistema | Estado |
|---|---|
| Layout determinista de 5–7 salas en rejilla 3×3 | ✅ |
| Pasillos y portales entre salas | ✅ |
| Render por sectores/portales del motor | ✅ |
| Colisión por rectángulos transitables | ✅ |
| Entrada desde una ruina del poblado | ✅ |
| Cofres con botín y estado de saqueado | ✅ |
| Enemigos interiores y combate | ✅ |
| Trampas de pinchos de un solo uso | ✅ |
| Puerta cerrada con llave y llave recogible | ✅ |
| Persistencia de cofres/enemigos/puertas/llaves/trampas | ✅ |
| Salida con `H` y guardado usando pose exterior | ✅ |
| Varias plantas y escaleras | 🔜 |

Ficheros:

```text
src/game/mw_dungeon.h/.c   layout, sectores, portales, colisión, cofres,
                           enemigos, puertas, llaves y trampas
src/game/mw_app.c          entrada, HUD, movimiento, interacción y guardado
src/render/mw_texture.c    texturas procedurales de trampa, puerta y llave
docs/ASENTAMIENTOS.md      poblado, casas y posada
```

---

## 2. Generación

- Rejilla de **3×3 celdas**.
- Cada celda de sala mide 12×12 u y las celdas están separadas 16 u: quedan
  pasillos de 4 u entre salas.
- Se empieza en la celda central y se hace un **paseo aleatorio determinista**
  hasta tener 5, 6 o 7 salas, siempre conectadas.
- Cada sala es un `mw_sector`; cada pasillo también.
- Los portales se colocan en las paredes que dan al pasillo:
  - portal de sala a pasillo,
  - portal de pasillo a la sala siguiente,
  - apertura de 3 u de ancho y 3 u de alto.
- Las salas usan `WALL_A`/`WALL_B` alternadas; los pasillos usan la textura
  complementaria.
- La habitación de entrada tiene una puerta de salida en la pared sur.
- Cada sala que no es la entrada recibe un cofre.
- Se elige una **sala hoja** del árbol como cámara del tesoro y se coloca una
  **puerta cerrada** en su pasillo de acceso.
- La **llave** aparece en otra sala accesible, fuera de la rama bloqueada.
- Se reparten **trampas de pinchos** por las salas no iniciales (hasta 8, una
  por sala como máximo). Cada trampa hace 6–10 de daño, se desarma al pisarla
  y no vuelve a activarse.

---

## 3. Puertas, llaves y trampas

### Puertas

- La puerta se representa con una barrera fina dentro del pasillo:
  - `axis = 0` bloquea el paso en X (pasillo horizontal),
  - `axis = 1` bloquea el paso en Z (pasillo vertical).
- Mientras está cerrada, `mw_dungeon_walkable` devuelve 0 en su rectángulo.
- `H` a menos de 2,4 u:
  - con al menos una llave, consume una y abre la puerta,
  - sin llave, muestra `PUERTA CERRADA: NECESITAS UNA LLAVE`.
- La apertura es persistente durante la sesión y en el guardado.

### Llaves

- La llave es un billboard dorado con textura propia.
- `H` a menos de 2,2 u la recoge: incrementa `rpg.keys` y reproduce el sonido
  de botín.
- La llave no se vuelve a generar en la misma partida.

### Trampas

- Placa con pinchos renderizada como billboard bajo.
- Al pisar su radio (1,1 u) aplica daño, activa el parpadeo de daño y se
  desarma.
- Si el daño mata al jugador, se sale de la mazmorra y se reaparece en una
  baliza, igual que con los enemigos.

---

## 4. Colisión

En vez de colisión fina contra paredes, la mazmorra guarda una lista de
**rectángulos transitables**:

- rectángulo de cada sala,
- rectángulo de cada pasillo.

El jugador se mueve con el controlador normal; si la nueva posición no está
dentro de ningún rectángulo, se revierte. Como los pasillos tocan la pared de
la sala en la apertura del portal, el jugador puede cruzarlos sin atravesar
muros.

Es una solución barata y determinista, adecuada para 8 bpp y consolas. La
colisión fina y las esquinas redondeadas quedan para una fase posterior.

---

## 5. Entrada, salida y cofres

- El poblado genera una **ruina** a 38 u del centro (billboard de piedra).
- `H` cerca de la ruina entra en la mazmorra.
- Se guarda la pose exterior; al salir se restaura.
- Dentro:
  - `H` cerca de la salida vuelve fuera,
  - `H` cerca de una puerta cerrada la abre si hay llave,
  - `H` cerca de una llave la recoge,
  - `H` cerca de un cofre lo saquea (oro/arma/reliquia según índice),
  - `F` ataca al enemigo más cercano (con enfriamiento y aguante),
  - los enemigos cercanos dañan al jugador,
  - las trampas de pinchos dañan al pisarlas y se desarman,
  - si el jugador cae, sale de la mazmorra y reaparece con mitad de vida/oro,
  - `I` inventario y `U` poción funcionan,
  - el mapa y el combate exterior están desactivados.
- El HUD muestra número de salas, cofres saqueados, llaves y estadísticas.

### Persistencia

- Cada entrada usa el mismo layout (semilla fija de la partida).
- Cofres, enemigos, puertas, llaves y trampas se mantienen durante la sesión.
- El guardado v3 añade un bloque de **48 bytes** tras el estado RPG:
  - magic `'D'`, versión 2, contadores de cofres/enemigos/puertas/llaves/trampas,
  - bits de cofres saqueados,
  - bits de enemigos vivos,
  - bits de puertas abiertas,
  - bits de llaves recogidas,
  - bits de trampas armadas.
- Se aceptan guardados antiguos de **24 bytes** (versión 1: solo cofres y
  enemigos); el resto del estado se reconstruye con el layout determinista.
- Al cargar se reconstruye el layout y se aplican las máscaras. El jugador
  aparece fuera, en la pose exterior guardada.

---

## 6. Pruebas

```text
[dungeontest] layout, cofres, enemigos, puertas, llaves, trampas y guardado
[dungeontest] OK (0 fallos)
```

El test comprueba:

1. Número de salas, sectores y portales.
2. Determinismo del layout.
3. Inicio transitable y exterior no transitable.
4. Existencia de puerta, llave y trampas.
5. Bloqueo de la puerta y apertura.
6. Detección y recogida de la llave.
7. Daño y desarme de la trampa.
8. Detección de salida y cofres.
9. Saqueo de cofre y derrota de enemigo.
10. Serialización/deserialización de todo el estado y compatibilidad v1.
11. Entrada en la mazmorra desde la escena 5.
12. Guardado dentro → carga fuera y regreso a la pose global.

Capturas: `docs/img/28_dungeon.png`, `docs/img/29_dungeon_enemy.png`,
`docs/img/34_dungeon_features_gl.png`, `docs/img/35_dungeon_door_gl.png`,
`docs/img/36_dungeon_key_gl.png` y `docs/img/37_dungeon_trap_gl.png`.

---

## 7. Limitaciones y siguientes pasos

1. **Escaleras y varias plantas**; hoy la mazmorra es de una sola altura.
2. **Jefes y variedad de enemigos**, con animación direccional.
3. **Salas prefabricadas** (biblioteca, cripta, tesoro) y decoración.
4. **Puertas con animación** y cerraduras de varios tipos.
5. **Iluminación por antorchas** y niebla interior.
6. **Mini-mapa de mazmorra** y brújula.
7. **Editor** de mazmorras y exportación de prefabs.
