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

# cortex-a7 is the Hi3536DV100 core; NEON/VFPv4 are present.
ARCH_FLAGS  := -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard
DEBUGFLAGS  := $(if $(filter 1,$(DEBUG)),-g,)
COMMON_FLAGS := $(ARCH_FLAGS) -O2 $(DEBUGFLAGS) -std=gnu99 -fomit-frame-pointer -w \
	-I$(DEPS)/include -I$(DEPS)/include/SDL -I$(DEPS)/include/freetype2 \
	-I$(SDK)/include \
	-I$(PNG)/include -I$(ROOT)/third_party/libretro \
	-I$(COMMON) -I$(PLATFORM) -I$(SETTINGS) \
	-DPLATFORM=\"hisi\" -DUSE_SDL

# msettings is compiled in, not shipped as libmsettings.so: one less file to
# deploy and one less way to run a stale library.
SOURCES := $(COMMON)/scaler.c $(COMMON)/utils.c $(COMMON)/api.c \
	$(COMMON)/settings.c \
	$(PLATFORM)/platform.c $(SETTINGS)/msettings.c

LIBS := $(DEPS)/lib/libSDL_ttf.a $(DEPS)/lib/libSDL_image.a \
	$(DEPS)/lib/libSDL.a $(DEPS)/lib/libfreetype.a \
	-L$(ALSA)/lib -lasound -L$(PNG)/lib -lpng16 -lz -lpthread -lm -ldl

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
