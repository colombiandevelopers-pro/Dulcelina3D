# Auditoría matemática y de render (diciembre 2026)

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Revisión del motor con foco en matemáticas, fórmulas, orientación, movimiento,
cálculos de render, ejemplos/CLI y rendimiento. Cada hallazgo tiene evidencia
en el código y una acción asociada. El estado de ejecución se actualiza al
final del documento.

## 1. Hallazgos y causas raíz

### Críticos (funcionalidad visible rota)

| # | Hallazgo | Evidencia | Efecto |
|---|---|---|---|
| C1 | `mw_vec3_length` y `fx_dist2d/3d` desbordan a partir de ~181 unidades | `mw_math.c` y `mw_fixed.c` truncan el cuadrado en 16.16 a `fx` (32 bits) antes de `fx_sqrt` | `flight_nearest` descarta planetas lejanos (HUD `ALT 10000`), el vuelo no ve el planeta (`docs/img` de ejemplo `--flight --up --down --run`), `mw_planet_render` confunde planeta lejano con cercano (LOD/niebla/props erroneos), `planet_actors_render` dibuja actores de planetas lejanos, `mw_planet_player_home_distance` falla en la cara opuesta |
| C2 | `fx_round` redondea mal los negativos | `(v + FX_HALF) >> 16` redondea -1.5 a -1 | HUD/valores negativos sesgados hacia +infinito |
| C3 | Matriz de instancing OpenGL mal construida | `instance_matrix` en `mw_gl.c`: columnas 0/1/2 mezcladas (`r10/r12/r22` en filas que no tocan) | Modelos instanciados girados al revés o con cizalla (casas, coches, barcos, avión) en escenas 4/5 |
| C4 | Proyección con orden inseguro | `fx_mul(v->x, focal)` antes de dividir por `z` | Desborda si `|x| > 256 u` aunque `x/z` esté dentro de pantalla (geometría grande cerca del borde, planetas lejanos, mundo streaming a futuro) |
| C5 | Niebla OpenGL no coincide con software | `setup_fog()` usa niebla lineal fija (escena 2: 1..8 u; escena 5: apagada); ignora `vertex.fog` | En GL los planetas lejanos desaparecen (todo a distancia >8 queda coloreado de niebla), el planeta activo queda lavado, el streaming no tiene niebla y el horizonte aparece duro |
| C6 | Culling del planeta con desbordamiento s32 | `mw_planet.c` `render_node`: `dotc + rcam < r2 - 12` con `dotc`, `rcam` en `fx`; además `mw_vec3_dot` trunca a `fx` en planetas lejanos (`150 u * 870 u = 130500 u²`) | El planeta 3 (radio 150) no dibujaba terreno (suma > 32767 unidades²) y el culling de planetas lejanos era aleatorio; corregido con `dot_wide` y comparación en s64 |

### Medios (matemática/geometría/optimización)

