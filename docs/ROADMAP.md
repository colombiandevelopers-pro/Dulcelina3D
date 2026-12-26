# MOTOR3D — Hoja de ruta hacia un motor tipo Daggerfall

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

> Objetivo: convertir la base actual en un **motor de mundo abierto 3D para
> hardware de 32 bits y 8 bpp**, capaz de cargar terrenos inmensos por
> *streaming*, funcionar en DOS y consolas retro, y servir a varios géneros
> mediante módulos de juego intercambiables.
>
> Referencia funcional: **Daggerfall**. Referencia técnica: presupuesto de
> **DOS (486/Pentium, 8–16 MB)** y **PS1 (2 MB de RAM principal)**.
>
> No es un clon de Daggerfall: es una base para juegos de mundo abierto con
> estética y limitaciones retro.

---

## 1. Principios de diseño

1. **Motor ≠ juego.** El motor ofrece render, mundo, streaming, entidades,
   física, audio, UI, scripting y guardado. Las reglas RPG, el combate, la
   magia o las misiones viven en un módulo de juego.
2. **Datos > código.** Armas, NPCs, misiones, diálogos, mapas y habitaciones
   deben definirse en archivos, no recompilando C.
3. **Mundo no residente.** Solo se mantiene en RAM una ventana alrededor del
   jugador; el resto se genera o carga bajo demanda.
4. **Presupuesto fijo.** Cada sistema tiene un límite de memoria y de tiempo de
   frame. Sin `malloc` en runtime y sin crecimiento impredecible.
5. **Determinismo.** Misma semilla + mismas acciones = mismo mundo. Necesario
   para pruebas, guardado y ports.
6. **8 bpp y punto fijo primero.** El renderer software es la referencia; los
   backends de consola deben poder reutilizar la misma lógica.
7. **Contenido authorable.** Sin editor y pipeline de assets no hay mundo
   grande posible.
8. **Ports por HAL.** Win32, DOS, PS1, Saturn, N64 o Dreamcast no deben meter
   código de plataforma en `world/` ni en `game/`.

---

## 2. Presupuestos objetivo

### 2.1 Plataformas

| Nivel | Referencia | RAM | Pantalla | Objetivo |
|---|---|---|---|---|
| DOS bajo | 486DX2/66 – Pentium 100 | 8–16 MB | VGA 320×200 8bpp | 15–20 FPS |
| DOS recomendado | Pentium 133–233 | 16–32 MB | VGA 320×200 8bpp | 25–30 FPS |
| PS1 | R3000A 33 MHz | 2 MB + 1 MB VRAM | 320×240 8bpp/15bpp | 20–30 FPS |
| Saturn | 2× SH-2 | 2 MB + VRAM | 320×224 | 20 FPS |
| N64 | R4300i | 4 MB + RSP/RDP | 320×240 | 20–30 FPS |
| Windows | PC actual | — | 320×200 escalado | 60 FPS y herramienta de desarrollo |

### 2.2 Frame

Presupuesto para 20 FPS (50 ms):

| Sistema | Presupuesto |
|---|---|
| Render (transformar, recortar, rasterizar) | 32–35 ms |
| Simulación y física | 5 ms |
| Streaming/generación de chunks | 4 ms |
| Audio | 2 ms |
| UI/HUD | 1–2 ms |
| Margen | 6–8 ms |

Para 30 FPS (33 ms) se reduce distancia de dibujado, número de props y
resolución interna; el juego debe seguir siendo jugable, no solo “más bonito”.

### 2.3 Memoria

Objetivo de RAM residente:

| Bloque | DOS | PS1 |
|---|---:|---:|
| Código + stack + estado | 512 KB | 384 KB |
| Framebuffer + z-buffer | 192 KB | 128 KB |
| Texturas/sprites | 256–512 KB | VRAM |
| Caché de terreno | 512 KB–1 MB | 384–512 KB |
| Entidades y objetos | 256–512 KB | 192–256 KB |
| Audio | 128–256 KB | 64–128 KB |
| UI, fuentes, mapas | 32–64 KB | 32–64 KB |
| Margen | 25 % | 25 % |

La suma debe caber con holgura en 8 MB (DOS) y en 2 MB (PS1). El motor debe
poder reportar el pico de memoria en cualquier momento.

