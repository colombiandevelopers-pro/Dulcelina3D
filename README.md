# MOTOR3D — núcleo de motor 3D retro multiplataforma (C99)

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](LICENSE)

Arquitectura inicial de un motor 3D estilo **Yeti3D evolucionado**, pensada
para escritorio moderno y para consolas de 32/64 bits (PS1 como piso de
hardware). Está basada en la documentación de `documentos/motor3d diseño
inicial.txt`: punto fijo, memoria estática, rasterizador por software,
mundo de celdas con rampas, sectores/portales, billboards y HAL gráfico.

**Estado:** compila y se ejecuta en **Windows x64** y en **MS-DOS (32 bits)**
con cuatro demos jugables, el mundo vivo de escritorio y el mundo grande con
streaming. En escritorio hay un
**backend OpenGL 3.3 por hardware** (shaders + instancing, con fallback 1.1 y
software):

1. **Isla procedural** — terreno por celdas con 4 alturas, mar animado,
   árboles billboard, niebla, física con gravedad y salto.
2. **Portales/Sectores** — tres habitaciones conectadas por portales con
   recorte convexo recursivo (occlusion culling sin coste de GPU).
3. **Sistema de mini planetas** — tres esferas caminables con montañas,
   mar y cráteres. El planeta activo se
   mantiene siempre en el origen (0,0,0); al cambiar de planeta con `R` el
   universo se **rebasea** (origen flotante) y los demás se ven en el cielo.
   Caminas en línea recta, completas la vuelta y regresas a la baliza.
   Con `F` despegas en **vuelo libre 6DOF**, viajas entre las tres esferas y
   aterrizas con `Espacio` o `F`: una transición de 0,9 s acerca la cámara a la
   superficie, rebasea el origen al nuevo planeta y devuelve el control a pie.
4. **Galería de modelos 3D (MDL3)** — carga binaria cero-copia, vértices
   `int16`, UV por triángulo en 1/16 de texel, keyframes, iluminación horneada,
   texturas externas `.mwtex` y arena estática. La galería incluye `demo.mdl`,
   `trooper.mdl` (MD2 + PCX) y `br_ambulance.mdl` (MD3 + 5 texturas JPG),
   convirtiendo **glTF 2.0 (.gltf/.glb), OBJ, MD2, MD3 e IQM** con
   `tools/mw_conv.py`; el runtime nunca parsea esos formatos. Ver
   [`docs/FORMATOS_3D.md`](docs/FORMATOS_3D.md).
5. **Mundo vivo de escritorio** — pueblo con carretera en anillo, 11 casas,
   8 coches/furgonetas siguiendo una ruta, 12 personas caminando, 3 barcos en
   el mar, un avión en círculo y un volcán con humo/lava. Todo con modelos
   MDL3; el hardware usa **instancing** y un **shader de agua** con efecto
   subacuático, partículas y niebla.
6. **Planetas grandes** — el sistema de escritorio usa radios 120/90/150 con
   caché de 384 parches; en MS-DOS mantiene 30/24/34 para conservar memoria y
   velocidad.
7. **Mundo streaming estilo Daggerfall** — terreno procedural sin límite fijo:
   una caché LRU de 36 chunks mantiene solo la ventana alrededor del jugador,
   con generación incremental, prefetch, LOD y faldones. Las posiciones usan
   **coordenadas globales de 64 bits** (`mw_worldpos`) y el origen se rebasea al
   cruzar cada chunk. El estado por chunk (visitas, balizas, cofres, NPCs y
   enemigos) persiste y se guarda en un binario **v3 little-endian con CRC**.
8. **Vertical slice RPG** — vida, aguante, oro, pociones, arma, XP, niveles y
   botín; diálogo con NPCs; enemigos persistentes y combate cuerpo a cuerpo;
   muerte con reaparición en baliza; inventario/estado en `I` y guardado del
   estado RPG como bloque extra del guardado v3.
9. **Poblados e interiores** — pueblo determinista de 7 casas alrededor de la
   plaza, modelos MDL3, colisión, puertas transitables e interior renderizado
   con sectores/portales. Dentro hay un mercader con diálogo y venta de pociones;
   salir con `H` devuelve al exterior.
10. **Mazmorras modulares** — mazmorra determinista de 5–7 salas por planta en
   rejilla 3×3, conectadas por pasillos y portales, con colisión por rectángulos
   transitables, cofres, enemigos interiores, trampas de pinchos, una puerta
   cerrada con llave y dos plantas unidas por escalera. Cada planta tiene su
   jefe; derrotarlo completa la misión del anciano. Se entra con `H`, se
   saquea/ataca/abre con `H`/`F` y se sale con `H`; cofres, enemigos, puertas,
   llaves, trampas, jefes, planta activa y misión persisten en el guardado.
11. **Interfaz con ratón, misiones y audio** — menús de diálogo e inventario con botones
   clicables, resaltado al pasar el cursor y cierre de la automapa y del diario con clic.
    Efectos procedurales (pasos, golpes, botín, puertas, pociones, nivel y
    magia) y música de fondo, mezclados con `waveOut` en Win32; `N` silencia o
    reactiva.
12. **Editor de proyectos 2.0** — `build/motor3d_editor.exe`: vista previa viva
    con el motor para los 5 tipos (streaming, planetas, mazmorra, poblado e
    interior), cámara interactiva (arrastrar/rueda), validación, duplicado,
    exportación PPM y `.bat` que reproduce semilla, luz, clima y cámara del
    proyecto (`--seed`, `--light`, `--weather`, `--yaw`, `--pitch`, `--floor`,
    `--inside-kind`). Ver [`docs/PLAN_RONDA_9.md`](docs/PLAN_RONDA_9.md).

La selección de backend es automática: OpenGL 3.3 (shaders + instancing) →
OpenGL 1.1 → rasterizador software. `--renderer` permite forzarlo.

