# MOTOR3D — Plan de mejoras y optimización

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

> Revisión del árbol actual (`src/`, `Makefile`, `Makefile.dos`, `docs/`) para
> decidir qué mejorar, qué optimizar y en qué orden. Complementa a
> [`ROADMAP.md`](ROADMAP.md): aquí el foco es el estado real del código y el
> camino más corto hacia un juego jugable en consolas de 32/64 bits.
>
> **Actualización (diciembre 2026 — Ronda retro PS1/N64/mantenibilidad):**
> - **MDL3 big-endian (N64):** `mw_model_swap_endian()` en `mw_model.c` y
>   `--endian big|little` en `tools/mw_conv.py` (probado con roundtrip byte a
>   byte en `--modeltest`).
> - **Guardado compacto de 8 KB (memory card PS1):** `mw_stream_save_mem()` /
>   `mw_stream_load_mem()` (`MW_SAVE_COMPACT_MAX = 8192`) en `mw_stream.c`,
>   serializando solo registros sucios + bloque extra + CRC (probado en
>   `--streamtest`).
> - **Normalización de winding:** `--fix-winding` en `tools/mw_conv.py` (BFS
>   por componentes conexas; orienta mallas cerradas hacia afuera y marca
>   `TWO_SIDED` en abiertas/no-manifold).
> - **Ordering Table PS1 y presupuesto de RAM:** `src/platform/ps1/mw_ps1_ot.*`
>   y backend GPU `POLY_F3`/`POLY_FT3` + billboards opcional
>   `src/platform/ps1/mw_ps1_gpu.*` (`-DMW_PS1_USE_GPU=1`) más driver base SPU
>   `src/platform/ps1/mw_audio_ps1.*` integrados en `Makefile.ps1` (compilan
>   `build/ps1/motor3d.exe` y `build/ps1_gpu/motor3d.exe` con PSn00bSDK, 0
>   warnings) y comando `--memreport` en `mw3d_headless.exe`.
> - **Ports de Nintendo 64, Sega Saturn y Sega Dreamcast:**
>   - `src/platform/n64/main_n64.c` + `Makefile.n64` (`libdragon`,
>     `mips64-elf-gcc -mabi=o64` + `n64tool`): genera la ROM
>     `build/n64/dulcelina.z64` (**816 KB**, exit 0).
>   - `src/platform/saturn/main_saturn.c` + `Makefile.saturn`
>     (`sh2eb-elf-gcc -m2 -mb`): compila los 35 objetos SH-2 (exit 0, 0
>     warnings).
>   - `src/platform/dreamcast/main_dc.c` + `Makefile.dc`
>     (`sh-elf-gcc -m4-single-only -ml`): compila los 35 objetos SH-4 (exit 0,
>     0 warnings).
>   - `mw_platform.h`, `mw_file.c` y `mw_profile.c` actualizados para
>     `MW_PLATFORM_N64`, `MW_PLATFORM_SATURN` y `MW_PLATFORM_DREAMCAST`.
> - **Backface culling en consolas:** `mw_model_set_backface_cull()` activado
>   por defecto en `MW_PLATFORM_LOW_MEM` (DOS/PS1) tras regenerar los `.mdl`
>   (`world/*.mdl`, `trooper.mdl`, `br_ambulance.mdl`) con `--fix-winding`.

---

## 1. Diagnóstico

### 1.1 Lo que está sano

- Compila limpio con `-Wall -Wextra` (verificado con rebuild forzado de
  `headless` en MinGW-w64 GCC 15.2): sin warnings ni `TODO/FIXME` en `src/`.
- Núcleo determinista y portable: C99, punto fijo 16.16, sin `malloc` en
  runtime, sin `float` fuera de los backends de plataforma.
- Memoria acotada y conocida (arenas + pools estáticos), guardado v3
  little-endian con CRC y compatibilidad hacia atrás.
- Base funcional muy completa para el objetivo: streaming de mundo, planetas,
  portales, RPG, poblado, mazmorra, misión, UI, audio y una batería de tests.
- Documentación excelente (`README`, `ARQUITECTURA`, `CAPACIDADES`,
  `ROADMAP`, `STREAMING`, `RPG`, `MAZMORRAS`, `PAQUETES`, `FORMATOS_3D`).

### 1.2 Brechas por impacto

