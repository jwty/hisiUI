# MinUI — hisi fork (KG-NVR2018L)

#   make                      build the launcher (minui.elf) and minarch
#   make clean
#
# The platform build lives in workspace/hisi/makefile. CROSS_COMPILE, DEPS,
# PNG and ALSA can be overridden on the command line or in the environment;
# dependencies come from scripts/build-deps.sh.

PLATFORMS := hisi

.PHONY: all clean $(PLATFORMS)

all: $(PLATFORMS)

$(PLATFORMS):
	$(MAKE) -C workspace/$@

clean:
	$(MAKE) -C workspace/hisi clean

