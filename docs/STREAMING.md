# Mundo grande con streaming (`mw_stream`)

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Este documento describe la capa de mundo abierto del motor: mapas enormes sin
cargar el terreno completo, coordenadas globales de 64 bits, generación
determinista, entidades persistentes por zona, viaje rápido y guardado
portable.

La idea no es renderizar más polígonos, sino **mantener el coste de memoria
constante** mientras el jugador recorre el mundo. El renderizador, las físicas
y las texturas son los mismos del resto del motor.

---

## 1. Qué está implementado

| Sistema | Estado |
|---|---|
| Terreno procedural de 64 u por chunk | ✅ |
| Coordenadas globales `mw_worldpos` (s64 16.16) | ✅ |
| Rebase de origen por chunk (mundo sin límite práctico) | ✅ |
| Ruido con coordenadas globales de 64 bits | ✅ |
| Caché LRU de chunks con memoria fija | ✅ |
| Carga incremental + prefetch oportunista | ✅ |
| LOD de terreno y faldones en bordes de chunk | ✅ |
| Estado persistente: visitas, balizas, objetos, NPCs y enemigos | ✅ |
| Cofres, NPCs y enemigos billboard por chunk | ✅ |
| Combate cuerpo a cuerpo e inventario/estadísticas básicas | ✅ |
| Interacción (`H`), ataque (`F`) y viaje rápido (`T`) | ✅ |
| Automapa de chunks visitados (`M`) | ✅ |
| Guardado/carga v3 little-endian con bloque RPG y CRC | ✅ |
| Física del jugador sobre el streaming | ✅ |
| Escena jugable (escena 5) y autotests | ✅ |
| Carga asíncrona desde disco / hilos | 🔜 |
| NPCs con rutinas, diálogo ramificado y pathfinding | 🔜 |
| Inventario/equipo completo y comercio avanzado | 🔜 |
| Ciudades y mazmorras modulares | 🔜 |

Ficheros:

```text
src/world/mw_stream.h      interfaz y configuración por plataforma
src/world/mw_stream.c      mundo, caché, entidades, persistencia, save/load
src/render/mw_texture.c    texturas procedurales de cofre, NPC, roca y enemigo
src/game/mw_physics.*      callback de altura para mundos arbitrarios
src/game/mw_rpg.*        estado RPG, botín, diálogo y serialización
src/game/mw_app.c          escena 5, rebase, HUD, combate, automapa y teclas
src/platform/headless/...  --streamtest y --streamflow
```

---

## 2. Coordenadas globales y rebase

Un `fx` de 32 bits solo cubre ±32.000 unidades. Para un mundo grande se separan
dos espacios:

```c
typedef struct { s64 x, z; } mw_worldpos;   // global, 16.16 de 64 bits
```

- La simulación, la física y el render usan **coordenadas locales** `fx`, dentro
  de un chunk (0..63 u). Son pequeñas y rápidas.
- `mw_stream` guarda `base_cx, base_cz`: el chunk global que corresponde a la
  coordenada local 0.
- Al cruzar una frontera de chunk, el juego **rebasea**: resta 64 u (o múltiplos)
  a jugador/cámara y suma el mismo desplazamiento a la base. El mundo global no
  cambia.

```text
global = base_cx * 64 u + local
local  = global - base_cx * 64 u
```

El terreno se muestrea con `mw_stream_sample_wide(s64 x, s64 z, seed)`, un
value-noise + FBM que funciona con índices de celosía de 64 bits. Así el mundo
es continuo aunque se viaje millones de unidades: no hay repetición ni costuras
al rebasar.

```c
mw_worldpos w = mw_stream_worldpos(&mundo, x_local, z_local);
mw_stream_rebase(&mundo, nuevo_base_cx, nuevo_base_cz);
```

La escena 5 rebasa en cada frontera de chunk. Las coordenadas que muestra el HUD
y las que se guardan son globales.

---

## 3. Jerarquía del mundo

```text
celda  = 2 x 2 unidades           (mw_cell, 4 alturas y luz por vértice)
chunk  = 32 x 32 celdas = 64x64 u (mw_stream_chunk)
ventana= (2*RADIUS+1)^2 chunks    (RADIUS=2 en escritorio)
```

- **Celda**: cuatro alturas de esquina en 8.8, textura base, flags de agua y 4
  niveles de luz.