| # | Brecha | Evidencia | Impacto |
|---|---|---|---|
| 1 | Sin métricas de rendimiento ni de memoria por subsistema | solo `mw_arena_peak`; ningún contador de tiempo/overdraw | Alto: no se puede optimizar sin medir |
| 2 | Rasterizador con divisiones de 64 bits en el bucle caliente | `mw_render.c`: `fx_div` por scanline en `edge_sample`, 5 divisiones por span, división de niebla por píxel | Alto: es el coste dominante en 486/PS1 |
| 3 | Base de cámara recalculada por vértice | `mw_camera_view` → `view_of_dir` → `camera_basis` (sin/cos) por cada vértice de triángulo | Alto y fácil de arreglar |
| 4 | Sin aceptación rápida de triángulos dentro de la región de portal | `emit_view_poly` recorta contra todas las aristas aunque el triángulo esté dentro | Medio |
| 5 | `mw_app.c` monolítico (3.430 líneas) | demos, HUD, escenas, UI y guardado en un archivo | Alto para mantenibilidad |
| 6 | Sin HAL de archivos/guardado | `fopen/fread/fwrite` en `mw_stream.c`, `mw_model.c`, `mw_texture.c`, `mw_pack.c` | Alto para ports (CD, memory card, N64) |
| 7 | Sin backend de consola | PS1/Saturn/N64/Dreamcast: HAL preparada, backend pendiente | Alto: es el objetivo del proyecto |
| 8 | Sin política de endianness de assets | MDL3 se castea cero-copia; N64 es big-endian | Alto para N64 |
| 9 | Guardado demasiado grande para memory card PS1 | 1.024 registros × 64 B en escritorio; un bloque PS1 son 8 KB | Alto para PS1 |
| 10 | Colisión basta | rectángulos/AABB, sin barrido, sin hash espacial; interiores sin colisión de paredes | Medio |
| 11 | IA y NPC limitados | enemigos por proximidad, vecinos por interpolación, sin pathfinding | Medio |
| 12 | Animación sin esqueleto en runtime | keyframes horneados; `bone_id` reservado | Medio |
| 13 | Sin scripting ni datos externos | misiones/NPCs en C | Medio |
| 14 | Pipeline de assets incompleto | MWPK con RLE; solo modelos se cargan del pack | Medio |
| 15 | Sin herramientas de autor | no hay editor ni compilador de mapas | Medio |
| 16 | Tests manuales y monolíticos | todo en `main_headless.c` (1.489 líneas); sin fuzz ni hashes de regresión | Medio |
| 17 | Sin perfilado del build | `-O2` fijo; sin LTO/PGO; sin mapa de tamaños | Bajo/Medio |
| 18 | Memoria de streaming mejorable | `mw_cell` = 14 B; 36 slots | Bajo/Medio |
| 19 | Audio de DOS limitado | altavoz de PC; sin SB/AdLib ni música | Medio |
| 20 | Sin control de versiones detectado en el árbol | entorno sin git | Bajo, pero recomendable |

---

## 2. Principios del plan

1. **Medir antes de tocar**: ninguna optimización entra sin un benchmark
   reproducible y una comparación contra la línea base.
2. **Primero la plataforma, luego el contenido**: el port PS1 condiciona el
   presupuesto de todo lo demás.
3. **No romper la referencia**: el rasterizador software y los tests de
   determinismo siguen siendo la verdad; los backends de consola deben
   producir la misma lógica.
4. **Una cosa a la vez**: no mezclar optimización, refactor y features en el
   mismo cambio.
5. **El juego no vive en el motor**: reglas, misiones y datos salen de `game/`
   hacia módulos y archivos.

---

## 3. Fases

### F0 — Medir y blindar (P0, ~1 semana)

**Objetivo:** línea base de rendimiento, memoria y regresión visual.

Trabajo:

- `mw_profile`: contadores por frame y por subsistema (render, simulación,
  streaming, audio, UI): ticks, triángulos, spans, píxeles sombreados,
  píxeles pasados por z-test y escritos (overdraw), divisiones, pico de
  memoria.
- `--bench` en headless: escenas fijas (isla, planetas, streaming, mazmorra,
  poblado) y salida CSV para comparar entre versiones/plataformas.
- Replay determinista de entrada (misma semilla + mismas acciones = mismo
  frame) para tests y para reproducir bugs.
- Hashes de las capturas PPM (`make regress`) para detectar cambios visuales
  no intencionados.
- Build de desarrollo con ASan/UBSan en Windows y fuzz mínimo de los
  cargadores MDL3, MWTX, MWPK y guardado v3 (datos corruptos no deben
  desbordar ni colgar).
- Tabla de línea base en este documento: FPS y ms por subsistema en Windows
  y DOSBox.

**Aceptación:** un comando da las métricas; cada cambio posterior se compara
contra ese baseline; los loaders sobreviven a entradas truncadas/aleatorias.

---

### F1 — Optimizar el rasterizador y el overdraw (P0, ~2–3 semanas)

**Objetivo:** bajar el coste por triángulo/píxel en el renderer software, que
es el denominador común de DOS y PS1.

Trabajo, por orden de coste/beneficio:

1. **Cachear la base de cámara una vez por frame** (`mw_render_begin`) y usarla
   en `mw_camera_view`/`view_of_dir`. Elimina 4 lookups de seno y ~6
   multiplicaciones por vértice.