| # | Hallazgo | Evidencia | Efecto |
|---|---|---|---|
| M1 | Mar planetario proyectado al plano tangente del parche | `mw_planet.c` `emit_patch` | Grietas/escalones entre parches de agua de distinto LOD; debería proyectarse sobre la esfera de radio `R + sea` |
| M2 | Quadtree planetario: ruido 3D por nodo interno cada frame | `render_node` llama `mw_planet_height` 4 veces por nodo | En planetas lejanos (LOD grueso) se sustituyó por una cota geométrica sin ruido (+6 u de margen), eliminando ~48 evaluaciones de ruido por frame y planeta. En el planeta activo se probó la cota conservadora sin ruido pero no dio ganancia medible (~2 % más de triángulos, mismo tiempo), así que se mantiene la cota real (las hojas ya se cachean) |
| M10 | `make tests` no enlazaba | `Makefile`: `test_render.exe` omitía `mw_file.c` y `mw_profile.c` | Error de enlace (`mw_file_open_read`, `mw_profile_global`); añadidos |
| M3 | `mw_camera_view` recalcula la base (seno/coseno) en cada llamada | `mw_render.c` | Se repite por celda de terreno, nodo de planeta, chunk y entidad; la base ya se cachea en `mw_render_begin` |
| M4 | Planos de recorte laterales con `MW_FOCAL` fijo | `emit_view_poly` | Si se cambia `cam.focal`, el frustum 3D y la proyección dejan de coincidir |
| M5 | `mw_fb_rect` comprueba límites píxel a píxel | `mw_render.c` | Recorte de HUD/UI innecesariamente costoso |
| M6 | Personas del mundo vivo saltan cada 256 u | `mw_living.c` usa `FX(256)` en vez del perímetro de la ruta (320 u) | Teleporte visible en el anillo; además los árboles solo evitan dos de las cuatro carreteras |
| M7 | `update_fly` no normaliza el movimiento en 3 ejes | `mw_app.c` | Vuelo libre diagonal (adelante+arriba) más rápido que en un eje |
| M8 | Wobble de ambulancias planetarias casi congelado | `mw_app.c` pasa segundos como si fueran unidades de ángulo | El zigzag depende de la fase y no del tiempo |
| M9 | `setup_fog` de OpenGL ignora `fog` por vértice y el shader de agua no aplica niebla de escena | `mw_gl.c` | Agua sin niebla en escena 0/2/5; el shader no desactiva stencil al volcar el agua |

### Ejemplos / CLI / documentación

| # | Hallazgo | Evidencia | Efecto |
|---|---|---|---|
| E1 | Faltan flags documentados en Win32 | `main_win32.c` no interpreta `--town`, `--light`, `--torch`, `--weather` | Los comandos del README para capturas GL no hacen lo que indican |
| E2 | `freecam` no se reinicia al entrar en escena 0/2 desde otras escenas | `mw_app_set_scene` / cambio con Tab | Estado residual de cámara libre |
| E3 | `planet_dist_clamped` duplica una limitación que ya no existe | `mw_app.c` | Trabajo alrededor de C1 innecesario y engañoso |
| E4 | Documentación con cifras contradictorias (caché 192/384) | `ARQUITECTURA.md` | Confusión; se alinea con el código |

## 2. Plan de corrección

### Fase A — Matemáticas y render
- [x] A1. `mw_fixed`: `isqrt_u64`, `fx_sqrt_d2`, arreglar `fx_dist2d/3d` (sin cambiar resultados para distancias pequeñas), arreglar `fx_round`; `mw_vec3_length` usa `fx_sqrt_d2`; eliminado `planet_dist_clamped`.
- [x] A2. `mw_render`: proyección en 64 bits `(x*focal)/z` (sin desbordar); base de cámara cacheada reutilizada por `mw_camera_view`/`mw_render_project_region`; planos laterales derivados de `cam.focal`; `mw_fb_rect` recortado una vez.
- [x] A3. `mw_gl.c`: corregido `instance_matrix` (columnas 0/1/2 y orden Ry·Rx·Rz) para que coincida con `model_rot_build`; niebla por vértice con `glFogCoordfEXT`/`glFogCoordf` y colores/escenas correctos; shader de agua con atributo de niebla por vértice de escena y stencil desactivado al volcar.
- [x] A4. `mw_planet.c`: agua esférica por vértice; radio conservador sin ruido solo para planetas lejanos; culling de horizonte en s64 (`dot_wide`), corrige también el planeta de radio 150; culling/lados según `cam.focal`; base de cámara cacheada.
- [x] A5. `mw_living.c`: personas con el perímetro real (320 u); árboles fuera de las cuatro carreteras. `mw_app.c`: normalización en 3 ejes en `update_fly`, wobble de ambulancias en unidades de ángulo.
- [x] A6. `main_win32.c`: añadidos `--town`, `--light`, `--torch`, `--weather`; reinicio de `freecam` al cambiar de escena.