---

## 3. Estado actual y brecha principal

### 3.1 Lo que ya sirve

- Rasterizador software 8bpp con z-buffer, niebla, recorte y regiones.
- Punto fijo 16.16 determinista y memoria estática.
- Terreno por celdas, sectores/portales y quadtree esférico.
- **Streaming de terreno procedural** (`mw_stream`): coordenadas globales s64,
  rebase de origen, caché LRU de chunks, generación incremental, LOD, entidades
  persistentes y guardado con CRC.
- **Vertical slice RPG** (`mw_rpg`): stats, botín, diálogo, enemigos, combate y
  guardado del estado como bloque extra.
- **Poblados e interiores**: pueblo determinista, casas MDL3, 6 vecinos con
  rutina diaria, puertas y una posada interior por portales.
- **Mazmorra de dos plantas**: salas, pasillos, portales, escalera, jefe,
  trampas, llaves, puerta cerrada y estado persistente en el bloque extra.
- **Misión y diario** (`mw_quest`): cadena anciano → jefe → recompensa, con
  diario modal (`J`) y serialización portable.
- **UI con ratón y audio procedural**: botones en diálogo/inventario/diario,
  cierre de mapa con clic, SFX y música mezclados en Win32, altavoz de PC en
  DOS.
- Billboards, HUD, entrada abstracta y física básica.
- Origen flotante en el sistema planetario.
- HAL multiplataforma Win32/DOS/headless.
- Pruebas automáticas y capturas reproducibles.

### 3.2 La brecha más importante: coordenadas

`fx` es un entero de 32 bits con 16 bits fraccionarios:

```text
rango ≈ ±32768 unidades
```

Si 1 unidad ≈ 1 metro, el mundo continuo se limita a unos **±32 km**. Para
terrenos inmensos eso no basta.

Solución recomendada (implementada en `mw_stream` como `mw_worldpos` + rebase
por chunk, con ruido global de 64 bits):

```c
typedef struct {
    int32_t tile_x, tile_y, tile_z;  /* coordenadas globales de tile */
    fx local_x, local_y, local_z;    /* posición dentro del tile       */
} mw_worldpos;
```

- El tile puede medir 256 o 512 unidades.
- El render y la física trabajan en coordenadas locales pequeñas.
- Al alejarse del origen se rebasea (`floating origin`), reutilizando la idea
  que ya funciona en `mw_system`.
- El guardado usa `tile + local`, no un `fx` gigante.
- Se evitan operaciones de 64 bits en los bucles calientes.

### 3.3 Otras brechas

| Área | Estado actual | Falta |
|---|---|---|
| Mundo | 9 chunks fijos (isla) + `mw_stream` procedural | Regiones, carga asíncrona desde pack |
| Interiores | Portales y sectores + posada/casa + mazmorra de dos plantas | PVS y puertas animadas |
| Assets | Texturas procedurales + MDL3/MWTX + pack MWPK con RLE | LZSS, sprites, fuentes y sonidos desde pack |
| Personajes | Billboards simples + 6 vecinos con rutina | Sprites direccionales, animación |
| Gameplay | Vertical slice RPG + misión encadenada | Inventario completo, facciones, crimen |
| Datos | Código C | Formato de datos, scripts, misiones externas |
| Guardado | `MW3D.SAV` v3 con CRC y bloque extra | Partida completa, formato portable entre plataformas |
| UI | HUD, automapa, botones, diario modal | Menús completos y mapa interactivo |
| Audio | SFX + música mezclados en Win32; bips PC speaker en DOS | Sound Blaster/AdLib y música en DOS/consolas |
| Herramientas | Scripts de captura | Editor, compilador de mapas, pipeline |
| Ports | Win32/DOS | PS1, Saturn, N64, Dreamcast |

---

## 4. Arquitectura objetivo