2. **Gradientes de atributos por triángulo**: en mapeado afín `du/dx`, `dv/dx`,
   `dshade/dx`, `dfog/dx` y `d(1/z)/dx` son constantes por triángulo. Sustituye
   las 5 divisiones por span por un único cálculo por triángulo.
3. **Recorrido incremental de aristas (DDA)**: elimina `fx_div` por scanline
   en `edge_sample`; interpola las aristas con sumas.
4. **Umbral de niebla incremental por span**: saca la división
   `fg * 64 / (15 * FX_ONE)` del bucle por píxel.
5. **Índices por puntero**: recorrer fila y z-buffer con punteros incrementales
   en vez de `y * MW_SCREEN_W + x`; dither de la fila precalculado.
6. **Aceptación rápida por triángulo** contra la región convexa: si el bbox o
   los 3 vértices están dentro, saltar el recorte de Sutherland–Hodgman.
7. **Limpieza de z-buffer por región** (o cielo como valor de clear) en vez de
   borrar siempre 128 KB.
8. **Overdraw**: medir primero; después ordenar opacos de cerca a lejos para
   que el z-buffer descarte más, y valorar span buffer/OT en software si sigue
   doliendo.
9. Opcional: mapeado con corrección de perspectiva como opción de calidad
   (la PS1 usa afín a propósito; mantenerlo como defecto).

**Aceptación:** mismas imágenes (salvo diferencias de dithering documentadas),
≈25–40 % menos ciclos por frame en el benchmark de DOSBox, sin regresiones en
`make test`.

---

### F2 — Arquitectura: motor/juego y HAL de plataforma (P0, ~2 semanas)

**Objetivo:** que el mismo código pueda compilar para Win32, DOS, PS1,
Dreamcast y N64 sin meter plataforma en `world/` ni en `game/`.

Trabajo:

- Interfaz `mw_game` (`init`, `update`, `render`, `save`, `config`) y mover las
  demos a `games/` (M0 del roadmap). `mw_app.c` queda como capa fina de
  arranque.
- `mw_platform` con HAL de **archivo** (abrir/leer/escribir/buscar), **tiempo**,
  **input**, **audio**, **guardado** y **pack**. Quitar `stdio` de
  `render/`, `world/` y `game/`.
- Perfiles por plataforma en `mw_config`/headers: resolución, slots de
  streaming, arena de modelos, features activas, límites de memoria.
- **Política de endianness**: MDL3/MWTX son bloques cero-copia; para N64
  (big-endian) definir si el conversor emite variante big-endian o si el
  cargador hace un paso de byte-swap. El guardado ya es little-endian campo a
  campo, y MWPK ya lee los campos multibyte de forma endian-safe.
- Romper `main_headless.c` en módulos de test (`tests/`) y `mw_app.c` en
  módulos de escena/UI.
- `-Werror` opcional, `static_assert` de presupuestos de memoria y tamaño de
  estructuras.
- Control de versiones + script de CI local (`scripts/ci.ps1`): build Windows,
  build DOS, `make test`, `make regress`, benchmarks.

**Aceptación:** `render/`, `world/` y `game/` no abren archivos directamente;
todos los tests siguen pasando; el binario DOS y el de Windows comparten la
lógica de juego.

---

### F3 — Port PS1 (P1, ~4–6 semanas)

**Objetivo:** primera consola real, y la de menor presupuesto (2 MB, sin
z-buffer, R3000A 33 MHz).

Trabajo:

- Backend de vídeo: ordering table, primitivas de polígono texturizado y
  sprite, doble buffer, 320×240, texturas 8bpp/4bpp con CLUT en VRAM.
- Transformación con GTE (encaja con el punto fijo actual), proyección y
  culling.
- Input por SIO, temporizador, CD-ROM y **memory card** para guardar.
- Perfil de presupuesto PS1: 9 slots de streaming (como DOS), 128–256
  registros, arena de modelos de ~96–128 KB, sin z-buffer (OT), audio SPU.
- **Guardado compacto**: un bloque de memory card son 8 KB; el guardado actual
  no cabe. Diseñar formato delta/RLE por registros válidos o guardado
  multi-bloque con validación.
- Streaming desde CD si se usa MWPK en imagen.
- Audio: ADPCM/SPU o efectos cortos.
- Validación en emulador (DuckStation / PCSX-Redux) y, si hay hardware, en real.

**Aceptación:** demo jugable (isla + poblado + mazmorra) a 20 FPS en emulador,
guardado/carga en memory card, cero asignación dinámica en runtime.

---

### F4 — Gameplay y contenido (P1, ~4–6 semanas)

**Objetivo:** que el mundo se sienta vivo y el bucle de juego sea completo.

Trabajo:

- Colisión: cápsula/AABB con barrido contra terreno, paredes y objetos; hash
  espacial para consultas; colisión fina en interiores.
- IA: máquina de estados, percepción, pathfinding por grid/portal graph,
  persistencia individual de NPCs y enemigos.
