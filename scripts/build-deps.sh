#!/bin/sh
# Build MinUI's dependencies for the hisi target into deps/.
#
#   scripts/build-deps.sh                 # CROSS_COMPILE defaults to arm-linux-musleabihf-
#   CROSS_COMPILE=/path/to/arm-linux-musleabihf- scripts/build-deps.sh
#
# Layout: deps/{include,lib} is the install prefix for FreeType; deps/png and
# deps/alsa hold the headers and link stubs for libpng and alsa-lib, taken from
# Alpine 3.24 armhf packages — the same userspace the board runs, so the
# sonames match at runtime. libretro.h is vendored in third_party/libretro/.
# SDL2 and its add-ons are built by sdl2/build.sh into this same deps/ tree.
#
# Everything is installed under deps/. Sources and build trees stay in
# deps/.src/ so rebuilds work offline; a completed package is marked with
# deps/.built-<name> so re-runs skip it.
set -eu

CROSS=${CROSS_COMPILE:-arm-linux-musleabihf-}
# SDL's 2012 config.sub rejects musl triples; pass the compiler explicitly.
HOSTTRIPLE=${HOSTTRIPLE:-arm-linux-gnueabi}
ALPINE_BRANCH=${ALPINE_BRANCH:-v3.24}
ALPINE_ARCH=${ALPINE_ARCH:-armhf}
ALPINE_BASE=https://dl-cdn.alpinelinux.org/alpine/$ALPINE_BRANCH/main/$ALPINE_ARCH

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

fetch() { # url file md5
    [ -f "$SRC/$2" ] || curl -fsSL -o "$SRC/$2" "$1"
    got=$(md5sum "$SRC/$2" | cut -d' ' -f1)
    [ "$got" = "$3" ] || { echo "error: md5 mismatch for $2 ($got)" >&2; exit 1; }
}

###########################################################
# Alpine dev trees (libpng, alsa-lib)

apk_install() { # destdir package...
    dest=$1; shift
    index=$SRC/APKINDEX.tar.gz
    [ -f "$index" ] || curl -fsSL -o "$index" "$ALPINE_BASE/APKINDEX.tar.gz"
    [ -f "$SRC/APKINDEX" ] || tar -xzf "$index" -C "$SRC" APKINDEX
    for pkg in "$@"; do
        ver=$(awk -v p="$pkg" '/^P:/{name=substr($0,3)} /^V:/{if(name==p){print substr($0,3); exit}}' "$SRC/APKINDEX")
        [ -n "$ver" ] || { echo "error: $pkg not in APKINDEX" >&2; exit 1; }
        file="$pkg-$ver.apk"
        [ -f "$SRC/$file" ] || curl -fsSL -o "$SRC/$file" "$ALPINE_BASE/$file"
        echo "   $file"
        # apk v2 packages are tarballs; drop "usr/" and the metadata entries so
        # the tree is include/ and lib/ like a normal prefix.
        mkdir -p "$dest"
        tar -xzf "$SRC/$file" -C "$dest" --strip-components=1 --exclude='.*'
    done
}

# Not stamped: extraction is cheap and keeps the trees complete if packages are
# added later.
echo "== alpine: libpng, zlib, alsa-lib (${ALPINE_ARCH}, $ALPINE_BRANCH)"
apk_install "$DEPS/png" libpng libpng-dev zlib zlib-dev
apk_install "$DEPS/alsa" alsa-lib alsa-lib-dev

###########################################################
# FreeType
#
# The --without-* flags keep configure from finding host harfbuzz/libpng/glib
# through pkg-config and mixing host include paths into the cross build.

if [ ! -f "$DEPS/.built-freetype" ]; then
    echo "== FreeType 2.13.3"
    fetch https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz freetype-2.13.3.tar.xz f3b4432c4212064c00500e1ad63fbc64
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
