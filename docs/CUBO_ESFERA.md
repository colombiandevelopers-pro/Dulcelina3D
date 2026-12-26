# Planeta cubo-esfera de 6 islas (`mw_archi`, escena 6)

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Este documento describe el ejemplo **Planeta Cubo-Esfera (6 islas conectadas)**
del motor3D, su implementación siguiendo la especificación técnica v2.1 y las
dos formas de ejecutarlo: **rasterizador por software** (8 bpp indexado) y
**hardware acelerado** (OpenGL 3.3 del backend de escritorio).

| | |
|---|---|
| Escena | `6` (`TAB` desde el juego o `--scene 6`) |
| Ficheros | `src/world/mw_archi.h`, `src/world/mw_archi.c` |
| Integración | `src/game/mw_app.c`, `src/platform/headless/main_headless.c`, `src/platform/win32/main_win32.c` |
| Ejecutable | `build/motor3d.exe --scene 6 [--renderer sw\|gl]` y `build/motor3d_archi.exe` (arranca directo en la escena 6) |
| Pruebas | `mw3d_headless.exe --architest`, `--archiflow`, `--archimap`; paridad `islas6` en `scripts/parity.ps1` |

![Planeta cubo-esfera con OpenGL 3.3](img/46_cubo_esfera_gl.png)
![Planeta cubo-esfera con el rasterizador software](img/45_cubo_esfera_sw.png)

---

## 1. Qué se ve y cómo se juega

El planeta es un cubo-esfera real: las 6 caras del cubo son 6 continentes-isla
con climas distintos y el océano las rodea y conecta por sus aristas. No hay
cuñas de relleno ni horizonte falso: la geometría vive en 3D sobre la esfera,
de modo que las 3 caras que se juntan en una esquina lo hacen con ángulos
reales y sin costuras.

| Cara | Isla | Clima predominante (latitud 3D + sesgo de cara) |
|---|---|---|
| 0 | Frontal (`.mw_archi` cara 0) | Continente templado: bosque, pradera, sabana y playas |
| 1 | Derecha | Desiertos, cañones y sabanas costeras |
| 2 | Trasera | Selvas y archipiélagos tropicales |
| 3 | Izquierda | Bosques y cordilleras; nieve en las cumbres |
| 4 | Superior (polo norte) | Tundra, glaciares y ríos/lagos helados |
| 5 | Inferior (polo sur) | Fiordos helados, tundra y nieve |

**Controles**

| Tecla | Acción |
|---|---|
| `W A S D` | Caminar (tierra), nadar/navegar (mar) o vadear (río) |
| Flechas | Girar y mirar (cámara 3D continua, sin saltos al cruzar caras) |
| `Shift` | Correr en tierra / izar vela en el mar (más velocidad) |
| `Espacio` | Saltar (solo en tierra) |
| `F1` | Cámara libre; a más de 24 u sobre el mar se activa la vista orbital |
| `Tab` | Cambiar de escena |
| `Esc` | Salir |

**HUD**

```text
CUBO-ESFERA 1/6 FRONTAL  A PIE
POOL 10/16  CARGAS 10  CRUCES 0  TRI 2794
ALT 2  BIOMA SABANA  LOD 4H/4L
RIOS 192 CEL  VISTA 15 CEL  NIEBLA 18
```

- **Cara**: cara actual (1..6), nombre y modo (`A PIE`, `SALTANDO`, `NAVEGANDO`,
  `VADEANDO RIO`, `CAMARA LIBRE`).
- **POOL**: chunks con malla residentes en el pool estático (16), construcciones
  acumuladas, cruces de arista del jugador y triángulos del frame.
- **ALT / BIOMA / LOD**: altura de los pies sobre el mar, bioma bajo el jugador
  y chunks dibujados a detalle completo (H) y a media resolución (L).
- **RIOS / VISTA / NIEBLA**: celdas de río del planeta, radio de visión actual
  en celdas y distancia de niebla en unidades de mundo.

---

## 2. Arquitectura híbrida: plano lógico 2D + plano visual 3D

```text
                    ┌─────────────────────────────────────────────┐
   ENTRADA / FÍSICA │  PLANO LÓGICO 2D  (face, u, v, h)           │
   (sin matrices 3D)│  6 caras x 64x64 celdas x 2 bytes = 48 KB   │
                    │  LUT de adyacencia 24 entradas (cruzar arista)│
                    └───────────────┬─────────────────────────────┘
                                    │ alturas, biomas, flags
                    ┌───────────────▼─────────────────────────────┐
   RENDER 3D        │  PLANO VISUAL 3D                            │
   (mismo HAL para  │  Pool de 16 chunks (16x16 celdas) con       │
    SW y HW)        │  vértices s16 locales al centro del chunk,  │
                    │  luz+AO horneados, LOD 17x17 / 9x9, agua    │
                    │  independiente, props por hash y fauna.     │
                    └─────────────────────────────────────────────┘
```

