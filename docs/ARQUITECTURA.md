# Arquitectura de MOTOR3D

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Documento técnico del núcleo implementado en `src/`. Explica las decisiones,
las interfaces y cómo conectar cada plataforma sin tocar la lógica del juego.

---

## 1. Objetivos y restricciones

El punto de partida es el documento `documentos/motor3d diseño inicial.txt`:

- C99 puro, sin dependencias externas en el núcleo.
- Punto fijo **16.16** obligatorio (PS1/Saturn sin FPU; N64 evita floats).
- **Sin `malloc` en runtime**: pools estáticos y arena.
- Mundo híbrido: **celdas con rampas** (exteriores) + **sectores/portales**
  (interiores), ambos sobre el mismo HAL.
- Renderizado por software en PC/DOS y acelerado en consolas.
- Piso de hardware: PS1 (2 MB de RAM, sin Z-buffer, ordenación por OT).
- Escritorio de 32 y 64 bits: MS-DOS (DJGPP, i586) y Windows x64.

En esta primera entrega se implementan las fases 1–3 completas y parte de la 4
de la hoja de ruta (entidades, físicas, billboards, modelos MDL3), con cuatro
demos ejecutables (isla, portales, sistema planetario con vuelo libre y
aterrizaje, y visor de modelos convertidos desde glTF/OBJ/MD2/MD3/IQM).

---

## 2. Capas y dependencias

```
                    ┌──────────────────────────────┐
                    │  platform/ (Win32, DOS, ...)  │  ventana, VGA, teclado, reloj
                    └──────────────┬───────────────┘
                                   │ mw_input, mw_app
┌──────────────────────────────────▼──────────────────────────────────────┐
│ game/     mw_app · mw_rpg · mw_town · mw_interior · mw_physics · mw_entity │
├─────────────────────────────────────────────────────────────────────────┤
│ world/    mw_terrain · mw_stream · mw_portal · mw_planet · mw_system       │
├─────────────────────────────────────────────────────────────────────────┤
│ render/   mw_render (HAL + rasterizador) · mw_model (MDL3) ·             │
│           mw_palette · mw_texture · mw_font                             │
├─────────────────────────────────────────────────────────────────────────┤
│ core/     mw_fixed · mw_math · mw_arena · mw_noise · mw_audio · mw_pack ·     │
│           mw_file · mw_profile · mw_platform · mw_endian · mw_config        │
└─────────────────────────────────────────────────────────────────────────┘
```

Regla de dependencias: `core` no conoce nada; `render` conoce `core`; `world`
conoce `core` y `render`; `game` conoce todo menos la plataforma; `platform`
solo llama a `mw_app`, `mw_input` y `mw_audio` (instala el sink de sonido).

Todo el estado del motor es estático (BSS). No hay asignaciones dinámicas
durante el frame.

---

## 3. Núcleo matemático

### 3.1 Punto fijo

`fx` = `int32_t` con 16 bits fraccionarios (`FX_ONE = 65536`).

| Operación | Implementación |
|---|---|
| `fx_mul(a,b)` | `(int64_t)a*b / 65536` |
| `fx_div(a,b)` | `((int64_t)a << 16) / b` |
| `fx_sqrt` | raíz entera sobre `(uint64_t)v << 16` |
| `fx_sqrt_d2` | raíz entera de un cuadrado s64 en 16.16 (distancias >181 u) |
| `fx_round` | redondeo al más cercano, mitad hacia fuera (simétrico en negativos) |
| `fx_sin/cos` | tabla Q15 de 4096 pasos en ROM (offline) |

Precauciones de desbordamiento:

- Productos de coordenadas y matrices siempre en `int64_t`.
- Los vértices de pantalla se recortan al frustum antes de proyectar, de modo
  que `x/z` queda acotado y la proyección no desborda.
- Las regiones convexas se comparan con coordenadas reducidas a 8.8 para que
  los productos cruzados quepan en `int64_t`.

### 3.2 Ángulos

Una vuelta = **4096** unidades. `fx_sin(a)` indexa la tabla con `a & 4095` y
`fx_cos(a) = fx_sin(a + 1024)`.

La tabla (`src/core/mw_sintab.h`) es una **Q15 de 4096 entradas generada
offline** por `tools/gen_sintab.py` y guardada en ROM (8 KB). Ventajas:

- cero inicialización en runtime (no bloquea el arranque en DOS),
- sin FPU ni dependencia del compilador,
- precisión verificada: `sin²+cos² = 1 ± 1 ulp` (la tabla satura en 32767,
  por lo que el máximo es 65534 en 16.16, un error de 1/65536).

Se probó antes un CORDIC en runtime; en DJGPP/DOSBox la inicialización podía
quedar bloqueada, así que se cambió a tabla estática, más fiable y rápida.

### 3.3 Vectores y matrices

`mw_math.h` ofrece `mw_vec3` y `mw_mat4` column-major (compatible con OpenGL),
con identidad, traslación, rotaciones, perspectiva y transformación de puntos.
El rasterizador usa una ruta optimizada (rotación de cámara + proyección) en
lugar de una matriz 4×4 completa por vértice.

Convención: **Y arriba**, **Z adelante**, yaw 0 mira a +Z, pitch positivo mira
arriba. Cámara derecha con `right = (cos(yaw), 0, -sin(yaw))`.

### 3.4 Ruido

`mw_noise` implementa value noise 2D y 3D entero con hashes
`mw_hash2_u32`/`mw_hash3_u32`, suavizado cúbico y FBM de hasta 6 octavas. Es
determinista entre plataformas y sirve para el terreno plano, el terreno
esférico (sin costuras), las nubes y el scatter de props.

---

## 4. Memoria estática

- `mw_arena`: bump allocator sobre un buffer dado, con alineación y pico de
  uso. Reservado para streaming de niveles/assets cuando se añada el cargador.
- Pools fijos: `mw_entity_pool` (256 entidades), `mw_world` (9 chunks),
  `mw_portal_world` (16 sectores / 32 portales), framebuffer (64 KB),
  z-buffer (128 KB).
- El sistema planetario **no tiene malla persistente**: tres semillas, spawns,
  balizas y ~200 props por planeta (~7,2 KB en total) y una **caché LRU fija
  compartida de 384 parches** en escritorio (192 en DOS, ~120 KB) que evita
  regenerar ruido 3D cada frame.
