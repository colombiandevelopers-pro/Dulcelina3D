# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# ---------------------------------------------------------------------------
# MOTOR3D - Build de escritorio (Windows x64 / MinGW-w64)
#
#   mingw32-make            -> build/motor3d.exe      (ventana Win32, sin Vulkan)
#   mingw32-make VULKAN=1   -> idem, con el backend Vulkan opcional
#   mingw32-make headless   -> build/mw3d_headless.exe (capturas/render)
#   mingw32-make test       -> autotest del nucleo + modelos
#   mingw32-make convtest   -> pruebas del conversor de formatos
#   mingw32-make models     -> regenera assets/models/demo.mdl
#   mingw32-make shots      -> capturas PPM de las cuatro escenas
#   mingw32-make clean
#
# El compilador por defecto es el del toolchain compartido; se puede
# sobreescribir con:  mingw32-make MINGW=C:/ruta/a/mingw64
# ---------------------------------------------------------------------------
MINGW ?= D:/proyectos/macondo/macondo/.toolchain/mingw/mingw64
CC     = $(MINGW)/bin/gcc.exe

VKINC  ?= D:/proyectos/macondo/macondo/.toolchain/android-ndk-r30/toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/include
CFLAGS  = -std=gnu99 -O2 -Wall -Wextra -Wno-unused-parameter \
          -Isrc/core -Isrc/render -Isrc/world -Isrc/game
WINLIBS = -lgdi32 -luser32 -lwinmm -lopengl32

# Vulkan es OPCIONAL (backend experimental). Por defecto se compila solo
# software + OpenGL. Para incluirlo:  mingw32-make VULKAN=1 (necesita VKINC).
VULKAN ?= 0
ifeq ($(VULKAN),1)
CFLAGS += -Ibuild/vkinc -DMW_ENABLE_VULKAN=1
VKSRC = src/platform/win32/mw_vk.c
VKDEP = build/vkinc
else
VKSRC =
VKDEP =
endif
# WERROR=1 convierte los warnings en errores (util en CI).
WERROR ?= 0
ifeq ($(WERROR),1)
CFLAGS += -Werror
endif

CORE = \
  src/core/mw_fixed.c \
  src/core/mw_math.c \
  src/core/mw_arena.c \
  src/core/mw_noise.c \
  src/core/mw_audio.c \
  src/core/mw_pack.c \
  src/core/mw_file.c \
  src/core/mw_profile.c \
  src/render/mw_palette.c \
  src/render/mw_texture.c \
  src/render/mw_render.c \
  src/render/mw_model.c \
  src/render/mw_font.c \
  src/world/mw_terrain.c \
  src/world/mw_portal.c \
  src/world/mw_map.c \
  src/world/mw_planet.c \
  src/world/mw_system.c \
  src/world/mw_living.c \
  src/world/mw_stream.c \
  src/world/mw_archi.c \
  src/game/mw_input.c \
  src/game/mw_entity.c \
  src/game/mw_physics.c \
  src/game/mw_planet_player.c \
  src/game/mw_particles.c \
  src/game/mw_rpg.c \
  src/game/mw_town.c \
  src/game/mw_interior.c \
  src/game/mw_dungeon.c \
  src/game/mw_quest.c \
  src/game/mw_script.c \
  src/game/mw_nav.c \
  src/game/mw_weather.c \
  src/game/mw_app_ui.c \
  src/game/mw_app_modals.c \
  src/game/mw_app_map.c \
  src/game/mw_app.c

MODEL = assets/models/demo.mdl
WINSRC = src/platform/win32/mw_gl.c $(VKSRC) \
         src/platform/win32/mw_audio_win32.c src/platform/win32/main_win32.c