### 2.1 Caras, ejes y proyección equiangular

Se usan los ejes de la especificación v2.1 (`+X` este, `+Y` norte, `+Z` frente;
`W = U x V` hacia fuera):

| Cara | `W` (normal) | `U` (eje `u`) | `V` (eje `v`) |
|---|---|---|---|
| 0 Frontal | (0, 0, +1) | (+1, 0, 0) | (0, +1, 0) |
| 1 Derecha | (+1, 0, 0) | (0, 0, -1) | (0, +1, 0) |
| 2 Trasera | (0, 0, -1) | (-1, 0, 0) | (0, +1, 0) |
| 3 Izquierda | (-1, 0, 0) | (0, 0, +1) | (0, +1, 0) |
| 4 Superior | (0, +1, 0) | (+1, 0, 0) | (0, 0, -1) |
| 5 Inferior | (0, -1, 0) | (+1, 0, 0) | (0, 0, +1) |

Cada celda `(i,j)` de una cara es un punto de muestreo que se proyecta con la
**LUT equiangular 1D** `k_equi[65]` (`fx`, 260 bytes):

```text
t_i = 2*i/64 - 1                      i = 0..64
k_equi[i] = tan(pi/4 * t_i) * 65536   (fix16)
Q(face, i, j) = W + k_equi[i]*U + k_equi[j]*V
dir = normalize(Q)                    (esfera unitaria, 16.16)
P3D = dir * (R + altura)
```

La distorsión de área entre centro y esquinas baja de ~2.4x (proyección
gnomónica) a ~1.1x. `R = 48 u` es el radio al nivel del mar; la altura sale del
byte `height` con pasos de `1/8 u` (`height 64` = nivel del mar, `0` = fondo a
-8 u, `255` = +23.9 u; el generador limita a `208`).

### 2.2 Tabla de adyacencia (24 entradas)

`k_adj[6][4]` es una LUT estática. Bordes: `0 = Norte (v >= N)`,
`1 = Este (u >= N)`, `2 = Sur (v < 0)`, `3 = Oeste (u < 0)`. Cada entrada
guarda cara vecina y la transformación afín:

```text
u' = m00*u + m01*v + k0*N
v' = m10*u + m11*v + k1*N
```

Es exactamente la tabla de la especificación v2.1. `mw_archi_check_topology()`
la valida contra la esfera 3D (puntos de arista, ida y vuelta y simetría).

- **Posiciones continuas** (jugador, agua, props): se aplica la fórmula tal cual
  con `u,v` en 16.16 en cuanto salen de `[0,N)`; el jugador nunca ve un salto
  porque su orientación de cámara vive en 3D (ver §6).
- **Índices enteros de celda** (ríos, vecinos de chunk, alturas de vértice): se
  usa el **centro** de la celda `(ci+0.5, cj+0.5)` y se cruza una sola arista;
  si el centro cae fuera otra vez (la celda diagonal que no existe en una
  esquina del cubo) se descarta. Así las costuras coinciden celda a celda.

### 2.3 Mapa lógico permanente (48 KB)

```c
u8 hgt[6 * 64 * 64];   /* altura 0..255 en pasos de 1/8 u (64 = mar) */
u8 att[6 * 64 * 64];   /* bits 0..3 bioma, bit 4 rio, bits 5..7 prop */
```

- **Biomas (4 bits):** fondo marino, playa, desierto, sabana, pradera, bosque,
  selva, altiplano, roca, tundra, nieve, lecho de río.
- **Prop (3 bits):** nada, árbol, roca, palmera, pino. Se decide una vez al
  generar con el hash espacial de la celda, de modo que el render solo lee el
  mapa: no se guardan listas de vegetación.
- Las alturas de **vértice** (`archi_vheight`) son la media de las celdas
  adyacentes; en aristas y esquinas del cubo se consultan las celdas de las
  caras vecinas con la LUT (3 celdas en una esquina), por lo que ambos lados de
  una costura obtienen exactamente el mismo valor y la misma Normal.

---

## 3. Generación procedural global (sin costuras)

1. **Tabla de ruido 3D envolvente** `g_nz[16*16*16]` (4 KB) inicializada con
   hash; `archi_nz3` hace interpolación trilineal con suavizado y máscaras
   `& 15`, sin divisiones. Cada octava usa un desplazamiento derivado de la
   semilla.
2. **Altura** (`archi_gen_height`):
   - continente: 2 octavas de la tabla (`0.75*n1 + 0.25*n2`), `x = cont - 0.555`;
   - `x > 0` (tierra): llanura `x*118` + cordilleras
     `ridge^2 * mascara * rise * 150` con `ridge = 1 - |2r-1|` + microdetalle;
   - `x <= 0` (océano): plataforma continental suave y caída a fondo marino.
   Todo se evalúa sobre `dir` (esfera 3D), así que las 12 aristas y 8 esquinas
   son continuas por construcción: dos caras comparten el mismo punto 3D.
