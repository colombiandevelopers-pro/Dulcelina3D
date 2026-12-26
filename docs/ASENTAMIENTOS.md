# Poblados e interiores

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Fase de contenido sobre el mundo streaming: un poblado determinista con casas
modeladas, puertas transitables y un interior renderizado con sectores/portales.
Es la primera base para ciudades y mazmorras.

---

## 1. Qué incluye

| Sistema | Estado |
|---|---|
| Poblado determinista de 7 edificios | ✅ |
| Posiciones globales s64 (sobreviven al rebase) | ✅ |
| Modelos MDL3 de casa y puerta billboard | ✅ |
| Colisión con edificios | ✅ |
| Entrada/salida por puerta con `H` | ✅ |
| Interior por sectores/portales | ✅ |
| Mercader dentro (diálogo y compra) | ✅ |
| Guardado estando dentro (usa pose exterior) | ✅ |
| Interior de casa/posada | ✅ |
| Mazmorra modular de salas y pasillos | ✅ |
| Varias plantillas de interior y ciudades | 🔜 |
| NPCs con rutinas dentro de la ciudad | 🔜 |
| Puertas persistentes y cerraduras | 🔜 |

Ficheros:

```text
src/game/mw_town.h/.c       layout del poblado y puertas
src/game/mw_interior.h/.c   habitación/posada con portal y mercader
src/game/mw_app.c           integración, colisión, entrada/salida y HUD
assets/models/world/house.mdl
```

---

## 2. Poblado

- El centro del poblado se coloca en el **spawn** del jugador: el terreno ya se
  validó como transitable y el jugador empieza en la plaza.
- 7 edificios en anillo (radio 20–21,5 u). El primero es la **posada**; el resto
  son casas.
- Cada edificio guarda:
  - posición global `mw_worldpos`,
  - punto de puerta global,
  - orientación hacia la plaza,
  - escala y tipo.
- Los edificios se validan contra `mw_stream_height_at`: si caen en agua o en
  una altura extrema se desactivan.
- La semilla/rebase no afecta al poblado: las posiciones son globales y el
  render las convierte a coordenadas locales alrededor del jugador.

### Render

- Se dibuja después del terreno con `mw_model_draw` y el modelo
  `assets/models/world/house.mdl`.
- `mw_model_bounds` ajusta la base a la altura del terreno.
- Fog del mundo streaming y culling por distancia (90 u).
- La puerta se marca con un billboard de madera (`MW_TEX_WALL_B`).
- Si el modelo no está disponible, se usa un billboard de pared como fallback.

### Colisión

- Radio de bloqueo de 3,4 u por edificio.
- La puerta está a 4,4 u del centro, fuera del radio de colisión.
- El movimiento del jugador se revierte si entra en un edificio.

---

## 3. Puertas e interiores

- `H` cerca de una puerta entra al interior del edificio.
- Se guarda la pose exterior (posición, yaw, pitch) y se construye una
  habitación de 16×12×4,5 u con el sistema de portales.
- Dentro:
  - un **mercader** en el fondo,
  - una puerta de salida en la pared sur,
  - colisión simple contra los límites de la habitación,
  - movimiento a pie con el mismo controlador.
- `H`:
  - cerca del mercader → abre diálogo (comprar poción con `2`),
  - cerca de la salida → vuelve al exterior,
  - en otro sitio → aviso.
- `I` inventario y `U` poción funcionan también dentro.
- El mapa y el combate se desactivan dentro.

### Guardado estando dentro

- `F5` guarda la pose **exterior** (la que se usó para entrar) y el estado RPG.
- `F9` carga y deja al jugador fuera, en esa pose.
- No se guarda la posición dentro de la habitación; es una limitación conocida.

---

## 4. HUD y controles

Fuera:

```text
H USAR / ENTRAR    F ATACAR    I INVENTARIO    M MAPA    T VIAJE
```

Dentro:

```text
INTERIOR: POSADA / CASA
H HABLAR / SALIR    I INVENTARIO    U POCIÓN    F5/F9 GUARDAR
```

El minimapa fuera marca el chunk de la plaza con un punto de arena.

---

## 5. Pruebas

```text
[towntest] poblado, puertas, interior y guardado
[towntest] OK (0 fallos)
```

`--towntest` comprueba:

1. Layout determinista con la misma semilla.
2. Detección de puerta cercana y lejana.
3. Entrada en un edificio y estado interior.
4. Salida con `H` y regreso a la posición global original.
5. Guardado dentro y carga: el jugador aparece fuera, en la pose guardada.

Capturas:

- `docs/img/26_town.png` — casa con puerta.
- `docs/img/27_interior.png` — posada con mercader.

---

## 6. Limitaciones y siguientes pasos

1. **Mazmorras más profundas**: ya hay enemigos, trampas y puertas con llave;
   faltan escaleras, varias plantas y jefes. Ver [`MAZMORRAS.md`](MAZMORRAS.md).
2. **Más plantillas**: posada con varias salas, herrería, templo, tienda.
3. **Puertas de ciudad persistentes**: cerraduras y estado abierto/cerrado.
4. **NPCs de ciudad**: rutinas, navegación, diálogo contextual y multitudes.
5. **Colisión interior**: hoy se limita a la caja de la habitación; falta
   colisión contra paredes/objetos y escaleras.
6. **Guardado interior completo**: guardar posición dentro, sector y estado de
   puertas/objetos.
7. **Herramientas**: editor de poblados y mazmorras, exportación de prefabs.
