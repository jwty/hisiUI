#!/bin/sh
# Build MinUI's dependencies for the hisi target into deps/.
#
#   scripts/build-deps.sh                 # CROSS_COMPILE defaults to arm-linux-musleabihf-
#   CROSS_COMPILE=/path/to/arm-linux-musleabihf- scripts/build-deps.sh
#
# Layout: deps/{include,lib} is the install prefix for the static libraries
# (SDL 1.2.15 with the fbcon patch, SDL_image, SDL_ttf, FreeType); deps/png and
# deps/alsa hold the headers and link stubs for libpng and alsa-lib, taken from
# Alpine 3.24 armhf packages — the same userspace the board runs, so the
# sonames match at runtime. libretro.h is vendored in third_party/libretro/.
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
PATCHES=$HERE/patches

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
# SDL 1.2.15

if [ ! -f "$DEPS/.built-sdl" ]; then
    echo "== SDL 1.2.15"
    fetch https://www.libsdl.org/release/SDL-1.2.15.tar.gz SDL-1.2.15.tar.gz 9d96df8417572a2afb781a7c4c811a85
    [ -d "$SRC/SDL-1.2.15" ] || tar -xzf "$SRC/SDL-1.2.15.tar.gz" -C "$SRC"
    (
        cd "$SRC/SDL-1.2.15"
        # Without this patch SDL waits for a VT switch that never completes on
        # this board, and the launcher sits in a black screen. Idempotent, but
        # loud: a patch that does not apply is a build failure, not a warning.
        if grep -q "No console driver on this board" src/video/fbcon/SDL_fbevents.c; then
            :
        else
            patch -p1 < "$PATCHES/sdl-fbcon-no-vt-wait.patch"
        fi
        ./configure --host=$HOSTTRIPLE --prefix="$DEPS" --disable-shared --enable-static \
            --disable-video-x11 --disable-video-directfb --enable-video-fbcon \
            --disable-video-opengl --disable-video-dga --disable-video-svga \
            --disable-video-vgl --disable-video-wscons --disable-video-aalib \
            --disable-video-caca --disable-video-photon --disable-video-ggi \
            --disable-video-ps2gs --enable-joystick --enable-audio --enable-alsa \
            --disable-oss --disable-esd --disable-pulseaudio --disable-arts \
            --disable-nas --disable-sndio \
            CPPFLAGS="-I$DEPS/alsa/include" LDFLAGS="-L$DEPS/alsa/lib"
        make -j"$(nproc)"
        make install
    )
    touch "$DEPS/.built-sdl"
fi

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

###########################################################
# SDL_ttf

if [ ! -f "$DEPS/.built-ttf" ]; then
    echo "== SDL_ttf 2.0.11"
    fetch https://www.libsdl.org/projects/SDL_ttf/release/SDL_ttf-2.0.11.tar.gz SDL_ttf-2.0.11.tar.gz 61e29bd9da8d245bc2471d1b2ce591aa
    [ -d "$SRC/SDL_ttf-2.0.11" ] || tar -xzf "$SRC/SDL_ttf-2.0.11.tar.gz" -C "$SRC"
    (
        cd "$SRC/SDL_ttf-2.0.11"
        # SDL_ttf 2.0.11's configure hunts for a host sdl-config/pkg-config and
        # mixes host include paths into the cross build. It is one source file,
        # so compile it directly instead.
        "$CC" -O2 -c -I"$DEPS/include" -I"$DEPS/include/SDL" \
            -I"$DEPS/include/freetype2" -DHAVE_ALLOCA_H=1 -DHAVE_ALLOCA=1 \
            SDL_ttf.c -o SDL_ttf.o
        "$AR" rcs "$DEPS/lib/libSDL_ttf.a" SDL_ttf.o
    )
    touch "$DEPS/.built-ttf"
fi

###########################################################
# SDL_image
#
# The trap: the per-format loaders are compiled conditionally on LOAD_<FORMAT>,
# and IMG.o decides which loaders are tried.  Objects built without their
# define are stubs (IMG_isBMP returns 0), which shows up as "Unsupported image
# format" for BMP and a NULL surface crash in minarch's save-state preview.
# MinUI needs BMP and PNG; the other loaders are still compiled (IMG.c calls
# their init functions unconditionally) but produce stubs.

if [ ! -f "$DEPS/.built-image" ]; then
    echo "== SDL_image 1.2.12"
    fetch https://www.libsdl.org/projects/SDL_image/release/SDL_image-1.2.12.tar.gz SDL_image-1.2.12.tar.gz a0f9098ebe5400f0bdc9b62e60797ecb
    [ -d "$SRC/SDL_image-1.2.12" ] || tar -xzf "$SRC/SDL_image-1.2.12.tar.gz" -C "$SRC"
    (
        cd "$SRC/SDL_image-1.2.12"
        # Compile the whole library here so every object sees the same LOAD_*
        # defines; see the trap above. All loaders are compiled: IMG.c calls
        # every IMG_Init<fmt> unconditionally, and the ones without their
        # LOAD_* define compile to stubs (their #else branch).
        for f in IMG.c IMG_*.c; do
            "$CC" -O2 -c -I. -I"$DEPS/include" -I"$DEPS/include/SDL" -I"$DEPS/png/include" \
                -DLOAD_BMP -DLOAD_PNG "$f"
        done
        "$AR" rcs "$DEPS/lib/libSDL_image.a" IMG.o IMG_*.o
    )
    touch "$DEPS/.built-image"
fi

# MinUI includes the extension headers as <SDL/SDL_image.h> and also as
# <SDL_image.h>, so install them in both places.
echo "== headers"
for pair in "SDL_image.h:SDL_image-1.2.12" "SDL_ttf.h:SDL_ttf-2.0.11"; do
    name=${pair%%:*}; dir=${pair#*:}
    [ -f "$SRC/$dir/$name" ] || continue
    mkdir -p "$DEPS/include/SDL"
    cp "$SRC/$dir/$name" "$DEPS/include/$name"
    cp "$SRC/$dir/$name" "$DEPS/include/SDL/$name"
done

echo
echo "== done: $(ls "$DEPS"/lib/*.a | wc -l) static libs in $DEPS/lib"
echo "   build with: make"