3. **Bioma** (`k_whittaker[8][8]`, temperatura x humedad):
   - temperatura = `1 - 0.96*|dir.y|` + sesgo de cara + ruido - enfriamiento por
     altura (los polos son las caras 4 y 5; las cumbres se vuelven nieve);
   - humedad = 2 octavas de ruido + sesgo de cara (Derecha seca = desierto,
     Trasera húmeda = selva, etc.);
   - overrides: `h <= 64` fondo marino; costa baja = playa (o nieve polar);
     pendiente fuerte = roca; altura > 156 y frío = nieve.
4. **Ríos globales** (`archi_carve_rivers`): se lanzan hasta 20 manantiales en
   cumbres (`h >= 150`, y si no `h >= 124`) separados entre sí; cada uno baja
   por el vecino más bajo de los 8 (consultando la LUT de 24 entradas cuando
   cruza una arista o esquina) hasta el mar. Si queda atrapado en una depresión
   desborda por el paso más bajo si el resalto es <= 14 pasos. El cauce se
   marca con el bit de río, se cambia el bioma a lecho de río y se restan
   **22 pasos (2.75 u)** a la altura de cada celda. Para la lámina de agua se
   recupera la altura pre-tallado (`archi_pre_vheight`), obteniendo un canal en
   V continuo en lugar de placas flotantes.

---

## 4. Plano visual: chunks, streaming, LOD y culling

### 4.1 Chunk y pool estático

```c
typedef struct {
    s16 x, y, z;    /* posición local al centro del chunk, 1/128 u */
    u8  u, v;       /* coordenadas de rejilla en la cara (0..64)   */
    u8  shade;      /* luz horneada: sol + hemisferio + AO (0..15) */
    u8  pad;
} mw_archi_vert;    /* 10 bytes */
```

Cada chunk son `16x16` celdas = `17x17` vértices = **512 triángulos** en HD
(LOD 0). El pool tiene **16 slots** (`MW_ARCHI_SLOTS`) con:
`center`, `dir`, `bound_r`, `stamp` LRU, vértices, `cell_tex[256]` (textura por
celda: arena/hierba/roca/nieve según bioma y pendiente) y `snap[4][8]` con la
variante interpolada de los vértices impares de cada borde.

Al construir un chunk (`archi_chunk_build`):

- cada vértice calcula una vez `dir(i,j)` con la LUT equiangular, su altura de
  vértice y `P3D = dir * (R + alt)`, y guarda `P3D - centro` en `s16`
  (1/128 u). En tiempo de render solo se suma `centro` y se envía al HAL.
- **Normales y luz horneadas**: la pendiente sale de las alturas vecinas (con
  la LUT en bordes de cara) y se proyecta sobre las tangentes de la cara;
  `shade = clamp((0.36 + 0.52*max(N·sol,0) + 0.14*hemi) * (0.78+0.22*AO))`.
  El AO aproxima la concavidad local (valles y cauces más oscuros). El motor
  aplica después la luz global día/noche.
- **Textura por celda**: bioma + roca automática si la pendiente supera ~1.1
  (48°); el agua y los ríos usan su propia malla.

### 4.2 Streaming amortizado

- El mapa lógico ya está completo en RAM; **no se regenera topología**.
- Cada frame, `archi_stream` marca los chunks necesarios: dentro del radio de
  visión (`view_limit`), no ocultos tras el horizonte y dentro de un cono de
  ~78° + radio angular alrededor de la cámara (precarga también lo que queda
  justo fuera de pantalla).
- Los que faltan se construyen **como máximo 1 por frame** en el pool; si hay
  más de 6 ausentes (teletransporte, giro brusco o `--cam`) se permite una
  ráfaga de 8 para el primer frame. El desalojo es LRU entre los slots que no
  se necesitan en ese frame.
- Si un chunk necesario aún no está listo, `archi_render_surface` lo dibuja con
  una **malla temporal sin caché** (LOD 1) para no dejar huecos. En marcha
  normal esto casi no ocurre (6 construcciones temporales en toda una vuelta).

### 4.3 Horizon culling, frustum y niebla

- **Horizon culling** (3 operaciones por chunk, en `s64`):
  `dot(centro_chunk, cam) + bound_r*|cam| < R^2` ⇒ el chunk está detrás del
  horizonte del mar y se descarta sin tocar sus vértices.
- **Frustum culling**: `mw_render_sphere_visible(centro, bound_r, view_limit)`
  del propio motor (esfera contra planos del frustum y distancia máxima).
- **Radio de visión**: `min(horizonte real, 23 celdas)`. El horizonte real es
  `sqrt(2*R*alt + alt^2)` con `alt = |cam| - R`; el tope de 23 celdas acota el
  coste. `view_limit` se convierte en distancia de niebla: empieza al 56 % y es
  total al 97 %.