- **Chunk**: rejilla de 32×32 celdas, hasta 32 props, 4 objetos, 3 NPCs y 3
  enemigos deterministas. Se genera al entrar en la ventana y se tira al salir.
- **Ventana**: chunks necesarios alrededor del jugador. La caché tiene más
  slots que la ventana para absorber el movimiento.

Coordenadas locales:

- `celda = x >> 17` (2 unidades),
- `chunk local = x >> 22` (64 unidades),
- `global = base + local`.

---

## 4. Generación determinista

`mw_stream_sample_wide` combina:

1. FBM de 4 octavas a escala 34 u (continente),
2. value noise a escala 9 u (detalle),
3. FBM de 3 octavas a escala 260 u (montañas y cuencas).

La altura se limita a [-26, +54]. La textura se elige por altura y pendiente:
arena, hierba, roca o nieve. El agua se marca si alguna esquina queda bajo
`MW_SEA_LEVEL`.

**Sin costuras entre chunks**: cada chunk calcula una rejilla compartida de
33×33 vértices en coordenadas globales. La esquina derecha del chunk A y la
izquierda del B se muestrean en el mismo punto y se cuantizan igual.

**Determinismo tras descargar**: las alturas se guardan en 8.8. Cuando un chunk
no está cargado, `mw_stream_height_at` muestrea las esquinas globales y las
cuantiza a 8.8 antes de interpolar. La altura no cambia al descargar/regenerar.

---

## 5. Caché de chunks

```c
typedef struct {
    s64 cx, cz;       // coordenadas GLOBALES de chunk
    u32 stamp;        // LRU
    u8  valid;
    mw_stream_chunk chunk;
} mw_stream_slot;
```

Reglas:

1. `mw_stream_update(x,z)` calcula el chunk global del jugador.
2. Recorre el anillo obligatorio de dentro hacia fuera (radio 2).
3. Si el chunk está residente, actualiza su marca LRU.
4. Si no, toma un slot libre o desaloja el LRU que no pertenezca al anillo.
5. Genera como máximo `MW_STREAM_LOAD_BUDGET` chunks por llamada.
6. Si quedan **huecos libres**, precarga parte del anillo siguiente. No se
   fuerza cuando la caché está llena para evitar recargar en bucle.

Presupuestos:

| Parámetro | Escritorio | MS-DOS |
|---|---:|---:|
| Radio visible (`RADIUS`) | 2 (25 chunks) | 1 (9 chunks) |
| Slots de caché | 36 | 9 |
| Chunks nuevos por frame | 4 | 1 |
| Niebla (inicio/fin) | 30 / 80 u | 26 / 58 u |
| LOD grueso a partir de | 40 u | 30 u |
| Registros persistentes | 1.024 | 256 |
| Props por chunk | 32 | 12 |
| Objetos / NPCs / enemigos por chunk | 4 / 3 / 3 | 4 / 3 / 3 |
| RAM de caché aprox. | ~529 KB | ~132 KB |
| RAM de registros | 64 KB | 16 KB |

La caché no crece con el mundo: es un array estático dentro de `mw_stream`.

---

## 6. Entidades persistentes

Cada chunk genera de forma determinista:

- **objetos** (`mw_stream_item`): cofres y reliquias colocados sobre tierra,
- **NPCs** (`mw_stream_npc`): aldeanos que pasean alrededor de su posición base,
- **enemigos** (`mw_stream_enemy`): salteadores que pasean alrededor de su
  campamento y atacan al jugador si se acerca.

El registro persistente guarda máscaras de estado:

```c
typedef struct {
    s64 cx, cz;             // chunk global
    u32 visits;
    u8  valid, mark_count;
    u32 item_mask;          // bit i = objeto i recogido
    u32 npc_mask;           // bit i = NPC i saludado
    u32 enemy_mask;         // bit i = enemigo i derrotado
    mw_stream_mark marks[4];
} mw_stream_record;
```

- `H` recoge el objeto más cercano o abre el diálogo del NPC más cercano.
- `F` ataca al enemigo más cercano dentro del alcance.
- El objeto desaparece al recogerlo y **no vuelve** al descargar/regenerar.
- El enemigo derrotado no reaparece (máscara persistente).
- Si la tabla se llena, solo se descartan registros sin balizas, objetos,
  NPCs ni enemigos con estado. El estado del jugador tiene prioridad.

