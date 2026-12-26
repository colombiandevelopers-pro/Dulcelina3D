# Capacidades de MOTOR3D

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Catálogo completo de lo que el motor implementa hoy, cómo se usa y qué queda
pendiente. Sirve como referencia rápida para jugar, probar y continuar el
desarrollo.

---

## 1. Plataformas y ejecutables

| Plataforma | Ejecutables | Estado |
|---|---|---|
| Windows x64 (MinGW-w64) | `build/motor3d.exe`, `motor3d_planeta.exe`, `motor3d_modelos.exe` | ✅ OpenGL por hardware con fallback a software |
| Windows headless | `build/mw3d_headless.exe` | ✅ capturas PPM y toda la batería de tests |
| MS-DOS 32 bits (DJGPP) | `build/dos/MW3D.EXE`, `MW3DSHOT.EXE` | ✅ VGA 13h, teclado BIOS y efectos por altavoz de PC; 4 escenas |
| PS1 (PSn00bSDK) | `build/ps1/motor3d.exe` | ✅ PS-EXE de ~1,17 MB: bring-up software→VRAM, pad y bucle de juego; backend GPU 🔜 |
| Dreamcast / N64 | — | 🔜 HAL preparada, backend pendiente |
| Vulkan | `--renderer vk` | 🔜 se acepta como alias y usa OpenGL |

- Ventana de escritorio: **960×600** (framebuffer 320×200 escalado ×3).
- El ejecutable de escritorio usa **OpenGL 3.3 compatibility** por defecto
  (shaders + instancing). Si no hay contexto, cae a OpenGL 1.1 o al
  rasterizador software.
- `--renderer sw` fuerza el rasterizador de referencia.

---

## 2. Núcleo (`src/core`)

- **Punto fijo 16.16** (`fx`, `s32`/`s64`) en todo el runtime: sin `float` ni
  `double` en el motor.
- Trigonometría con tabla Q15 de 4096 entradas generada offline.
- Vectores, matrices, distancias, raíz entera y utilidades de ángulo.
- **Arena estática** y pools de memoria fijos; sin `malloc` durante el frame.
- Ruido value-noise 2D/3D y FBM entero, determinista entre plataformas.
- RNG determinista para mundo, botín, enemigos y diálogo.
- **Audio**: cola de eventos, mute y sink por plataforma.
- **HAL de archivos** (`mw_file`): backend stdio en PC/DOS y nulo en PS1;
  una plataforma instala CD-ROM o memory card con `mw_file_set_backend()`.
- **Perfilado** (`mw_profile`): tiempo por subsistema y contadores de spans,
  píxeles sombreados/z-testados/escritos; `--bench` y regresión de hashes.
- **Perfiles de plataforma** (`mw_platform.h`): Win32/DOS/PS1 y
  `MW_PLATFORM_LOW_MEM` para presupuestos de consola.
- **Endianness** (`mw_endian.h`): detección, swap y lectores little-endian;
  MDL3 cero-copia exige el endianness del host.
- **Paquete de assets MWPK** (`mw_pack`): cabecera validada, tabla de entradas,
  búsqueda exacta y por ruta/basename sin distinguir mayúsculas, y RLE acotado
  con verificación de tamaño. La plataforma aporta el buffer y puede
  registrarlo como global: los cargadores lo consultan antes del sistema de
  archivos.

---

## 3. Render (`src/render` + `src/platform/win32/mw_gl.c`)

### Rasterizador software 8bpp

- Framebuffer 320×200 indexado con paleta de 256 colores (14 rampas × 16).
- Z-buffer de 1/z de 16 bits, niebla por dithering ordenado y color-key.
- Recorte de frustum, recorte convexo en pantalla, regiones de recorte y
  subdivisión de polígonos para corregir el warp afín.
- Cielo, agua animada, billboards y HUD compuesto sobre el framebuffer.
- **Luz global 0..15** para ciclo día/noche (`mw_render_set_light`), aplicada
  también en los backends de hardware.
- **Agua semitransparente** por dithering 50 % en software (sin escritura de
  z); el agua conserva el z-test contra la geometría opaca.
- **Mipmaps** software con selección por gradiente (desactivados en perfiles
  de poca memoria) y **horizonte lejano** en el mundo streaming.