### Fase B — Validación y documentación
- [x] B1. Ampliado `--selftest`: redondeo negativo, distancias >181 en 2D/3D/normalize, proyección de geometría lejana (sin desbordar) y planeta de radio 150 con terreno visible.
- [x] B2. Compilado con `WERROR=1` (headless, 3 ejecutables Win32, editor, test_render); `make test`, `make tests`, `make convtest` OK. Capturas antes/después revisadas: planeta software/OpenGL, vuelo, mundo vivo, streaming.
- [x] B3. Benchmark ejecutado y `tests/bench_golden.txt` actualizado; `scripts/bench.ps1 -Check` OK.
- [x] B4. Documentación actualizada (`README.md`, `ARQUITECTURA.md`, `PLAN_MEJORAS.md`, este archivo).

## 3. Criterios de aceptación
- `--scene 2 --flight --up --down --run --frames 80` muestra el planeta (no un cielo vacío) y el HUD indica el planeta cercano con una altura coherente.
- El sistema planetario dibuja los tres planetas completos con LOD grueso para los lejanos.
- Las capturas OpenGL de las escenas 2, 4 y 5 son coherentes con las de software (casas/coches sin deformar, niebla atmosférica y de streaming presentes).
- Todos los tests pasan, el benchmark es estable y reproducible, y no hay warnings con `-Werror`.
- La documentación refleja el estado real.

## 4. Estado de ejecución y resultados

Todas las fases A y B están ejecutadas.

### Verificación visual

- **Vuelo software** (`--scene 2 --flight --up --down --run --frames 80`):
  antes el HUD mostraba `CERCANO P0 ALT 10000` y un cielo vacío; ahora
  muestra el planeta cercano con altura coherente y la superficie es visible.
- **Planeta 3 (radio 150)** (`--scene 2 --cycle 2`): antes la pantalla quedaba
  negra (el culling desbordaba en s32); ahora renderiza el terreno y el mar.
- **OpenGL escena 2**: antes toda la superficie quedaba lavada por la niebla
  fija de 1..8 u; ahora la niebla es por vértice y coincide con software
  (horizonte, mar, ambulancias y trooper visibles).
- **OpenGL escena 4/5**: la matriz de instancing corregida mantiene la
  orientación de casas/coches/barcos/avión; la niebla por vértice del
  streaming y del agua coincide con software.
- **Mundo vivo**: las personas recorren el anillo completo (320 u) sin salto
  y los árboles ya no aparecen sobre las carreteras derecha/inferior.

### Pruebas automáticas

- `--selftest`: OK (incluye checks nuevos de redondeo negativo, distancias
  >181 u, proyección lejana sin desbordar y planeta de radio 150).
- `make test` (17 pruebas), `make tests` (palette/quad/room), `make convtest`:
  OK con `WERROR=1`.
- `make all`, `make editor`: compilan sin warnings con `WERROR=1`.

### Línea base de rendimiento actualizada

Windows x64, software 320×200, 60 frames/escena (`tests/bench_golden.txt`):

| Escena | µs/frame (aprox.) | Triángulos/frame | Hash |
|---|---:|---:|---|
| 0 isla | 785–796 | 2.077 | `988daee2` |
| 1 portales | 266–281 | 278 | `19e3c019` |
| 2 planetas | 1465–1506 | 5.166 | `a7b9afc2` |
| 3 modelos | 600–693 | 2.188 | `ac5bfb62` |
| 4 mundo vivo | 914–1020 | 5.017 | `b01c8965` |
| 5 streaming | 944–995 | 1.497 | `d6e30bf4` |

(Hashes finales tras el seguimiento de orientación/escala de modelos de la
sección 5.)

Notas de la medición:

- La escena 2 incluye ahora los planetas lejanos completos y los actores
  (trooper + ambulancias: ~830 µs/frame del total). Sin assets, el sistema
  planetario solo cuesta ~655 µs/frame.
- Los hashes de las escenas 2, 4 y 5 cambiaron por correcciones visuales
  intencionadas (planetas lejanos/agua esférica, árboles/personas, etc.).
- Eliminar el ruido de los nodos internos del planeta activo con una cota
  conservadora +4.7 u apenas cambió el coste (~2 % más de triángulos, mismo
  tiempo) y se descartó; la cota sin ruido se aplica solo a planetas lejanos,
  donde no hay pérdida visual ni de rendimiento.

## 5. Seguimiento: orientación y escala de modelos del mundo vivo