La capa de juego (`mw_rpg`) convierte ese estado en una vertical slice:
oro, pociones, arma, XP, niveles, vida, aguante, diálogo y combate. Sus datos
viajan como bloque extra dentro del guardado v3 (40 bytes).

### 6.1 Combate básico

- Los enemigos son billboards con textura propia y paseo sinusoidal.
- `mw_stream_enemy_threat` cuenta enemigos vivos a menos de 2,5 u; si hay
  alguno, el jugador recibe daño periódico.
- `mw_stream_attack` derrota al enemigo vivo más cercano dentro de 3 u y marca
  su bit persistente.
- Cada ataque cuesta aguante y tiene enfriamiento; el aguante se regenera.
- Al morir, el jugador reaparece en la baliza más cercana con la mitad de vida
  y la mitad de oro.
- El botín de los cofres es determinista: oro, poción, arma o reliquia.

---

## 7. Viaje rápido y automapa

- `G` coloca una baliza persistente en el chunk actual.
- `T` busca la baliza más cercana en **coordenadas globales**, ajusta el origen
  al chunk destino y teletransporta al jugador. Funciona aunque la baliza esté
  a millones de unidades.
- `M` abre la automapa: gris = chunk visitado, naranja = baliza, cian = chunk con
  objetos/NPCs usados, blanco = jugador. El mapa se centra en el chunk global
  actual.

---

## 8. Guardado / carga v3

Archivo: `MW3D.SAV` en el directorio de trabajo (`F5` guarda, `F9` carga).

```text
cabecera fija (64 bytes, little-endian)
  0  magic  "MW3S" (u32)
  4  version 3 (u16)
  6  header_size 64 (u16)
  8  record_size 64 (u32)
 12  seed (u32)
 16  tick (u32)
 20  y del jugador (fx)
 24  yaw (s32)
 28  pitch (s32)
 32  x global (s64, 16.16)
 40  z global (s64, 16.16)
 48  record_count (u32)
 52  payload_size (u32) = registros*64 + extra
 56  payload_crc FNV-1a (u32)
 60  extra_size (u32)   // bloque RPG, 0..4096

registros (64 bytes cada uno)
  cx, cz (s64), visits (u32), valid + mark_count,
  item_mask, npc_mask, enemy_mask (u32),
  4 balizas (x,z u16 + tipo + flags), padding

extra (opcional)
  40 bytes de mw_rpg (hp, stamina, oro, XP, nivel, pociones, arma...)
  +48 bytes de mw_dungeon ('D', versión 2, cofres, enemigos, puertas,
    llaves y trampas)
```

Características:

- **Little-endian y campo a campo**: no depende del padding del compilador.
- **Versionado**: una versión desconocida se rechaza.
- **CRC**: cubre registros y bloque extra; un byte corrupto invalida la carga.
- **Validación defensiva**: número de registros, tamaño, marcas, coordenadas y
  extra máximo.
- Al cargar se vacía la caché de chunks, se restauran semilla, registros, pose
  global y estado RPG; el origen se coloca en el chunk del jugador.
- La posición global se conserva aunque el jugador haya viajado mucho más allá
  del rango de `fx`.

Prueba automática:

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

`--rpgtest` prueba botín, niveles, pociones, muerte y serialización.
`--audiotest` prueba eventos, mute, el sink y los efectos inválidos.
`--towntest` prueba poblado, puertas e interiores. `--dungeontest` prueba la
mazmorra, sus cofres/enemigos y la persistencia. `--streamtest` prueba el módulo:
10.000 u de viaje, rebase de un millón de chunks, continuidad del terreno,
objetos/NPCs/enemigos persistentes, viaje rápido, guardado/carga con bloque
extra y rechazo de un archivo corrupto por CRC. `--streamflow` prueba la escena
5 real con `G`, `F5`, `T`, `F9` y una compra de poción con clic de ratón.

---

## 9. Render y LOD

Por chunk residente:

1. Se descartan slots de un origen anterior (tras viaje rápido/carga).
2. **Culling por esfera** contra frustum y distancia de niebla.
3. **LOD**: a más de `MW_STREAM_LOD_DIST` se usan quads de 2×2 celdas.
4. En chunks con LOD grueso se emiten **faldones verticales** en los cuatro
   bordes para tapar las grietas con chunks vecinos de LOD fino.
