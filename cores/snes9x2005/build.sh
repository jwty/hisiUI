#!/bin/sh
# Build the snes9x2005 libretro core for the HiSilicon Hi3536DV100.
#
#   cores/snes9x2005/build.sh
#
# Clones the pinned upstream commit into deps/.src/snes9x2005, applies the
# patches in this directory, builds the hisi platform stanza with the stock
# APU (USE_BLARGG_APU=0) and installs the stripped core into deps/cores/.
#
# Environment:
#   CROSS_COMPILE   toolchain prefix (default: the firmware tree's musl one)
#   SNES9X2005_SRC  local checkout instead of cloning/updating
#   SNES9X2005_URL  upstream URL
#   SNES9X2005_COMMIT  pinned upstream commit
#   DEPS            install root (default: <checkout>/deps)
#   JOBS            make parallelism
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
W=$(cd "$HERE/../.." && pwd)
DEPS=${DEPS:-"$W/deps"}
FW=$(cd "$W/../../.." && pwd)
CROSS=${CROSS_COMPILE:-"$FW/build/toolchain/musl/bin/arm-linux-musleabihf-"}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}

SRC=${SNES9X2005_SRC:-"$DEPS/.src/snes9x2005"}
URL=${SNES9X2005_URL:-https://github.com/libretro/snes9x2005.git}
COMMIT=${SNES9X2005_COMMIT:-a79dfe9047e7fec58808aefe48ad2bf499c7af11}

command -v "${CROSS}gcc" >/dev/null 2>&1 || {
	echo "error: ${CROSS}gcc not found; set CROSS_COMPILE" >&2; exit 2; }

if [ -z "${SNES9X2005_SRC:-}" ]; then
	if [ ! -d "$SRC/.git" ]; then
		[ ! -e "$SRC" ] || {
			echo "error: $SRC exists and is not a git checkout" >&2; exit 2; }
		mkdir -p "$(dirname "$SRC")"
		git init -q "$SRC"
		git -C "$SRC" remote add origin "$URL"
		echo "== initialised $SRC ($URL)"
	fi
	if ! git -C "$SRC" cat-file -e "$COMMIT^{commit}" 2>/dev/null; then
		git -C "$SRC" fetch -q --depth 1 origin "$COMMIT" || {
			echo "error: cannot fetch $COMMIT from $URL" >&2; exit 2; }
	fi
	git -C "$SRC" checkout -q -f "$COMMIT"
	git -C "$SRC" clean -q -fdx
fi

[ -d "$SRC" ] || { echo "error: missing source tree $SRC" >&2; exit 2; }

for p in "$HERE"/*.patch; do
	[ -f "$p" ] || continue
	if git -C "$SRC" apply --reverse --check "$p" >/dev/null 2>&1; then
		continue
	fi
	git -C "$SRC" apply "$p" || {
		echo "patch failed: $p" >&2; exit 1; }
done

make -C "$SRC" -j"$JOBS" platform=hisi USE_BLARGG_APU=0 \
	CROSS_COMPILE="$CROSS" > "$SRC/build.log" 2>&1 || {
		echo "build failed, see $SRC/build.log" >&2; exit 1; }

mkdir -p "$DEPS/cores"
"${CROSS}strip" -o "$DEPS/cores/snes9x2005_libretro.so" \
	"$SRC/snes9x2005_libretro.so"
echo "== snes9x2005 installed under $DEPS/cores"
ls -l "$DEPS/cores/snes9x2005_libretro.so" | awk '{print "   " $5 " " $9}'
