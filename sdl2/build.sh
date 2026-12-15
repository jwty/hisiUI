#!/bin/sh
# Build SDL2, SDL2_ttf, SDL2_image and the controller database for the
# HiSilicon Hi3536DV100; see README.md.
#
#   sdl2/build.sh              # SDL2 static + DB + SDL2_ttf + SDL2_image -> deps/
#   sdl2/build.sh --shared     # shared libSDL2-2.0.so.0                   -> deps/sdl2-shared
#   sdl2/build.sh --only=db    # one step only (core | db | ttf | image)
#
# Environment:
#   CROSS_COMPILE  toolchain prefix (default: the firmware tree's musl one)
#   SDL2_SDK       vendor mpp tree with lib/libtde.a and include/
#   SDL2_TARBALL   use a local SDL2 tarball instead of downloading
#   DEPS           install root (default: <checkout>/deps)
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
W=$(cd "$HERE/.." && pwd)
DEPS=${DEPS:-"$W/deps"}
FW=$(cd "$HERE/../../../.." && pwd)
SDK=${SDL2_SDK:-"$FW/vendor/sdk/mpp"}
ALSA="$DEPS/alsa"
CROSS=${CROSS_COMPILE:-"$FW/build/toolchain/musl/bin/arm-linux-musleabihf-"}
JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)

SDL2_VERSION=2.32.10
TTF_VERSION=2.22.0
IMAGE_VERSION=2.6.2
GITHUB=https://github.com/libsdl-org

MODE=static
ONLY=
for arg in "$@"; do
	case $arg in
	--shared) MODE=shared ;;
	--static) MODE=static ;;
	--only=*) ONLY=${arg#--only=} ;;
	*) echo "unknown argument: $arg" >&2; exit 2 ;;
	esac
done
[ -n "$ONLY" ] || ONLY="core db ttf image"

command -v "${CROSS}gcc" >/dev/null 2>&1 || {
	echo "error: ${CROSS}gcc not found; set CROSS_COMPILE" >&2; exit 2; }
[ -f "$SDK/lib/libtde.a" ] || { echo "error: missing $SDK/lib/libtde.a (set SDL2_SDK)" >&2; exit 2; }
[ -d "$ALSA/include" ] || { echo "error: missing ALSA headers: $ALSA" >&2; exit 2; }

CFLAGS_ARM="-O2 -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard"

fetch() { # url file
	[ -f "$2" ] && return 0
	echo "== downloading $1"
	mkdir -p "$(dirname "$2")"
	curl -fL --retry 3 -o "$2" "$1"
}

unpack() { # tarball dir
	[ -d "$2" ] && return 0
	mkdir -p "$2"
	tar xzf "$1" -C "$2" --strip-components=1
	echo "== extracted $(basename "$2")"
}

build_core() {
	SRC=${SRC:-"$DEPS/.src/SDL2-$SDL2_VERSION"}
	TARBALL=${SDL2_TARBALL:-"$DEPS/.src/SDL2-$SDL2_VERSION.tar.gz"}
	fetch "https://www.libsdl.org/release/SDL2-$SDL2_VERSION.tar.gz" "$TARBALL"
	unpack "$TARBALL" "$SRC"

	# Registration + the shared evdev keycode table, applied once.
	if ! grep -q 'CheckHifbVideo' "$SRC/configure.ac"; then
		( cd "$SRC" && patch -p1 --forward < "$HERE/hifb.patch" )
	fi

	mkdir -p "$SRC/src/video/hifb"
	for f in SDL_hifbvideo.c SDL_hifbrender.c SDL_hifb.h SDL_hifb_internal.h \
	         hifb_tde.c hifb_tde.h hifb_mmz.c hifb_mmz.h; do
		cp "$HERE/hifb/$f" "$SRC/src/video/hifb/$f"
	done

	# configure is regenerated only when the hook is missing from it
	if ! grep -q 'video-hifb' "$SRC/configure"; then
		( cd "$SRC" && ./autogen.sh >/dev/null 2>&1 ) || {
			echo "autogen.sh failed (autoconf/automake/libtool required)" >&2; exit 1; }
		echo "== regenerated configure"
	fi

	COMMON_ARGS="--host=arm-linux-gnueabi --enable-audio --enable-alsa \
	 --enable-joystick --enable-video-hifb \
	 --disable-pipewire --disable-oss --disable-pulseaudio --disable-esd \
	 --disable-arts --disable-nas --disable-sndio --disable-fusionsound \
	 --disable-jack --disable-video-x11 --disable-video-wayland \
	 --disable-video-kmsdrm --disable-video-directfb --disable-video-vivante \
	 --disable-video-rpi --disable-video-opengl --disable-video-vulkan \
	 --disable-dbus --disable-ime --disable-libsamplerate --disable-rpath"

	if [ "$MODE" = shared ]; then
		PREFIX=${PREFIX:-"$DEPS/sdl2-shared"}
		FLAVOUR="--enable-shared --disable-static"
		# TDE into the .so: the hifb renderer needs it, consumers do not.
		LDEXTRA="-Wl,--no-warn-mismatch"
		LIBEXTRA="$SDK/lib/libtde.a"
	else
		PREFIX=${PREFIX:-"$DEPS/sdl2"}
		FLAVOUR="--disable-shared --enable-static"
		LDEXTRA=""
		LIBEXTRA=""
	fi

	cd "$SRC"
	"$SRC/configure" $COMMON_ARGS $FLAVOUR --prefix="$PREFIX" \
		CC="${CROSS}gcc" \
		CFLAGS="$CFLAGS_ARM -I$SDK/include -I$ALSA/include" \
		LDFLAGS="-L$ALSA/lib $LDEXTRA" > configure.log 2>&1 || {
			echo "configure failed, see $SRC/configure.log" >&2; exit 1; }

	# EXTRA_LDFLAGS lands after the objects in the library link, which is where
	# a static archive has to sit; LIBS only reaches program links. The shared
	# build uses -no-undefined, so the TDE archive must be pulled in here.
	make clean >/dev/null 2>&1 || true
	make -j"$JOBS" EXTRA_LDFLAGS="$LIBEXTRA" > build.log 2>&1 || {
		echo "build failed, see $SRC/build.log" >&2; exit 1; }
	make install >> build.log 2>&1 || { echo "install failed, see $SRC/build.log" >&2; exit 1; }

	echo "== SDL2 ($MODE) installed under $PREFIX"
	ls -l "$PREFIX"/lib/libSDL2* 2>/dev/null | awk '{print "   " $5 " " $9}'
}