- Texturas: 11 buffers de 64×64 (32×64 el árbol y la baliza) generados al
  arrancar.
- Nada de fragmentación: tamaño total acotado y conocido en tiempo de enlace.

En PS1 el presupuesto de 2 MB obliga a reducir: un chunk de 32×32 con celdas de
12–16 bytes ocupa ~16 KB; 9 chunks ~147 KB; texturas y framebuffer suman otros
~250 KB. El diseño deja margen para bajar `MW_RENDER_RADIUS`, el número de
chunks residentes y la resolución.

---

## 5. Mundo de celdas (`mw_terrain`)

### 5.1 Celda

```c
typedef struct {
    s16 h[4];      // 4 alturas de esquina en 8.8
    u8  tex;       // textura base
    u8  flags;     // agua, sólido...
    u8  light[4];  // luz horneada por vértice
} mw_cell;
```

- 4 alturas por celda = rampas reales, colinas y terreno natural.
- Alturas en **8.8** (rango ±128 unidades) para ahorrar RAM; se convierten a
  16.16 al renderizar.
- Chunks de 32×32 celdas. El mundo de la demo es 3×3 chunks = 96×96 celdas de
  2 unidades (192×192 m).
- `mw_world_height_at` interpola bilinealmente las 4 esquinas: es la base de la
  física (pies del jugador) y del scatter.

### 5.2 Generación

`mw_terrain_sample` combina:

- FBM de 4 octavas (continente),
- ruido de detalle de alta frecuencia,
- máscara radial de isla (desvanece a mar en el borde).

La textura por celda se elige por altura media y pendiente (arena, hierba,
roca). La luz por vértice se calcula de la pendiente y la altura relativa.

### 5.3 Render

Por cada celda dentro de `MW_RENDER_RADIUS`:

1. Culling barato: distancia a la niebla + posición en espacio de cámara
   contra el frustum (con margen de una celda).
2. Dos triángulos con UV de 32 texeles/unidad (una celda = 64 px = una textura
   completa, sin costuras).
3. Sombreado por vértice y niebla por distancia.
4. Si algún vértice está bajo el nivel del mar, se emite un quad de agua a
   `y = 0` con UV animadas por `tick`.

La vegetación se genera de forma determinista con `mw_hash2_u32` y se guarda
en el pool de entidades (billboards con color-key).

### 5.4 Streaming: mundo grande (`mw_stream`)

El mundo fijo de `mw_terrain` (3×3 chunks) se mantiene para la demo de isla.
Para mapas grandes se añadió `mw_stream`, independiente del renderizador:

- **Chunks de 32×32 celdas (64×64 u)** generados proceduralmente y mantenidos
  en una **caché LRU de slots fijos** (36 en escritorio, 9 en DOS). La ventana
  obligatoria es de radio 2 chunks (25) en escritorio y radio 1 (9) en DOS.
- **Coordenadas globales**: `mw_worldpos` guarda la posición en s64 16.16. La
  simulación usa coordenadas locales y el origen se rebasea al cruzar cada
  chunk. El ruido de terreno (`mw_stream_sample_wide`) usa índices s64, así que
  el mundo es continuo más allá de ±32.000 unidades.
- **Carga incremental**: como máximo `MW_STREAM_LOAD_BUDGET` chunks nuevos por
  frame (4 / 1), de dentro hacia fuera, con prefetch oportunista si hay huecos.
- **Sin costuras**: cada chunk muestrea una rejilla de 33×33 vértices en
  coordenadas globales y comparte las esquinas con los vecinos.
- **Determinismo con caché**: la altura procedural se cuantiza igual (8.8) que
  las celdas cargadas, de modo que descargar y regenerar un chunk devuelve el
  mismo terreno. `mw_stream_height_at` es la base de la física vía callback
  (`mw_player_update_ground`).
- **LOD**: a partir de 40 u (30 en DOS) se emiten quads de 2×2 celdas con
  faldones en los bordes. La niebla a 80 u (58 en DOS) define la distancia de
  corte.
- **Persistencia**: cada registro de chunk guarda visitas, hasta 4 balizas,
  máscara de cofres recogidos, máscara de NPCs saludados y máscara de enemigos
  derrotados. Descargar un chunk no pierde el estado. La automapa (`M`), la
  interacción (`H`), el ataque (`F`) y el viaje rápido (`T`) usan esos registros.
- **Guardado**: `MW3D.SAV` v3 little-endian campo a campo, con posición global
  s64, semilla, pose, registros, bloque extra (RPG + mazmorra) y CRC FNV-1a.
  La carga valida todo antes de aplicar y vacía la caché para regenerar
  alrededor del jugador.
- **Memoria** constante: ~529 KB de caché y 64 KB de registros en escritorio,
  ~132 KB + 16 KB en DOS; no crece al viajar.
- **Vertical slice RPG** (`mw_rpg`, `src/game/mw_rpg.*`): vida, aguante, oro,
  pociones, arma, XP/niveles, botín, diálogo con 4 tipos de NPC, combate y
  reaparición. Su estado (40 bytes) viaja como extra en el guardado v3. Ver
  [`RPG.md`](RPG.md).

El detalle completo (estructuras, presupuestos, formato de guardado, pruebas y
limitaciones) está en [`STREAMING.md`](STREAMING.md). La capa RPG (stats,
botín, diálogo, combate y bloque extra) está en [`RPG.md`](RPG.md).

### 5.5 Poblados e interiores (`mw_town`, `mw_interior`)

- `mw_town` genera 7 edificios en anillo alrededor del spawn, con posiciones y
  puertas en **coordenadas globales s64**. El render los convierte a locales y
  dibuja `house.mdl`; la colisión es un radio por edificio.
- `mw_interior` construye una habitación con `mw_portal_world` (suelo, techo,
  cuatro paredes), un mercader y una puerta de salida.
- `H` cerca de una puerta entra; dentro, `H` habla con el mercader o sale.
  Guardar dentro usa la pose exterior y cargar deja al jugador fuera.
- Limitaciones: una sola plantilla de interior, sin colisión fina de paredes.
  Ver [`ASENTAMIENTOS.md`](ASENTAMIENTOS.md).