Revisión específica de la escena 4 a partir de una captura donde los coches
aparecían atravesados en la carretera.

### 5.1 Hallazgos

| # | Hallazgo | Evidencia | Efecto |
|---|---|---|---|
| O1 | `car.mdl` se generaba con el eje largo en `X`, pero `mw_model_pose.yaw=0` mira a `+Z` | `tools/gen_world_models.py` `make_car()` (`x -2..2`, `z -1..1`); `ring_point()` devuelve el rumbo de avance en convención `+Z` (`yaw=1024` = `+X`) | El coche quedaba perpendicular a la carretera (captura cenital: coche a lo largo de `Z` sobre una carretera que corre en `X`) |
| O2 | `trooper.mdl` (MD2) y `br_ambulance.mdl` (MD3) miran a `+X` local (convención Quake), pero `mw_living.c` les pasaba el `yaw` de avance directamente | `planet_model_draw()` ya usa `front_x=1` para estos modelos; en `mw_living.c` `draw_people()`/`draw_cars()` usaban `yaw` tal cual | Peatones y furgonetas avanzaban de lado (90° girados) |
| O3 | Escala de modelos truncada a 0/1 | `mw_model.c`: `sx = fx_mul(h->scale[0], p.scale)` con pasos de cabecera minúsculos (`1`, `2`, `5` en 16.16) y luego `q * sx` | Con `pose.scale < 1` la ambulancia (paso 1) se aplanaba a altura/profundidad 0 y desaparecía; coches, casas, barcos y trooper quedaban aplastados o mal escalados en software (OpenGL por instancing ya usaba floats y no lo sufría) |
| O4 | Escala de furgoneta absurda | `draw_cars()` usaba `FX(0.55)` para la ambulancia (1,4 × 0,74 × 0,58 u) | Quedaba en ~0,77 u de largo, más pequeña que una persona (1,47 u) y que un coche (3,6 u) |

### 5.2 Correcciones

- `tools/gen_world_models.py`: `make_car()` con el eje largo en `Z` (`+Z` =
  avance), manteniendo proporciones. Regenerados `assets/models/world/car.obj`
  y `car.mdl` (los demás modelos salieron idénticos byte a byte).
- `src/world/mw_living.c`: constante `L_YAW_FRONT_X = -MW_QUARTER_TURN` aplicada
  a peatones (trooper) y furgonetas (ambulancia); coche, barco, avión y casas
  siguen usando el `yaw` de avance `+Z`.
- `src/render/mw_model.c`: `model_point()` y `mw_model_bounds()` aplican la
  escala de la pose **después** de `q * step` (`fx_mul(mx, pose->scale)`), sin
  truncar los pasos. Esto restaura el tamaño real de todos los modelos
  escalados en software.
- `src/world/mw_living.c`: escala de furgoneta `0.55 → 2.6` (~3,6 u de largo,
  acorde al coche y al trooper).
- `--modeltest`: nuevos checks de `mw_model_bounds` con escala 0.5 en X/Y.

### 5.3 Verificación

- Captura cenital software antes/después: el coche pasa de estar atravesado a
  quedar alineado con la carretera.
- Captura cercana de la ambulancia: aparece a tamaño correcto (cabina delante)
  y avanza en el sentido de su frente; el trooper camina de frente hacia su
  dirección de avance.
- Captura OpenGL de escena 4: coches y furgonetas alineados con la calle.
- `make test` (17 pruebas) OK; `scripts/bench.ps1 -Check` OK con
  `tests/bench_golden.txt` regenerado (cambian los hashes de las escenas 2, 3,
  4 y 5 por la escala y orientación corregidas).

### Pendientes recomendados (fuera de esta ronda)

- Culling de triángulos por cara trasera en modelos software (las ambulancias
  son el mayor coste de la escena 2: 1362 triángulos por instancia).
- Integrar `mw_model_draw_instances` también para los actores del planeta.
- Rejilla de horizonte con más resolución y LOD de modelos lejanos.
- Compilación/validación DOS y PS1 en su toolchain (no disponible en este
  entorno); los cambios son C99 portable y no añaden dependencias.
