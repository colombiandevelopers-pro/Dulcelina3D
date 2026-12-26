# Formatos 3D y pipeline MDL3

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Este documento implementa el plan de `docs/modelos 3d soportados.txt`:

- **Runtime (MOTOR3D / PS1 / DOS):** solo carga `modelo.bin` (formato `MDL3`).
  No hay parseo de JSON, texto ni descompresión en tiempo de ejecución.
- **Herramienta de PC (`mw_conv.py`):** importa los formatos estándar
  recomendados y escribe el binario cuantizado.
- **Cero `malloc`:** el `.mdl` se lee una vez en `mw_arena` y se interpreta con
  casts.

```text
 glTF 2.0 (.gltf/.glb) ─┐
 Wavefront .obj ────────┤
 Quake 2 .md2 ──────────┼──> tools/mw_conv.py ──> assets/*.mdl
 Quake 3 .md3 ──────────┤        (PC, offline)      (binario MDL3)
 IQM .iqm ──────────────┘                                │
                                                         v
                                      mw_arena + mw_model_bind/mw_model_draw
```

## 1. Formatos de entrada

| Formato | Uso en MOTOR3D | Qué hace el conversor |
|---|---|---|
| **glTF 2.0** `.gltf` / `.glb` | Estándar principal: estáticos, jerarquías y animación esquelética. | Lee nodos, mallas, `POSITION`, `TEXCOORD_0`, `JOINTS_0`, `WEIGHTS_0`, `skins` y canales de animación; hornea frames. |
| **Wavefront OBJ** `.obj` | Props estáticos, piezas arquitectónicas, pruebas de malla. | Triangula caras, toma `v`/`vt`; ignora `mtl`, normales y grupos. |
| **Quake 2 MD2** `.md2` | Personajes con animación por vértices. | Lee todos los frames comprimidos, la tabla UV de la skin y convierte Z-arriba a Y-arriba. |
| **Quake 3 MD3** `.md3` | Personajes y props con superficies y frames. | Une superficies, lee frames, vértices int16/UV por superficie y convierte Z-arriba a Y-arriba. |
| **IQM** `.iqm` | Personajes con huesos rígidos y animación esquelética. | Lee huesos, poses, animaciones y pesos; aplica skinning y hornea frames. |

**No se soportan a propósito:** FBX (`.fbx`) y Collada (`.dae`). Requieren
SDKs/parsers enormes. En Blender se exporta a **glTF** o **IQM** y se convierte
con esta herramienta.

### Conversión de coordenadas

- OBJ, glTF y GLB ya usan **Y arriba**.
- MD2 y MD3 usan **Z arriba**; el conversor aplica `(x, y, z) -> (x, z, -y)`.
- La escala por defecto de MD2/MD3 es `0.0254` (1 unidad Quake ≈ 1 pulgada).
  Se puede cambiar con `--scale`.
- OBJ invierte V por defecto (origen abajo-izquierda). glTF no. IQM sí
  (convención OpenGL). Se puede forzar con `--flip-v` / `--no-flip-v`.

## 2. Binario MDL3

### 2.1 Correcciones respecto al documento original

El documento de modelos contenía tres errores de tamaño/fórmula que se han
corregido en la implementación (el formato sigue siendo el mismo concepto):

| Punto | Documento | Implementación |
|---|---|---|
| Magic | `0x4D444C33` (“MDL3” en little-endian) | `0x334C444D`, que en disco **sí** es `4D 44 4C 33` (`"MDL3"`). Se acepta el valor antiguo al leer. |
| Cabecera | 48 bytes | **56 bytes** (sus campos reales suman 56). |
| Triángulo | 16 bytes | **20 bytes**: 3 índices + flags + 3 UV U + 3 UV V, todos los UV `int16`. |
| Escala | `pos_fx = vert.x * scale >> 16` | `local_fx = vert.x * scale`, con `scale` ya expresado como paso en 16.16 por unidad cuantizada (relativo al pivote). |
| UV | 12.4 (1/16 texel) | Igual: `valor 16 = 1 texel`. |

El porqué de 20 bytes: el documento quería UV **por triángulo** (para costuras
sin duplicar vértices animados) y además `flags`; 3 índices (6) + flags/pad (2)
+ U (6) + V (6) = 20.

### 2.2 Layout

Todos los offsets son múltiplos de 4 y se miden desde el inicio del archivo.