![Isla procedural](docs/img/01_isla.png)
![Portales](docs/img/03_portal_a.png)
![Sistema planetario](docs/img/08_planeta.png)
![Otro planeta activo](docs/img/12_sistema_b.png)
![Vuelta completa](docs/img/10_planeta_retorno.png)
![Vuelo entre planetas](docs/img/13_vuelo.png)
![Modelo MDL3 convertido desde OBJ](docs/img/15_modelo.png)
![Galería de modelos con texturas y OpenGL](docs/img/16_galeria_gl.png)
![Mundo vivo con OpenGL, instancing y shader de agua](docs/img/17_mundo_vivo_gl.png)
![Mundo vivo con el rasterizador software](docs/img/18_mundo_vivo_sw.png)
![Modo subacuático con niebla y shader de agua](docs/img/19_underwater.png)
![Mundo streaming: terreno grande con árboles y chunks](docs/img/20_streaming.png)
![Automapa de chunks y balizas](docs/img/21_streaming_map.png)
![Viaje largo con cargas/descargas y coordenadas globales](docs/img/22_streaming_travel.png)
![Inventario y estado RPG](docs/img/23_inventory.png)
![Diálogo con un mercader](docs/img/24_dialog.png)
![Enemigo salteador y HUD de combate](docs/img/25_enemy.png)
![Casa del poblado con puerta](docs/img/26_town.png)
![Interior de la posada con mercader](docs/img/27_interior.png)
![Mazmorra modular con salas y portales](docs/img/28_dungeon.png)
![Enemigo y cofre en una sala de mazmorra](docs/img/29_dungeon_enemy.png)
![Poblado con OpenGL 3.3 e instancing](docs/img/30_town_gl.png)
![Mazmorra con OpenGL 3.3 y regiones/stencil](docs/img/31_dungeon_gl.png)
![Inventario con botones de ratón en OpenGL](docs/img/32_ui_inventory_gl.png)
![Diálogo con botones de ratón en OpenGL](docs/img/33_ui_dialog_gl.png)
![Mazmorra con llaves, trampas y puerta cerrada](docs/img/34_dungeon_features_gl.png)
![Puerta cerrada con llave en OpenGL](docs/img/35_dungeon_door_gl.png)
![Llave recogible en una sala](docs/img/36_dungeon_key_gl.png)
![Trampa de pinchos y enemigo](docs/img/37_dungeon_trap_gl.png)
![Jefe de la mazmorra con vida propia](docs/img/38_dungeon_boss_gl.png)
![Escalera entre plantas de la mazmorra](docs/img/39_dungeon_stairs_gl.png)
![Cripta inferior con su propio jefe](docs/img/40_dungeon_crypt_gl.png)
![Diario de misiones con recompensa](docs/img/41_quest_log_gl.png)
![Vecino con rutina diaria en el poblado](docs/img/42_town_npc_gl.png)
![Diálogo con el anciano de la plaza](docs/img/43_town_npc_dialog_gl.png)
![Menú de pausa con ratón](docs/img/44_pause_menu_gl.png)

## Validación

| Plataforma | Compilador / ejecución | Estado |
|---|---|---|
| Windows x64 | MinGW-w64 GCC 15.2 | ✅ 320×200 software, ~53 FPS, ~2.000 triángulos |
| Windows x64 + OpenGL | MinGW-w64 GCC 15.2 / WGL | ✅ GL 3.3 compatibility: shaders, instancing, agua y HUD |
| Galería de modelos | Windows x64 / OpenGL / software | ✅ demo + trooper (MD2) + ambulancia (MD3, 5 texturas) |
| Mundo vivo | Windows x64 / OpenGL / software | ✅ casas, coches, personas, barcos, avión, volcán y partículas |
| Mundo streaming | Windows x64 / headless | ✅ s64, rebase, 10.000 u, entidades, guardado v3 con CRC |
| Vertical slice RPG | Windows x64 / headless | ✅ misión encadenada, botín, diálogo, combate y persistencia |
| Interfaz con ratón | Windows x64 | ✅ botones en diálogo/inventario/diario y cierre de mapa |
| Audio procedural | Windows x64 / MS-DOS | ✅ SFX y música con waveOut; bips de PC speaker en DOS; mute con `N` |
| Poblados e interiores | Windows x64 / headless | ✅ casas, rutinas de vecinos, colisión, puertas y guardado |
| Mazmorras modulares | Windows x64 / headless | ✅ dos plantas, escalera, jefe, cofres, trampas, puertas con llave y persistencia |
| Ruta OpenGL de escritorio | Windows x64 | ✅ casas instanciadas, interiores y mazmorras con stencil |
| Planeta grande | Windows x64 / headless | ✅ radios 120/90/150; vuelta completa en 6470 frames |
| MS-DOS (DJGPP i586, 32 bits) | DJGPP GCC 12.2 + CWSDPMI | ✅ VGA Mode 13h, 320×200, 40–53 FPS en DOSBox Pure |
| Mini planeta | Windows / headless | ✅ vuelta completa: 754 u recorridas, regreso a 2 u del inicio |
| Sistema de planetas | Windows x64 / MS-DOS | ✅ 3 cuerpos, rebase del activo al origen y `R` para cambiar |
| Vuelo y aterrizaje | Windows / MS-DOS / headless | ✅ despegue, vuelo 6DOF, descenso de 0,9 s y rebase al planeta destino |
| Modelos MDL3 | Windows / MS-DOS / headless | ✅ carga desde arena, keyframes, UV 1/16, texturas y dibujo cero-copia |
| Conversor de PC | Python 3 | ✅ glTF/GLB, OBJ, MD2, MD3 e IQM -> MDL3 |
| PS1 (PSn00bSDK) | mipsel-none-elf GCC 12.3 | ✅ PS-EXE de ~1,17 MB; bring-up software→VRAM; backend GPU 🔜 |
| Dreamcast / N64 | KallistiOS / libdragon | 🔜 misma API HAL, backend pendiente |
| Vulkan | MinGW-w64 + cabeceras Vulkan (`VKINC`) | ⚙️ opcional: `mingw32-make VULKAN=1`; por defecto se compila solo software + OpenGL |

Reproducido en MS-DOS real (emulado) con DOSBox Pure a través de RetroArch:

![MS-DOS](docs/img/06_dos_isla.png)
![Sistema planetario en MS-DOS](docs/img/11_dos_planeta.png)
![Vuelo en MS-DOS](docs/img/14_dos_vuelo.png)

## Compilar y ejecutar

El proyecto usa el toolchain compartido de este equipo. Las rutas se pueden
sobreescribir (`MINGW=...`, `DJGPP=...`).

### Windows x64

