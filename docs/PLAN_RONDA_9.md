# MOTOR3D — Ronda 9: rasterizador, culling de instancias y editor 2.0

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Revisión del motor y del editor de proyectos (diciembre de 2026). El plan se
ejecutó completo: todas las fases F0–F4 están cerradas, con benchmark,
pruebas automáticas, build MS-DOS con `-Werror` y comprobaciones visuales de
la GUI.

## 1. Revisión y hallazgos

### 1.1 Motor

| # | Hallazgo | Evidencia | Impacto |
|---|---|---|---|
| M1 | La textura se leía y se sombreaba **antes** del z-test | `mw_render.c` `raster_tri`: `tpix[...]`, `mw_shade_lut`, niebla y luego `if (z > zrow[x])` | Se gastaban fetch + sombreado + niebla en pixeles que el z-buffer descartaba. En la escena 3 se rechazan 1.321.585 de 5.072.532 pixeles (26 %); en la 5, 1.215.520. |
| M2 | El nivel de mipmap se recalculaba en cada scanline | `raster_tri`: bucle `while (mag >= 2<<16)` dentro del bucle de filas | El gradiente de textura es constante por triángulo: trabajo repetido en cada span. |
| M3 | División por 15 por píxel con luz global ≠ 15 | `ti = ti * g_light / 15` en el bucle interior | Coste en interiores/noche/antorcha; evitable con una tabla de 16 entradas. |
| M4 | Niebla total y ausencia de niebla seguían el camino general | `drow[x & 7] < thr` y actualización de `rem/thr` por píxel | En niebla total no hace falta textura ni luz; con `fog = 0` no hace falta dithering. |
| M5 | Las instancias de modelo no se descartaban por esfera | `mw_model_draw_instances` recorría todas las instancias y transformaba sus vértices | Modelos detrás de la cámara o fuera del frustum pagaban vértices, clipping y draw calls. |
| M6 | El perfil no distinguía pixeles rechazados de texels reales | `mw_profile` solo tenía `ztested` y `written` | No se podía medir cuánto ahorraba el z-test temprano. |

### 1.2 Editor

| # | Hallazgo | Evidencia | Efecto |
|---|---|---|---|
| E1 | El poblado no tenía vista previa | `ed_render_preview` devolvía error para `type=town` | 4 de 5 tipos previsualizables. |
| E2 | La vista previa era estática y parcial | `yaw/pitch` se ignoraban en mazmorra/interior; la antorcha se añadía después de dibujar (se borraba en el siguiente `mw_render_begin`) | No reflejaba el proyecto; interiores oscuros sin antorcha. |
| E3 | `.bat` y VISTA PREVIA ignoraban los campos del proyecto | `ed_write_bat` solo escribía `k_types[type].launch` | Semilla, clima, hora y cámara del proyecto no llegaban al motor. |
| E4 | Colores R/B intercambiados en la GUI | `g_rgb` es RGB pero se pintaba con DIB de 24 bpp `BI_RGB` (espera BGR) | El cielo azul se veía naranja en la vista previa. |
| E5 | Pitch negativo mostrado como unsigned | `SetDlgItemInt(..., FALSE)` con `-40` mostraba `4294967256` | Campo de pitch ilegible y edición confusa. |
| E6 | Parser frágil | `fgets` de 160 B, solo `\n` (en CRLF el nombre conservaba `\r`), sin rangos | Nombres/valores corruptos o sin validar. |
| E7 | Sin edición interactiva ni utilidades | sin vista viva, sin arrastrar/rueda, sin duplicar/exportar, sin `--validate/--args/--duplicate` | Flujo de trabajo manual y sin pruebas reales de render. |
| E8 | `selftest` mínimo | solo roundtrip de un proyecto | No cubría parser, rangos, argumentos ni render de los 5 tipos. |

### 1.3 Oportunidades descartadas por ahora

- **Backface culling de modelos**: el análisis de los MDL3 actuales muestra
  windings mezclados (por ejemplo `demo.mdl`: 32 triángulos positivos y 100
  negativos; la ambulancia solo tiene 188 de 1.362 triángulos en componentes
  cerrados). Hacer culling global produciría agujeros. Requiere normalizar el
  winding por componentes conexas en `mw_conv.py` y regenerar assets; queda
  como siguiente ronda.
- **Caché de vértices transformados por modelo**: útil para modelos de muchos
  triángulos y pocos vértices; se pospone tras medir el nuevo perfil.

## 2. Plan ejecutado

### F0 — Línea base y medición
- [x] Benchmark previo (`scripts/bench.ps1 -Out build/bench_before_r9.csv`) y
  capturas de referencia de las 6 escenas.
