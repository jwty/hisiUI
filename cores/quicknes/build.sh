#!/bin/sh
# Build the QuickNES libretro core for the HiSilicon Hi3536DV100.
#
#   cores/quicknes/build.sh
#
# Clones the pinned upstream commit into deps/.src/quicknes, applies the
# patches in this directory, builds the hisi platform stanza and installs the
# stripped core into deps/cores/.
#
# Environment:
#   CROSS_COMPILE   toolchain prefix (default: the firmware tree's musl one)
#   QUICKNES_SRC    local checkout instead of cloning/updating
#   QUICKNES_URL    upstream URL
#   QUICKNES_COMMIT pinned upstream commit
#   DEPS            install root (default: <checkout>/deps)
#   JOBS            make parallelism
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
W=$(cd "$HERE/../.." && pwd)
DEPS=${DEPS:-"$W/deps"}
FW=$(cd "$W/../../.." && pwd)
CROSS=${CROSS_COMPILE:-"$FW/build/toolchain/musl/bin/arm-linux-musleabihf-"}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}

SRC=${QUICKNES_SRC:-"$DEPS/.src/quicknes"}
URL=${QUICKNES_URL:-https://github.com/libretro/QuickNES_Core.git}
COMMIT=${QUICKNES_COMMIT:-dbf19f73e3eb9701d1c7f5898f57c097e05c9fbd}

command -v "${CROSS}g++" >/dev/null 2>&1 || {
	echo "error: ${CROSS}g++ not found; set CROSS_COMPILE" >&2; exit 2; }

if [ -z "${QUICKNES_SRC:-}" ]; then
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

make -C "$SRC" -j"$JOBS" platform=hisi CROSS_COMPILE="$CROSS" \
	GIT_VERSION="\"$COMMIT\"" > "$SRC/build.log" 2>&1 || {
		echo "build failed, see $SRC/build.log" >&2; exit 1; }

mkdir -p "$DEPS/cores"
"${CROSS}strip" -o "$DEPS/cores/quicknes_libretro.so" \
	"$SRC/quicknes_libretro.so"
echo "== quicknes installed under $DEPS/cores"
ls -l "$DEPS/cores/quicknes_libretro.so" | awk '{print "   " $5 " " $9}'