```powershell
# desde D:\proyectos\motor3D
powershell -File scripts/build_windows.ps1

.\build\motor3d.exe                 # demo con ventana 960x600 y OpenGL
.\build\motor3d_planeta.exe         # ejecutable dedicado al sistema de mini planetas
.\build\motor3d_modelos.exe         # galería de modelos con texturas (OpenGL)
.\build\motor3d.exe --scene 4       # mundo vivo: pueblo, tráfico, mar y volcán
.\build\motor3d.exe --scene 5       # mundo grande con streaming y guardado
.\build\motor3d.exe --renderer sw   # fuerza el rasterizador por software
.\build\motor3d_modelos.exe --renderer sw
.\build\motor3d_modelos.exe --shot build\galeria.ppm --frames 60
.\build\motor3d.exe --scene 4 --shot build\mundo_vivo.ppm --frames 90
.\build\motor3d.exe --scene 5 --shot build\streaming.ppm --frames 120
.\build\motor3d.exe --scene 5 --town --shot build\town_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --town --npcfocus 0 --shot build\npc_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --dungeon --shot build\dungeon_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --dungeon --floor 1 --shot build\cripta_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --focus boss --shot build\boss_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --focus stairs --shot build\stairs_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --inv --shot build\inv_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --talk --shot build\dialogo_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --quest --journal --shot build\diario_gl.ppm --frames 60
.\build\motor3d.exe --scene 5 --mute   # arranca sin audio
.\build\mw3d_headless.exe --selftest
.\build\mw3d_headless.exe --modeltest
.\build\mw3d_headless.exe --streamtest
.\build\mw3d_headless.exe --rpgtest
.\build\mw3d_headless.exe --questtest
.\build\mw3d_headless.exe --audiotest
.\build\mw3d_headless.exe --towntest
.\build\mw3d_headless.exe --dungeontest
.\build\mw3d_headless.exe --streamflow
.\build\mw3d_headless.exe --planettest
.\build\mw3d_headless.exe --cachetest
.\build\mw3d_headless.exe --systemtest
.\build\mw3d_headless.exe --flighttest
.\build\mw3d_headless.exe --scene 1 --out build\shot_portal.ppm --cam -8,2,-4,721,0
.\build\mw3d_headless.exe --scene 2 --out build\planeta.ppm
.\build\mw3d_headless.exe --scene 3 --out build\modelo.ppm
.\build\mw3d_headless.exe --scene 3 --model assets\models\mi_modelo.mdl --out build\mi_modelo.ppm
.\build\mw3d_headless.exe --scene 5 --player --frames 600 --forward --run --out build\streaming.ppm
.\build\mw3d_headless.exe --scene 5 --player --map --mark --out build\streaming_mapa.ppm
.\build\mw3d_headless.exe --scene 5 --player --frames 180 --inv --out build\inventario.ppm
.\build\mw3d_headless.exe --scene 5 --player --frames 180 --talk --out build\dialogo.ppm
.\build\mw3d_headless.exe --scene 5 --player --enemy --frames 60 --out build\enemigo.ppm
.\build\mw3d_headless.exe --scene 5 --player --town --frames 60 --out build\poblado.ppm
.\build\mw3d_headless.exe --scene 5 --player --inside --frames 60 --out build\interior.ppm
.\build\mw3d_headless.exe --scene 5 --player --dungeon --frames 60 --out build\mazmorra.ppm
```

El renderer de escritorio se elige con `--renderer gl|opengl|sw|software`
(por defecto intenta OpenGL y cae a software si no hay contexto). `--vsync 0`
desactiva la sincronización vertical y `--shot ruta.ppm --frames N` captura el
framebuffer (incluido el HUD) y sale: es útil para validar el backend de
hardware sin depender de capturas de pantalla. `--fixedstep` fija `dt = 1/60 s`
(como el headless) para que las capturas sean reproducibles entre backends.
`--renderer vulkan` usa Vulkan solo si el ejecutable se compiló con
`mingw32-make VULKAN=1`; si no, avisa y usa OpenGL. `--underwater` coloca la cámara bajo el mar en la escena 4 para probar
la niebla/tinte subacuático. En la escena 5, `--inside`, `--dungeon`, `--inv`,
`--talk` y `--quest` arrancan directamente en la posada, la mazmorra, el
inventario, un diálogo o la misión aceptada; `--floor 0|1` elige la planta,
`--focus door|key|trap|boss|stairs` enfoca un elemento de la mazmorra,
`--npcfocus N` coloca la cámara delante de un vecino, `--pause` abre el menú de
pausa, `--mute` desactiva el audio, `--light N` fuerza el nivel de luz global
(0..15) del ciclo día/noche, `--torch N` regula la antorcha del jugador y
`--weather clear|rain|snow` elige el clima. Para proyectos del editor:
`--seed N` fija la semilla (mundo/poblado/mazmorra/planetas), `--yaw N` y
`--pitch N` la orientación inicial de la cámara e `--inside-kind 0|1` elige
casa o posada con `--inside`.

El **editor de mapas** es lo que abre `build/motor3d_editor.exe` por defecto.
Un mapa (`maps/*.mwmap`, texto `MWMAP 1`) son salas (sectores), portales
entre salas pegadas y objetos (inicio, salida, cofres, enemigos, jefe, llaves,
puertas, trampas, escaleras, luces, PNJ):

- Planta 2D a la izquierda: `R` dibuja salas arrastrando, `P` crea un portal
  con un clic en la pared común, `O` coloca el objeto elegido en la barra y
  `V` selecciona, mueve y redimensiona con los tiradores. Rueda = zoom, botón
  derecho = desplazar o menú contextual, doble clic = poner la cámara 3D ahí.
- Vista 3D en vivo arriba a la derecha (arrastrar = mirar, rueda o W/S =
  avanzar) y panel de propiedades con texturas, tamaños y alturas.
- Deshacer/rehacer (`Ctrl+Z`/`Ctrl+Y`, 100 pasos), duplicar (`Ctrl+D`),
  imán a rejilla (`G`), comprobación del mapa en vivo y aviso de cambios sin
  guardar. `F1` muestra la guía rápida.
- **Archivo > Importar ejemplo** carga los mapas de las demos: portales de la
  escena 1, casa, posada y los dos pisos de la mazmorra. La primera vez se
  escriben también en `maps/ejemplo_*.mwmap`. Abrir un `.mwproj` de mazmorra
  o interior lo convierte en mapa.
- `F5` (Probar) abre el mapa en el motor: `build\motor3d.exe --map maps\x.mwmap`.

El **editor de proyectos** (`motor3d_editor.exe --projects`, o el botón
*Proyectos...* del editor de mapas) tiene GUI Win32 con vista previa viva de
los 5 tipos (arrastrar = girar, rueda = zoom, exportar PPM, duplicar, `.bat`
con los parámetros del proyecto) y modo CLI:

```powershell
build\motor3d_editor.exe --selftest
build\motor3d_editor.exe --list
build\motor3d_editor.exe --create town mi_pueblo 4242
build\motor3d_editor.exe --args projects\mi_pueblo.mwproj
build\motor3d_editor.exe --validate projects\mi_pueblo.mwproj
build\motor3d_editor.exe --render projects\mi_pueblo.mwproj build\mi_pueblo.ppm
build\motor3d_editor.exe --duplicate mi_pueblo mi_pueblo_2
build\motor3d_editor.exe --delete mi_pueblo
build\motor3d_editor.exe maps\mi_mapa.mwmap            # abre un mapa
build\motor3d_editor.exe --map-export-examples maps     # escribe los ejemplos
build\motor3d_editor.exe --map-validate maps\mi_mapa.mwmap
build\motor3d_editor.exe --map-render maps\mi_mapa.mwmap build\mapa.ppm [x z yaw [pitch]]
build\motor3d_editor.exe --gui-test build\gui.bmp       # prueba de interfaz
```

La **versión de escritorio usa aceleración por hardware** por defecto:
OpenGL 3.3 con shaders, instancing y stencil. Las casas del poblado se dibujan
con `glDrawArraysInstanced`, y los interiores/mazmorras usan el recorte por
regiones con stencil del backend GL. `--renderer sw` queda para validar el
rasterizador de referencia o equipos sin contexto.

