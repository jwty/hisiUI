# MinUI for the KG-NVR2018L (HiSilicon Hi3536DV100, hifb display path).
#
# Cross-compiled for musl armhf. Dependencies are static (SDL 1.2, SDL_image,
# SDL_ttf, FreeType) plus headers/stubs for the board's libasound and libpng;
# scripts/build-deps.sh builds them into deps/.
#
#   make -C workspace/hisi
#   make -C workspace/hisi DEPS=/path/to/deps PNG=... ALSA=...
#
# CROSS_COMPILE must name a musl armhf toolchain (arm-linux-musleabihf-).

CROSS_COMPILE ?= arm-linux-musleabihf-

ROOT     := $(abspath ../..)
DEPS     ?= $(ROOT)/deps
PNG      ?= $(DEPS)/png
ALSA     ?= $(DEPS)/alsa
# Vendor SDK out-of-tree libs (libmpi for HDMI control); supplied by build.sh.
SDK      ?= $(ROOT)/../../toolchain/sdk

COMMON   := $(ROOT)/workspace/all/common
PLATFORM := $(ROOT)/workspace/hisi/platform
SETTINGS := $(ROOT)/workspace/hisi/libmsettings
MINUI    := $(ROOT)/workspace/all/minui
MINARCH  := $(ROOT)/workspace/all/minarch
OUT      := $(ROOT)/build/hisi

CC := $(CROSS_COMPILE)gcc

# SDL2 dependency tree, as installed by sdl2/build.sh.
SDL2 ?= $(ROOT)/deps
ifeq ($(wildcard $(SDL2)/sdl2/include/SDL2/SDL.h),)
  $(error SDL2 tree not found under $(SDL2); run sdl2/build.sh)
endif
# Vendor TDE library: needed when libSDL2.a carries the hifb renderer. It is a
# soft-float archive with an integer-only API; Woof links it the same way.
TDE ?= $(ROOT)/../../../vendor/sdk/mpp/lib/libtde.a

# SDL_image/SDL_ttf headers include "SDL.h", so the SDL2 dir is needed too.
SDL_CFLAGS := -I$(SDL2)/sdl2/include -I$(SDL2)/sdl2/include/SDL2 \
              -I$(SDL2)/sdl2_image/include -I$(SDL2)/sdl2_ttf/include \
              -I$(DEPS)/include/freetype2
# SDL2_SHARED=1 links the shared libSDL2-2.0.so.0 (sdl2/build.sh --shared);
# TDE is inside that library.
ifeq ($(SDL2_SHARED),1)
  SDL_LIBS := $(SDL2)/sdl2_ttf/lib/libSDL2_ttf.a \
              $(SDL2)/sdl2_image/lib/libSDL2_image.a \
              -L$(SDL2)/sdl2-shared/lib -lSDL2
else
  SDL_LIBS := $(SDL2)/sdl2_ttf/lib/libSDL2_ttf.a \
              $(SDL2)/sdl2_image/lib/libSDL2_image.a \
              $(SDL2)/sdl2/lib/libSDL2.a $(TDE)
endif

# cortex-a7 is the Hi3536DV100 core; NEON/VFPv4 are present.
ARCH_FLAGS  := -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard
DEBUGFLAGS  := $(if $(filter 1,$(DEBUG)),-g,)
COMMON_FLAGS := $(ARCH_FLAGS) -O2 $(DEBUGFLAGS) -std=gnu99 -fomit-frame-pointer -w \
	$(SDL_CFLAGS) \
	-I$(SDK)/include \
	-I$(PNG)/include -I$(ROOT)/third_party/libretro \
	-I$(COMMON) -I$(PLATFORM) -I$(SETTINGS) \
	-DPLATFORM=\"hisi\"

# msettings is compiled in, not shipped as libmsettings.so: one less file to
# deploy and one less way to run a stale library.
SOURCES := $(COMMON)/scaler.c $(COMMON)/utils.c $(COMMON)/api.c \
	$(COMMON)/settings.c \
	$(PLATFORM)/platform.c $(SETTINGS)/msettings.c

LIBS := $(SDL_LIBS) $(DEPS)/lib/libfreetype.a \
	-L$(ALSA)/lib -lasound -L$(PNG)/lib -lpng16 -lz -lpthread -lm -ldl \
	-Wl,--no-warn-mismatch

BUILD_DATE := $(shell date +%Y.%m.%d)
BUILD_HASH := $(shell git -C $(ROOT) rev-parse --short HEAD 2>/dev/null || echo unknown)

.PHONY: all clean

all: $(OUT)/minui.elf $(OUT)/minarch.elf

$(OUT)/minui.elf: $(MINUI)/minui.c $(SOURCES)
	@mkdir -p $(OUT)
	$(CC) $(COMMON_FLAGS) -I$(MINUI) $(MINUI)/minui.c $(SOURCES) -o $@ $(LIBS)

$(OUT)/minarch.elf: $(MINARCH)/minarch.c $(SOURCES)
	@mkdir -p $(OUT)
	$(CC) $(COMMON_FLAGS) -I$(MINARCH) \
		-DBUILD_DATE=\"$(BUILD_DATE)\" -DBUILD_HASH=\"$(BUILD_HASH)\" \
		$(MINARCH)/minarch.c $(SOURCES) -o $@ $(LIBS)

clean:
	rm -f $(OUT)/minui.elf $(OUT)/minarch.elf