- **Niebla por vértice** en el terreno (el agua usa la misma función) para que
  el detalle LOD y los bordes de chunk se fundan con el cielo. El color de
  niebla cambia con el clima del jugador: glaciar (`MW_PAL_SKY(2)`) en nieve /
  tundra, calima dorada (`MW_PAL_RAMP(MW_SAND, 11)`) en desierto/sabana
  calurosa y el color de horizonte normal en el resto. Se aplica con
  `mw_render_set_fog_color()`, que respetan el rasterizador software y OpenGL.
  En cámara libre se usa la niebla espacial (`MW_FOG_SPACE`).

### 4.4 LOD geomipmapping sin grietas

- **LOD 0 (HD)**: chunk a distancia `<= 19 celdas` de la cámara → 17x17
  vértices, 512 triángulos, props y agua.
- **LOD 1**: el resto → se saltan los vértices impares (9x9 vértices, 128
  triángulos) y no se dibujan props.
- **Costura HD↔LOD**: si un borde de un chunk HD limita con un chunk que este
  frame se dibuja como LOD (o no se dibuja), sus vértices impares se sustituyen
  por `snap[e][k]`, el punto medio de los dos vértices pares vecinos (posición,
  luz y niebla interpoladas). El chunk LOD usa exactamente esos vértices pares,
  de modo que la arista coincide y no aparecen T-junctions. `draw_state[96]`
  registra el LOD efectivo de cada chunk antes de emitir geometría.
- **Aristas entre caras**: los vértices pares se calculan con las mismas
  coordenadas 3D y alturas (LUT), así que LOD-LOD y HD-HD coinciden; en
  HD-LOD se aplica la misma regla de `snap`.

### 4.5 Agua y espuma

- **Mar**: malla independiente y gruesa (bloques de 4x4 celdas = 5x5 vértices
  por chunk) sobre la esfera de radio `R`, solo en bloques con agua (se
  comprueban las 4 esquinas y el centro). Se emite con `MW_TEX_WATER`, UV en
  mosaico con desplazamiento por `tick`, y sombreado por profundidad: espuma
  animada (12/13 alternando con el tiempo) donde el fondo está a menos de
  0.75 u, 11 en somero y 10 en profundo. El z-buffer recorta el agua bajo la
  tierra; en SW se difiere y mezcla por dithering; en GL usa el shader de agua
  con mezcla alfa.
- **Ríos**: por cada celda con bit de río se emite una lámina de agua a la
  altura pre-tallado del vértice (menos 0.22 u), con la misma textura y UV
  animadas. Los tramos altos quedan encajados en su canal en V.
- El mar y los ríos se dibujan **después** del terreno opaco y antes de que
  termine el frame (orden gestionado por `mw_render_end` en SW y por
  `water_flush` en GL).

### 4.6 Vista orbital (LOD de planeta)

En cámara libre, si `|cam| - R > 24 u`, se entra en modo orbital: se dibuja el
globo completo muestreando el mapa lógico con 16x16 quads por cara (paso 4
celdas), con luz por pendiente, descarte de caras traseras/limbo
(`dot(dir, cam) < R`) y agua orbital en la esfera `R`. Se saltan los quads de
fondo marino profundo (los cubre el agua). No usa el pool de chunks, así que
siempre está completo y cuesta ~1.000–1.600 triángulos. Por debajo de 24 u de
altitud se vuelve al render de chunks normal.

---

## 5. Cámara 3D continua y física híbrida

- El jugador vive en `(face, u, v, alt)` (plano lógico 2D) pero la cámara
  guarda `yaw_fwd` (tangente horizontal 3D), `up` (normal radial) y `pitch`.
  Cada frame: `fwd = yaw_fwd*cos(pitch) + up*sin(pitch)` y
  `mw_camera_set_basis(cam, ojo, fwd, up)`.
- Al cruzar una arista solo se transforman `(u,v)` y `face` con la LUT; los
  vectores 3D no se tocan. Después `yaw_fwd` se reproyecta sobre el plano
  tangente de la nueva posición. No hay saltos de 90° ni gimbal lock.
- El movimiento de entrada (`WASD` relativo a la cámara) se proyecta sobre las
  tangentes de la cara actual; la escala métrica es el arco por celda
  (`cell_arc = R*(pi/2)/64 = 1.178 u`), constante gracias a la proyección
  equiangular. El desplazamiento en celdas se convierte en `(du,dv)` y, si sale
  de `[0,N)`, `archi_resolve_pos` aplica la LUT (varias aristas si hiciera
  falta).