5. Por celda/bloque: 2 triángulos, UV de 32 texeles/unidad, luz horneada,
   niebla por distancia y agua animada si toca.
6. Props, cofres, NPCs y enemigos se dibujan como billboards con la misma
   niebla. Los derrotados/recogidos no se dibujan.
7. Las balizas persistentes se dibujan desde los registros cercanos.

El coste típico en escritorio con el rasterizador software es de ~3.000 a
~11.000 triángulos por frame según la vista; la generación de chunks está
repartida entre frames.

---

## 10. Integración con el juego

La física no conoce `mw_stream`. Usa un callback de altura:

```c
typedef fx (*mw_ground_fn)(void *ctx, fx x, fx z);

void mw_player_update_ground(mw_player *p, const mw_input *in, s32 yaw,
                             fx dt, mw_ground_fn ground, void *ctx);
```

En la escena 5:

```c
static fx stream_ground(void *ctx, fx x, fx z)
{
    (void)ctx;
    return mw_stream_height_at(&app.stream, x, z);
}

mw_player_update_ground(&app.splayer, in, app.cam.yaw, dt,
                        stream_ground, &app.stream);
stream_rebase_if_needed();      // mantiene local dentro de un chunk
mw_stream_update(&app.stream, app.cam.x, app.cam.z);
```

Teclas: `WASD` andar, flechas mirar, `Shift` correr, `Espacio` saltar, `G`
baliza, `H` usar/recoger, `M` mapa, `T` viaje rápido, `F5` guardar, `F9`
cargar y `F1` cámara libre.

---

## 11. Cómo usarlo desde otro módulo

```c
static mw_stream mundo;

mw_stream_init(&mundo, 0xC0FFEEu);
mw_stream_update(&mundo, jugador.x, jugador.z);

fx h = mw_stream_height_at(&mundo, x, z);

mw_stream_render(&mundo, &cam, tick);

mw_stream_pose pose = { x, y, z, yaw, pitch, tick };
mw_stream_save(&mundo, &pose, "mundo.sav");
mw_stream_load(&mundo, &pose, "mundo.sav");

/* Interacción */
mw_stream_collect_item(&mundo, x, z);
mw_stream_talk_npc(&mundo, x, z);

/* Viaje rápido: puede cambiar la base global */
if (mw_stream_fast_travel(&mundo, x, z, &tx, &tz)) {
    jugador.x = tx;
    jugador.z = tz;
}
```

No hay `malloc`: `mw_stream` debe vivir en memoria estática o en la arena del
juego. En escritorio ocupa ~529 KB de caché + ~64 KB de registros; en DOS
~132 KB + ~16 KB.

---

## 12. Limitaciones y siguientes pasos

1. **Carga asíncrona real**: hoy la generación es determinista y se reparte por
   presupuesto, pero ocurre en el hilo principal. Falta una cola con hilo o
   carga desde un pack/CD.
2. **Entidades más ricas**: inventario/equipo completo, comercio, diálogo
   ramificado, rutinas diarias y pathfinding (la vertical slice actual usa
   contadores y una máscara por chunk).
3. **Criaturas y combate**: los enemigos son salteadores billboard estáticos
   con paseo corto; falta percepción, persecución, animación direccional y
   variedad de ataques.
4. **Ciudades y mazmorras**: prefabs, interiores, puertas, PVS y transiciones
   exterior/interior.
5. **LOD de horizonte**: los faldones tapan grietas cercanas; para distancias
   mayores conviene un anillo de horizonte de baja resolución.
6. **Formato de guardado compartido**: v3 ya es little-endian y campo a campo;
   falta validarlo contra PS1/Dreamcast y decidir compresión.
7. **Presupuesto DOS**: el módulo compila y ocupa poca RAM, pero la escena 5 no
   se expone en el build DOS de 4 escenas. Activarla exige recortar la arena de
   modelos o cargar terreno desde XMS/disco.

La capa RPG (stats, botín, diálogo, combate y bloque extra) está en
[`RPG.md`](RPG.md). Los poblados, casas, puertas e interiores están en
[`ASENTAMIENTOS.md`](ASENTAMIENTOS.md) y la mazmorra modular en
[`MAZMORRAS.md`](MAZMORRAS.md).