- Animación de personajes: partes rígidas por hueso o skinning software por
  vértice; sprites direccionales.
- RPG: inventario/equipo completo, tiendas, magia, diálogo ramificado,
  facciones, consecuencias.
- Puertas animadas, más variantes de mazmorra y de jefe.
- Datos de misión/NPC fuera del C (enlaza con F5).

**Aceptación:** bucle completo pueblo → misión → mazmorra → recompensa →
guardar; 50 NPCs en el poblado sin bajar de 20 FPS en DOS.

---

### F5 — Datos, scripting y herramientas (P2, ~4–6 semanas)

**Objetivo:** crear contenido sin recompilar.

Trabajo:

- VM de bytecode pequeña y determinista con eventos (`on_enter`, `on_use`,
  `on_tick`, `on_dialogue`).
- Formatos de datos para NPCs, objetos, diálogos, misiones y facciones, con
  validador que falle limpio ante datos inválidos.
- Editor de escritorio (Dear ImGui) y compilador de mapas/exportador.
- Pipeline de assets: LZSS además de RLE, texturas/sprites/fuentes/sonidos en
  MWPK, manifiesto y verificador de presupuesto.
- Localización de textos.

**Aceptación:** una misión y un NPC completos creados solo con datos; el juego
detecta datos inválidos sin romperse.

---

### F6 — Escala visual, audio y otros ports (P2, continuo)

- Render: luz puntual por vértice, ciclo día/noche, clima, agua semitransparente
  por dithering, anillo de horizonte lejano, LOD de entidades, mipmaps y
  paginación de texturas.
- Audio: mezclador con más voces, tracker con samples, Sound Blaster/AdLib en
  DOS, SPU en PS1.
- Ports tras PS1: Dreamcast (KallistiOS/GLdc) → N64 (libdragon) → Saturn por
  último. Vulkan en escritorio es opcional y no bloquea nada.

---

## 4. Quick wins (bajo esfuerzo, alto retorno)

| Acción | Dónde | Ganancia esperada |
|---|---|---|
| Cachear base de cámara por frame | `mw_render.c` | Alta (por vértice) |
| Gradientes afines por triángulo | `mw_render.c` | Alta |
| DDA de aristas | `mw_render.c` | Alta |
| División de niebla fuera del píxel | `mw_render.c` | Media/Alta |
| Aceptación rápida triángulo↔región | `mw_render.c` | Media |
| `-flto` y PGO en release de PC | `Makefile` | 5–15 % |
| Compactar `mw_cell` 14→12 B | `mw_terrain.h` | ~14 % de caché de streaming |
| Ordenar triángulos MDL3 por textura al convertir | `tools/mw_conv.py` | Menos cambios de textura |
| Recorte previo en `mw_fb_rect`/HUD | `mw_render.c` | Bajo/Medio |
| `static_assert` de presupuestos | varios | Evita regresiones |

---

## 5. Orden recomendado

```text
F0 (medir) ──► F1 (rasterizador) ──► F2 (arquitectura/HAL) ──► F3 (PS1)
                                                   │
                                                   ├──► F4 (gameplay)
                                                   └──► F5 (datos/herramientas)
                                                              │
                                                              └──► F6 (visual/audio/ports)
```

Reglas:

- No empezar el port PS1 sin F0 y F2: sin métricas y sin HAL se multiplica el
  trabajo.
- No añadir contenido grande antes de F5: sin datos ni herramientas se
  vuelve inmantenible.
- F4 y F5 pueden solaparse con F3 si hay manos suficientes, pero no se
  mezclan en el mismo cambio.

---

## 6. Riesgos y mitigaciones

| Riesgo | Mitigación |
|---|---|
| Scope creep | Una fase a la vez; criterio de aceptación escrito antes de empezar |
| Memoria PS1 (2 MB) | Perfil PS1 con presupuestos del nivel DOS; `static_assert` y contador de pico |
| Sin z-buffer en PS1 | OT ordenada por profundidad; opacos antes que transparentes; portales por orden de sector |
| Overdraw en software | Medirlo en F0; LOD, niebla agresiva, orden frontal y oclusión |
| Endianness N64 | Política explícita en F2 y variante de assets o swap de carga |
| Guardado en memory card | Formato compacto validado en F3 |
| Contenido y autoría | Editor + validador en F5 antes de producir un mundo grande |
| Regresiones de rendimiento | Baseline de F0 en CI |
| Pruebas solo en emulador | Buscar hardware real cuando haya backend estable |

---

## 7. Qué no hacer ahora

- Vulkan (la HAL lo admite; no aporta al objetivo retro).
- Animación esquelética compleja, ragdoll o física de objetos.
- Multijugador.
- Ports a consolas de 8 bits.
- Más escenas de demo antes de medir y refactorizar.
- Editor antes de definir formatos de datos.
- Un Daggerfall completo: primero la vertical slice.

