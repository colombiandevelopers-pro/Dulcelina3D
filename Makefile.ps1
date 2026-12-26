# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# ---------------------------------------------------------------------------
# MOTOR3D - Build para PlayStation 1 (PSn00bSDK, MIPS R3000A)
#
#   mingw32-make -f Makefile.ps1
#       -> build/ps1/motor3d.exe
#
# Requiere PSn00bSDK instalado; se puede sobreescribir con:
#   mingw32-make -f Makefile.ps1 PSXSDK=C:/ruta/PSn00bSDK
# ---------------------------------------------------------------------------
PSXSDK ?= D:/proyectos/macondo/macondo/.toolchain/psn00bsdk/PSn00bSDK-0.24-win32
CC     = $(PSXSDK)/bin/mipsel-none-elf-gcc.exe
ELF2X  = $(PSXSDK)/bin/elf2x.exe

CFLAGS = -std=gnu99 -O2 -Wall -Wextra -Wno-unused-parameter \
         -Isrc/core -Isrc/render -Isrc/world -Isrc/game \
         -I$(PSXSDK)/include/libpsn00b \
         -march=r3000 -mtune=r3000 -msoft-float -mabi=32 -mno-mt -mno-llsc \
         -ffreestanding -fno-builtin -nostdlib -fsigned-char \
         -fno-strict-overflow -ffunction-sections -fdata-sections \
         -G8 -fno-pic -mno-abicalls -mgpopt -mno-extern-sdata \
         -DPSN00BSDK=1 -DNDEBUG=1

LDFLAGS = -nostdlib -Wl,-gc-sections -G8 -static \
          -T$(PSXSDK)/lib/libpsn00b/ldscripts/exe.ld

# Las librerias del SDK llevan sufijo por tipo de enlace; este build es un
# ejecutable con $gp-relative, igual que el template oficial.
LIBS = -L$(PSXSDK)/lib/libpsn00b/release \
       -lpsxgpu_exe_gprel -lpsxgte_exe_gprel -lpsxspu_exe_gprel \
       -lpsxcd_exe_gprel -lpsxpress_exe_gprel -lpsxsio_exe_gprel \
       -lpsxetc_exe_gprel -lpsxapi_exe_gprel -lsmd_exe_gprel \
       -llzp_exe_gprel -lc_exe_gprel -lgcc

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

PS1SRC = src/platform/ps1/main_ps1.c src/platform/ps1/mw_file_ps1.c \
         src/platform/ps1/mw_ps1_ot.c src/platform/ps1/mw_ps1_gpu.c \
         src/platform/ps1/mw_audio_ps1.c
HEADERS = $(wildcard src/core/*.h src/render/*.h src/world/*.h src/game/*.h)
OUT = build/ps1
GPU_OUT = build/ps1_gpu

.PHONY: all gpu clean

all: $(OUT)/motor3d.exe

gpu:
	$(MAKE) -B -f Makefile.ps1 OUT=$(GPU_OUT) CFLAGS="$(CFLAGS) -DMW_PS1_USE_GPU=1"

$(OUT):
	@if not exist "$(OUT)" mkdir "$(OUT)"

$(OUT)/motor3d.elf: $(CORE) $(PS1SRC) $(HEADERS) | $(OUT)
	$(CC) $(CFLAGS) -o $@ $(CORE) $(PS1SRC) $(LDFLAGS) $(LIBS)

$(OUT)/motor3d.exe: $(OUT)/motor3d.elf
	$(ELF2X) -q $< $@

clean:
	@if exist build\ps1 rmdir /s /q build\ps1