- `mw_dungeon` genera una mazmorra modular: 5–7 salas en rejilla 3×3, pasillos,
  portales, colisión por rectángulos transitables, cofres, enemigos, trampas de
  pinchos y una puerta cerrada con llave. Se entra por una ruina del poblado;
  `F` ataca, `H` saquea, recoge la llave, abre la puerta o sale. Todo el estado
  se serializa en un bloque extra de 48 bytes (con compatibilidad v1 de 24).
  En escritorio se renderiza con el backend OpenGL (regiones/stencil) y las
  casas usan instancing. Ver [`MAZMORRAS.md`](MAZMORRAS.md).

---

## 6. Sectores y portales (`mw_portal`)

### 6.1 Modelo

```c
typedef struct {
    fx minx,miny,minz, maxx,maxy,maxz; // caja del sector
    u8 tex_floor, tex_ceil, tex_wall[4];
    s8 portal[4];                      // portal por pared o -1
} mw_sector;

typedef struct {
    u8 a, b;          // sectores conectados
    u8 wall_a, wall_b;
    fx u0,u1,v0,v1;   // abertura en coordenadas locales de la pared
} mw_portal;
```

Las paredes con portal se construyen con **4 rectángulos** alrededor de la
abertura (izquierda, derecha, abajo, arriba), de modo que el agujero es real y
se ve el sector vecino.

### 6.2 Render recursivo

`mw_portal_world_render`:

1. Localiza el sector que contiene la cámara.
2. `render_sector` dibuja la geometría del sector **recortada a la región
   convexa actual** (al principio, la pantalla completa).
3. Para cada portal de una pared que mira a la cámara:
   - proyecta sus 4 esquinas a pantalla (recorte near en 3D),
   - construye una región convexa con el polígono proyectado,
   - la intersecta con la región actual,
   - si queda área, entra al sector vecino con esa región y profundidad + 1.
4. Se evita volver a sectores ya visitados en la rama y se limita la
   profundidad (`MW_PORTAL_DEPTH = 6`).

El recorte de geometría es **2D exacto contra un polígono convexo**
(Sutherland–Hodgman + abanico de triángulos), no un simple AABB. Esto evita que
el sector vecino se dibuje sobre las paredes que rodean el portal.

La intersección de regiones es también un recorte convexo; `mw_region_intersect`
descarta por bounding box y luego recorta arista a arista.

### 6.3 Geometría

- Suelo y techo subdivididos en parches de 2×2 unidades.
- Paredes subdivididas en parches de 2×2 unidades.
- La subdivisión es **obligatoria** con mapeado afín: un quad de 10×5 unidades
  con una sola textura “nadaría” de forma exagerada. Con parches de 2 unidades
  el warp es el clásico de PS1 y no rompe la lectura visual.

### 6.4 Iluminación

Cada pared tiene un nivel de luz fijo por orientación; suelo y techo usan
niveles distintos. El siguiente paso es luz puntual por vértice (linterna,
disparos) sumando a `light[]` en un radio de celdas.

---

## 6.5 Mini planetas esféricos (curvatura cerrada)

La tercera demo implementa mundos con **curvatura cerrada**: un planeta
esférico de radio 30 unidades en DOS y 120 en escritorio, donde el jugador camina en línea recta, completa
la vuelta y regresa al punto de partida.

La superficie se recorre con un **quadtree** sobre las 6 caras del cubo-esfera
(equivalente esférico de un octree: el planeta es una superficie, no un
volumen). No se guarda malla: la RAM no depende del radio.

### 6.5.1 Quadtree cubo-esfera con LOD (sin malla en RAM)

No hay malla persistente del planeta. Cada frame:

1. Se recorren las 6 caras del cubo-esfera como un **quadtree**.
2. Un nodo se descarta si:
   - está detrás del horizonte (`dot(C, cam) + r·|cam| < R²`),
   - queda más lejos que el **fin de la niebla automática**,
   - su esfera envolvente está fuera del frustum.
   El culling de horizonte (`dot(C, cam) + r·|cam| < R²`) y las distancias se
   calculan en 64 bits (`dot_wide`): en 32 bits el planeta de radio 150 se
   cullaba entero y los planetas lejanos desbordaban.
3. Si el radio proyectado del nodo supera `MW_PLANET_PATCH_MIN_PX` (≈38 px)
   y no se alcanzó la profundidad máxima, se subdivide en 4 hijos. Los
   planetas lejanos usan una cota geométrica sin ruido (+6 u de margen); el
   activo usa la cota real de sus 4 esquinas.
4. Las hojas generan una rejilla procedural de `4×4` quads muestreando
   `mw_planet_height(dir)` (FBM 3D), con presupuesto global de 6.000 triángulos.
   Se añade un pequeño **solape** angular para tapar T-junctions entre niveles.
5. Cada vértice lleva sombra por sol; la niebla por distancia se recalcula por
   parche y no se cachea. La superficie del mar proyecta cada vértice sobre la
   esfera `R + sea` en su dirección radial, de modo que el agua es continua
   entre parches de distinto LOD.
6. La geometría de cada hoja es determinista para `(cuerpo, cara, profundidad,
   ix, iy)` y se guarda en una **caché LRU de 384 parches** (~240 KB en escritorio, 192/~120 KB en DOS), indexada
   por `body_id` para compartirse entre planetas. El primer frame construye
   ~135 parches del activo más los gruesos de los lejanos; los siguientes
   reutilizan el 100% si la cámara está quieta y ~98% en movimiento. Los huecos
   libres se prefieren siempre a desalojar por LRU (evita *thrashing* cíclico).

La niebla se calcula a partir del horizonte real del planeta:

```text
horizonte ≈ sqrt(2·R·h + h²)      (h = altura de la cámara)
fog_end   = horizonte·1.05 + 3
fog_start = fog_end·0.20
```

`fog_end` es también la distancia de corte: los nodos más lejanos no se
procesan ni se generan. La niebla (azul atmosférico) oculta el cambio de LOD y
el borde de la distancia de dibujado. El resultado:

- **RAM constante**: la malla no se guarda; solo una caché LRU fija de 384
  parches en escritorio (192 en DOS, ~120 KB; compartida), semillas, spawns y
  ~200 props por planeta.
- Se puede aumentar el planeta sin tocar la memoria; solo cambia el número de
  parches visibles, acotado por el presupuesto.