- **Clima**: lluvia/nieve con pool fijo de billboards (`--weather`).
- **Luces puntuales por vértice** (máx. 4): radio, intensidad y suma al
  sombreado; la antorcha del jugador se activa en interiores, mazmorra y de
  noche. Sin sombras ni luces por píxel.

### Backend OpenGL

- **OpenGL 3.3 compatibility** con shaders, VBOs e **instancing**
  (`glDrawArraysInstanced` para las casas del poblado).
- Regiones de recorte y portales con **stencil**.
- Shader de agua con UVs animadas.
- Subida de texturas procedurales y de modelos; HUD 8bpp como overlay RGBA.
- Fallback automático a OpenGL 1.1 y después a software.
- Capturas con `--shot ruta.ppm --frames N`.

### Modelos y texturas

- Formato **MDL3**: cabecera validada, vértices `int16`, UV por triángulo,
  AABB por frame, animación por keyframes y varias texturas por triángulo.
- Carga en arena estática con una sola lectura; sin esqueletos en runtime.
- Texturas procedurales 64×64 (32×64 en árboles/balizas) y carga externa
  `.mwtex` en escritorio.
- Texturas específicas de juego: suelo, paredes, techo, agua, hierba, arena,
  roca, nieve, árbol, baliza, cofre, NPC, enemigo, trampa, puerta, llave y
  escalera.

---

## 4. Mundo (`src/world`)

### Terreno por celdas y portales

- Mundo de celdas con 4 alturas de esquina, rampas implícitas, mar animado y
  billboards.
- Sectores convexos con portales, recorrido recursivo y oclusión por región
  proyectada.
- Física de jugador con gravedad, salto, altura bilineal y bloqueo de agua
  profunda.

### Sistema planetario

- Tres planetas de radios 120/90/150 con quadtree cubo-esfera y LOD,
  montañas (crestas), mar esférico, cráteres con pico central y borde
  irregular, sombreado Gouraud por normales del terreno y splatting por
  altura/pendiente.
- Caché LRU de 384 parches (~240 KB) compartida; en DOS 192 parches.
- Origen flotante: el planeta activo se mantiene en el origen y el resto se
  rebasea al cambiar con `R`.
- Vuelo 6DOF, turbo y aterrizaje con transición de 0,9 s.

### Mundo vivo

- Pueblo con carretera en anillo, casas, coches, furgonetas, personas, barcos,
  avión en círculo y volcán con humo/lava.
- Modelos MDL3 y partículas; instancing en OpenGL.

### Streaming estilo Daggerfall (`mw_stream`)

- Terreno procedural sin límite fijo, chunks de 64×64 celdas.
- **Coordenadas globales s64** (`mw_worldpos`) y rebase al cruzar cada chunk.
- Caché LRU de **36 chunks** en escritorio (**9 en DOS**), prefetch, generación
  incremental con presupuesto por frame, LOD y faldones.
- Persistencia por chunk: visitas, balizas, objetos, NPCs y enemigos en una
  tabla de 1.024 registros (256 en DOS).
- Viaje rápido a balizas, automapa de chunks, HUD de streaming y guardado v3
  little-endian con CRC FNV-1a y bloque extra.

---

## 5. Juego y vertical slice (`src/game`)

### Scripting y navegación

- **VM de bytecode** (`mw_script`): pila de 32 valores, 256 B de datos,
  eventos, saltos relativos, `EMIT` y límite de pasos determinista.
- **Navegación A*** (`mw_nav`): rejilla 32×32, 4 vecinos, desempate estable,
  sin asignación dinámica.

### RPG (`mw_rpg`)

- Vida, aguante, maná, oro, pociones, arma, armadura, hechizo, XP, nivel,
  bajas, charlas, llaves y reliquias.
- Botín determinista: oro, poción, arma o reliquia.
- Armas: puños, daga y espada; daño creciente y coste de aguante.
- Subida de nivel con vida/aguante máximos y relleno.
- Muerte con reaparición en baliza y mitad de vida/oro.
- Diálogo con 4 tipos de NPC: aldeano, mercader, guardia y anciano.
- Compra de pociones por 10 de oro y páginas de rumor.
- Inventario/estado con `I`; uso de poción con `U` o clic y curación con
  `1` o clic (gasta maná). La armadura reduce el daño y el hechizo se aprende
  al subir de nivel. El estado extra viaja al final del guardado con
  compatibilidad hacia atrás.

### Poblado e interiores (`mw_town`, `mw_interior`)