La escena 3 es una galería: carga todos los modelos de `assets/models` con
textura (`demo.mdl`, `trooper.mdl`, `br_ambulance.mdl`) y los reparte sobre una
rejilla. La escena 4 es el mundo vivo: carga además `assets/models/world/*.mdl`
(casa, coche, avión, barco) y usa `trooper`/`ambulancia` como peatones y
furgonetas. El tamaño de la arena de modelos es 1,5 MB en escritorio (96 KB en
MS-DOS, donde solo se carga `DEMO.MDL`). La escena 5 es el mundo streaming:
terreno procedural de 64 u por chunk, árboles y rocas billboard, cofres, NPCs
con diálogo, enemigos persistentes, un poblado con casas y vecinos con rutina
diaria, una posada interior y una mazmorra de dos plantas con jefe, automapa,
viaje rápido, misión, diario, combate e inventario; no necesita ningún asset
externo salvo el modelo de casa. Las coordenadas del HUD son
globales de 64 bits y el origen se rebasea en cada frontera de chunk.

### Formatos 3D y texturas (conversor de PC)

El runtime solo lee binario `MDL3` y texturas `MWTX`. La conversión se hace
offline:

```powershell
mingw32-make models        # demo + trooper + ambulancia + mundo vivo + texturas
mingw32-make convtest      # pruebas con OBJ/glTF/GLB/MD2/MD3/IQM sintéticos
python tools/mw_conv.py mi_modelo.glb -o assets/models/mi_modelo.mdl --tex 11
python tools/mw_conv.py personaje.md2 --scale 0.0254 --anim Walk --tex 12 --tex-size 128
python tools/mw_texgen.py textura.jpg -o assets/models/textura.mwtex --size 128
python tools/mw_conv.py arma.md3 --tex-map assets/models/arma/textures.json
```

`mw_texgen.py` reduce la imagen y la cuantiza a la paleta fija del motor; genera
un índice 8bpp que usan tanto el rasterizador software como el backend OpenGL
(este lo sube como RGBA). Para MD3 con varios materiales, `--tex-map` recibe un
JSON `{ "nombre_sin_extension": indice_textura }` y el conversor marca cada
triángulo con su textura (flag `4` + byte `pad`). El detalle completo está en
[`docs/FORMATOS_3D.md`](docs/FORMATOS_3D.md).

### MS-DOS (DJGPP 32 bits)

```powershell
powershell -File scripts/build_dos.ps1

# Resultado:
#   build/dos/MW3D.EXE       -> demo interactiva (VGA 13h)
#   build/dos/MW3DSHOT.EXE   -> autotest, escribe SHOT.PPM y sale
#   build/dos/CWSDPMI.EXE    -> host DPMI
#   build/dos/MW3D.conf      -> plantilla DOSBox / DOSBox Pure
#   build/dos/PLANETA.conf   -> arranque directo en el sistema planetario
#   build/dos/FLIGHT.conf    -> autotest de vuelo, escribe FLIGHT.PPM
#   build/dos/DEMO.MDL       -> modelo MDL3 de la escena 3
```

En DOSBox / DOSBox Pure: cargar `build/dos/MW3D.conf` (el `autoexec` monta la
carpeta como `C:` y arranca `MW3D.EXE`). También se puede lanzar el `.EXE`
directamente en DOS real; el stub de DJGPP carga `CWSDPMI.EXE` si está junto
al ejecutable (o se arranca `CWSDPMI` antes). Para arrancar en el planeta:

```powershell
# editar MW3D.conf o desde el prompt de DOS
C> MW3D.EXE -scene 2
```

> `mount C .` toma el directorio de trabajo del proceso. Si lanzas RetroArch a
> mano, entra primero en `build/dos` (o usa `scripts/build_dos.ps1` y el
> `autoexec` del `.conf`):
>
> ```powershell
> cd D:\proyectos\motor3D\build\dos
> C:\RetroArch-Win64\retroarch.exe -L C:\RetroArch-Win64\cores\dosbox_pure_libretro.dll MW3D.conf
> ```
>
> `MW3DSHOT.conf` hace lo mismo con `MW3DSHOT.EXE`, que escribe `SHOT.PPM` y
> sale: sirve como prueba automática del render DOS. `FLIGHT.conf` arranca ese
> autotest en la escena 2, entra en vuelo, sube y mira hacia abajo durante 80
> frames y escribe `FLIGHT.PPM` (usado para `docs/img/14_dos_vuelo.png`).

### PlayStation 1 (PSn00bSDK)

```powershell
mingw32-make -f Makefile.ps1
# Resultado: build/ps1/motor3d.exe (PS-EXE)
```

El primer hito de PS1 reutiliza el rasterizador software del motor y sube el
framebuffer 8bpp a VRAM como imagen 15bpp con doble buffer; el mando se mapea
a `mw_input`. El backend de archivos usa la BIOS (`open/read/lseek/close`)
para CD-ROM y memory card. El backend GPU con ordering table, el guardado
completo en memory card y el audio SPU están pendientes. Se puede sobreescribir
la ruta del SDK con `PSXSDK=...`.

### Pruebas

```powershell
mingw32-make test          # selftest + modelo + fuzz + vuelta + caché + sistema + vuelo + stream + rpg + audio + town + dungeon
mingw32-make tests         # quad/habitacion/paleta -> build/shots/test_*.ppm
mingw32-make convtest      # conversor: OBJ/glTF/GLB/MD2/MD3/IQM -> MDL3
mingw32-make gltest        # captura de la galería con el backend OpenGL
mingw32-make bench         # linea base de rendimiento + regresion de hashes
mingw32-make editor        # editor de proyectos (GUI Win32 + modo CLI)
mingw32-make editortest    # autotest del editor: 5 previews reales, parser, args, PPM
powershell -File scripts/ci.ps1   # build + tests + regresion + paridad SW/GL + build DOS
powershell -File scripts/parity.ps1 -Report   # paridad SW vs OpenGL sin fallar
```

`scripts/parity.ps1` captura las escenas 0, 2, 3, 4 y 5 con `--renderer sw` y
`--renderer gl` (`--fixedstep`, mismos frames), quita el HUD, reduce 4×4 para
anular el tramado de 8 bpp y compara con `tools/parity_check.py`. Imágenes y
diferencias quedan en `build/parity/` (`tools/ppm_strip_png.py` las une en un
PNG). Necesita ventana y OpenGL; en un equipo sin GPU usa `ci.ps1 -SkipParity`.

El agua sigue el mismo modelo en los dos backends: el rasterizador software la
difiere (`mw_render_set_defer` / `mw_render_end`) y la dibuja tras la geometría
opaca con mezcla por tramado 50 %; el shader de agua de OpenGL usa la misma
textura de paleta × `shade`, alfa 0,5 y niebla por vértice. Bajo el agua GL
conserva su sombreado propio.