- En la demo se dibujan ~2.600–3.100 triángulos/frame (planeta activo detallado
  más los otros dos con LOD grueso; antes, con malla fija, ~100 visibles pero
  375 KB de BSS).

### 6.5.2 Cámara con base local

Para caminar sobre una esfera, "arriba" cambia con la posición. `mw_camera`
incorpora una base explícita:

```c
struct mw_camera {
    fx x, y, z;
    s32 yaw, pitch;       // camaras planas
    fx focal;
    mw_vec3 right, up, fwd; // base local (custom = 1)
    u8 custom, space;
};
```

`mw_camera_view` transforma con esa base; las escenas planas construyen la
misma base a partir de yaw/pitch, así que el pipeline de render no cambia.
`space = 1` activa un cielo estrellado procedural con sol proyectado.

### 6.5.3 Jugador sobre la esfera

`mw_planet_player` guarda `pos`, `up` (normal radial), `heading` (tangente) y
un desplazamiento de salto radial.

- **Movimiento**: `delta = heading·fwd + right·strafe`, con
  `right = normalize(cross(up, heading))`.
- **Reanclaje**: `up = normalize(pos - center)`, `pos = center + up·(R+h(up)+jump)`.
- **Transporte paralelo**: tras moverse, se proyecta `heading` sobre el nuevo
  plano tangente y se normaliza. Caminar recto describe una geodésica (círculo
  máximo) y, tras `2πR`, se vuelve exactamente al inicio.
- **Salto/gravedad**: `jump` es altura sobre la superficie; la gravedad apunta
  al centro.
- **Vueltas**: `traveled` acumula la longitud recorrida; al superar
  `2πR·(laps+1)` sube el contador y se muestra `¡VUELTA COMPLETA!`.
  `home_distance` (distancia 3D al punto de partida) se muestra en el HUD.

La baliza de inicio es un poste 3D de dos quads cruzados, colocado unos metros
delante del spawn para que se vea desde el primer frame; al completar la vuelta
el jugador pasa junto a ella y `home ≈ 0`.

### 6.5.4 Validación automática

`mw3d_headless --planettest` simula 6.470 frames con avance + correr:

```text
PLANET TEST: laps=1 traveled=754 circ=754 home=2
PLANET TEST: OK (vuelta completa, regreso al inicio)
```

Es decir: se recorre una circunferencia completa (754 u) y se regresa a 2 u del
punto de inicio, sin teletransportes ni trucos de cámara.

La caché de parches se valida aparte con `--cachetest`, que renderiza varios
frames y comprueba que hay reutilización:

```text
CACHE TEST: hits=287 misses=41
CACHE TEST: OK (reutiliza parches entre frames)
```

### 6.5.5 Limitaciones

- La caché es de tamaño fijo (384 parches en escritorio, 192 en DOS): si el planeta crece mucho o el LOD
  pide más parches que la caché, habrá desalojos. El presupuesto de triángulos
  (6.000) acota el conjunto visible.
- Sin agua, sin colisión con props (los árboles son billboards).
- Los billboards se orientan a la cámara en pantalla; cerca del horizonte su
  "arriba" no coincide exactamente con la normal local.
- En MS-DOS el quadtree con caché corre a ~35 FPS con un planeta y ~32 FPS con
  el sistema de tres; el render fijo de la isla sigue cerca de 40–53 FPS.

---

## 6.6 Sistema de planetas y origen flotante (`mw_system`)

La escena planetaria es un **sistema de tres cuerpos** en posiciones relativas
fijas:

```c
typedef struct {
    mw_planet planets[3];
    mw_vec3 rel[3];     // posiciones relativas en el sistema
    int active;         // planeta donde camina el jugador
    int rebases;        // veces que se ha rebasado el origen
} mw_system;
```

### 6.6.1 Rebase del origen

`mw_system_set_active`:

1. Cambia el planeta activo.
2. Recoloca los centros: `center[i] = rel[i] - rel[active]`.
3. Deja el planeta activo en **(0,0,0)** y los demás a su alrededor.
4. Limpia la caché de parches y el jugador reaparece en la superficie activa.
5. Incrementa `rebases` (se muestra en el HUD).

Así las coordenadas locales del jugador y de la cámara se mantienen pequeñas
(~radio del planeta) aunque el sistema crezca. Al cambiar de planeta el
universo se reexpresa respecto al nuevo origen; no se acumulan offsets.

### 6.6.2 Caché compartida por cuerpo

La caché global se indexa por `body_id` además de cara/nivel/ix/iy. El planeta
activo y los dos lejanos comparten las 384 entradas de escritorio (192 en DOS).
Al rebasar se llama a
`mw_planet_cache_clear()` para evitar mezclar parches de configuraciones
antiguas y el *thrashing* del primer frame.

### 6.6.3 Render cerca/lejos

Cada planeta decide su modo según la altitud de la cámara sobre su superficie:

- **Cerca** (`alt < 35`): niebla desde el horizonte real, props y baliza. El
  umbral es amplio para que el descenso y la transición de atmósfera ya
  muestren detalle de superficie antes de tocar el suelo.
- **Lejos**: sin niebla, sin props/baliza, quadtree con LOD grueso (una hoja
  por cara a ~160–220 u). Igual se ve la esfera completa con textura y sombra
  solar.

La cámara está siempre sobre el planeta activo, así que solo él entra en modo
"cerca"; los demás aparecen como cuerpos en el cielo. La dirección global del
sol se eligió para que el planeta vecino de la vista inicial quede iluminado.

### 6.6.4 Controles y HUD

- `R`: cambia el planeta activo (y rebasea el origen) **solo a pie**.
- `F`: entra en vuelo desde el suelo o inicia el aterrizaje durante el vuelo.
- `Espacio`: salta a pie o aterriza en vuelo (equivalente a `F`).
- El HUD muestra `PLANETA n/3`, progreso de vuelta, vueltas, distancia al
  inicio, rebases y la pista de controles. En vuelo muestra velocidad, planeta
  más cercano y altura; durante el descenso, el planeta destino.
- La baliza de inicio de cada planeta se hereda de `mw_planet`.

### 6.6.5 Vuelo libre y aterrizaje (`mw_app`)

El vuelo vive en `mw_app` y reutiliza la cámara de base libre que ya usaban
los portales (`mw_camera_set_basis`), sin añadir estado al jugador esférico:

```c
int flying, landing;
mw_vec3 ship_pos, ship_fwd, ship_up;
mw_vec3 l_from_pos, l_to_pos, l_from_up, l_to_up, l_from_fwd, l_to_fwd;
fx landing_t;
```

- **Despegue**: `mw_app_enter_flight` toma la base actual (a pie o cámara
  libre), coloca la nave 6 u por encima de la altura de ojos (≈7,7 u sobre la
  superficie) y activa `flying`.
- **Vuelo**: `WASD` desplaza, `Q`/`E` sube/baja, las flechas aplican yaw/pitch
  a la base de la nave. Velocidad base 30 u/s, turbo 70 u/s con `Shift`; al
  combinar ejes se normaliza el paso (0,707 / 0,577). Cada frame se corrige la
  posición contra las tres esferas para no atravesar la superficie.
- **Planeta cercano**: `flight_nearest` recorre los tres centros y calcula
  `gap = |pos - center| - radio_superficie(dir)`, guardando índice, altura y
  dirección. El HUD usa ese resultado.
- **Aterrizaje**: `mw_app_start_landing` solo acepta si `gap <= 8 u`; si no,
  muestra `ACERQUESE A UN PLANETA`. Con el destino fijado, guarda los vectores
  de origen y destino (posición, `up` y `fwd` tangente) e inicia un temporizador
  de 0,9 s.
- **Transición**: cada frame avanza `t` y aplica smoothstep (`3t² - 2t³`) a
  posición y base. Al llegar a 1 se llama a `mw_system_set_active`, se coloca
  al jugador con `mw_planet_player_place` (que proyecta el heading sobre el
  plano tangente) y se vuelve al modo a pie. El rebase deja el nuevo planeta en
  el origen y limpia la caché de parches.
- El render decide cerca/lejos por altitud, así que el planeta destino gana
  detalle y niebla durante la aproximación sin cambiar de escena.

### 6.6.6 Validación automática

`mw3d_headless --systemtest` cambia de planeta dos veces y comprueba que el
activo está siempre en el origen:

```text
SYSTEM TEST: active 0->1->2 rebases 0->1->2
SYSTEM TEST: centros activos (0,0,0) (0,0,0) (0,0,0)
SYSTEM TEST: OK (planeta activo rebasado al origen)
```

`mw3d_headless --flighttest` despega, pide aterrizaje y avanza frames hasta
completar la transición; comprueba que se sale del vuelo y se vuelve a pie:

```text
FLIGHT TEST: flying=1 landing=1 frames=55 done=1
FLIGHT TEST: OK (despegue, descenso y aterrizaje)
```

### 6.6.7 Limitaciones

- El vuelo es cinemático: sin inercia, gravedad, combustible ni combate.
- El aterrizaje exige `gap <= 8 u`; no hay aproximación automática ni
  autopiloto, y la transición es visual (smoothstep), no física.
- La atmósfera es un descenso suave con niebla de superficie; no hay
  dispersión volumétrica, nubes ni reentrada.
- Sin órbitas dinámicas; las posiciones relativas son estáticas.
- El estado de cada planeta (vueltas, props) no se conserva entre visitas: al
  aterrizar se reinicia el jugador.

---

## 6.7 Mundo vivo y partículas

La escena 4 (`mw_living`) es un pueblo de escritorio sobre una llanura con una
carretera en anillo de 40 u de radio, mar al este y un volcán en la costa.

- **Casas**: 11 instancias estáticas de `world/house.mdl`.
- **Coches**: 8 agentes (6 coches, 2 furgonetas/ambulancias) que recorren el
  anillo; la posición/yaw se calcula desde una distancia acumulada.
- **Personas**: 12 instancias de `trooper.mdl` caminando por la acera interior;
  comparten el frame de animación actual.
- **Barcos**: 3 instancias de `world/boat.mdl` en una ruta circular en el mar,
  con balanceo por seno.
- **Avión**: `world/plane.mdl` en un círculo de radio 62 u a 26 u de altura.
- **Partículas**: `mw_particles` mantiene un pool estático de 192 partículas de
  humo/lava; el volcán emite cada 0,12 s, la lava cae con gravedad y el humo
  se expande. Se dibujan como billboards, así que funcionan en software y GL.
- **Agua**: la superficie es un plano de 6×16 celdas con UV animadas; en GL 3.3
  se dibuja con shader (UVs onduladas, mezcla profundidad/superficie, brillo).
  Si la cámara baja de `sea_level`, se activa la niebla subacuática, el shader
  cambia de paleta y se compone un overlay azul (software: tinte ditherizado).
- **Instancing**: las entidades llaman a `mw_model_draw_instances()`. En GL 3.3
  se agrupan por modelo/frame/textura, se construye un VBO de malla y se dibuja
  con `glDrawArraysInstanced` y una matriz 4×4 por instancia; en software/GL1
  se cae a `mw_model_draw` por entidad.

---



### 7.1 Interfaz

```c
void mw_render_begin(const mw_camera *cam);
void mw_render_set_region(const mw_region *r);
void mw_render_tri(const mw_vertex *a, const mw_vertex *b,
                   const mw_vertex *c, int texture);
void mw_render_billboard(fx x, fx y, fx z, fx w, fx h,
                         int texture, u8 shade, u8 fog);
int  mw_render_project_region(const mw_camera *cam, const mw_vertex *pts,
                              int n, const mw_region *base, mw_region *out);
```

Un backend de consola solo necesita implementar esas cuatro operaciones (o sus
equivalentes). El resto del motor no sabe si dibuja píxeles, quads de PS1 o
triángulos de PowerVR.

En escritorio, `mw_render_set_backend()` registra el vtable de hardware
(OpenGL/WGL). El motor sigue calculando cámaras, regiones, estadísticas y el
HUD; el backend solo recibe primitivas y el recorte convexo actual. Si no hay
backend, todo pasa por el rasterizador software.

`mw_camera` puede usar `yaw/pitch` (escenas planas) o una base explícita
`right/up/fwd` (`custom = 1`) para planetas y cámaras libres; `space = 1`
selecciona el cielo estrellado. El pipeline de primitivas es el mismo.

### 7.2 Pipeline por primitiva

1. **Mundo → vista**: trasladar por la cámara y proyectar sobre
   `right/up/fwd` (que en escenas planas se derivan de `-yaw` y `-pitch`).