HEADERS = $(wildcard src/core/*.h src/render/*.h src/world/*.h src/game/*.h)

.PHONY: all headless test tests shots planet planet6 archi modelos models convtest gltest bench editor editortest clean

all: build/motor3d.exe build/motor3d_planeta.exe build/motor3d_archi.exe build/motor3d_modelos.exe build/DEMO.MDL

build:
	@if not exist build mkdir build

build/DEMO.MDL: $(MODEL) | build
	@powershell -NoProfile -Command "Copy-Item -Force '$(MODEL)' 'build/DEMO.MDL'"

models:
	python tools/gen_demo_model.py
	python tools/mw_conv.py assets/models/demo.obj -o $(MODEL) --tex 11
	python tools/build_model_assets.py

convtest:
	python tools/test_mw_conv.py

gltest: build/motor3d_modelos.exe
	@if not exist build\shots mkdir build\shots
	build/motor3d_modelos.exe --shot build/shots/16_galeria_gl.ppm --frames 60

# F0: linea base de rendimiento y contadores por escena.
bench: build/mw3d_headless.exe
	powershell -NoProfile -File scripts/bench.ps1

# Editor de proyectos (GUI Win32 nativa + modo CLI).
editor: build/motor3d_editor.exe

editortest: build/motor3d_editor.exe
	build/motor3d_editor.exe --selftest

build/motor3d_editor.exe: $(CORE) $(HEADERS) src/platform/editor/main_editor.c src/platform/editor/ed_mapwin.c src/platform/editor/ed_mapwin.h | build
	$(CC) $(CFLAGS) -Isrc/platform/editor -o $@ $(filter %.c,$^) -lgdi32 -luser32 -lcomdlg32

build/vkinc:
	@if not exist build\vkinc\vulkan mkdir build\vkinc\vulkan
	@if not exist build\vkinc\vk_video mkdir build\vkinc\vk_video
	@powershell -NoProfile -Command "Copy-Item -Force '$(VKINC)/vulkan/vulkan.h','$(VKINC)/vulkan/vulkan_core.h','$(VKINC)/vulkan/vulkan_win32.h','$(VKINC)/vulkan/vk_platform.h' 'build/vkinc/vulkan/'; Copy-Item -Force '$(VKINC)/vk_video/*.h' 'build/vkinc/vk_video/'"

build/motor3d.exe: $(CORE) $(HEADERS) $(WINSRC) | build $(VKDEP)
	$(CC) $(CFLAGS) -mwindows -o $@ $(filter %.c,$^) $(WINLIBS)

planet: build/motor3d_planeta.exe

build/motor3d_planeta.exe: $(CORE) $(HEADERS) $(WINSRC) | build $(VKDEP)
	$(CC) $(CFLAGS) -DMW_DEFAULT_SCENE=2 -mwindows -o $@ $(filter %.c,$^) $(WINLIBS)

# Planeta cubo-esfera de 6 islas (escena 6): mismo ejecutable con --renderer sw|gl
archi planet6: build/motor3d_archi.exe

build/motor3d_archi.exe: $(CORE) $(HEADERS) $(WINSRC) | build $(VKDEP)
	$(CC) $(CFLAGS) -DMW_DEFAULT_SCENE=6 -mwindows -o $@ $(filter %.c,$^) $(WINLIBS)

modelos: build/motor3d_modelos.exe

build/motor3d_modelos.exe: $(CORE) $(HEADERS) $(WINSRC) | build $(VKDEP)
	$(CC) $(CFLAGS) -DMW_DEFAULT_SCENE=3 -mwindows -o $@ $(filter %.c,$^) $(WINLIBS)

headless: build/mw3d_headless.exe

build/mw3d_headless.exe: $(CORE) $(HEADERS) src/platform/headless/main_headless.c | build
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

test: build/mw3d_headless.exe build/motor3d_editor.exe
	build/mw3d_headless.exe --selftest
	build/mw3d_headless.exe --modeltest
	build/mw3d_headless.exe --fuzztest
	build/mw3d_headless.exe --planettest
	build/mw3d_headless.exe --cachetest
	build/mw3d_headless.exe --systemtest
	build/mw3d_headless.exe --flighttest
	build/mw3d_headless.exe --streamtest
	build/mw3d_headless.exe --rpgtest
	build/mw3d_headless.exe --questtest
	build/mw3d_headless.exe --scripttest
	build/mw3d_headless.exe --navtest
	build/mw3d_headless.exe --audiotest
	build/mw3d_headless.exe --packtest
	build/mw3d_headless.exe --towntest
	build/mw3d_headless.exe --dungeontest
	build/mw3d_headless.exe --streamflow
	build/mw3d_headless.exe --architest
	build/mw3d_headless.exe --archiflow
	build/motor3d_editor.exe --selftest

tests: build/test_render.exe
	build/test_render.exe palette build/shots/test_palette.ppm
	build/test_render.exe quad build/shots/test_quad.ppm
	build/test_render.exe room build/shots/test_room.ppm

build/test_render.exe: src/core/mw_fixed.c src/core/mw_math.c src/core/mw_noise.c \
                        src/core/mw_file.c src/core/mw_profile.c \
                        src/render/mw_palette.c src/render/mw_texture.c \
                        src/render/mw_render.c src/render/mw_font.c \
                        $(HEADERS) tests/test_render.c | build
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

shots: build/mw3d_headless.exe build/motor3d_modelos.exe build/motor3d.exe
	@if not exist build\shots mkdir build\shots
	build/mw3d_headless.exe --scene 0 --out build/shots/01_isla.ppm --cam 0,16,55,2048,-260
	build/mw3d_headless.exe --scene 0 --out build/shots/02_isla_suelo.ppm --player
	build/mw3d_headless.exe --scene 1 --out build/shots/03_portal_a.ppm --cam -8,2,-4,721,0
	build/mw3d_headless.exe --scene 1 --out build/shots/04_portal_b.ppm --cam 8,2,-4,3906,0
	build/mw3d_headless.exe --scene 1 --out build/shots/05_portal_c.ppm --cam 5,2,16,2048,0
	build/mw3d_headless.exe --scene 2 --out build/shots/06_planeta.ppm
	build/mw3d_headless.exe --scene 2 --cycle 1 --out build/shots/07_sistema_b.ppm
	build/mw3d_headless.exe --scene 2 --flight --up --down --run --frames 80 --out build/shots/09_vuelo.ppm
	build/mw3d_headless.exe --scene 2 --forward --run --frames 1400 --out build/shots/07_planeta_vuelta.ppm
	build/mw3d_headless.exe --scene 2 --forward --run --frames 1620 --out build/shots/08_planeta_retorno.ppm
	build/mw3d_headless.exe --scene 3 --frames 60 --out build/shots/15_modelo.ppm
	build/motor3d_modelos.exe --shot build/shots/16_galeria_gl.ppm --frames 60
	build/motor3d.exe --scene 4 --shot build/shots/17_mundo_vivo.ppm --frames 90
	build/motor3d.exe --renderer sw --scene 4 --shot build/shots/18_mundo_vivo_sw.ppm --frames 60
	build/mw3d_headless.exe --scene 5 --player --frames 120 --out build/shots/20_streaming.ppm
	build/mw3d_headless.exe --scene 5 --player --map --mark --frames 120 --out build/shots/21_streaming_map.ppm
	build/mw3d_headless.exe --scene 5 --cam 0,70,0,0,-350 --forward --run --frames 5000 --out build/shots/22_streaming_travel.ppm
	build/mw3d_headless.exe --scene 5 --player --frames 180 --inv --out build/shots/23_inventory.ppm
	build/mw3d_headless.exe --scene 5 --player --frames 180 --talk --out build/shots/24_dialog.ppm
	build/mw3d_headless.exe --scene 5 --player --enemy --frames 60 --out build/shots/25_enemy.ppm
	build/mw3d_headless.exe --scene 5 --player --town --frames 60 --out build/shots/26_town.ppm
	build/mw3d_headless.exe --scene 5 --player --inside --frames 60 --out build/shots/27_interior.ppm
	build/mw3d_headless.exe --scene 5 --player --dungeon --frames 60 --out build/shots/28_dungeon.ppm
	build/mw3d_headless.exe --scene 5 --player --dungeon --forward --run --frames 90 --out build/shots/29_dungeon_enemy.ppm

clean:
	@if exist build rmdir /s /q build