| Offset | Bloque | Tamaño |
|---:|---|---:|
| 0 | `mw_mdl_header` | 56 |
| `off_tris` | `mw_mdl_tri[num_tris]` | 20 × triángulos |
| `off_frames` | `mw_mdl_frame[num_frames]` | 16 × frames |
| `off_verts` | `mw_mdl_vert[num_frames × num_verts]` | 8 × vértices |

### 2.3 Cabecera (56 bytes)

```c
typedef struct {
    u32 magic;          /* 0x334C444D = "MDL3" */
    u16 version;        /* 1 */
    u16 flags;          /* KEYFRAMES / BONES / COLORKEY */

    u16 num_verts;      /* vértices por frame */
    u16 num_tris;
    u16 num_frames;     /* >= 1 */
    u16 num_bones;

    u8  tex_id;         /* índice de textura del motor */
    u8  pad0[3];

    s32 scale[3];       /* paso 16.16 por eje: pos_fx = q * scale */
    s32 origin[3];      /* centro/pivote 16.16 */

    u32 off_tris;
    u32 off_frames;
    u32 off_verts;
} mw_mdl_header;
```

### 2.4 Triángulo (20 bytes)

```c
typedef struct {
    u16 v[3];           /* índices 0..num_verts-1 */
    u8  flags;          /* 1 doble cara, 2 sin niebla, 4 textura por tri */
    u8  pad;            /* si flags & 4: índice de textura */
    s16 u[3];           /* U en 1/16 texel */
    s16 v_tex[3];       /* V en 1/16 texel */
} mw_mdl_tri;
```

El flag `4` (`MW_MDL_TRI_TEX`) permite **multi-material sin cambiar el tamaño**
del triángulo: `pad` guarda el índice de textura de ese triángulo. Si no está
puesto, se usa `header.tex_id`. Así un MD3 con varias superficies/texturas se
dibuja con un solo bloque `MDL3` y `mw_model_draw` elige la textura por
triángulo.

### 2.5 Frame y vértice

```c
typedef struct {
    s16 bmin[3];        /* AABB del frame en unidades cuantizadas */
    s16 bmax[3];
    u32 first_vert;     /* índice en el array global de vértices */
} mw_mdl_frame;         /* 16 bytes */

typedef struct {
    s16 x, y, z;        /* posición cuantizada */
    u8  light;          /* iluminación horneada 0..15 */
    u8  bone_id;        /* hueso rígido (armas/partes) */
} mw_mdl_vert;          /* 8 bytes */
```

La posición local (relativa al pivote) y la de mundo se reconstruyen así:

```c
local_fx = (int32_t)vert[eje] * header.scale[eje];
world_fx = pose.pos[eje] + (R * local)[eje];
```

`header.origin` guarda el pivote/centro en el espacio original del modelo (útil
para herramientas y para reconstruir la posición absoluta). El conversor centra
el modelo en su AABB o usa `--pivot`, elige para cada eje el menor paso que
mantiene `|vert| <= 32767` y deja los vértices relativos a ese pivote. Así se
aprovecha todo el rango de `int16` y se conserva la precisión sub-milésima.

### 2.6 Animación

`num_frames = 1` es un modelo estático. Para animación por vértices (MD2, MD3 o
glTF/IQM horneados) cada frame tiene `num_verts` vértices consecutivos y
`first_vert = frame * num_verts`. Los huesos no se evalúan en runtime: el
conversor ya hornea la pose de cada frame y rellena `bone_id` con el hueso
dominante para futuros accesorios rígidos.

### 2.7 Texturas externas `MWTX`

`tools/mw_texgen.py` convierte PCX/JPG/PNG/BMP a un binario indexado:

```text
offset 0  : "MWTX"
offset 4  : u16 version (1)
offset 6  : u16 flags (bit 0 = masked)
offset 8  : u16 width   (potencia de 2, 8..256)
offset 10 : u16 height  (potencia de 2, 8..256)
offset 12 : u32 data_size (width * height)
offset 16 : u8  pixels[data_size]  (índices de la paleta del motor)
```

La imagen se reduce con box filter (PCX) o System.Drawing (JPG/PNG) y se
cuantiza a la paleta fija de 256 colores. El runtime lo carga en una ranura
`MW_TEX_*` con `mw_texture_load_mwtex()`; el software lo muestrea como 8bpp y
OpenGL lo sube a RGBA con la misma paleta (mismo aspecto en ambos backends).
La escena 3 usa:

| Ranura | Archivo |
|---:|---|
| 12 | `assets/models/trooper/trooper.mwtex` |
| 13 | `assets/models/br_ambulance/br_flashers.mwtex` |
| 14 | `assets/models/br_ambulance/br_ambutires.mwtex` |
| 15 | `assets/models/br_ambulance/br_ambulance2.mwtex` |
| 16 | `assets/models/br_ambulance/br_ambulance1.mwtex` |
| 17 | `assets/models/br_ambulance/br_ambuwindows.mwtex` |

`--size 128` es el tamaño recomendado: los UV del conversor se escalan con
`--tex-size 128`. Los assets de `demo.mdl` siguen usando la textura procedural
11.

## 3. Uso de `mw_conv.py`

```powershell
# glTF / GLB
python tools/mw_conv.py assets/models/robot.glb -o assets/models/robot.mdl --tex 11

# glTF con una animación concreta, muestreada a 15 fps
python tools/mw_conv.py personaje.gltf -o personaje.mdl --anim Walk --fps 15

# Estático (sin animación)
python tools/mw_conv.py personaje.glb -o personaje.mdl --no-anim

# OBJ
python tools/mw_conv.py props/silla.obj -o assets/models/silla.mdl --tex 11

# MD2 / MD3 (escala Quake -> mundo)
python tools/mw_conv.py enemigo.md2 -o enemigo.mdl --tex 12 --tex-size 128 --scale 0.0254
python tools/mw_conv.py arma.md3 -o arma.mdl --tex 16 --tex-size 128 --scale 0.0254 \
    --tex-map assets/models/arma/textures.json

# Textura externa
python tools/mw_texgen.py assets/models/mi_textura.jpg -o mi_textura.mwtex --size 128

# IQM
python tools/mw_conv.py npc.iqm -o npc.mdl --tex 11 --anim Idle
```

Opciones principales:

| Opción | Descripción |
|---|---|
| `-o`, `--output` | salida `.mdl` (por defecto, misma ruta con extensión `.mdl`). |
| `--format` | fuerza `obj`, `gltf`, `glb`, `md2`, `md3` o `iqm`. |
| `--tex N` | índice de textura del motor (0..255). Por defecto 11 (`MW_TEX_MODEL`). |
| `--tex-map JSON` | mapa `{"nombre_sin_extension": indice}` para MD3 multi-material. |
| `--tex-size N` | tamaño de textura para UV normalizadas (defecto 64). |
| `--scale S` | unidades de entrada -> unidades de mundo. |
| `--pivot x,y,z` | pivote en unidades de entrada (si no, centro del AABB). |
| `--keep-origin` | no recentrar; conserva el origen del archivo. |
| `--light 0..15` | iluminación horneada por vértice (defecto 15). |
| `--fps N` | muestreo de animaciones glTF (defecto 15). |
| `--max-frames N` | límite de frames (0 = todos). |
| `--anim NAME` | animación glTF/IQM por nombre; `all` para todas. |
| `--no-anim` | exporta solo la pose estática/bind. |
| `--flip-v` / `--no-flip-v` | control explícito de la coordenada V. |

El conversor imprime un resumen con frames, vértices, triángulos, tamaño y la
escala/origen usados.

## 4. Runtime

`src/render/mw_model.h` y `mw_model.c` implementan la carga y el dibujo:

```c
#include "mw_model.h"

static u8 model_mem[96 * 1024];
static mw_arena model_arena;
static mw_model_asset model;

mw_arena_init(&model_arena, model_mem, sizeof(model_mem));
if (!mw_model_load_file(&model, &model_arena, "assets/models/demo.mdl"))
    /* sin modelo: la escena sigue funcionando */;

mw_model_pose pose;
pose.pos = mw_vec3_make(FX(0), FX(0), FX(0));
pose.yaw = 512;
pose.pitch = 0;
pose.roll = 0;
pose.scale = FX_ONE;

/* frame, pose, shade global, fog, textura (-1 = la de la cabecera) */
mw_model_draw(&model, 0, &pose, 15, 0, -1);
```

- `mw_model_bind()` valida magic, versión, conteos, alineación y que todos los
  bloques quepan en el archivo antes de exponer los punteros.
- `mw_model_load_file()` hace una sola lectura dentro de `mw_arena`.
- `mw_model_bounds()` devuelve el AABB del frame relativo al pivote, para
  colocar el modelo sobre el suelo o hacer culling.