- **Velocidades**: andar 4 u/s, correr 7, nadar 3.4, navegar 9, vadear 3/6.
- **Colisión de pendiente**: en tierra, si el terreno sube más de
  `1.6 * distancia` (≈58°) el paso se bloquea y se intenta deslizar en cada
  eje. Saltar (`Espacio`) permite superar resaltes. La gravedad y el salto usan
  las constantes del motor (`MW_GRAVITY`, `MW_JUMP_SPEED`).
- **Altura caminable**: interpolación bilineal de las alturas de vértice; si
  la celda es de río se usa la lámina de río; si queda bajo el mar se flota a
  nivel del mar (modo `NAVEGANDO`). El HUD y el modo (`A PIE`, `NAVEGANDO`,
  `VADEANDO RIO`, `SALTANDO`) salen de aquí.

---

## 6. Vegetación, fauna y clima

- **Vegetación determinista**: el tipo de prop se decidió al generar el mapa
  con `hash = (face*131+i+1)*73856093 ^ (j+3)*19349663 ^ seed` y umbral según
  el bioma (bosque 1/8, selva 1/8, pradera/sabana 1/32, playa 1/64, tundra
  1/16, roca/desierto/nieve 1/32…). Solo se dibujan billboards en chunks HD,
  ordenados de cerca a lejos, con tope de 110 por frame: árboles y pinos con
  `MW_TEX_TREE` (escala y sombra según hash), palmeras con el mismo árbol más
  claro y rocas con `MW_TEX_BOULDER`.
- **Fauna (pool estático de 12)**: peces (`MW_TEX_FISH`), aves (`MW_TEX_BIRD`,
  aleteo) y cuadrúpedos (`MW_TEX_CRITTER`). Cada animal tiene un ancla
  `(face,u,v)` y una órbita local; si se aleja más de 21 celdas del jugador (o
  cambia de cara) se recicla delante de su dirección de avance (cono ±55°) y
  el tipo se decide con el bioma de la celda destino: agua/río → pez, alta
  montaña/roca/nieve/tundra → ave, resto → critter. Los peces nunca se dibujan
  sobre tierra (si su órbita sale del agua vuelven al ancla).
- **Clima**: la temperatura y la humedad descritas en §3 dan los biomas; la
  niebla por clima se describe en §4.3. El ciclo día/noche global del motor
  (`daylight_level`) sigue activo.

---

## 7. Software vs hardware acelerado

El módulo no habla con ninguna API gráfica: emite triángulos y billboards por
el HAL de `mw_render` (`mw_render_tri`, `mw_render_billboard`). Las dos
versiones funcionales son el mismo ejemplo con distinto backend:

### 7.1 Versión software (`--renderer sw`)

- Rasterizador de referencia del motor: framebuffer indexado 8 bpp 320x200,
  z-buffer 1/z, recorte, texturas afines con mipmaps y LUT de sombreado
  (`mw_shade_lut`) + dithering Bayer para niebla y agua.
- Lo que aporta `mw_archi`: chunks ordenados **de cerca a lejos** (el
  z-buffer descarta antes los píxeles tapados), agua diferida y gruesa (solo
  bloques con agua), LOD geomipmapping, horizon culling y una malla temporal
  para huecos. El mapa lógico de 48 KB cabe en la caché de un CPU retro.
- Medido en headless (`--scene 6 --frames 60 --bench`): **~566 µs/frame**,
  **974 triángulos/frame** en el spawn, `defer_ovf=0`.

### 7.2 Versión hardware (`--renderer gl`, OpenGL 3.3)

- Backend GL 3.3 del motor: shaders, VBOs en streaming, corrección de
  perspectiva, mipmapping, z-buffer de hardware y shader de agua con mezcla
  alfa. El HUD 8 bpp se compone como overlay.
- `mw_archi` emite la misma geometría; el agua usa el shader de agua existente
  y la niebla por vértice respeta el color por clima vía
  `mw_render_set_fog_color` (uniform `uFogColor` en el shader de batch y en el
  de agua, y `g_fog_index` en software).
- En el spawn: **2.794 triángulos/frame** (más chunks HD y props visibles que
  en la captura SW de 12 frames), 60 FPS con vsync desactivado.
- Paridad SW/GL (`scripts/parity.ps1`, caso `islas6`): **mean 2.92 / bad
  0.00 %** con máscara de HUD, blur 4 y umbral 6.5 / 2.0 %. También se verificó
  a mano en costa (2.97 / 0.04 %), desierto (2.84 / 0.04 %) y selva
  (2.26 / 0.08 %).

```powershell
# Versión software (headless, captura reproducible)
.\build\mw3d_headless.exe --scene 6 --frames 24 --render-each --out build\islas_sw.ppm

# Versión hardware (OpenGL 3.3, ventana 960x600 -> captura PPM)
.\build\motor3d_archi.exe --scene 6 --renderer gl --fixedstep --mute --vsync 0 `
    --frames 24 --shot build\islas_gl.ppm