- [x] Nuevos contadores `pixels_zrejected` y `pixels_texels` en
  `mw_profile.*`, reset y salida CSV de `--bench`.

### F1 — Rasterizador software (sin cambios visuales)
- [x] Z-test antes de textura/sombreado en el camino opaco.
- [x] Caminos rápidos por span: niebla total (sin textura ni luz), sin niebla
  (sin umbral/dithering) y niebla ditherizada (z-test temprano).
- [x] Nivel de mipmap elegido una vez por triángulo (se conserva el conteo
  `mip_samples` por span).
- [x] Tabla `g_light_lut[16]` para la luz global; sin división por píxel.
- [x] Camino general preservado para texturas con máscara y transparentes
  (billboards/agua) para no alterar su dithering.

### F2 — Culling de instancias de modelo
- [x] `mw_render_sphere_visible(x,y,z,radius,max_dist)`: test conservador
  contra near, planos laterales y distancia opcional.
- [x] `mw_model.c`: esfera envolvente local por frame; `mw_model_draw` y el
  fallback software de `mw_model_draw_instances` saltan instancias fuera del
  frustum antes de transformar vértices.
- [x] Pruebas en `--modeltest`: detrás de cámara, fuera del frustum y visible.

### F3 — Argumentos de proyecto en el motor Win32
- [x] `mw_app_set_seed(u32)` antes de inicializar escena: afecta a mundo
  streaming, poblado, mazmorras y semillas de los 3 planetas.
- [x] `mw_app_set_view(yaw,pitch)` para orientación inicial.
- [x] Flags nuevos en `main_win32.c`: `--seed N`, `--yaw N`, `--pitch N`,
  `--inside-kind 0|1` (casa/posada). Se mantienen `--light`, `--weather`,
  `--floor`, `--town`, `--dungeon`, `--inside`.

### F4 — Editor 2.0
- [x] Campo nuevo `distance` en `MWPROJ 1` (compatible con archivos antiguos:
  si falta se usa el valor por defecto del tipo). `yaw/pitch/distance` tienen
  valores por defecto por tipo.
- [x] Validación/normalización (`ed_project_clamp`): nombre limpio, rangos de
  radio/slots/variante/clima/hora/yaw/pitch/distancia; aviso de ajustes al
  guardar.
- [x] Parser robusto: líneas de 512 B, CRLF/CR/LF, espacios, claves
  desconocidas ignoradas, cabecera `MWPROJ` obligatoria.
- [x] Vista previa de los **5 tipos**, incluido poblado: búsqueda de claro
  transitable, terreno streaming, casas MDL3 (`house.mdl`), puertas y vecinos
  según la hora, clima solo al aire libre.
- [x] Argumentos de lanzamiento únicos (`ed_launch_args`) para `.bat`, VISTA
  PREVIA, `--args` y `--validate`; `--create` valida el tipo. En poblado con
  cámara por defecto no se fuerza `--yaw/--pitch` para conservar el encuadre
  inicial del motor.
- [x] GUI: vista previa viva con temporizador (EN_CHANGE / combos), arrastrar
  para girar yaw/pitch, rueda para zoom/distancia, CENTRAR CAMARA, DUPLICAR,
  EXPORTAR PPM, borrar con confirmación, ayuda y estado con tris/ms.
- [x] Correcciones visuales: DIB de 32 bpp (`g_dib`) para colores correctos,
  `SetProcessDPIAware()`, pitch con signo, botones reordenados en 3 columnas.
- [x] CLI: `--list`, `--create`, `--delete`, `--duplicate`, `--validate`,
  `--args`, `--render`, `--selftest`.
- [x] `--selftest` ampliado: roundtrip de 5 tipos, compatibilidad CRLF/antigua,
  rechazo de cabecera inválida, clamping de rangos, argumentos por tipo,
  render real determinista de los 5 tipos, dependencia de semilla en
  stream/poblado y exportación PPM.
- [x] `Makefile`: `make editortest`; `make test` construye y ejecuta el
  selftest del editor.

## 3. Resultados

### 3.1 Benchmark software (Windows x64, 320×200, 60 frames/escena)

`us_render` por frame; línea base medida antes de los cambios y mediana de 3
ejecuciones posteriores (variación típica ±10 %). El tiempo no es
determinista; los contadores y hashes sí.

