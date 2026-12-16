#!/bin/sh
# Build Woof for the HiSilicon Hi3536DV100 from the hisi fork.
#
#   ports/woof/build.sh
#
# Clones or updates the hisi branch of https://github.com/jwty/woof-hisi into
# deps/.src/woof, builds it against the shared SDL2 (hifb/TDE path) and the
# other deps, and installs the stripped binary and its pk3 into deps/woof/.
#
# Requires a built deps/sdl2-shared and deps/alsa (sdl2/build.sh --shared and
# scripts/build-deps.sh) and the WOOF_DEPS packages.
#
# Environment:
#   CROSS_COMPILE   toolchain prefix (default: the firmware tree's musl one)
#   WOOF_TOOLCHAIN  CMake toolchain file (default: the firmware tree's)
#   WOOF_DEPS       prefix holding sdl2_net, openal, sndfile, ebur128
#                   (default: the firmware tree's build/deps)
#   WOOF_SRC        local checkout instead of cloning/updating
#   DEPS            install root (default: <checkout>/deps)
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
W=$(cd "$HERE/../.." && pwd)
DEPS=${DEPS:-"$W/deps"}
FW=$(cd "$W/../../.." && pwd)
WOOF_DEPS=${WOOF_DEPS:-"$FW/build/deps"}
TOOLCHAIN=${WOOF_TOOLCHAIN:-"$FW/build/cmake/musl-armhf.cmake"}
CROSS=${CROSS_COMPILE:-"$FW/build/toolchain/musl/bin/arm-linux-musleabihf-"}
JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)

SRC=${WOOF_SRC:-"$DEPS/.src/woof"}
WOOF_URL=${WOOF_URL:-https://github.com/jwty/woof-hisi.git}
WOOF_BRANCH=${WOOF_BRANCH:-hisi}

for f in "$DEPS/sdl2-shared/lib/cmake/SDL2/sdl2-config.cmake" \
         "$DEPS/alsa/include/alsa/asoundlib.h" \
         "$WOOF_DEPS/openal" "$WOOF_DEPS/sdl2_net" \
         "$WOOF_DEPS/sndfile" "$WOOF_DEPS/ebur128"; do
	[ -e "$f" ] || { echo "error: missing $f (build sdl2/ and set WOOF_DEPS)" >&2; exit 2; }
done
[ -f "$TOOLCHAIN" ] || { echo "error: missing $TOOLCHAIN (set WOOF_TOOLCHAIN)" >&2; exit 2; }

if [ -z "${WOOF_SRC:-}" ]; then
	if [ ! -d "$SRC/.git" ]; then
		mkdir -p "$(dirname "$SRC")"
		git clone --depth 1 --branch "$WOOF_BRANCH" "$WOOF_URL" "$SRC"
		echo "== cloned $WOOF_URL ($WOOF_BRANCH)"
	elif git -C "$SRC" fetch --depth 1 origin "$WOOF_BRANCH" 2>/dev/null; then
		git -C "$SRC" checkout -q -B "$WOOF_BRANCH" FETCH_HEAD
		echo "== updated $SRC to origin/$WOOF_BRANCH"
	else
		echo "== cannot reach $WOOF_URL; using existing $SRC"
	fi
fi

mkdir -p "$SRC/build"
cmake -S "$SRC" -B "$SRC/build" \
	-DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
	-DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
	-DCMAKE_PREFIX_PATH="$DEPS/sdl2-shared;$DEPS/sdl2_image;$WOOF_DEPS/sdl2_net;$WOOF_DEPS/openal;$WOOF_DEPS/sndfile;$WOOF_DEPS/ebur128" \
	-DSndFile_DIR="$WOOF_DEPS/sndfile/lib/cmake/SndFile" \
	-DALSA_INCLUDE_DIR="$DEPS/alsa/include" \
	-DALSA_LIBRARY="$DEPS/alsa/lib/libasound.so" \
	-DCMAKE_DISABLE_FIND_PACKAGE_FluidSynth=TRUE \
	-DCMAKE_DISABLE_FIND_PACKAGE_libxmp=TRUE \
	-DCMAKE_DISABLE_FIND_PACKAGE_yyjson=TRUE \
	-DCMAKE_C_STANDARD_LIBRARIES="-Wl,-Bstatic -lstdc++ -latomic -Wl,-Bdynamic -lm -lpthread -lrt" \
	-DWOOF_LINK_SDL2_SHARED=ON \
	-DWOOF_OPL_CORE=dbopl \
	-DWOOF_HIFB_INCLUDE_DIR="$W/sdl2/hifb" \
	-DWOOF_HEARTBEAT_PATH=/run/minui/hb \
	> "$SRC/build/configure.log" 2>&1 || { echo "configure failed, see $SRC/build/configure.log" >&2; exit 1; }

cmake --build "$SRC/build" -j"$JOBS" > "$SRC/build/build.log" 2>&1 || {
	echo "build failed, see $SRC/build/build.log" >&2; exit 1; }

mkdir -p "$DEPS/woof"
"${CROSS}strip" "$SRC/build/src/woof"
cp "$SRC/build/src/woof" "$DEPS/woof/woof"
cp "$SRC/build/src/woof.pk3" "$DEPS/woof/woof.pk3"
echo "== Woof installed under $DEPS/woof"
ls -l "$DEPS/woof" | awk '{print "   " $5 " " $9}'