# Ambas con el mismo ejecutable y la misma escena
.\build\motor3d.exe --scene 6 --renderer sw
.\build\motor3d.exe --scene 6 --renderer gl
```

Opciones útiles añadidas a `motor3d*.exe` y a `mw3d_headless.exe`:

- `--cam x,y,z,yaw,pitch`: teletransporta la cámara en modo libre (sirve para
  la vista orbital, p. ej. `--cam 0,25,96,2048,-140`).
- `--archi face,u,v,yaw[,pitch]`: coloca al jugador en una celda de una cara
  (p. ej. `--archi 0,24,26,512,-50` para la vista de costa).
- `--archi` en el HUD/headless imprime además estadísticas de streaming
  (`archi: cara=... cruces=... pool=... cargas=...`).

### 7.3 Presupuesto de memoria (medido)

| Bloque | Bytes |
|---|---:|
| Mapa lógico `hgt[6*64*64] + att[6*64*64]` | 49.152 |
| Pool de chunks (16 slots) + chunk temporal + metadatos | ~59.000 |
| Jugador, fauna, estadísticas, resto de `mw_archi` | ~4.200 |
| **`sizeof(mw_archi)`** (medido por `--memreport`) | **112.396 (109,8 KB)** |
| Tabla de ruido 3D `g_nz` (estática del módulo) | 4.096 |
| LUT equiangular (en ROM) | 260 |
| LUT de adyacencia (en ROM) | 168 |
| Texturas nuevas de fauna (3 x 64x64, solo con `MW_ENABLE_EXTRA_TEX`) | 12.288 |

Cero `malloc`: todo vive en `mw_archi` (BSS estático de `mw_app`). El módulo se
activa por defecto en perfiles de memoria media/grande (`MW_ENABLE_SCENE_ARCHI
= !MW_PLATFORM_LOW_MEM`, igual que la escena 5): escritorio, N64, Dreamcast,
NDS, etc. En PS1/Saturn/MS-DOS (2 MB o menos) la escena se omite por defecto,
aunque `mw_archi.c` compila en esos perfiles.

---

## 8. Correspondencia con la especificación v2.1

| Punto de la especificación | Implementación |
|---|---|
| 6 islas = 6 caras del cubo con ejes `(W,U,V)` | Tabla §2.1 idéntica; `archi_dir_sph` |
| LUT maestra de adyacencia de 24 entradas | `k_adj[6][4]`, validada por `mw_archi_check_topology()` |
| `64x64` celdas por cara, 2 bytes/celda (48 KB) | `hgt`/`att` en `mw_archi`; altura `u8`, bioma 4 bits + río + prop 3 bits |
| Pool estático de 12–16 chunks activos | 16 slots (`MW_ARCHI_SLOTS`), LRU, sin `malloc` |
| Proyección equiangular con LUT 1D | `k_equi[65]` fix16 (260 B) |
| Ruido 3D en tabla envolvente de 4 KB + máscaras `&15` | `g_nz[4096]` + `archi_nz3` trilineal |
| Ridge noise, curva de plataforma, microdetalle | `archi_gen_height` |
| Ríos globales por descenso voraz con la LUT | `archi_carve_rivers` (cruza aristas y esquinas; desborda depresiones) |
| Biomas por latitud 3D + humedad (Whittaker) | `k_whittaker[8][8]` + sesgos por cara + altura/pendiente |
| Geometría 3D real por chunks, sin cuñas ni curvatura por frame | Pool de chunks esféricos; posiciones `s16` locales precalculadas |
| Generación amortizada (1 chunk/frame) | `archi_stream`: 1/frame; ráfaga de 8 solo si faltan > 6 |
| Horizon + backface culling | `archi_hidden_horizon` (`dot + r*|cam| < R^2`) + `mw_render_sphere_visible` |
| Normales/AO/luz horneados sin costuras | `archi_chunk_build` con alturas vecinas vía LUT |
| Texturizado por bioma y pendiente | `cell_tex[256]` por chunk + roca automática por pendiente |
| LOD 0 (`17x17`) y LOD 1 (`9x9`) con costura | `snap[4][8]` + `draw_state[]` + `archi_corner` |
| Agua independiente + espuma animada | Malla gruesa 4x4 celdas + shade animado en someros + shader GL |
| Cámara 3D continua y puente de control 3D→2D | `yaw_fwd`/`up` en espacio planetario; proyección sobre tangentes de la cara |
| Fauna/vegetación determinista con hash y pool | Props en `att` + hash; 12 animales reciclados delante del jugador |
| Cielo/niebla por latitud | Color de niebla por clima (glaciar / dorado / horizonte) |
| Render por software y por hardware | Mismo HAL: `--renderer sw` y `--renderer gl` (§7) |

**Decisiones y adaptaciones respecto al borrador**

- **Colores por vértice RGB555/888 → shade 0..15 + textura de bioma.** El HAL
  del motor y su rasterizador 8 bpp trabajan con un `shade` escalar y texturas
  de paleta; el ejemplo hornea sol + hemisferio + AO en ese `shade` y usa las
  texturas de arena/hierba/roca/nieve del motor. OpenGL multiplica la textura
  por el mismo `shade`, lo que mantiene la paridad SW/GL.
- **`s16` locales + traslación por chunk.** El HAL de `mw_render` recibe
  vértices de mundo en 16.16, así que el módulo guarda la malla en `s16`
  relativa al centro del chunk (mitad de ancho de banda en RAM) y suma el
  centro una vez por vértice al emitir. No se ha añadido un hook de VBO
  estático al backend GL; sería el siguiente paso para PS1/Dreamcast/N64.
- **Ríos que cruzan caras:** el descenso consulta celdas de la cara vecina con
  la LUT, por lo que un río puede nacer en una cara y desembocar en otra; el
  cauce se talla en ambas. Las alturas y biomas de arista son continuos porque
  todo sale del mismo ruido 3D.
- **Rasterizador software:** no se reescribe el rasterizador del motor
  (*Voxel Space* / span buffer / empaquetado de 32 bits son técnicas a nivel de
  rasterizador). El ejemplo usa el rasterizador 8 bpp existente (ya con LUT de
  sombreado, mipmaps, z-buffer y agua diferida) y aporta orden cercano→lejano
  de chunks, agua de baja resolución y recorte por horizonte.
- **Niebla por latitud:** se selecciona un color de paleta por clima (glaciar,
  dorado o de horizonte) en vez de interpolar RGB continuamente, porque la
  niebla del motor es un índice de paleta compartido por SW y GL.
- **Perfiles de 2 MB:** la escena no se habilita por defecto en PS1/Saturn/DOS;
  el módulo está escrito con `N`, `CHUNK` y `SLOTS` como macros y el mapa
  lógico bajaría a 12 KB con `N=32`, pero esa variante no se ha probado en esta
  entrega.

---

## 9. Notas por consola (cómo se mapea el ejemplo)

| Plataforma | Cómo aprovecha esta arquitectura |
|---|---|
| **PS1** | El plano lógico de 48 KB y la LUT de 24 entradas son ideales para la R3000A; los chunks `s16` por centro de chunk encajan con el GTE. El ejemplo compila pero la escena está desactivada por defecto (`MW_ENABLE_SCENE_ARCHI=0` en `LOW_MEM`); para activarla habría que reducir `N` a 32 (12 KB) y el pool a 12. |
| **Sega Saturn** | El mapa lógico y los ríos globales no dependen del render; los quads de terreno por celda encajan con VDP1 (un quad = un primitivo nativo). El módulo compila en perfil `LOW_MEM`. |
| **Nintendo 64** | Perfil `MID_MEM`: escena activa. El pool de 16 chunks y el mapa de 48 KB caben de sobra en 4 MB; el LOD 1 de 9x9 vértices y la caché de 4 KB de ruido reducen el trabajo de CPU/RSP. |
| **Dreamcast** | Perfil `MID_MEM`: escena activa; el backend GL de escritorio usa el mismo modelo de datos (triángulos + agua aparte) que un backend PowerVR con triangle strips y niebla por hardware. |
| **Software (DOS/fallback)** | `--renderer sw` en escritorio usa el mismo rasterizador 8 bpp que MS-DOS; la escena no se incluye en el build DOS por el límite de escenas del perfil `LOW_MEM`. |

---

## 10. API, pruebas y archivos

### 10.1 API principal (`mw_archi.h`)

```c
void mw_archi_init(mw_archi *a, u32 seed);
void mw_archi_player_update(mw_archi *a, const mw_input *in, fx dt,
                            mw_camera *cam);        /* camara 3D continua */