- El rasterizador recibe triángulos normales de `mw_render_tri`; no hay un
  pipeline especial ni se duplica la geometría.

### 4.1 Modelos del mundo vivo

`tools/gen_world_models.py` genera mallas OBJ low-poly (`house`, `car`,
`plane`, `boat`) en `assets/models/world/` y las convierte a MDL3 con texturas
procedurales del motor (pared, modelo, nieve y pared B). El mundo vivo usa
esos MDL3 más `trooper.mdl` (peatones) y `br_ambulance.mdl` (furgonetas). La
geometría de carreteras, mar, volcán y partículas es procedural, no MDL3.

Convención de orientación en runtime:

- `mw_model_pose.yaw = 0` hace mirar el modelo hacia **+Z** local. Coches,
  barcos (proa), avión (morro) y casas siguen esa convención.
- Los modelos de Quake (`trooper.mdl` de MD2 y `br_ambulance.mdl` de MD3)
  miran hacia **+X** local; `planet_model_draw()` los soporta con
  `front_x = 1` y `mw_living.c` les resta 90° (`L_YAW_FRONT_X`) al `yaw` de
  avance.
- La escala de la pose se aplica después de `q * step` (`mw_model.c`); los
  pasos de cabecera en 16.16 son enteros muy pequeños (1, 2, 5...) y no deben
  premultiplicarse con `fx_mul`.

## 5. Demo y pruebas
La escena **3** (`Tab` hasta “MODELOS 3D (MDL3)”) es una **galería**: carga
`demo.mdl`, `trooper.mdl` y `br_ambulance.mdl` en una arena compartida, los
coloca sobre una rejilla, los hace girar/animer y muestra nombres, triángulos y
texturas en el HUD. El ejecutable dedicado `motor3d_modelos.exe` arranca
directamente en esta escena con OpenGL.

```powershell
# Regenerar todos los modelos y texturas (demo + trooper + ambulancia)
mingw32-make models

# Pruebas del runtime (modelo sintético de 2 frames, bind y rechazo de datos)
build/mw3d_headless.exe --modeltest

# Pruebas del conversor con OBJ/glTF/GLB/MD2/MD3/IQM sintéticos
python tools/test_mw_conv.py
# o
mingw32-make convtest

# Captura de la galería (software)
build/mw3d_headless.exe --scene 3 --out build/shots/15_modelo.ppm

# Captura de la galería con el backend OpenGL
build/motor3d_modelos.exe --shot build/shots/galeria_gl.ppm --frames 60

# Ver un MDL3 arbitrario en la escena de modelos
build/mw3d_headless.exe --scene 3 --model assets/models/mi_modelo.mdl \
    --out build/mi_modelo.ppm
```

En MS-DOS, `mingw32-make -f Makefile.dos` copia `demo.mdl` como
`build/dos/DEMO.MDL`; `MW3D.EXE` lo busca en el directorio actual. La galería
de escritorio y las texturas `.mwtex` no se cargan en DOS. Para cargar otro
archivo: `MW3D.EXE -scene 3 -model OTRO.MDL`.

## 6. Límites actuales

- El runtime soporta **varias texturas por triángulo** (flag 4 + `pad`), pero
  no conserva materiales/normales: la iluminación es horneada por vértice.
- Las texturas `.mwtex` se cuantizan a la paleta fija del motor (estilo PS1);
  no hay texturas a color completo en el rasterizador software. OpenGL usa la
  misma paleta para mantener la coherencia visual.
- MD3: se aceptan offsets relativos/absolutos y vértices escalados x16/x32/x64.
  El factor se infiere de las cotas de frame; si un exportador escribe cotas
  incoherentes, puede ser necesario reescalar el archivo.
- glTF: se soportan `LINEAR`, `STEP` y `CUBICSPLINE` (se usa el valor de cada
  key, sin tangentes). Morphtargets y materiales no se importan. Se recorren
  todos los nodos con malla del archivo (no se selecciona una escena concreta).
- IQM: se hornean animaciones a frames; no se conserva el esqueleto en runtime.
- El formato usa `u16` para vértices por frame, triángulos y frames
  (máx. 65535 cada uno). El presupuesto típico de un personaje PS1
  (300 vértices × 20 frames + 450 triángulos) ocupa ~58 KB (cabecera 56 B,
  frames 320 B, triángulos 9.000 B y vértices 48.000 B).