---

## 8. Métricas de éxito

| Métrica | Objetivo |
|---|---|
| FPS en escena de referencia | ≥ 20 en PS1 emulada; ≥ 25 en DOS; 60 en Windows |
| Tiempo por subsistema | conocido y estable por frame |
| Pico de memoria | < 1,5 MB en PS1; < 4 MB en DOS 8 MB |
| Overdraw | medido y con tendencia a la baja |
| Determinismo | mismos hashes con misma semilla y entradas |
| Loaders | 0 fallos con fuzz de entradas corruptas |
| Ports | misma lógica en Win32, DOS y PS1 sin `#ifdef` en `game/` |
| Contenido | una misión y un NPC creados sin recompilar |

---

## 9. Estado de ejecución (ronda 1)

### 9.1 F0 — Medir (en marcha, base lista)

Hecho:

- `src/core/mw_profile.*`: tiempo por subsistema y contadores de render
  (spans, píxeles sombreados, z-testados y escritos).
- Contadores en el rasterizador (`mw_render.c`).
- `--bench` en headless: renderiza cada frame, imprime CSV y el hash FNV-1a
  del framebuffer; reloj QPC de alta resolución en Windows.
- `scripts/bench.ps1` con `-Check` / `-UpdateGolden` y
  `tests/bench_golden.txt` para regresión visual.
- `--fuzztest`: MDL3 truncado/corrupto y guardado v3 truncado/corrupto sin
  desbordar ni colgar.
- `make bench` y `scripts/ci.ps1` (build + tests + regresión + DOS).

Pendiente:

- Línea base ejecutada en DOSBox (aquí solo hay Windows x64).
- Timing fino de streaming/audio/UI y replay de entrada completo.
- Build con ASan/UBSan (MinGW no lo trae de serie en este entorno).

### 9.2 Línea base de rendimiento

Windows x64, rasterizador software, 320×200, 60 frames por escena. Los
tiempos varían ±10 % entre ejecuciones; los contadores y hashes son
deterministas. No son comparables directamente con DOS/PS1.

| Escena | Antes de F1 (µs/frame) | Después de F1 (µs/frame) | Mejora |
|---|---:|---:|---:|
| 0 isla | 983 | 759 | −23 % |
| 1 portales | 376 | 250 | −33 % |
| 2 planetas | 442 | 387 | −12 % |
| 3 modelos | 832 | 574 | −31 % |
| 4 mundo vivo | 1.089 | 935 | −14 % |
| 5 streaming/RPG | 1.663 | 1.317 | −21 % |

En la escena 5 el overdraw medido es 1,46× (la más alta). En DOS/PS1 la
ganancia de F1 debe ser mayor porque se eliminan divisiones de 64 bits que
allí cuestan decenas de ciclos.

### 9.3 F1 — Rasterizador (núcleo completado)

Hecho:

- Base de cámara cacheada una vez por frame (antes: por vértice).
- Gradiente de plano por triángulo para u, v, shade, niebla y 1/z: 5
  divisiones por atributo y triángulo en vez de 5 por span.
- Aristas con DDA: sin división por scanline.
- Umbral de niebla incremental por span: sin división por píxel.
- Punteros de fila para framebuffer, z-buffer y dither.
- Aceptación/rechazo rápido de triángulos contra la región convexa de
  portal (la escena 1 pasó de 20.940 a 13.500 draw calls).

Verificación: contadores de cobertura dentro del ±0,04 % del renderer
anterior; 0,07–1,9 % de píxeles difieren (redondeo de textura/sombreado en
bordes). Los hashes de `tests/bench_golden.txt` se actualizaron.

Pendiente: limpieza de z-buffer por región, orden front-to-back para
overdraw y banco de pruebas en DOSBox.

### 9.4 F2 — Arquitectura (en marcha)

Hecho:

- `mw_file`: HAL de archivos con backend stdio en PC/DOS y backend nulo en
  PS1 (allí el libc no expone `FILE`); CD-ROM o memory card se instalan con
  `mw_file_set_backend`.
- Migrados a la HAL: `mw_pack`, `mw_model`, `mw_texture` y el guardado v3 de
  `mw_stream`.
- `mw_platform.h`: detección de Win32/DOS/PS1 y perfil `MW_PLATFORM_LOW_MEM`
  (sustituye los `#ifdef __DJGPP__` dispersos).
- `mw_endian.h`: detección de endianness, helpers de swap y lectores LE.
  Política documentada: MDL3 es cero-copia y exige el endianness del host;
  el guardado, MWPK y MWTX ya son portables.
- `static_assert` de presupuesto de `mw_cell`, `WERROR=1` en los Makefiles,
  `scripts/ci.ps1`.

Pendiente: interfaz `mw_game` y separación de `mw_app.c`, división de los
tests de `main_headless.c`, perfiles completos de plataforma y backend de
archivos de consola (CD/memory card).