void mw_archi_update(mw_archi *a, const mw_camera *cam, fx dt);
void mw_archi_render(mw_archi *a, const mw_camera *cam, u32 tick);
u8   mw_archi_fog_color(const mw_archi *a, const mw_camera *cam);
void mw_archi_place(mw_archi *a, int face, fx u, fx v, s32 yaw, s32 pitch);

int  mw_archi_check_topology(void);   /* LUT vs esfera 3D */
int  mw_archi_check_seams(const mw_archi *a);  /* alturas/direcciones en aristas */
u32  mw_archi_state_bytes(void);      /* sizeof(mw_archi) */
/* + consultas para HUD/pruebas: face, altitud, bioma, cargas, cruces, rios... */
```

En `mw_app` la escena 6 se integra con `mw_app_archi()` y
`mw_app_archi_place(face, u, v, yaw, pitch)`.

### 10.2 Pruebas automáticas

```powershell
.\build\mw3d_headless.exe --architest
.\build\mw3d_headless.exe --archiflow
.\build\mw3d_headless.exe --archimap        # mapa ASCII de biomas/rios/spawn
mingw32-make test                           # incluye --architest y --archiflow
powershell -ExecutionPolicy Bypass -File scripts\parity.ps1   # incluye islas6
```

Salida de referencia (`--architest`):

```text
[architest] planeta cubo-esfera 6 islas (v2.1)
  init: 0 ms  estado=112396 B (109 KB)
  mapa: tierra=9117 mar=15459 rios=192  H=[23..189]
  biomas: playa=1044 desierto=262 selva=91 bosque=2369 roca=301 tundra=2159 nieve=827
  vuelta: frames=2079 cruces=4 cara=0 uv=(31.04,32.00) recorrido=300.5 u caras=0xf
  polo norte: alt=0.94 bioma=TUNDRA