- **7 casas** deterministas en anillo alrededor del spawn, con modelos MDL3.
- **6 vecinos** con rutina diaria: casa, mercado, plaza y paseo según la hora
  del mundo (un día dura 12 minutos reales y empieza a las 09:00).
- El anciano permanece en la plaza y ofrece la misión; mercader, guardia y
  aldeanos tienen diálogo contextual.
- Colisión global por edificio y puertas transitables.
- Posada/interior con sectores y portales, mercader y salida con `H`.
- Guardado dentro usa la pose exterior.

### Misiones y diario (`mw_quest`)

- Misión encadenada: hablar con el anciano → aceptar → entrar en la mazmorra
  → derrotar al jefe → volver a cobrar oro y XP.
- Estados `NONE`, `ACTIVE`, `READY` y `DONE`; no se puede cobrar dos veces.
- Diario con `J`: título, estado, objetivo, recompensa y estado del jefe.
- Serialización portable de 16 bytes dentro del bloque extra.

### Mazmorra (`mw_dungeon`)

- Layout determinista de **5–7 salas por planta** en rejilla 3×3, pasillos y
  portales.
- **Dos plantas** conectadas por escalera: planta superior y cripta inferior,
  cada una con su propio layout y estado persistente.
- Colisión por rectángulos transitables y margen de seguridad.
- **Cofres** con botín y estado de saqueado.
- **Enemigos** interiores con combate, daño por proximidad y recompensa;
  persecución con A* por la rejilla de la mazmorra.
- **Jefe** en la cámara del tesoro, con vida propia, varias fases visuales y
  recompensa; derrotarlo completa la misión.
- **Trampas de pinchos** de un solo uso: 6–10 de daño.
- **Puerta cerrada con llave** en la rama de una sala hoja; la llave aparece en
  otra sala accesible. `H` recoge la llave y abre la puerta.
- Puertas con llave animadas al abrirse (estado persistente).
- `--focus door|key|trap|boss|stairs` coloca la cámara delante del elemento
  para capturas y depuración; `--floor 0|1` elige la planta.
- HUD con planta, salas, cofres, llaves, vida del jefe, vida, aguante y oro.
- Estado persistente: cofres, enemigos, puertas, llaves, trampas, jefe y
  planta activa.

---

## 6. Entrada y UI

- Acciones abstractas (`MW_ACT_*`) desacopladas de las teclas.
- **Teclado**: WASD, flechas, `Q`/`E`, `Shift`, `Espacio`, `F1`, `Tab`, `Esc`,
  `F`, `R`, `G`, `H`, `I`, `J`, `U`, `M`, `T`, `F5`, `F9`, `1`–`3`, `N`.
- **Ratón** en escritorio:
  - posición en píxeles del framebuffer,
  - botón izquierdo/derecho,
  - clic en botones de diálogo, inventario, diario y pausa, con resaltado al
    pasar el cursor,
  - cierre de la automapa y del diario con un clic.
- **Menú de pausa** (`Esc` en la escena 5): continuar, guardar, cargar o salir;
  bloquea el mundo mientras está abierto y es navegable con ratón.
- HUD de texto, barras de vida/aguante, mensajes contextuales y marcadores de
  mapa.

---

## 7. Audio

- 9 efectos procedurales: paso, ataque, impacto, daño, botín, poción, puerta,
  subida de nivel y magia.
- Backend Win32: síntesis de WAV PCM 8 bits mono a 11025 Hz en buffers
  estáticos, mezcla en un anillo de 3 buffers con `waveOut` y música procedural
  de fondo (arpegio menor con bajo).
- Los efectos se mezclan con la música; ya no se cortan entre sí.
- El juego arranca **en silencio**: `N` activa el audio (efectos y música);
  `--mute` sigue forzando el arranque silenciado.
- MS-DOS: los eventos se traducen a bips del altavoz de PC mediante el PIT
  (canal 2); el modo interactivo los reproduce y los apaga al terminar.
- Headless: el sink de prueba contabiliza eventos, sin hardware.
- Falta un sink Sound Blaster/AdLib y música en DOS.

---

## 8. Persistencia

- Guardado **v3** little-endian con CRC FNV-1a en `MW3D.SAV`.
- Cabecera versionada, registros de streaming y bloque extra.
- Bloque extra:
  - **40 bytes** de RPG,
  - **48 bytes** de mazmorra de la planta 0 (versión 2),
  - **16 bytes** de misión,
  - **48 bytes** de mazmorra de la planta 1 (versión 2),
  - **1 byte** de planta activa,
  - se aceptan guardados antiguos de 24 bytes de mazmorra (versión 1) y sin
    misión o sin segunda planta.