El autotest cubre: aritmética 16.16, redondeo simétrico (`fx_round` negativo),
raíces y distancias largas (>181 u) en 2D/3D y normalización, identidades
trigonométricas, arena estática, ruido determinista, generación de mundo,
intersección de regiones convexas (portales), matrices, proyección sin
desbordamiento de geometría lejana y renderizado de un planeta de radio 150.
El **planet test** simula 6470 frames
caminando y corriendo: verifica que se cruza una vuelta completa
(`laps=1`) y que se regresa al inicio (`home < 5 u`). El **cache test**
renderiza varios frames en el planeta y comprueba que hay aciertos de caché.
El **flight test** despega, inicia el descenso y simula la transición completa
hasta volver al modo a pie con el planeta destino activo. El **rpg test**
prueba botín, niveles, pociones, muerte, reaparición y serialización. El
**audio test** verifica eventos, mute, sink y descarte de efectos inválidos. El
**town test** comprueba el poblado determinista, las puertas, la entrada a un
edificio, la salida y el guardado dentro. El **dungeon test** comprueba el
layout modular, los portales, la colisión, los cofres, los enemigos, las
puertas con llave, las trampas, la serialización de estado y el guardado dentro
de la mazmorra. El **stream test** carga la ventana de
chunks, viaja 10.000 unidades, rebasea el origen un millón de chunks, comprueba
la continuidad del terreno global, recoge objetos, habla con NPCs, derrota
enemigos, verifica que todo persiste al descargar y volver, prueba el viaje
rápido y valida el guardado v3 con bloque extra y CRC. El **stream flow** usa la
escena 5 real: baliza con `G`, compra en diálogo con clic de ratón, guardado con
`F5`, viaje rápido con `T`, teletransporte y carga con `F9`, comprobando posición
global y estado RPG.