```text
src/
├── core/          # fx, math, arena, noise, random, profile
├── render/        # rasterizador, paleta, texturas, sprites, cielo
├── world/         # worldpos, regiones, chunks, terreno, colisión
├── stream/        # caché LRU, prefetch, deltas persistentes
├── entity/        # pool, componentes, spatial hash, triggers
├── physics/       # controlador, colisión, gravedad, agua
├── audio/         # mixer, tracker/SFX, HAL
├── ui/            # fuentes, menús, ratón, inventario
├── script/        # VM de bytecode y eventos
├── save/          # serialización versionada
├── engine/        # bucle, recursos, configuración, juego
└── platform/
    ├── win32/
    ├── dos/
    ├── ps1/
    └── headless/

games/
├── daggerfall_like/   # reglas RPG, stats, magia, quests
├── island_demo/
├── portal_demo/
└── planet_demo/
```

Las demos actuales (`isla`, `portales`, `planetas`) deben salir del núcleo y
pasar a `games/`. `mw_app.c` debe quedar como una capa fina de arranque y
selección de módulo.

### 4.1 Jerarquía de mundo

Propuesta:

- **Cell**: unidad de colisión y altura (1 unidad).
- **Chunk**: 64×64 celdas.
- **Region**: 32×32 chunks (≈ 2×2 km).
- **Tile global**: 256–512 unidades para `mw_worldpos`.
- **Mundo**: cualquier cantidad de tiles.

Un `terrain_provider` decide de dónde sale cada chunk:

- heightmap precalculado,
- generación procedural determinista,
- datos de mapa importados,
- o una mezcla (base procedural + deltas guardados).

El motor no debe saber si el mundo es una isla, un planeta o un continente.

---

## 5. Roadmap por fases

Las duraciones son orientativas para una persona, sin contar producción de
arte, música y contenido. El orden importa más que las fechas.

### M0 — Separar motor y juego (1 semana)

**Objetivo:** dejar de tener una demo hardcodeada y preparar el presupuesto.

Entregables:

- Interfaz `mw_game` (init, update, render, save, config).
- Mover isla, portales y planetas a `games/`.
- `mw_profile` y contador de memoria por subsistema.
- RNG determinista separado del ruido.
- Replay de entrada para pruebas.

Criterio de aceptación:

- Las demos existentes (isla, portales, planetas y modelos) siguen funcionando.
- `mw_app.c` no contiene reglas de ningún género.
- Win32, DOS y headless compilan con el mismo módulo.

### M1 — Pipeline de recursos (2–3 semanas)

**Estado actual:** base del pipeline implementada: formato `MWPK` con índice,
tipos, alineación a 4 bytes y RLE simple; lector `mw_pack` validado; herramienta
`tools/mw_pack.py` para empaquetar y listar; carga de modelos desde el pack con
prioridad sobre el sistema de archivos y flag `--pack` en escritorio/headless.
Faltan LZSS, cargadores de texturas/sprites/fuentes/sonidos desde pack,
manifiesto/verificador de presupuesto y el pipeline PNG→textura.

**Objetivo:** que el contenido venga de archivos, no del código.

Entregables:

- Formato de pack `MWPK`: índice, tipos, alineación y compresión simple
  (RLE/LZSS).
- Carga de texturas 8bpp, sprites, fuentes y sonidos.
- Manifiesto de assets y verificador de presupuesto.
- Herramientas:
  - `tools/png2tex.py` (PNG → 8bpp + paleta),
  - `tools/pack.py` (empaquetado),
  - `tools/font2bin.py`.
- Fallback procedural para las demos actuales.

Criterio de aceptación:

- Las texturas de la isla y los planetas se cargan desde un pack.
- El ejecutable no contiene la fuente ni las texturas embebidas.
- El juego arranca en DOS y en Windows con el mismo pack.

### M2 — HAL completo de plataforma (2 semanas)

**Estado actual:** Win32 tiene teclado, ratón en la UI, SFX y música mezclados
con `waveOut` y guardado en disco. DOS usa altavoz de PC para los efectos
(`PIT canal 2`); faltan Sound Blaster/AdLib, ratón `INT 33h` y el formato de
guardado común entre plataformas.

**Objetivo:** que el motor no dependa de una plataforma concreta.

Entregables:

- HAL de archivos, reloj, input, ratón, audio y guardado.
- DOS: Sound Blaster/AdLib, ratón `INT 33h`, Modo X opcional.
- Windows: audio simple y guardado en disco.
- Interfaz `mw_save` con formato versionado.

Criterio de aceptación:

- La misma partida se guarda y carga en Win32 y DOS.
- Un sonido de prueba suena en DOSBox y Windows.
- El ratón funciona en los menús.

### M3 — Mundo inmenso y streaming (3–4 semanas)

**Estado actual:** base implementada en `mw_stream`: coordenadas globales s64
con rebase, caché LRU fija, generación incremental con prefetch, LOD con
faldones, persistencia de visitas/balizas/objetos/NPCs, viaje rápido, guardado
v2 con CRC y automapa. Quedan carga asíncrona desde disco, regiones y más
contenido/NPCs. Ver [`STREAMING.md`](STREAMING.md).

**Objetivo:** resolver el problema central: terreno enorme sin cargarlo entero.

Entregables:

- `mw_worldpos` con tile global + local.
- Sistema de regiones, chunks y celdas.
- `terrain_provider` genérico.
- Caché LRU de chunks con presupuesto de memoria.
- Prefetch en anillo alrededor de la cámara.
- Generación incremental con límite por frame.
- Persistencia de deltas: altura modificada, objetos, puertas, estado.
- LOD de terreno, faldones/skirts y malla de horizonte.
- Rebase de origen generalizado.
- Colisión por muestreo de altura y grid.

Criterio de aceptación:

- Recorrer 10 000 unidades sin fugas y con memoria estable.
- No hay costuras visibles entre chunks.
- El jugador puede cruzar una frontera de región y volver: el estado persiste.
- Guardar/cargar conserva deltas y posición global.
- En DOS, el streaming no consume más de 4 ms/frame.

### M4 — Ciudades, interiores y mazmorras (3–4 semanas)

**Estado actual:** poblado determinista con casas MDL3, colisión, 6 vecinos con
rutina diaria y una posada interior; mazmorra modular de dos plantas con
pasillos, portales, escalera, cofres, enemigos, trampas de pinchos, puerta con
llave y jefe persistentes. Faltan puertas animadas, pathfinding de NPCs y
ciudades grandes. Ver [`ASENTAMIENTOS.md`](ASENTAMIENTOS.md) y
[`MAZMORRAS.md`](MAZMORRAS.md).

**Objetivo:** que el mundo no sea solo terreno.

Entregables:

- Formato de prefabs/bloques reutilizables.
- Puertas, portales y transiciones exterior/interior.
- Oclusión y PVS para interiores y ciudades.
- Generador de mazmorras por bloques.
- Automapa.
- Colocación de ciudades y puntos de interés en el terreno.

Criterio de aceptación:

- Entrar y salir de una ciudad sin recargar toda la escena.
- Una mazmorra de 20 salas funciona a 20 FPS en DOS.
- Las puertas y el estado de los objetos se guardan.

### M5 — Render de escala y atmósfera (2–3 semanas)

**Objetivo:** que el mundo grande se vea bien y quepa en el presupuesto.

Entregables:

- Iluminación por vértice/lightmap de baja resolución.
- Ciclo día/noche y clima sencillo.
- Agua animada y espuma barata.
- Sprites direccionales para personajes y objetos.
- LOD de objetos y props.
- Paginación de texturas y mipmaps simples.
- Cielo, nubes y horizonte lejano.
- Culling: frustum, portales, PVS/occluders y distancia de niebla.

Criterio de aceptación:

- Ciudad con 100 edificios y 20 NPCs a 20 FPS en DOS.
- Mazmorra con antorchas a 20 FPS.
- El horizonte no muestra el borde del mundo.

### M6 — Entidades, física y controlador genérico (2–3 semanas)

**Objetivo:** que el motor sirva a más de un género.

Entregables:

- Pool de entidades con componentes: transform, render, collider, controller,
  inventory, stats, AI, script.
- Spatial hash para colisiones y consultas.
- Colisión cápsula/AABB contra terreno y geometría estática.
- Controlador de caminar, correr, saltar, nadar y volar.
- Triggers y volúmenes.
- Sistema de eventos genérico.

Criterio de aceptación:

- Un ejemplo FPS y un ejemplo de aventura usan el mismo motor.
- El módulo RPG no es obligatorio para compilar.
- Se puede añadir una entidad sin tocar el renderer.

### M7 — Datos, scripting y UI (3–4 semanas)