- Guardar/cargar con `F5`/`F9`; dentro de interiores o mazmorra se guarda la
  pose exterior.
- Rechazo de archivos corruptos por CRC y validación de contadores.

---

## 9. Herramientas y assets

- `tools/mw_conv.py`: glTF/GLB, OBJ, MD2, MD3 e IQM → MDL3.
- `tools/mw_texgen.py`: imagen → textura 8bpp `.mwtex` con paleta fija.
- `tools/mw_pack.py`: empaqueta assets en `.mwpk` (opcional RLE o LZSS) y
  valida un pack con `--list`. Formato documentado en [`PAQUETES.md`](PAQUETES.md).
- `tools/build_model_assets.py`, `tools/gen_world_models.py`,
  `tools/gen_demo_model.py` y `tools/ppm2png.py`.
- Assets incluidos: modelos demo, trooper y ambulancia; casas y props del mundo
  vivo; `DEMO.MDL` para DOS.
- Scripts de build para Windows y DOS en `scripts/`.
- **Editor de proyectos** (`build/motor3d_editor.exe`): GUI Win32 nativa con
  vista previa viva de los 5 tipos (streaming, planetas, mazmorra, poblado e
  interior), cámara interactiva (arrastrar = yaw/pitch, rueda = zoom),
  validación de rangos, duplicar, exportar PPM y `.bat` con los argumentos
  reales del proyecto (`--seed`, `--light`, `--weather`, `--yaw`, `--pitch`,
  `--floor`, `--inside-kind`). Campos: nombre, semilla, radio, slots,
  variante, clima, hora, yaw, pitch y distancia (`MWPROJ 1`, compatible con
  archivos antiguos). CLI: `--list`, `--create`, `--delete`, `--duplicate`,
  `--validate`, `--args`, `--render` (5 tipos) y `--selftest` (roundtrip,
  CRLF, rangos, argumentos, renders deterministas y PPM). Detalle en
  [`PLAN_RONDA_9.md`](PLAN_RONDA_9.md).

---

## 10. Compilación y pruebas

```bat
mingw32-make -B all        :: escritorio + planeta + modelos
mingw32-make headless      :: capturas y tests
mingw32-make test          :: batería completa
mingw32-make -B -f Makefile.dos
```

Tests automáticos:

| Test | Cobertura |
|---|---|
| `--selftest` | punto fijo, trigonometría, arena, ruido, mundo, regiones y matrices |
| `--modeltest` | cabecera MDL3, triángulos, frames y vértices |
| `--fuzztest` | MDL3 y guardado v3 truncados/corruptos sin desbordar |
| `--planettest` | vuelta completa y regreso al inicio |
| `--cachetest` | reutilización de la caché de parches |
| `--systemtest` | cambio de planeta y rebase del origen |
| `--flighttest` | despegue, descenso y aterrizaje |
| `--streamtest` | streaming, 10.000 u, rebase, entidades y guardado |
| `--rpgtest` | stats, botín, niveles, muerte y serialización |
| `--questtest` | oferta, jefe, recompensa, anti-duplicado y serialización |
| `--scripttest` | VM de bytecode: pila, datos, ramas, bucle, eventos y límites |
| `--navtest` | A*: camino mínimo, rodeo, sin ruta, determinismo y límites |
| `--audiotest` | eventos, mute, sink y efectos inválidos |
| `--towntest` | poblado, rutinas de vecinos, puertas, interior y guardado |
| `--dungeontest` | layout, escaleras, jefe, cofres, puertas y guardado |
| `--streamflow` | escena 5 real con guardado, viaje, carga y clic de ratón |
| `editor --selftest` | 5 tipos de proyecto, parser/CRLF, rangos, args de lanzamiento, previews reales y PPM |

Comandos útiles:

```bat
build\motor3d.exe --scene 5
build\motor3d.exe --scene 5 --town --shot build\town_gl.ppm --frames 60
build\motor3d.exe --scene 5 --town --npcfocus 0 --shot build\npc_gl.ppm --frames 60
build\motor3d.exe --scene 5 --dungeon --shot build\dungeon_gl.ppm --frames 60
build\motor3d.exe --scene 5 --dungeon --floor 1 --shot build\cripta_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus door --shot build\door_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus key --shot build\key_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus trap --shot build\trap_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus boss --shot build\boss_gl.ppm --frames 60
build\motor3d.exe --scene 5 --focus stairs --shot build\stairs_gl.ppm --frames 60
build\motor3d.exe --scene 5 --inv --shot build\inv_gl.ppm --frames 60
build\motor3d.exe --scene 5 --talk --shot build\dialogo_gl.ppm --frames 60
build\motor3d.exe --scene 5 --quest --journal --shot build\diario_gl.ppm --frames 60
build\motor3d.exe --scene 5 --town --pause --shot build\pausa_gl.ppm --frames 60
python tools\mw_pack.py build\assets.mwpk --rle assets\models\demo.mdl
build\motor3d.exe --scene 3 --pack build\assets.mwpk
build\motor3d.exe --scene 5 --mute
build\mw3d_headless.exe --scene 5 --player --dungeon --frames 60 --out build\mazmorra.ppm

:: Win32: semilla/camara/kind de proyecto (los usan el editor y su .bat)
build\motor3d.exe --scene 5 --town --seed 4242 --light 15 --weather rain
build\motor3d.exe --scene 5 --inside --inside-kind 0 --seed 77 --yaw 512
build\motor3d.exe --scene 5 --dungeon --floor 1 --seed 99
build\motor3d.exe --scene 2 --seed 777

:: Editor (GUI si no se pasa comando)
build\motor3d_editor.exe --create town mi_pueblo 4242
build\motor3d_editor.exe --validate projects\mi_pueblo.mwproj
build\motor3d_editor.exe --args projects\mi_pueblo.mwproj
build\motor3d_editor.exe --duplicate mi_pueblo mi_pueblo_2
build\motor3d_editor.exe --render projects\mi_pueblo.mwproj build\mi_pueblo.ppm
build\motor3d_editor.exe --selftest
```

---

## 11. Controles

| Tecla | Acción |
|---|---|
| `W A S D` | mover / volar |
| Flechas | girar y mirar |
| `Shift` | correr / turbo |
| `Espacio` | saltar / aterrizar |
| `Q` / `E` | subir / bajar (portales y vuelo) |
| `F` | volar/aterrizar; atacar en escena 5 |
| `R` | cambiar planeta activo |
| `G` | colocar baliza |
| `H` | interactuar: objeto, NPC, puerta, llave, cofre o salida |
| `I` | inventario / estado |
| `J` | diario de misiones |
| `U` | usar poción |
| `1` `2` `3` | opciones de diálogo |
| Ratón | botones de diálogo/inventario/diario; cerrar automapa o pausa |
| `N` | silenciar/reactivar audio |
| `M` | automapa |
| `T` | viaje rápido a baliza |
| `F5` / `F9` | guardar / cargar |
| `Tab` | cambiar de escena |
| `F1` | vuelo libre |
| `Esc` | salir; en la escena 5 abre/cierra el menú de pausa |

---

## 12. Limitaciones conocidas y siguientes fases

- **Mazmorras**: dos plantas y jefe implementados; faltan puertas animadas,
  pathfinding de enemigos y más variantes de jefe.
- **NPCs**: rutinas diarias básicas y diálogo contextual; faltan pathfinding,
  percepción, combate y persistencia individual.
- **RPG**: inventario/equipo completo, tiendas con precios variables, magia,
  facciones y crimen pendientes.
- **Streaming**: la generación es procedural en el hilo principal con
  presupuesto incremental; no hay carga asíncrona desde disco/pack.
- **Audio**: música procedural y mezcla en Win32; bips de PC speaker en DOS;
  falta Sound Blaster/AdLib y música en DOS.
- **UI**: menús completos y mapa interactivo pendientes; el diario y la pausa
  ya son modales con ratón.
- **Colisión**: rectángulos/cajas, sin colisión fina de paredes ni esquinas.
- **Ports**: PS1 tiene bring-up compilado (software→VRAM, pad, perfil de
  memoria); faltan backend GPU con OT, memory card, CD y audio SPU. Dreamcast,
  N64 y Saturn siguen pendientes; Vulkan no compilado.

El diseño técnico está en [`ARQUITECTURA.md`](ARQUITECTURA.md); el estado por
subsistema, en [`ROADMAP.md`](ROADMAP.md).