2. **Recorte 3D**: plano near (`z >= 1.0`) + 4 planos laterales del frustum
   derivados de `cam.focal`.
3. **Proyección**: `sx = W/2 + (x·focal)/z`, `sy = H/2 − (y·focal)/z`, con el
   producto en 64 bits antes de dividir para no desbordar con coordenadas
   grandes. La base de cámara se cachea una vez por frame y `mw_camera_view`
   la reutiliza en todo el mundo (terreno, planetas, streaming, entidades).
4. **Recorte 2D** contra la región convexa (portal o pantalla).
5. **Rasterizado** por scanlines con interpolación afín de UV, sombra y niebla.

El **z-buffer** guarda `1/z` en 16 bits (lineal en pantalla, correcto para
profundidad). Se eligió z-buffer en el backend software por robustez
(terreno/agua/billboards); PS1 usaría ordering table y ordenación por
profundidad, que el HAL permite implementar sin cambiar el mundo.

### 7.3 Sombreado y niebla

- `shade` 0..15 por vértice, interpolado.
- `mw_shade_lut[16][256]` mueve cada color por su rampa de paleta.
- Niebla por **dithering ordenado 8×8** hacia el color del horizonte
  (`MW_FOG_INDEX`), con curva cuadrática para despejar el primer plano.
- El cielo puede ser un degradado por filas (escenas planas) o un campo de
  estrellas 3D con sol proyectado (`space = 1`), usado en el mini planeta.

### 7.4 Paleta y texturas

- 256 colores: 16 grises, 16 de cielo, 14 rampas × 16 sombras.
- Texturas procedurales al arrancar (hierba, arena, roca, agua, ladrillo,
  panel metálico, techo, suelo, árbol), sin assets externos.
- Fuente 5×7 incluida en ROM (sin cargar fuentes del sistema).

### 7.5 Billboards

Quad vertical orientado a cámara en espacio de vista, con color-key (índice 0).
Se usa para árboles y vegetación; el mismo camino sirve para partículas,
enemigos 2D o hierba.

---

## 8. Entidades, físicas y entrada

### 8.1 Entidades

Pool fijo de 256 entidades (`mw_entity`), sin malloc. La demo usa billboards;
la estructura admite futuros componentes (posición, velocidad, render, IA) con
bitmask.

### 8.2 Físicas

`mw_player_update`:

- movimiento relativo al yaw (WASD),
- gravedad y salto en punto fijo,
- altura del suelo por interpolación bilineal de la celda,
- bloqueo de paso a agua profunda / borde del mundo.

El modo interior es vuelo libre (Q/E) para inspeccionar portales; la colisión
de paredes es una tarea pendiente (cilindro contra planos del sector).

`mw_planet_player` implementa el caso esférico: movimiento tangente, transporte
paralelo de la dirección, salto radial y contador de vueltas. Se describe en la
sección 6.5.3.

### 8.3 Entrada

Los backends solo rellenan `u8 mw_keys[MW_KEY_COUNT]`; `mw_input_update`
genera acciones abstractas (`MW_ACT_FORWARD`, `MW_ACT_JUMP`, `MW_ACT_TOGGLE_SCENE`
…). Portar a gamepad en consolas no toca la lógica.

- **Win32**: `WM_KEYDOWN`/`WM_KEYUP`; `WM_MOUSEMOVE` y botones se convierten
  a coordenadas del framebuffer 320×200 y viajan en `mw_input` (`mouse_x`,
  `mouse_y`, `mouse_buttons`, `mouse_clicked`).
- **MS-DOS**: `bioskey()` (sondeo del buffer de la BIOS, con typematic).
  Se descartó el hook de IRQ1 porque los wrappers de DJGPP/DOSBox pueden
  ejecutar el manejador en contextos con DS no válido; el sondeo es estable.

### 8.4 Audio

`mw_audio` es independiente de la plataforma: expone efectos (`MW_SFX_STEP`,
`ATTACK`, `HIT`, `HURT`, `LOOT`, `POTION`, `DOOR`, `LEVEL`, `MAGIC`), mute y
contadores para tests. El juego solo llama a `mw_audio_play`; la plataforma
instala un *sink*.

- **Win32** (`mw_audio_win32.c`): sintetiza WAV PCM 8 bits mono a 11025 Hz en
  buffers estáticos al arrancar y mezcla efectos (8 voces) con música
  procedural en un anillo de 3 buffers de `waveOut`. Sin assets de audio ni
  hilos propios.
- **MS-DOS** (`main_dos.c`): traduce cada evento a un bip del altavoz de PC
  programando el PIT (canal 2, modo 3) y lo apaga tras unos frames.
- **Headless**: sink de prueba que solo contabiliza eventos.

La UI de diálogo, inventario, diario y pausa dibuja botones con resaltado y
consume clics en `mw_app`; la automapa y el diario se cierran con un clic. `Esc`
abre el menú de pausa en la escena 5 (continuar, guardar, cargar, salir).

---

## 9. Backends por plataforma

### 9.1 Windows (implementado)

`src/platform/win32/main_win32.c`:

- ventana 976×639, cliente 960×600 (320×200 ×3),
- framebuffer 8bpp → 32bpp con la paleta (LUT) y `SetDIBitsToDevice`,
- reloj `QueryPerformanceCounter` a 60 Hz, `timeBeginPeriod(1)`,
- teclado y ratón por mensajes Win32 (posiciones escaladas al framebuffer),
- audio procedural con `winmm` (`mw_audio_win32.c`), mezcla de SFX y música y
  mute con `N`,
- selección de backend con `--renderer gl|sw` y captura con
  `--shot ruta.ppm --frames N`.

### 9.1.1 Backend OpenGL por hardware (`src/platform/win32/mw_gl.c`)

El vtable de `mw_render_backend` desacopla el motor de OpenGL:

```c
typedef struct mw_render_backend {
    void (*begin)(const mw_camera *cam);
    void (*set_region)(const mw_region *r);
    void (*tri)(const mw_vertex *, const mw_vertex *, const mw_vertex *,
                int texture, const mw_region *);
    void (*billboard)(fx, fx, fx, fx, fx, int, u8, u8, const mw_region *);
    void (*end)(void);
} mw_render_backend;
```

Decisiones:

- **OpenGL 3.3 compatibility + fallback 1.1**: al crear el contexto se intenta
  un perfil 3.3 compatibility con `wglCreateContextAttribsARB`; si falla, se
  usa el contexto WGL clásico. Con 3.3 se cargan VBO/VAO/shaders/instancing;
  sin él todo sigue funcionando con fixed-function.
- **Matrices**: la vista usa una base `right/up/fwd` y `glFrustum`; la cámara
  del motor mira a **+Z**, así que la tercera fila del modelview es `-fwd`
  (OpenGL espera la cámara hacia `-Z`).
- **Texturas**: los buffers 8bpp (procedurales y `.mwtex`) se convierten a RGBA
  con `mw_pal_rgb` y se suben una vez por `generation`; filtrado `GL_NEAREST`.
- **Portales**: la región convexa se dibuja en el **stencil buffer** con
  `GL_TRIANGLE_FAN`; la geometría se dibuja con `GL_EQUAL` a 1. Es el
  equivalente hardware del recorte 2D exacto del software.
- **Instancing**: `mw_model_draw_instances()` agrupa las instancias por modelo,
  frame y textura; construye un VBO de malla (pos/UV/luz) y dibuja con
  `glDrawArraysInstanced` usando una matriz 4×4 por instancia. La animación se
  agrupa por frame (los peatones comparten el frame actual) y el resto cae a
  `mw_model_draw` por instancia.
- **Shader de agua**: los triángulos con `MW_TEX_WATER` se recolectan y se
  dibujan al final con un shader que desplaza UVs con `uTime`, mezcla
  profundidad/superficie y aplica niebla. Si el shader no compila, se usa el
  camino fixed-function con UVs animadas.
- **Subacuático**: si la cámara baja del nivel del mar, la niebla pasa a azul
  oscuro, el shader de agua cambia de paleta y se compone un overlay azul
  translúcido sobre el 3D (el HUD queda por encima). En software se aplica un
  tinte ditherizado al framebuffer.
- **HUD**: el framebuffer 8bpp se limpia con el índice `MW_HUD_TRANSPARENT`
  (255); el HUD escribe sus colores normales y se compone como una textura
  RGBA con alpha 0 en el índice transparente. Así los fondos negros del HUD
  siguen siendo opacos.
- **Niebla**: por coordenada de niebla de vértice (`glFogCoordfEXT` o
  `glFogCoordf`, con fallback a niebla lineal por distancia si no existe la
  extensión). El color es el de la paleta del horizonte (`MW_FOG_SPACE` en la
  escena planetaria, `MW_FOG_INDEX` en el resto) y el nivel 0..15 es el mismo
  `vertex.fog` que calcula el motor para software; el agua lo interpola en su
  shader. Bajo el agua se mantiene la niebla teal por distancia 0,5–18 u.
- **Cielo**: degradado por vértices con el mismo horizonte calculado desde
  `pitch`; en el espacio se dibujan estrellas deterministas y el sol.
- **Sin estado en el motor**: `world/`, `game/` y `render/` no incluyen
  `windows.h` ni `GL/gl.h`. Un backend Vulkan puede implementar el mismo
  vtable y el mismo contrato de instancing (`mw_model_set_instance_backend`).

### 9.2 MS-DOS (implementado)

`src/platform/dos/main_dos.c`:

- VGA Mode 13h (320×200×256) vía BIOS `int 10h` a través de DPMI,
- paleta de 6 bits en los registros DAC (`0x3C8/0x3C9`),
- framebuffer lineal en `0xA0000` con `__djgpp_nearptr_enable()` + `memcpy`,
- teclado `bioskey()`, reloj `uclock()`,
- `MW3DSHOT.EXE` escribe `SHOT.PPM` y sale, para validación automatizada.

### 9.3 PS1 (siguiente)

- Mantener `mw_render` para transformar y recortar.
- Sustituir el rasterizado por emisión de `POLY_FT4`/`POLY_F3` a la OT.
- Ordenar por `1/z` (o por distancia de sector) porque no hay Z-buffer.
- Texturas 4/8bpp con CLUT; el generador de assets debe convertir la paleta.
- Geometría ya subdividida (2 unidades) para mitigar el affine mapping nativo.
- El mar y los billboards pueden usar semitransparencia por hardware.

### 9.4 Dreamcast (siguiente)

- KallistiOS + GLdc o la API de PowerVR2.
- `mw_render_tri` → `glVertex`/`glTexCoord` con pipeline fijo.
- Z-buffer real; se puede desactivar el z-buffer software.
- Texturas VQ/CLUT convertidas por herramienta.

### 9.5 N64 (siguiente)

- libdragon (RDP): agrupar por textura para no saturar TMEM (4 KB).
- Texturas 32×32 o 64×64 con formatos CI4/CI8.
- El núcleo y el mundo no cambian.

### 9.6 Saturn (futuro)

- VDP1 dibuja quads; convertir pares de triángulos en quads cuando sea posible.
- Dos SH-2: el segundo puede llevar animación o colisiones (fuera del alcance
  de esta entrega).

---

## 10. Formatos y herramientas (implementado)

El documento original insiste en **binario crudo** para consolas:

- `modelo.bin` (`MDL3`): **implementado**. Cabecera de 56 bytes, vértices
  `int16` cuantizados, UV por triángulo en 1/16 de texel, keyframes por
  vértices, `bone_id` rígido, alineación a 4 bytes y lectura cero-copia desde
  `mw_arena` (`src/render/mw_model.*`). El byte `pad` del triángulo es el índice
  de textura cuando `flags & 4` (multi-material).
- Conversor de PC `tools/mw_conv.py`: **implementado**. Importa glTF 2.0
  (`.gltf`/`.glb`, con jerarquía, skinning y animaciones), OBJ, MD2, MD3 e IQM.
  El runtime no lee ninguno de esos formatos. MD3 acepta offsets relativos o
  absolutos, UV normalizadas o en texeles, y escala de vértices x16/x32/x64
  detectada desde las cotas de frame.
- Texturas externas `tools/mw_texgen.py` → `.mwtex`: índice 8bpp cuantizado a
  la paleta del motor (128×128 o 256×256 potencia de 2). Se cargan en ranuras
  `MW_TEX_*` y las comparten el software y OpenGL.
- Galería de modelos: `assets/models/demo.mdl`, `trooper.mdl` (MD2 + PCX) y
  `br_ambulance.mdl` (MD3 + 5 JPG) con `textures.json` para multi-material.