build_db() {
	OUT="$DEPS/sdl2-shared/share/gamecontrollerdb.txt"
	python3 "$HERE/gen-gamecontrollerdb.py" --out "$OUT"
	echo "== controller database installed under $DEPS/sdl2-shared/share"
}

build_ttf() {
	[ -f "$DEPS/sdl2/lib/libSDL2.a" ] || { echo "error: build core first" >&2; exit 2; }
	SRC="$DEPS/.src/SDL2_ttf-$TTF_VERSION"
	fetch "$GITHUB/SDL_ttf/releases/download/release-$TTF_VERSION/SDL2_ttf-$TTF_VERSION.tar.gz" \
	      "$DEPS/.src/SDL2_ttf-$TTF_VERSION.tar.gz"
	unpack "$DEPS/.src/SDL2_ttf-$TTF_VERSION.tar.gz" "$SRC"

	mkdir -p "$DEPS/sdl2_ttf/lib" "$DEPS/sdl2_ttf/include/SDL2"
	"${CROSS}gcc" -c $CFLAGS_ARM -I"$DEPS/sdl2/include" -I"$DEPS/sdl2/include/SDL2" \
		-I"$DEPS/include/freetype2" -o "$SRC/SDL_ttf.o" "$SRC/SDL_ttf.c"
	"${CROSS}ar" rcs "$DEPS/sdl2_ttf/lib/libSDL2_ttf.a" "$SRC/SDL_ttf.o"
	cp "$SRC/SDL_ttf.h" "$DEPS/sdl2_ttf/include/SDL2/"
	echo "== SDL2_ttf $TTF_VERSION installed under $DEPS/sdl2_ttf"
}

build_image() {
	[ -f "$DEPS/sdl2/lib/libSDL2.a" ] || { echo "error: build core first" >&2; exit 2; }
	SRC="$DEPS/.src/SDL2_image-$IMAGE_VERSION"
	fetch "$GITHUB/SDL_image/releases/download/release-$IMAGE_VERSION/SDL2_image-$IMAGE_VERSION.tar.gz" \
	      "$DEPS/.src/SDL2_image-$IMAGE_VERSION.tar.gz"
	unpack "$DEPS/.src/SDL2_image-$IMAGE_VERSION.tar.gz" "$SRC"

	cd "$SRC"
	# JPG and PNG come from stb_image, the rest are built in; the external
	# codecs are disabled so a host pkg-config cannot leak the build machine's
	# headers into the cross build.
	SDL2_CONFIG="$DEPS/sdl2/bin/sdl2-config" \
	PKG_CONFIG_PATH="$DEPS/sdl2/lib/pkgconfig" \
	./configure --host=arm-linux-gnueabi --prefix="$DEPS/sdl2_image" \
		--disable-shared --enable-static --disable-dependency-tracking \
		--disable-avif --disable-jxl --disable-tif --disable-webp \
		CC="${CROSS}gcc" CFLAGS="$CFLAGS_ARM" > configure.log 2>&1 || {
			echo "configure failed, see $SRC/configure.log" >&2; exit 1; }
	# Test programs link SDL2 and need the vendor TDE, so only the library is
	# built; its header and archive are installed by hand.
	make -j"$JOBS" libSDL2_image.la > build.log 2>&1 || {
		echo "build failed, see $SRC/build.log" >&2; exit 1; }
	mkdir -p "$DEPS/sdl2_image/lib" "$DEPS/sdl2_image/include/SDL2"
	cp "$SRC/.libs/libSDL2_image.a" "$DEPS/sdl2_image/lib/"
	cp "$SRC/SDL_image.h" "$DEPS/sdl2_image/include/SDL2/"
	echo "== SDL2_image $IMAGE_VERSION installed under $DEPS/sdl2_image"
}

for step in $ONLY; do
	case $step in
	core) build_core ;;
	db) build_db ;;
	ttf) build_ttf ;;
	image) build_image ;;
	*) echo "unknown step: $step" >&2; exit 2 ;;
	esac
done