```text
[rpgtest] estado, botin, niveles, muerte y serializacion
[rpgtest] OK (0 fallos)
[audiotest] eventos, mute y sink de audio
[audiotest] OK (0 fallos)
[towntest] poblado, puertas, interior y guardado
[towntest] OK (0 fallos)
[dungeontest] layout, cofres, enemigos, puertas, llaves, trampas y guardado
[dungeontest] OK (0 fallos)
PLANET TEST: laps=1 traveled=754 circ=754 home=2
PLANET TEST: OK (vuelta completa, regreso al inicio)
CACHE TEST: hits=287 misses=41
CACHE TEST: OK (reutiliza parches entre frames)
SYSTEM TEST: active 0->1->2 rebases 0->1->2
SYSTEM TEST: centros activos (0,0,0) (0,0,0) (0,0,0)
SYSTEM TEST: OK (planeta activo rebasado al origen)
FLIGHT TEST: flying=1 landing=1 frames=55 done=1
FLIGHT TEST: OK (despegue, descenso y aterrizaje)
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

`tests/vgatest.c` es una prueba mínima de VGA Mode 13h + `nearptr` para
validar el backend DOS en hardware/emulador.

## Controles

| Tecla | Acción |
|---|---|
| `W A S D` | mover / volar |
| Flechas | girar y mirar |
| `Shift` | correr / turbo de vuelo |
| `Espacio` | saltar (a pie) / aterrizar (en vuelo) |
| `Q` / `E` | subir / bajar (portales y vuelo) |
| `F` | entrar en vuelo (a pie) / aterrizar (en vuelo) |
| `R` | cambiar de planeta activo (solo a pie) |
| `G` | colocar baliza persistente (mundo streaming) |
| `H` | interactuar: objeto, NPC, puerta, llave, cofre o salida |
| `F` | atacar (mundo streaming) |
| `I` | inventario / estado RPG (mundo streaming) |
| `J` | diario de misiones (mundo streaming) |
| `U` | usar poción (mundo streaming) |
| `1` `2` `3` | opciones de diálogo (mundo streaming) |
| Ratón | clic en botones de diálogo/inventario y cerrar automapa o diario |
| `N` | activar / silenciar el audio (el juego arranca en silencio) |
| `M` | abrir/cerrar automapa (mundo streaming) |
| `T` | viaje rápido a la baliza más cercana (mundo streaming) |
| `F5` / `F9` | guardar / cargar partida (mundo streaming) |
| `Tab` | cambiar de escena (isla → portales → planetas → modelos → mundo vivo → streaming) |
| `F1` | vuelo libre (escenas planas) |
| `Esc` | salir (en la escena 5 abre/cierra el menú de pausa) |

En la **galería de modelos** (`Tab` hasta “MODELOS 3D (MDL3)”) se muestran los
tres modelos con textura sobre una rejilla, girando y animándose. `WASD` y las
flechas mueven la cámara libre; `Tab` cambia de escena y `Esc` sale.

En el **mundo vivo** (`Tab` hasta “MUNDO VIVO”) la cámara vuela sobre un pueblo
con carretera en anillo. Los coches/furgonetas recorren la ruta, las personas
caminan por la acera, los barcos navegan por el mar, el avión da vueltas y el
volcán emite humo y lava. Si desciendes por debajo del nivel del mar (`Q`/`E`
o volando), se activa la niebla/tinte subacuático. Los modelos se dibujan con
**instancing** en OpenGL 3.3 y caen a dibujo por modelo en software/GL1.

En el **sistema planetario**: camina con `WASD`, gira con las flechas, `R`
cambia el planeta activo (y rebasea el origen) y la baliza marca el inicio.
Al completar la vuelta aparece `¡VUELTA COMPLETA!` y sube el contador. El HUD
muestra el planeta activo, el progreso, la distancia al inicio y los rebases.

Pulsa `F` para despegar. En vuelo, `WASD` desplaza la nave, `Q`/`E` sube y baja,
las flechas orientan la nave en 6DOF y `Shift` activa el turbo. El HUD indica
velocidad, planeta más cercano y altura sobre su superficie. Si la altura es
menor que 8 u, `Espacio` o `F` inicia el aterrizaje; si no, avisa con
`ACERQUESE A UN PLANETA`. Durante 0,9 s la cámara interpola posición y base
(smoothstep), se rebasea el origen al planeta destino y se reaparece a pie.

En el **mundo streaming** (`Tab` hasta “MUNDO STREAMING”) caminas por un
terreno procedural de miles de unidades. La caché mantiene 36 chunks (9 en
MS-DOS) alrededor del jugador y va cargando/descargando al avanzar; el HUD
muestra chunks residentes, cargas, descargas, posición global, chunks visitados,
balizas y objetos, además de vida, aguante, oro, pociones y arma. `G` coloca una
baliza, `H` recoge un cofre o abre el diálogo de un NPC, `F` ataca, `I` abre el
inventario/estado, `U` usa una poción, `M` abre la automapa, `T` viaja a la
baliza más cercana y `F5`/`F9` guardan y cargan `MW3D.SAV`. El origen se rebasea
al cruzar cada chunk y la memoria no aumenta al viajar. El jugador empieza en
una plaza rodeada de casas: `H` junto a una puerta entra en la casa/posada; ya
dentro, `H` habla con el mercader o sale. Seis vecinos recorren el poblado según
la hora (casa, mercado, plaza y paseo); el anciano de la plaza ofrece la misión
del jefe (`1`/`2`/`3` o clic). Cerca de la plaza hay una ruina: `H` entra en una
mazmorra de dos plantas con cofres, enemigos, trampas, llave, puerta y jefe; la
escalera de la sala de la llave baja a la cripta. `J` abre el diario de la
misión y `F5`/`F9` guardan/cargan también el jefe y la planta activa. Guardar
dentro guarda la posición exterior. Los diálogos, el inventario y el diario
aceptan clics de ratón en sus botones (con resaltado al pasar el cursor) y la
automapa se cierra con un clic; `N` silencia efectos y música.

En MS-DOS el teclado se lee con `bioskey()` (sondeo de la BIOS, incluye
typematic). No se instalan manejadores de IRQ propios: más robusto en DOSBox
y en hardware real.

## Estructura

```
motor3D/
├── src/
│   ├── core/            # sin dependencias del sistema
│   │   ├── mw_fixed.*   # punto fijo 16.16, sqrt, distancias
│   │   ├── mw_sintab.h  # tabla seno Q15 4096 (generada offline)
│   │   ├── mw_math.*    # Vec3 / Mat4
│   │   ├── mw_arena.*   # allocator estático
│   │   ├── mw_noise.*   # value noise 2D/3D + FBM entero
│   │   ├── mw_audio.*   # eventos SFX y mute (sink por plataforma)
│   │   ├── mw_pack.*    # paquete de assets MWPK con RLE/LZSS
│   │   ├── mw_file.*    # HAL de archivos (stdio / CD / memory card)
│   │   ├── mw_profile.* # tiempos y contadores del render (--bench)
│   │   ├── mw_platform.h# deteccion de plataforma y perfil de memoria
│   │   ├── mw_endian.h  # endianness y lectores little-endian
│   │   └── mw_config.h
│   ├── render/          # HAL + rasterizador por software 8bpp
│   │   ├── mw_render.*  # pipeline, recorte, z-buffer, regiones, cielo
│   │   ├── mw_model.*   # MDL3: carga en arena, keyframes y dibujo
│   │   ├── mw_palette.* # paleta 256 colores + dithering + LUT de luz
│   │   ├── mw_texture.* # texturas procedurales (sin assets externos)
│   │   └── mw_font.*    # fuente 5x7 incluida
│   ├── world/
│   │   ├── mw_terrain.* # celdas, chunks, rampas, mar, billboards
│   │   ├── mw_portal.*  # sectores, portales, recorrido recursivo
│   │   ├── mw_planet.*  # quadtree cubo-esfera, terreno 3D, baliza
│   │   ├── mw_system.*  # 3 planetas + origen flotante
│   │   ├── mw_living.*  # pueblo, tráfico, mar, volcán y rutas
│   │   └── mw_stream.*  # mundo grande, caché LRU, persistencia y guardado
│   ├── game/
│   │   ├── mw_app.*     # demos, cámara, HUD
│   │   ├── mw_particles.* # humo/lava billboard
│   │   ├── mw_physics.* # gravedad, salto, altura bilineal
│   │   ├── mw_planet_player.* # caminar sobre esfera (transporte paralelo)
│   │   ├── mw_rpg.*     # stats, inventario, botín, diálogo, niveles
│   │   ├── mw_town.*    # poblado determinista y puertas
│   │   ├── mw_interior.* # posada/casa por sectores y portales
│   │   ├── mw_dungeon.* # mazmorra modular por salas/portales
│   │   ├── mw_script.*  # VM de bytecode para triggers/eventos
│   │   ├── mw_nav.*     # rejilla A* para NPCs
│   │   ├── mw_weather.* # lluvia/nieve por billboards
│   │   ├── mw_entity.*  # pool estático + billboards
│   │   └── mw_input.*   # acciones abstractas
│   └── platform/
│       ├── win32/       # ventana Win32 + OpenGL (WGL) + audio winmm
│       ├── dos/         # VGA 13h, paleta DAC, BIOS keyboard, uclock
│       ├── ps1/         # PSn00bSDK: GPU/pad, archivos BIOS
│       ├── editor/      # editor de proyectos Win32
│       └── headless/    # render a PPM + autotest
├── assets/models/       # demo + trooper + ambulancia + world/ (casas, coches...)
├── dist/dos/            # plantillas de ejecución DOS
├── docs/
│   ├── CAPACIDADES.md   # catálogo completo de funciones y controles
│   ├── ARQUITECTURA.md  # diseño detallado y guía de port
│   ├── FORMATOS_3D.md   # pipeline MDL3, MWTX y conversor de formatos
│   ├── STREAMING.md     # mundo grande, caché de chunks y guardado
│   ├── RPG.md           # stats, botín, diálogo, combate y guardado RPG
│   ├── ASENTAMIENTOS.md # poblados, casas, puertas e interiores
│   ├── MAZMORRAS.md     # mazmorra modular, portales y cofres
│   └── img/             # capturas
├── scripts/             # builds y capturas
├── tools/               # mw_conv, mw_texgen, gen_world_models y pruebas
├── tests/               # test del rasterizador, VGA, trigonometria, analizador PPM
├── Makefile             # Windows x64
└── Makefile.dos         # MS-DOS (DJGPP)
```

## Rasgos técnicos

- **C99 puro**, sin dependencias externas en el núcleo (solo `stdint.h`).
- **Punto fijo 16.16** en todo el runtime; enteros de 64 bits para productos
  intermedios. Sin `float` ni `double` en el motor.
- **Ángulos de 4096 unidades/vuelta**, tabla seno Q15 de 4096 pasos generada
  offline y guardada en ROM (8 KB): sin inicialización en runtime ni FPU.
- **Rasterizador por software** con:
  - mapeado de texturas **afín** (wobble PS1 intencionado),
  - **z-buffer 1/z** de 16 bits,
  - **sombreado Gouraud** por vértice (4 bits),
  - **niebla por dithering ordenado 8×8**,
  - recorte de frustum y recorte **convexo en pantalla**,
  - billboards con color-key.
- **Paleta de 256 colores** generada en runtime, 14 rampas × 16 sombras.
- **Mundo de celdas** de 32×32 por chunk, 4 alturas por celda (rampas),
  agua animada por UV, scatter determinista de vegetación.
- **Sectores + portales** con intersección de regiones convexas y
  recursión limitada; las paredes se parten alrededor de las aberturas.
- **Sistema de planetas con origen flotante**: tres cuerpos en posiciones
  relativas; el activo se mantiene en (0,0,0) y al cambiar con `R` se rebasea
  todo el sistema. La caché de parches está indexada por cuerpo; los planetas
  lejanos se dibujan con LOD grueso y sin props/niebla.
- **Vuelo libre y aterrizaje**: `F` despega con una base 6DOF (posición,
  forward y up independientes), `WASD` + `Q/E` desplazan, las flechas orientan
  y `Shift` da turbo. `flight_nearest` calcula altura y planeta más cercano;
  si hay menos de 8 u, `Espacio`/`F` inicia un descenso de 0,9 s con smoothstep
  que rebasea el origen al destino y devuelve el control a pie.
- **Mini planetas esféricos con LOD procedural**: 6 caras de cubo-esfera
  recorridas como quadtree (el equivalente esférico de un octree, ya que el
  mundo es una superficie); las hojas generan rejillas con ruido 3D, crestas
  de montaña, cráteres con pico central, normales reales para el sombreado y
  un mar esférico, y se
  guardan en una **caché LRU de 384 parches** (~240 KB en escritorio, 192/~120 KB
  en DOS) reutilizada entre
  frames. **No hay malla persistente**: la RAM es constante aunque el planeta
  crezca. Cámara con base local, jugador que transporta su dirección en
  paralelo, cielo estrellado, sol y **niebla automática desde el horizonte**
  que oculta los cambios de LOD y define la distancia de corte (no se procesan
  parches más lejanos).
- **Cargador de modelos MDL3**: binario crudo con cabecera validada, vértices
  `int16` cuantizados, UV por triángulo en 1/16 de texel, AABB por frame y
  animación por keyframes. Se lee con una sola `fread` en `mw_arena` y se dibuja
  con `mw_render_tri` sin copias ni `malloc`. El conversor de PC importa glTF
  2.0/GLB, OBJ, MD2, MD3 e IQM (incluido skinning glTF/IQM).
- **Mundo grande con streaming** (`mw_stream`): terreno procedural
  determinista de 64 unidades por chunk, cache LRU de 36 slots (9 en DOS) con
  carga incremental (`MW_STREAM_LOAD_BUDGET` chunks/frame), prefetch cuando hay
  huecos y LOD de terreno a partir de 40 unidades (quads de 2×2 celdas) con
  faldones en los bordes de chunk. La altura se cuantiza a 8.8 dentro del chunk,
  de modo que descargar y regenerar produce exactamente el mismo terreno.
  Posiciones globales en **s64 16.16** (`mw_worldpos`) y ruido de 64 bits: el
  origen se rebasea al cruzar cada chunk y el mundo no tiene el límite de
  ±32.000 u de `fx`. Cofres, NPCs y enemigos deterministas por chunk, con
  máscaras persistentes de recogido/saludado/derrotado. Los chunks visitados,
  balizas, objetos, NPCs y enemigos viven en una tabla de 1.024 registros (256
  en DOS); el guardado v3 es little-endian campo a campo, con CRC FNV-1a y
  bloque extra (RPG + mazmorra). Memoria fija: ~529 KB de caché en escritorio
  (~132 KB en DOS) más 64 KB / 16 KB de registros.
- **Vertical slice RPG** (`mw_rpg`): vida, aguante, oro, pociones, arma,
  XP/niveles, botín determinista, diálogo con 4 tipos de NPC, enemigos
  persistentes, combate cuerpo a cuerpo y reaparición en baliza. El estado se
  serializa en 40 bytes y viaja como bloque extra del guardado v3; el CRC cubre
  registros y extra (incluido el bloque de mazmorra de 48 bytes).
- **Poblados e interiores** (`mw_town`, `mw_interior`): pueblo determinista de
  7 casas en anillo alrededor de la plaza, posiciones globales s64, modelos
  MDL3 de casa, colisión por edificio y puertas transitables. El interior es una
  habitación por sectores/portales con mercader, salida con `H` y guardado que
  usa la pose exterior.
- **Mazmorras modulares** (`mw_dungeon`): layout determinista de 5–7 salas en
  rejilla 3×3, pasillos y portales, colisión por rectángulos transitables,
  cofres, enemigos interiores, trampas de pinchos y una puerta cerrada con
  llave. Cofres, enemigos, puertas, llaves y trampas se serializan en un bloque
  extra de 48 bytes; guardar dentro usa la pose exterior.
- **Subdivisión de polígonos** en parches de 2×2 unidades para controlar el
  warp afín (necesario en interiores grandes).
- **Sin `malloc` en runtime**: pools y buffers estáticos; arena disponible
  para streaming de niveles.
- **Backend de hardware en escritorio**: OpenGL 3.3 compatibility vía WGL.
  `mw_render` expone un vtable (`mw_render_set_backend`) y el backend dibuja
  los mismos triángulos/billboards, aplica las regiones de portal con
  **stencil** y compone el HUD 8bpp como overlay con transparencia.
- **Instancing y shaders**: los modelos MDL3 se dibujan con VBOs y
  `glDrawArraysInstanced` (matriz por instancia); las animaciones se agrupan
  por frame. Un **shader de agua** anima UVs, mezcla profundidad/superficie y
  aplica niebla; al bajar del nivel del mar se activa el **modo subacuático**
  (fog y overlay). Todo cae a fixed-function/software si no hay GL 3.3.
- **Particulas**: pool estático de humo/lava con billboards, gravedad y
  emisión desde el volcán del mundo vivo.
- **Mundo vivo**: pueblo con carretera en anillo, casas, coches, personas,
  barcos, avión y volcán; los modelos están en `assets/models/world/` y se
  generan con `tools/gen_world_models.py`.
- **Planetas mayores**: radios 120/90/150 en escritorio y caché LRU de 384
  parches; en DOS se mantienen 30/24/34 y 192 para conservar memoria.
- **HAL** `mw_render.h` preparado para mapear a OT de PS1, PowerVR/GLdc en
  Dreamcast, RDP de N64 o VDP1 de Saturn.

## Rendimiento medido

A 320×200, 8 bpp:

| Escena / entorno | FPS |
|---|---|
| Isla procedural, Windows x64 (blit GDI x3) | ~53 |
| Sistema planetario, Windows x64 (quadtree + niebla + caché) | ~53 |
| Galería de modelos, Windows x64 + OpenGL | ~53 |
| Isla procedural, Windows x64 + OpenGL | ~53 |
| Mundo vivo, Windows x64 + OpenGL 3.3 (instancing/agua) | ~53 |
| Mundo vivo, rasterizador software 320x200 | ~54 |
| Mundo streaming, Windows x64 + software (≈4-11k triángulos) | ~53 |
| Isla procedural, DOSBox Pure `cycles=max` | ~40–53 |
| Sistema planetario, DOSBox Pure `cycles=max` (con caché) | ~32 |

La isla dibuja ~1.900–2.100 triángulos/frame; el sistema planetario ~2.600–3.100
(planeta activo detallado + otros dos con LOD grueso). No hay malla persistente:
se usa una **caché LRU fija de 384 parches** (~240 KB en escritorio, 192/~120 KB
en DOS, compartida e indexada
por cuerpo) más ~2,4 KB de metadatos por planeta. Sigue siendo menos que los
375 KB de la malla fija anterior, y el radio puede crecer sin aumentar la
memoria (la caché es de tamaño constante).

## Limitaciones actuales

- El audio de escritorio mezcla **efectos y música procedural** (WAV PCM 8 bits
  en memoria con `waveOut`); no hay tracker con samples ni más de un tema.
- En MS-DOS los eventos suenan como bips del **altavoz de PC** (PIT canal 2);
  falta soporte Sound Blaster/AdLib y música.
- Los modelos MDL3 pueden usar **varias texturas por triángulo** (flag 4 + byte
  `pad`), pero el esqueleto no se conserva en runtime: las animaciones se
  hornean por frame y `bone_id` queda preparado para partes rígidas.
- El backend de hardware es **OpenGL 3.3 compatibility** (con fallback 1.1 y
  software); **Vulkan** (`src/platform/win32/mw_vk.c`) es opcional y
  experimental: solo entra con `mingw32-make VULKAN=1` y no está cubierto por
  la prueba de paridad. La niebla de OpenGL usa coordenada de niebla por vértice
  (`glFogCoordfEXT`) con los mismos niveles 0..15 que el rasterizador software,
  pero sin el dithering ordenado 8×8; los portales usan stencil en lugar del
  recorte poligonal exacto 2D.
- El agua por hardware usa shader con UVs animadas; en software es una textura
  animada mezclada por dithering 50 % (sin escritura de z). El modo subacuático
  es niebla + tinte, no dispersión física.
- No hay blending real de agua: es dithering en software y shader en OpenGL; el
  mar se genera por celdas (orilla escalonada).
- Los mipmaps software se desactivan en perfiles de poca memoria (DOS/PS1) y
  el clima usa menos gotas en esos perfiles; la niebla/tinte subacuático sigue
  siendo un truco de color, no dispersión física.
- Los interiores no tienen colisión de paredes (modo vuelo para inspección).
- El culling de portales usa la región convexa proyectada, pero no hace
  clipping de geometría contra planos de portal en 3D (sí recorte 2D exacto).
- El mundo streaming usa posiciones globales s64 y rebase por chunk, pero la
  generación sigue siendo procedural en CPU y en el hilo principal: no hay
  carga asíncrona desde disco/pack ni hilos. Cofres, NPCs y enemigos son
  billboards deterministas con estado persistente por máscaras; el RPG es una
  vertical slice: hay misión encadenada y diario, pero no inventario/equipo
  completo, facciones, diálogo ramificado ni pathfinding. Los seis vecinos del
  poblado siguen rutinas diarias por interpolación, sin navegación. Los enemigos
  pasean y atacan por proximidad. El poblado tiene plantillas de casa/posada y
  colisión global por edificio; los interiores son una sola habitación. La
  mazmorra modular tiene dos plantas, salas/pasillos/portales, cofres,
  enemigos, trampas, llave, puerta y jefe con persistencia; no hay puertas
  animadas ni colisión fina. La colisión es por rectángulos. El LOD
  de terreno usa quads de 2×2 celdas y faldones en los bordes, sin anillo de
  horizonte lejano. En MS-DOS la escena no es accesible porque el build conserva
  4 escenas y 2,5 MB de arena de modelos, pero el módulo compila con 9 chunks y
  256 registros.
- Hay luces puntuales por vértice y luz global día/noche, pero no sombras,
  iluminación por píxel ni niebla volumétrica.
- El sistema planetario usa un quadtree procedural con **caché LRU de 384
  parches** en escritorio (192 en DOS/perfil de poca memoria; ~240 KB / ~120 KB,
  compartida por cuerpo):
  en reposo reutiliza el 100% de
  los parches tras el primer frame; en movimiento ronda el 98% de aciertos. El
  vuelo es cinemático (sin inercia ni combustible), el aterrizaje exige estar a
  menos de 8 u de la superficie y no hay agua ni colisión con props; la
  vegetación son billboards.
- La transición de atmósfera es un fundido/descenso suave, no un modelo físico:
  no hay dispersión volumétrica, nubes ni entrada con sobrecalentamiento.
- En MS-DOS el modo de vídeo se fija con la BIOS (`int 10h`); en hardware muy
  antiguo conviene un backend VESA para resoluciones mayores.

## Próximos pasos

1. Carga asíncrona real de chunks desde disco/pack o en un hilo de fondo; hoy
   la generación es procedural y se reparte por presupuesto en el hilo
   principal.
2. RPG más profundo: inventario/equipo completo, tiendas con precios, más
   misiones, facciones, diálogo ramificado y pathfinding de NPCs.
3. Ciudades más grandes, puertas animadas y más variantes de mazmorra/jefe.
4. Anillo de horizonte lejano y LOD de entidades; los faldones solo tapan las
   grietas cercanas.
5. Backend PS1 (PSn00bSDK, ordering table) y Dreamcast (KallistiOS/GLdc).
6. Luces puntuales por vértice y agua semitransparente con dithering.
7. Editor de proyectos: deshacer/rehacer, colocación visual de entidades y
   exportador `.bin` (la vista previa de los 5 tipos ya está en
   `motor3d_editor.exe`).
8. Música tracker con samples, variación de pitch y sink Sound Blaster/AdLib
   para DOS.
9. VM de bytecode para eventos/triggers por celda.

La ronda de optimización del rasterizador, culling de instancias y editor 2.0
(plan, benchmark y verificación) está en
[`docs/PLAN_RONDA_9.md`](docs/PLAN_RONDA_9.md). La auditoría matemática y de
render anterior (errores corregidos y optimizaciones) está en
[`docs/AUDITORIA_2026-12.md`](docs/AUDITORIA_2026-12.md).
El diseño detallado, las decisiones y la guía de port están en
[`docs/ARQUITECTURA.md`](docs/ARQUITECTURA.md). El catálogo completo de
capacidades, controles y pruebas está en
[`docs/CAPACIDADES.md`](docs/CAPACIDADES.md). El formato binario de modelos y
el conversor de formatos están en [`docs/FORMATOS_3D.md`](docs/FORMATOS_3D.md).
Los paquetes de assets están en [`docs/PAQUETES.md`](docs/PAQUETES.md).
El mundo grande, la caché de chunks y el guardado están en
[`docs/STREAMING.md`](docs/STREAMING.md). La fase RPG (stats, botín, diálogo,
combate y bloque extra de guardado) está en [`docs/RPG.md`](docs/RPG.md). Los
poblados, casas, puertas e interiores están en
[`docs/ASENTAMIENTOS.md`](docs/ASENTAMIENTOS.md). La mazmorra modular está en
[`docs/MAZMORRAS.md`](docs/MAZMORRAS.md).