[architest] OK (0 fallos)
```

Salida de referencia (`--archiflow`, escena 6 real con render software):

```text
[archiflow] escena 6: cubo-esfera, streaming y vuelta
  reposo: pool=10/16 necesarios=10 max=10 lod=4H/4L tris=974
  vuelta: frames=2079 cruces=4 caras=0xf recorrido=300.5 u tris=[344..1445]
  streaming: cargas=70 descargas=54 fuera=6 max_necesarios=11 podado=80/2/4
  orbital: orbit=1 tris=1068
  freecam superficie: orbit=0 tris=2261 cargas=1 descargas=1
  cumbre: cara=2 h=189  peor_necesarios=9  max_historico=14 slots=16
[archiflow] OK (escena 6: streaming + vuelta + orbital)
```

`--architest` comprueba: LUT contra la esfera, costuras de aristas/esquinas,
proporción tierra/mar, existencia de ríos, montañas y variedad de biomas,
presupuesto de estado <= 128 KB, determinismo con la misma semilla, una vuelta
completa al planeta (4 cruces, caras 0→1→2→3→0) y teleport a ambos polos.
`--archiflow` ejecuta la escena 6 real con render software: llenado del pool en
reposo, vuelta completa renderizando cada frame, vista orbital, freecam cerca
de la superficie y barrido de 8 rumbos desde la cumbre más alta comprobando
que nunca se necesitan más chunks que slots.

### 10.3 Capturas

| Imagen | Descripción |
|---|---|
| `docs/img/45_cubo_esfera_sw.png` | Vista inicial con el rasterizador software (320x200) |
| `docs/img/46_cubo_esfera_gl.png` | La misma vista con OpenGL 3.3 (960x600) |
| `docs/img/47_cubo_orbita_sw.png` | Vista orbital (globo desde el mapa lógico) en software |
| `docs/img/48_cubo_orbita_gl.png` | Vista orbital con OpenGL |
| `docs/img/49_cubo_costa_gl.png` | Navegando frente a una isla (agua, espuma, pez) |
| `docs/img/50_cubo_desierto_gl.png` | Cara Derecha: desierto y sabanas |
| `docs/img/51_cubo_selva_gl.png` | Cara Trasera: selva, árboles, aves y peces |
| `docs/img/52_cubo_nieve_gl.png` | Cara Superior: nieve y tundra |

Para regenerar las capturas GL se usó `build/motor3d_archi.exe` con
`--renderer gl --fixedstep --mute --vsync 0` y `--shot`; las SW con
`--renderer sw`. Los PPM se convirtieron con `tools/ppm2png.py`.

---

## 11. Limitaciones y siguientes pasos

1. **VBO estático por chunk en GL**: hoy la malla `s16` se expande a vértices de
   mundo en CPU; un hook de malla en `mw_render_backend` permitiría subir cada
   chunk una vez a VBO y dibujarlo con una matriz por chunk (el modelo de la
   especificación v2.1).
2. **Perfil 2 MB**: probar `N=32` (mapa de 12 KB), 12 slots y el render 100 %
   software del módulo en PS1/Saturn.
3. **Texturas de agua por CLUT animada** en lugar de solo desplazamiento de UV
   (PS1/Saturn) y espuma como anillo de vértices dedicado.
4. **Cámara libre con colisión** opcional y tercera persona.
5. **Ríos**: resuelto. La lámina de agua de cada vértice de río se suaviza con sus 4 vecinos (`archi_river_level`) y la altura caminable usa la misma lámina, así que las cascadas ya no muestran escalones. Los tramos empinados se dibujan con espuma más clara y animada (`archi_river_slope`).
6. **Mar somero en GL**: con el jugador sobre el mar, OpenGL deja ver el lecho en verde oliva, mientras que el software muestra el agua verde azulada. El lecho sumergido ya se oscurece con la profundidad, pero la diferencia persiste y su causa sigue sin aislar (no es z-fighting ni el orden de dibujo).
7. **Pesca/navegación jugable**: los peces son ambientales; se podría añadir
   interacción (pesca, brújula, balizas) sobre el mismo plano lógico.