**Estado actual:** hay botones con ratón en diálogo/inventario y automapa con
clic; faltan menús completos, diario, localización y la VM de scripting.

**Objetivo:** crear contenido sin recompilar.

Entregables:

- VM de bytecode pequeña y determinista.
- Eventos: `on_enter`, `on_use`, `on_tick`, `on_dialogue`.
- Formato de datos para NPCs, objetos, diálogos, misiones y facciones.
- UI con ratón: menús, inventario, mapa, diario, diálogo.
- Fuentes y localización.
- Validadores de datos.

Criterio de aceptación:

- Una misión completa y un NPC se crean solo con datos.
- El juego detecta datos inválidos sin romperse.
- La UI funciona a 320×200 con teclado y ratón.

### M8 — NPCs, navegación e IA (3–4 semanas)

**Objetivo:** que el mundo esté vivo.

Entregables:

- Rutinas diarias y horarios.
- Navegación en interiores y ciudades.
- Pathfinding por grid/portal graph.
- Percepción, combate y huida.
- LOD de multitudes: lógica completa cerca, simplificada lejos.
- Persistencia de estado de NPCs.

Criterio de aceptación:

- 50 NPCs en un pueblo a 20 FPS.
- Un NPC cambia de rutina y se le puede seguir.
- Al salir y volver, el NPC conserva estado.

### M9 — Capa RPG tipo Daggerfall (4–6 semanas)

**Estado actual:** vertical slice básica en `mw_rpg`: stats, botín, diálogo,
enemigos, combate y persistencia. Faltan inventario/equipo completo, quests,
facciones, magia y crimen. Ver [`RPG.md`](RPG.md).

**Objetivo:** construir el “juego” encima del motor, no dentro del motor.

Entregables:

- Atributos, habilidades y niveles.
- Inventario, equipo, peso, dinero y tiendas.
- Combate cuerpo a cuerpo y a distancia.
- Magia, hechizos y encantamientos.
- Facciones, reputación y diálogo.
- Misiones, rumores y consecuencias.
- Crimen, guardias y justicia.
- Viaje rápido, caballos y barcos.
- Enfermedades, vampiros y hombres lobo (opcional).

Criterio de aceptación:

- Bucle jugable: pueblo → misión → mazmorra → recompensa → guardar.
- El motor sigue compilando sin esta capa.

### M10 — Ports y optimización (continuo)

**Objetivo:** que el mismo juego corra en DOS y consolas.

Entregables:

- Backend PS1 con ordering table, sin z-buffer y con CD streaming.
- Backend Saturn, N64 o Dreamcast según prioridad.
- Modo X y page flipping en DOS.
- Rutinas calientes en ensamblador si hacen falta.
- Streaming desde CD y memory cards en consolas.
- Perfiles de memoria por plataforma.

Criterio de aceptación:

- Una demo jugable en emulador de PS1.
- Sin asignación dinámica en runtime.
- El juego no cambia de lógica entre plataformas.

### M11 — Herramientas y contenido (paralelo desde M2)

**Objetivo:** poder crear un mundo grande sin editar binarios a mano.

Entregables:

- Editor de terreno y regiones.
- Editor de prefabs, ciudades y mazmorras.
- Editor de entidades, NPCs, objetos y misiones.
- Compilador de mapas y validador.
- Visor de colisiones, LOD y presupuesto.
- Exportador de assets.

Criterio de aceptación:

- Crear una región, una ciudad y una misión desde el editor.
- Ejecutarla en DOS y PS1 sin tocar C.

### M12 — Vertical slice tipo Daggerfall (6–8 semanas)

**Objetivo:** demostrar que el motor sostiene un juego real.

Contenido mínimo:

- Región de 2×2 km con costa, colinas y un pueblo.
- 20–30 NPCs con rutinas y diálogo.
- Una mazmorra de 15–20 salas.
- Inventario, combate, una escuela de magia.
- Una misión con recompensa y consecuencia.
- Guardado/carga, mapa y viaje rápido.
- Música y efectos.
- Versión DOS a 20 FPS y versión PS1 en emulador.

Criterio de aceptación:

- 30–60 minutos de juego sin caídas ni fugas.
- Memoria estable tras entrar y salir varias veces.
- Guardar, salir, cargar y continuar en el mismo estado.