| Escena | Antes (µs/frame) | Después (µs/frame) | Cambio | zreject/60f | texels/60f | Hash |
|---|---:|---:|---:|---:|---:|---|
| 0 isla | 797 | 754 | −5,4 % | 39.240 | 3.234.180 | `988daee2` (igual) |
| 1 portales | 264 | 222 | −15,9 % | 1.740 | 3.830.280 | `19e3c019` (igual) |
| 2 planetas | 1.531 | 1.445 | −5,6 % | 543.987 | 3.214.890 | `a7b9afc2` (igual) |
| 3 modelos | 677 | 636 | −6,1 % | 1.321.585 | 3.750.947 | `ac5bfb62` (igual) |
| 4 mundo vivo | 1.016 | 759 | −25,3 % | 193.825 | 2.401.182 | `b01c8965` (igual) |
| 5 streaming | 931 | 790 | −15,1 % | 1.215.520 | 4.360.511 | `9146801e` (cambia HUD) |

- Las escenas 0–4 tienen el **framebuffer idéntico byte a byte** al de antes
  de la ronda (verificado con las capturas `bench_scene*.ppm`): el camino
  rápido reproduce exactamente el dithering y el redondeo anteriores.
- En la escena 5 el único cambio visual son 17 píxeles de texto del HUD:
  `TRI 1517` → `TRI 1513` porque el culling de instancias descarta 4
  triángulos fuera de cámara por frame (89.807 → 89.567 triángulos en 60
  frames). El resto de la imagen es idéntico.
- `pixels_texels` mide fetches reales: en la escena 3 baja a 3.750.947 frente
  a 5.072.532 píxeles sombreados; en la 5, 4.360.511 frente a 6.536.292.
  `tests/bench_golden.txt` está actualizado y `bench.ps1 -Check` pasa.
- La escena 4 se beneficia sobre todo del z-test temprano en modelos; en la
  cámara panorámica del bench todas las instancias están delante, por lo que
  su número de triángulos no cambia. El culling de instancias se nota en
  juego al girar la cámara o mirar hacia otro lado; está cubierto por
  `--modeltest` y por la escena 5.

### 3.2 Verificación automática

- `WERROR=1 make -B all headless editor`: sin warnings.
- `make test`: 17 pruebas del núcleo + `modeltest` con culling + `editortest`;
  todo OK.
- `make tests`: palette/quad/room OK. `python tools/test_mw_conv.py`: OK.
- `powershell -File scripts/ci.ps1` con `WERROR=1`: CI OK, incluyendo
  benchmark/regresión visual y build MS-DOS (DJGPP, `MW3D.EXE` y
  `MW3DSHOT.EXE`).
- `build/motor3d_editor.exe --selftest`: 5 previews reales (stream 1613 tris,
  planet 2389, dungeon 130, town 3754, interior 222), determinismo, semilla y
  PPM OK.

### 3.3 Verificación manual

- GUI del editor capturada en Windows: layout completo, colores correctos,
  preview de poblado, arrastre (yaw `0` → `3656`, pitch `-340` → `-445` y
  preview actualizada), cambio de semilla con refresco automático y CENTRAR
  CAMARA restaurando la vista (3752 tris).
- Motor Win32 con los argumentos del editor:
  `--scene 5 --town --seed 4242 --light 15 ...`, `--scene 5 --inside
  --inside-kind 0 --seed 77`, `--scene 5 --dungeon --floor 1 --seed 99` y
  `--scene 2 --seed 777` generan capturas válidas; `--inside-kind 0` muestra
  `INTERIOR: CASA`.

## 4. Archivos modificados

- `src/render/mw_render.c/.h`: rasterizador optimizado, contadores y
  `mw_render_sphere_visible`.
- `src/render/mw_model.c`: esfera envolvente y culling de modelos/instancias.
- `src/core/mw_profile.c/.h`: contadores `pixels_zrejected` y `pixels_texels`.
- `src/game/mw_app.c/.h`: `mw_app_set_seed`, `mw_app_set_view`.
- `src/platform/win32/main_win32.c`: `--seed`, `--yaw`, `--pitch`,
  `--inside-kind`.
- `src/platform/headless/main_headless.c`: `--bench` ampliado y test de
  culling en `--modeltest`.
- `src/platform/editor/main_editor.c`: editor 2.0 completo.
- `Makefile`: `editortest` y selftest del editor dentro de `test`.
- `tests/bench_golden.txt`: línea base actualizada.

## 5. Próximos pasos recomendados

1. Normalizar winding por componentes conexas en `mw_conv.py` (marcar
   `TWO_SIDED` solo en superficies abiertas) y activar backface culling en
   `mw_model.c`; medir de nuevo con `--bench`.
2. Cachear vértices transformados por instancia para modelos con más
   triángulos que vértices (ambulancia, trooper).
3. Editor: deshacer/rehacer, colocar entidades/puertas/prefabs sobre el mapa,
   zoom con botones y exportación de argumentos a archivo de texto.
4. Llevar los contadores nuevos al perfil de DOS/PS1 y repetir la línea base
   en DOSBox cuando haya banco automatizado.