### 9.5 F3 — PS1 (primer hito)

Hecho:

- `Makefile.ps1` con la toolchain de PSn00bSDK 0.24, flags oficiales
  (R3000A, soft-float, `-G8`, `$gp`-relative) y enlazado con `exe.ld`.
- `src/platform/ps1/main_ps1.c`: inicialización de GPU/pad, bucle de juego,
  lectura de mando mapeada a `mw_input`, presentación del framebuffer 8bpp
  del motor como imagen 15bpp en VRAM con doble buffer.
- Perfil PS1 de memoria vía `MW_PLATFORM_LOW_MEM` (9 slots de streaming,
  256 registros, 1 slot de modelo, 4 escenas).
- El ELF de PS1 mide ~1,17 MB (text+data+bss): cabe en los 2 MB de RAM.

Pendiente / bloqueado:

- Backend GPU con ordering table (el bring-up actual rasteriza por software
  en la CPU de PS1; será lento).
- Guardado en memory card (el formato actual no cabe en un bloque de 8 KB).
- Carga de assets desde CD con `mw_file`.
- Audio SPU.
- Validación en emulador/hardware: el entorno local arranca la BIOS pero no
  ejecuta PS-EXEs ni discos sin licencia (el ejemplo oficial `hello` del SDK
  se comporta igual), así que la ejecución visual queda pendiente.

### 9.11 Ronda 6

- **Shader de agua (GL)**: dos capas de UV animadas, olas en el vertex shader,
  Fresnel hacia el cielo, especular con la dirección del sol y mezcla alfa
  (0,78; 0,92 bajo el agua) con depth-write desactivado. Corregido el atributo
  de UV que se enviaba con 3 componentes.
- **Planetas con montañas, mar y cráteres**: crestas ridged para cordilleras,
  8 cratones deterministas con cuenco y borde, nivel del mar esférico con
  superficie de agua ditherizada por parche, spawn/baliza en tierra seca,
  vegetación solo en tierra y jugador que flota en la superficie del mar.
  `selftest` verifica que hay mar, montañas y que se renderizan triángulos de
  agua; `--planettest` sigue completando la vuelta.
- **Audio**: los ejemplos arrancan silenciados (`mw_app_init`); la tecla `N`
  activa el sonido (efectos y música).

### 9.12 Ronda 7

- **Audio silenciado de verdad**: el mute se perdía porque `mw_audio_init()`
  se llama después de `mw_app_init()` y ponía `g_muted = 0`. Ahora
  `mw_audio_init` arranca silenciado por defecto con el condicional
  `MW_AUDIO_START_MUTED` (1); `N` activa el audio. `--audiotest` comprueba el
  estado inicial.
- **Cráteres y montañas mejorados**: perfil radial normalizado
  `t = (d/r)^2` con cuenco parabólico, borde elevado, pico central en los
  cráteres grandes, radio del borde perturbado por el ruido de detalle y
  mezcla con el terreno para "aplastar" montañas dentro del impacto.
- **Sombreado por normales reales**: las hojas recalculan la normal del
  terreno por diferencias de vecinos y hacen Gouraud con el sol, así las
  laderas y las paredes de los cráteres se leen en 3D.
- **Splatting por altura y pendiente** para elegir textura (arena bajo el mar,
  roca en laderas, nieve en cumbres, pasto en valles), en vez de usar la
  latitud del parche.
- Nivel del mar ajustado a −0,6 para que existan océanos visibles sin ahogar
  el spawn: `selftest` muestrea 256 direcciones y encuentra mar y montañas;
  renderiza desde encima del mar y exige triángulos de agua.

### 9.6 Corrección fuera de fase

- Backend OpenGL: los billboards (árboles, NPCs, cofres) tenían la V
  invertida respecto al rasterizador software; ahora la fila 0 de la textura
  va al vértice superior, igual que en software.

### 9.7 Ronda 2: F4, F5 y F6 iniciadas

F5 — assets y scripting:

- **LZSS en MWPK** (flag 2): decodificador en `mw_pack.c`, codificador en
  `tools/mw_pack.py --lzss`, validación de flags excluyentes y roundtrip en
  `--packtest`. Un modelo de 3.416 B queda en 1.306 B (62 %) y la escena
  renderiza el mismo hash con el pack LZSS que con el archivo suelto.
- **VM de bytecode** (`mw_script`): pila, 256 B de datos, eventos, saltos
  relativos, `EMIT`, límite de pasos y rechazo de opcodes/underflow/saltos
  fuera de rango. Tests en `--scripttest`.

F4 — juego:

- **Rejilla de navegación A*** (`mw_nav`, 32×32): 4 vecinos, desempate
  determinista, sin malloc y con stamp por búsqueda. Tests en `--navtest`
  (camino mínimo, rodeo de muro, sin ruta, determinismo, límites).