- `nivel.bin`: pendiente (volcado directo de `mw_sector[]`, `mw_portal[]`,
  celdas y props).
- `textura.bin`: el `.mwtex` cubre la textura indexada; falta el CLUT de
  consolas (PS1).
- Editor: `build/motor3d_editor.exe` (Win32 nativo, sin dependencias) cubre
  proyectos de los 5 tipos con vista previa viva, cámara interactiva, CLI y
  `.bat` con parámetros reales; pendiente el exportador `.bin` y la colocación
  visual de entidades/prefabs. Ver [`PLAN_RONDA_9.md`](PLAN_RONDA_9.md).

El formato exacto, las correcciones al documento original y el uso del
conversor están en [`FORMATOS_3D.md`](FORMATOS_3D.md).

---

## 11. Pruebas y validación

- `mw3d_headless --selftest`: aritmética, trigonometría, arena, ruido, mundo,
  regiones convexas y matrices.
- `mw3d_headless --modeltest`: construye un MDL3 sintético de 2 frames, valida
  bind, rechazo de magic/truncado y rasteriza el modelo.
- `python tools/test_mw_conv.py` (`make convtest`): genera OBJ/glTF/GLB/MD2/
  MD3/IQM sintéticos, ejecuta el conversor y valida cabecera, offsets, frames,
  UV, skinning y animaciones.
- `mw3d_headless --planettest`: 6.470 frames caminando/corriendo sobre el
  planeta; verifica `laps=1` y regreso al inicio (`home < 5 u`).
- `mw3d_headless --cachetest`: renderiza 8 frames y exige aciertos de caché
  (`CACHE TEST: OK`). En movimiento la tasa de acierto ronda el 98%.
- `mw3d_headless --systemtest`: cambia de planeta dos veces y verifica el
  rebase del activo al origen y el contador de rebases.
- `mw3d_headless --flighttest`: despega, inicia el aterrizaje y comprueba que
  la transición termina en modo a pie (`FLIGHT TEST: OK`).
- `mw3d_headless --scene 2 --flight ... --out`: captura vuelo para docs
  (`docs/img/13_vuelo.png`).
- `FLIGHT.conf` en MS-DOS ejecuta `MW3DSHOT.EXE -scene 2 -flight -up -down` y
  escribe `FLIGHT.PPM` (`docs/img/14_dos_vuelo.png`).
- `tests/test_render.c`: quad frontal, habitación y paleta en PPM.
- `tests/vgatest.c`: prueba mínima de VGA Mode 13h + nearptr para DOS.
- Capturas Windows: `build/shots/*.ppm` (headless) y ventana Win32.
- Capturas MS-DOS: `MW3DSHOT.EXE` escribe `SHOT.PPM`; además se captura el
  framebuffer real de RetroArch por comando de red (`SCREENSHOT`).

Resultados: 320×200, ~1.900–2.100 triángulos en la isla, ~2.600–3.100 en el
sistema planetario, ~53 FPS en Windows (blit GDI), ~40–53 FPS en DOSBox para
la isla y ~32 FPS para el sistema planetario con caché.

---

## 12. Riesgos y decisiones abiertas

| Tema | Decisión actual | Riesgo / siguiente paso |
|---|---|---|
| Profundidad | z-buffer 1/z 16 bits | PS1 no lo tiene: backend OT con ordenación |
| Texturas | afines, 8bpp, nearest | PS1 necesita CLUT y subdivisión (ya hecha) |
| Agua | opaca, UV animadas | blending/dithering semitransparente |
| Colisión interior | vuelo libre | cilindro vs planos/portales |
| Memoria | estática + arena | streaming real de chunks y assets |
| Trigonometría | tabla Q15 de 4096 en ROM | suficiente; sin FPU ni init runtime |
| Fog | dither 8×8 al color del cielo | ajustar rampa artísticamente |
| Modelos | MDL3 implementado (glTF/OBJ/MD2/MD3/IQM offline) | una textura por modelo; esqueleto no residente |
| Niveles | demo procedural | editor + binario crudo |
| Audio | SFX + música mezclados en Win32 (`waveOut`); bips de PC speaker en DOS | Sound Blaster/AdLib y música en DOS |
| Planeta | quadtree procedural + caché LRU por cuerpo | cache dimensionada al presupuesto; LOD por error de pantalla |
| Sistema planetario | 3 cuerpos + rebase del activo al origen | vuelo 6DOF y aterrizaje con transición de 0,9 s; falta inercia/atmósfera física |

---

## 13. Mapa con la hoja de ruta del documento

| Fase | Estado |
|---|---|
| 1. Núcleo matemático y memoria | ✅ implementado y testeado |
| 2. Estructura del mundo (celdas + chunks + portales) | ✅ base implementada |
| 3. HAL y prototipo software (PC/DOS) | ✅ implementado |
| 4. Físicas, entidades, billboards | ✅ base (terreno + esfera + modelos MDL3); falta colisión interior |
| 5. Herramientas y assets | 🟡 conversor MDL3, pack MWPK con RLE y lector; falta editor de niveles y más cargadores |
| 6. Ports a consolas mínimas | 🔜 PS1, Dreamcast, N64 (HAL preparado) |
| Mundo planetario | ✅ 3 cuerpos, quadtree LOD, niebla, rebase y vuelo/aterrizaje |
| Audio, scripting, luces dinámicas | 🟡 SFX + música en Win32, PC speaker en DOS y UI con ratón; faltan scripting y luces |

---

## 14. Cómo añadir un backend de consola

1. Crear `src/platform/<consola>/main_<consola>.c` con el bucle principal,
   entrada y presentación.
2. Implementar los puntos del HAL (`begin`, `set_region`, `tri`, `billboard`,
   `project_region`) en un archivo `backend_<consola>.c` reutilizando
   `mw_camera_view` para no duplicar matemáticas.
3. Mantener intactos `core/`, `world/` y `game/`.
4. Ajustar `mw_config.h` (resolución, radio de render, niebla, límites de
   memoria) por plataforma con `#ifdef`.
5. Validar con `--selftest` (en el host) y una captura/volcado del primer frame.

La separación actual ya respeta esa frontera: el juego y el mundo no incluyen
cabeceras de Windows ni de DOS.


