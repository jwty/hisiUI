#!/bin/sh
# Build MinUI's dependencies for the hisi target into deps/.
#
#   scripts/build-deps.sh                 # CROSS_COMPILE defaults to arm-linux-musleabihf-
#   CROSS_COMPILE=/path/to/arm-linux-musleabihf- scripts/build-deps.sh
#
# Layout: deps/{include,lib} is the install prefix for FreeType; deps/png and
# deps/alsa hold zlib/libpng and alsa-lib, built from pinned source tarballs
# with the same sonames as the board's userspace. libretro.h is vendored in
# third_party/libretro/.
# SDL2 and its add-ons are built by sdl2/build.sh into this same deps/ tree.
#
# Everything is installed under deps/. Sources and build trees stay in
# deps/.src/ so rebuilds work offline; a completed package is marked with
# deps/.built-<name> so re-runs skip it.
set -eu

CROSS=${CROSS_COMPILE:-arm-linux-musleabihf-}
# Autoconf config.sub rejects musl triples; pass the compiler explicitly.
HOSTTRIPLE=${HOSTTRIPLE:-arm-linux-gnueabi}
CFLAGS_ARM="-O2 -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard"
JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)

HERE=$(cd "$(dirname "$0")/.." && pwd)
DEPS=${DEPS:-$HERE/deps}
SRC=$DEPS/.src

command -v "${CROSS}gcc" >/dev/null 2>&1 || {
    echo "error: ${CROSS}gcc not found; set CROSS_COMPILE or put the toolchain on PATH" >&2
    exit 1
}

CC="${CROSS}gcc"; AR="${CROSS}ar"; RANLIB="${CROSS}ranlib"; STRIP="${CROSS}strip"
export CC AR RANLIB STRIP
# sdl-config and freetype-config must be the ones we install, not the host's.
export PATH="$DEPS/bin:$PATH"

mkdir -p "$DEPS" "$SRC"

echo "== toolchain: $CC"
echo "== installing into $DEPS"

fetch() { # url file sha256
    [ -f "$SRC/$2" ] || curl -fsSL -o "$SRC/$2" "$1"
    got=$(sha256sum "$SRC/$2" | cut -d' ' -f1)
    [ "$got" = "$3" ] || { echo "error: sha256 mismatch for $2 ($got)" >&2; exit 1; }
}

###########################################################
# zlib, libpng, alsa-lib (shared runtime libraries)

if [ ! -f "$DEPS/.built-zlib" ]; then
    echo "== zlib 1.4"
    fetch https://zlib.net/zlib-1.4.tar.gz zlib-1.4.tar.gz \
        02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
    [ -d "$SRC/zlib-1.4" ] || tar xzf "$SRC/zlib-1.4.tar.gz" -C "$SRC"
    (
        cd "$SRC/zlib-1.4"
        CFLAGS="$CFLAGS_ARM" ./configure --prefix="$DEPS/png"
        make -j"$JOBS"
        make install
    )
    for f in "$DEPS/png/lib"/libz.so.*; do
        [ -f "$f" ] && [ ! -L "$f" ] && "$STRIP" --strip-unneeded "$f"
    done
    touch "$DEPS/.built-zlib"
fi

if [ ! -f "$DEPS/.built-libpng" ]; then
    echo "== libpng 1.6.59"
    fetch https://downloads.sourceforge.net/project/libpng/libpng16/1.6.59/libpng-1.6.59.tar.xz \
        libpng-1.6.59.tar.xz \
        d80dd2a38a37f803cb9b6ac7b14bd6e74ddc3b654780a8380bdf93523fdb4389
    [ -d "$SRC/libpng-1.6.59" ] || tar xJf "$SRC/libpng-1.6.59.tar.xz" -C "$SRC"
    (
        cd "$SRC/libpng-1.6.59"
        # Restrict pkg-config to the zlib we just installed so a host zlib
        # cannot leak into the cross build.
        PKG_CONFIG_LIBDIR="$DEPS/png/lib/pkgconfig" \
        CPPFLAGS="-I$DEPS/png/include" LDFLAGS="-L$DEPS/png/lib" \
        ./configure --host=$HOSTTRIPLE --prefix="$DEPS/png" \
            --disable-static --enable-shared \
            --disable-tests --disable-tools --disable-dependency-tracking \
            --with-pkgconfigdir="$DEPS/png/lib/pkgconfig" \
            CC="$CC" CFLAGS="$CFLAGS_ARM"
        make -j"$JOBS"
        make install
    )
    for f in "$DEPS/png/lib"/libpng16.so.*; do
        [ -f "$f" ] && [ ! -L "$f" ] && "$STRIP" --strip-unneeded "$f"
    done
    touch "$DEPS/.built-libpng"
fi

if [ ! -f "$DEPS/.built-alsa" ]; then
    echo "== alsa-lib 1.2.15.3"
    fetch https://www.alsa-project.org/files/pub/lib/alsa-lib-1.2.15.3.tar.bz2 \
        alsa-lib-1.2.15.3.tar.bz2 \
        7b079d614d582cade7ab8db2364e65271d0877a37df8757ac4ac0c8970be861e
    [ -d "$SRC/alsa-lib-1.2.15.3" ] || tar xjf "$SRC/alsa-lib-1.2.15.3.tar.bz2" -C "$SRC"
    (
        cd "$SRC/alsa-lib-1.2.15.3"
        # Runtime paths match the appliance rootfs (and the board today).
        ./configure --host=$HOSTTRIPLE --prefix="$DEPS/alsa" \
            --enable-shared --disable-static \
            --with-configdir=/usr/share/alsa \
            --with-plugindir=/usr/lib/alsa-lib \
            --disable-python \
            CC="$CC" CFLAGS="$CFLAGS_ARM"
        make -j"$JOBS"
        # Compiled-in ALSA_CONFIG_DIR stays /usr/share/alsa for the target,
        # but stage the config tree under deps/ instead of the host's /usr.
        make install alsaconfigdir="$DEPS/alsa/share/alsa"
    )
    for f in "$DEPS/alsa/lib"/libasound.so.* "$DEPS/alsa/lib"/libatopology.so.*; do
        [ -f "$f" ] && [ ! -L "$f" ] && "$STRIP" --strip-unneeded "$f"
    done
    touch "$DEPS/.built-alsa"
fi

###########################################################
# FreeType
#
# The --without-* flags keep configure from finding host harfbuzz/libpng/glib
# through pkg-config and mixing host include paths into the cross build.

if [ ! -f "$DEPS/.built-freetype" ]; then
    echo "== FreeType 2.13.3"
    fetch https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz freetype-2.13.3.tar.xz \
        0550350666d427c74daeb85d5ac7bb353acba5f76956395995311a9c6f063289
    [ -d "$SRC/freetype-2.13.3" ] || tar -xJf "$SRC/freetype-2.13.3.tar.xz" -C "$SRC"
    (
        cd "$SRC/freetype-2.13.3"
        # PKG_CONFIG=false: never let a host pkg-config leak host libraries
        # into the cross build (it was finding the host's brotli, harfbuzz,
        # libpng and glib).
        PKG_CONFIG=false ./configure --host=$HOSTTRIPLE --prefix="$DEPS" \
            --disable-shared --enable-static \
            --without-harfbuzz --without-brotli --without-bzip2 \
            --without-png --without-zlib
        make -j"$(nproc)"
        make install
    )
    touch "$DEPS/.built-freetype"
fi

echo "   build with: make"