F6 — escala visual:

- **Luz global y ciclo día/noche**: `mw_render_set_light(0..15)` aplica al
  software y a los backends de hardware; `mw_app` la deriva de la hora del
  mundo (`mw_town_hour`) y `--light N` permite forzarla para capturas y
  pruebas. Por defecto a las 09:00 la luz es 15, así que la regresión visual
  no cambia.

### 9.8 Ronda 3

- **F4**: A* conectado a la mazmorra. `mw_dungeon_update_enemies` construye
  una rejilla 32×32 de 1,5 u (solo cuando cambia la celda del jugador o cada
  60 frames), busca camino con presupuesto escalonado y mueve a los enemigos
  vivos hacia el jugador a 1,5 u/s, respetando paredes, puertas y salas.
  Verificado en `--dungeontest`: un enemigo reduce su distancia al centro de
  la sala.
- **F6**: agua semitransparente por dithering 50 % en el rasterizador
  software. El agua pasa el z-test pero no escribe z, de modo que se ve el
  fondo; la regresión visual se actualizó y sigue siendo determinista.
- **F6**: luces puntuales por vértice (máx. 4, radio e intensidad). La
  antorcha del jugador ilumina interiores/mazmorra y la noche; `--torch N`
  permite apagarla o regularla. En la mazmorra, `--torch 15` sube la
  luminancia media de la captura frente a `--torch 0` con el mismo hash de
  geometría y contadores de cobertura idénticos.

### 9.9 Ronda 4

- **F4**: RPG extendido. Maná (`mana`/`mana_max`), armadura 0..3 que reduce el
  daño recibido y hechizo CURAR que se aprende al subir de nivel; la poción
  restaura también maná. El panel de inventario muestra maná, armadura y
  hechizo, con botón/tecla para curar.
- **F4**: el estado nuevo viaja en un bloque extendido de 16 B al final del
  guardado. Los guardados antiguos no lo traen y siguen cargando con valores
  por defecto; el bloque base de 40 B no cambió. `--streamflow` comprueba la
  persistencia de maná/armadura/hechizo.
- **F4**: puertas animadas de la mazmorra (deslizamiento de ~0,5 s) con el
  estado abierto persistente.
- **F3**: backend de archivos de PS1 sobre la BIOS (`open/read/lseek/close`),
  válido para CD-ROM y memory card, instalado por `main_ps1` en `mw_file`.

### 9.10 Ronda 5: F6 y editor

- **Clima** (`mw_weather`): pool fijo de gotas relativas a la cámara,
  recicladas, con lluvia o nieve determinista. Texturas procedurales de
  lluvia/copo y `--weather clear|rain|snow`. En escena 0 la lluvia añade
  billboards visibles y cambia el hash manteniendo el resto de contadores.
- **Horizonte lejano**: anillo de 48 segmentos a la distancia de niebla que
  muestrea el terreno global (`mw_stream_sample_wide`) y dibuja una banda
  vertical totalmente nevada. Tapa el borde del mundo sin competir con los
  chunks cercanos, que se dibujan después y pasan el z-test.
- **Mipmaps** software: cadena 64→32→16→8 (modo 2×2 por color más frecuente),
  selección por span según el gradiente de textura y contadores
  `mip0..mip3` en `--bench`. En perfiles de poca memoria (DOS/PS1) se
  mantiene un solo nivel para no gastar RAM.
- **Editor** (`build/motor3d_editor.exe`): aplicación Win32 nativa con
  controles estándar y sin dependencias externas. Lista `projects/*.mwproj`,
  permite elegir tipo (mundo streaming, planetas, mazmorra, poblado,
  interior), editar nombre/semilla/radio/slots, crear, cargar, guardar,
  borrar, refrescar y lanzar una vista previa con `motor3d.exe`. Genera un
  `.bat` por proyecto. Modo CLI para automatización y autotest.

Pendiente todavía: IA/pathfinding conectado a NPCs, tiendas y más magia;
datos externos y editor visual avanzado; manifiesto de assets; mezclador y
tracker de audio; ports Dreamcast/N64/Saturn. El backend GPU de PS1 y el
guardado en memory card siguen bloqueados por la validación en emulador.

### 9.13 Ronda 8: auditoría matemática y de render (diciembre 2026)

Detalle completo en [`AUDITORIA_2026-12.md`](AUDITORIA_2026-12.md). Resumen:

- **Distancias largas**: `fx_dist2d/3d` y `mw_vec3_length` truncaban el
  cuadrado a `fx` y fallaban a partir de ~181 u. Nuevo `fx_sqrt_d2` con raíz
  entera de 64 bits (idéntico bit a bit para distancias cortas). Arregla
  `flight_nearest`, el vuelo entre planetas, `planet_actors_render`, la
  distancia al inicio en la cara opuesta y el culling de planetas lejanos.