---

## 6. Dependencias y orden

```text
M0 → M1 → M2 → M3 → M4 → M5 → M6 → M7 → M8 → M9 → M12
                    │
                    └→ M10 (ports, tras estabilizar M3)
          M11 (herramientas, en paralelo desde M2)
```

Reglas:

- No empezar el port a PS1 hasta que M3 (streaming) sea estable.
- No construir la capa RPG hasta que M6 (entidades) y M7 (datos) existan.
- No producir contenido grande hasta que M11 tenga editor y validador.
- Mantener Windows/headless como plataforma de iteración rápida; DOS como
  prueba de realidad; PS1 como prueba de presupuesto extremo.

---

## 7. Primer bloque de trabajo recomendado

Si se empieza mañana, yo haría esto antes de añadir más features visibles:

1. **M0:** separar `mw_app` en motor + módulos de juego.
2. Añadir contadores de memoria y tiempo por subsistema.
3. Introducir `mw_worldpos` y convertir cámara/jugador a coordenadas locales.
4. Implementar el primer `terrain_provider` con chunks y caché LRU.
5. Medir: memoria, tiempo de generación, FPS y aciertos de caché.
6. Repetir la prueba en DOS, no solo en Windows.

Ese bloque responde a la pregunta clave del proyecto: **¿puede el motor sostener
un mundo grande en hardware retro?** Todo lo demás se construye encima.

---

## 8. Métricas de aceptación del motor

| Métrica | Objetivo |
|---|---|
| Memoria residente | < 4 MB en DOS 8 MB; < 1,5 MB en PS1 |
| Pico de memoria | conocido y sin crecimiento por frame |
| FPS mínimo | 20 FPS en la escena de referencia |
| Streaming | < 4 ms/frame; aciertos de caché > 95 % |
| Generación de chunk | < 2 ms de media en DOS |
| Guardado | < 2 s y < 512 KB para una región |
| Determinismo | mismo estado con misma semilla y entradas |
| Soak test | 1 hora de recorrido sin fugas ni corrupción |
| Ports | misma lógica en Win32, DOS y PS1 |

---

## 9. Riesgos principales

1. **Scope creep.** Intentar Morrowind/Skyrim antes de terminar el slice.
2. **Contenido.** Un mundo grande sin herramientas se vuelve inmantenible.
3. **Rango de coordenadas.** Resolverlo pronto con `mw_worldpos`.
4. **Stutter de streaming.** Presupuesto por frame y prefetch, no generación
   completa al cruzar una frontera.
5. **Sobrecarga de píxeles.** El software renderer sufre con overdraw; usar
   oclusión, LOD y niebla agresiva.
6. **Memoria en DOS/PS1.** Pools estáticos, presupuestos y perfilado continuo.
7. **Formato de guardado.** Versionado y compatible entre plataformas.
8. **Arte 8bpp.** La paleta y los sprites requieren dirección artística, no
   solo código.

---

## 10. Qué no hacer todavía

- Modelos 3D con animación esquelética compleja.
- Shaders, luces por píxel o sombras dinámicas.
- Física de objetos tipo ragdoll.
- Multijugador.
- Mundo infinito sin puntos de interés autorales.
- Modding o editor avanzado antes del vertical slice.
- Port a consolas de 8 bits: el objetivo es 32 bits.
- Clonar Daggerfall entero; construir primero una rebanada jugable.

---

## 11. Definición de “motor terminado” para esta hoja de ruta

El motor estará en condiciones de sostener un Daggerfall-like cuando pueda:

- recorrer un terreno continuo de varios kilómetros con memoria estable;
- entrar y salir de ciudades y mazmorras sin recargar todo;
- cargar assets, audio y datos desde packs;
- guardar y restaurar el estado completo;
- ejecutar NPCs con rutinas y misiones definidas por datos;
- funcionar en DOS y PS1 con la misma lógica de juego;
- ofrecer un editor para crear regiones, prefabs y misiones;
- mantener 20 FPS en el hardware de referencia.

Eso es el objetivo realista. Un Morrowind o Skyrim completo queda fuera de esta
hoja de ruta; sería otro motor, otro presupuesto y otro equipo.