- **Redondeo**: `fx_round` redondea bien los negativos.
- **Culling planetario**: comparación de horizonte en s64 (`dot_wide`); antes
  el planeta 3 (radio 150) quedaba totalmente cullado por desbordar s32, y
  `mw_vec3_dot` desbordaba con planetas lejanos.
- **Render**: proyección `(coord*focal)/z` en 64 bits (sin desbordar con
  coordenadas >256 u); planos de frustum derivados de `cam.focal`; base de
  cámara cacheada reutilizada por `mw_camera_view`; `mw_fb_rect` recortado una
  vez; agua planetaria proyectada sobre la esfera de mar.
- **OpenGL**: corregida `instance_matrix` (casas/coches/barcos/avión
  deformados o girados al revés); niebla por vértice con
  `glFogCoordfEXT`/`glFogCoordf` (planetas lejanos visibles y streaming con
  niebla coherente); shader de agua con niebla por vértice y sin stencil
  residual.
- **Mundo vivo / app**: personas recorren los 320 u del anillo (antes
  saltaban a 256); árboles fuera de las cuatro carreteras; vuelo libre
  normalizado en 3 ejes; wobble de ambulancias en unidades de ángulo.
- **CLI/tests**: `--town`, `--light`, `--torch`, `--weather` en Win32;
  `make tests` enlaza `mw_file.c` y `mw_profile.c`; `--selftest` añade
  redondeo negativo, distancias >181, proyección lejana y planeta radio 150.
- **Benchmark**: `tests/bench_golden.txt` regenerado (hashes 2/3/4/5
  cambiaron por correcciones visuales intencionadas); `scripts/bench.ps1
  -Check` OK.

### 9.14 Seguimiento: orientación y escala de modelos del mundo vivo

- **Coche atravesado en la carretera**: `tools/gen_world_models.py` generaba
  `car.mdl` con el eje largo en `X`; `mw_model_pose.yaw` usa `+Z` como avance.
  `make_car()` ahora tiene el eje largo en `Z` y se regeneraron `car.obj` y
  `car.mdl`.
- **Trooper y ambulancia girados 90°**: son modelos Quake que miran a `+X`
  local; `mw_living.c` aplica `-MW_QUARTER_TURN` (`L_YAW_FRONT_X`) a peatones
  y furgonetas.
- **Escala de modelos truncada**: `model_point()`/`mw_model_bounds()` en
  `mw_model.c` multiplicaban los pasos de cabecera (1, 2, 5 en 16.16) por la
  escala con `fx_mul` antes de multiplicar por el vértice, colapsando a 0/1
  (la ambulancia con escala 0,55 desaparecía). Ahora la escala de la pose se
  aplica después de `q * step`. Test de regresión en `--modeltest`.
- **Furgonetas de juguete**: la ambulancia pasa de escala 0,55 (0,77 u) a 2,6
  (~3,6 u de largo), acorde a coches y personas.

### 9.15 Ronda 9: rasterizador, culling de instancias y editor 2.0

Detalle completo, mediciones y verificación en
[`PLAN_RONDA_9.md`](PLAN_RONDA_9.md). Resumen:

- **Rasterizador software**: z-test antes de textura/sombreado, caminos
  rápidos por span (niebla total, sin niebla, ditherizada), mipmap elegido una
  vez por triángulo y tabla de luz global sin división por píxel. Las escenas
  0–4 conservan el framebuffer **idéntico byte a byte**; el benchmark baja
  entre ~5 % y ~25 % según escena.
- **Perfil**: contadores `pixels_zrejected` y `pixels_texels` en `--bench`.
- **Culling de instancias de modelo**: `mw_render_sphere_visible` y esfera
  envolvente por frame; `mw_model_draw`/`mw_model_draw_instances` saltan
  instancias fuera del frustum. Test en `--modeltest`. En la escena 5 se
  descartan 4 triángulos fuera de cámara por frame (solo cambia el contador
  `TRI` del HUD).
- **Argumentos de proyecto en Win32**: `--seed`, `--yaw`, `--pitch`,
  `--inside-kind` y setters `mw_app_set_seed`/`mw_app_set_view` para que el
  `.bat` del editor reproduzca semilla, luz, clima, planta/kind y cámara.
- **Editor 2.0**: vista previa real de los 5 tipos (incluido poblado con
  terreno streaming, casas MDL3, puertas y vecinos), preview viva al editar,
  arrastrar para orbitar, rueda para zoom, centrar cámara, duplicar, exportar
  PPM, validación/ajuste de rangos, parser CRLF/robusto, campo `distance`,
  colores BGR corregidos, pitch con signo, DPI aware, CLI
  `--validate/--args/--duplicate` y `--selftest` con renders reales.
- **CI**: `make editortest` y selftest del editor dentro de `make test`;
  `scripts/ci.ps1` completo (incluido build MS-DOS) pasa con `WERROR=1`.
