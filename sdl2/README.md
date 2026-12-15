# SDL2 for HiSilicon Hi3536DV100

SDL 2.32.10 with a `hifb` video driver for the HiSilicon Hi3536DV100 SoC and
its hardware 2D engine (TDE), plus the add-on libraries and runtime data the
frontends need (`SDL2_ttf`, `SDL2_image`, the SDL controller database).

The vendor MPP names its 2D engine API the **TDE2 API** (`hi_tde_api.h`,
`HI_TDE2_*` entries, `libtde.a`); this document calls the engine TDE.

The driver is not a compositor: it maps the SoC's hifb framebuffer layer,
exposes its pages to SDL as a single fixed-mode window, and presents by panning
on the layer's vblank. A matching `SDL_Renderer` backend performs drawing and
scaling on the TDE.

## Layout

```
hifb/
  SDL_hifb.h, SDL_hifb_internal.h   driver-private interface and page API
  SDL_hifbvideo.c                   SDL video driver (hifb layer, evdev keyboard)
  SDL_hifbrender.c                  SDL_Renderer backend backed by TDE
  hifb_tde.c, hifb_tde.h            TDE job API: blit, fill, alpha, colour key,
                                    CLUT, mirroring
  hifb_mmz.c, hifb_mmz.h            physically contiguous memory for textures
  tests/                            standalone TDE/MMZ test programs
hifb.patch                          changes applied to upstream SDL2 (see below)
gen-gamecontrollerdb.py             fetches SDL_GameControllerDB and trims it
build.sh                            build recipe for everything above
```

## Components

### Video driver (`SDL_VIDEODRIVER=hifb`)

- Takes over the existing hifb layer 0 (`/dev/fb0`, fixed 1280x720x16): the
  display controller is already configured at boot, so the driver does not set
  a mode. One window, one 60 Hz mode.
- The layer is mapped into the process as pages; frames are presented by
  panning between the two display pages (`FBIOPAN_DISPLAY`). With the optional
  vblank wait (`SDL_HIFB_VBLANK`) the pan is issued after the layer's blanking
  interval (`FBIOGET_VBLANK_HIFB`, which blocks for one refresh period).
  Panning can also run on a helper thread (`SDL_HIFB_PANTHREAD=1`; the vblank
  wait is on by default there, `SDL_HIFB_NOVBLANK` disables it), in which case
  `SDL_HIFB_WaitPan` bounds the wait before the next frame overwrites the
  page still on screen.
- Drawing goes directly into the back page as RGB555 over the layer's ARGB1555
  canvas; no shadow copy is kept when the mapping is available.
- Applications that composite themselves with the TDE can switch the layer to
  canvas mode (`SDL_HIFB_UseCanvasMode`): the canvas page becomes the drawing
  target and presentation uses `FBIO_REFRESH`, since hifb does not allow a pan
  after a refresh on the same layer.
- Keyboard input is read from evdev and pumped into SDL's event queue. Pointer
  devices are not handled.
- The window claims keyboard and mouse focus on creation, because SDL discards
  joystick events while a window exists and none has keyboard focus.

### TDE renderer (`SDL_RENDER_DRIVER=hifb`)

- An `SDL_Renderer` backend that draws straight into the hifb canvas page
  (ARGB1555, physical address known) with TDE jobs. TDE-backed operations:
  scaled and non-scaled blits (nearest and linear), global and per-pixel alpha
  blending, horizontal/vertical mirroring, and solid fills, over 16-bit
  (ARGB1555/RGB555/BGR555/RGB565/BGR565) and 32-bit
  (RGB888/ARGB8888/ABGR8888/RGBA8888/BGRA8888) formats.
- Textures are allocated in MMZ (`/dev/mmz_userdev`), because the TDE addresses
  surfaces by physical address. A texture that cannot be placed in MMZ fails at
  creation instead of falling back silently.
- Operations the TDE cannot express (colour modulation, additive/modulated/
  multiply blending, rotation, XRGB source-over) are composited on the CPU
  inside the backend. Render targets are unsupported and not advertised.
- Creation is opt-in: the backend only takes over when `SDL_RENDER_DRIVER=hifb`
  is set, so applications that do not ask for it keep SDL's software renderer.

### Helper API

Three small C interfaces are exported from the library (SDL builds with
`-fvisibility=hidden`, so they carry explicit visibility attributes):

- `SDL_HIFB_*` — page geometry and identity (`GetPage`, `GetBackPage`,
  `GetSpare`, `GetPhysBase`, `GetPageBytes`), canvas mode and presentation
  (`UseCanvasMode`, `PresentCanvas`, `WaitVblank`, `WaitPan`), layer blanking,
  keyboard device count.
- `HIFB_TDE_*` — job-based compositing (`Begin`, `Blit`, `Fill`, `End`,
  `Wait`, `WaitAll`, `Cancel`) with the format, alpha, blend, mirror and
  colour-key parameters of `HIFB_Op`, plus `SetPalette` for CLUT sources.
- `HIFB_MMZ_*` — allocation and release of physically contiguous, optionally
  cached blocks for TDE surfaces.

## Building

```
sdl2/build.sh              # SDL2 static + DB + SDL2_ttf + SDL2_image -> deps/
sdl2/build.sh --shared     # shared libSDL2-2.0.so.0                   -> deps/sdl2-shared
sdl2/build.sh --only=db    # one step only (core | db | ttf | image)
```

Outputs are installed under `deps/` (the dependency prefix used by the build):

```
deps/sdl2/                 static SDL2 (headers, libSDL2.a, sdl2-config)
deps/sdl2-shared/          shared libSDL2-2.0.so.0 (+ share/gamecontrollerdb.txt)
deps/sdl2_ttf/             SDL2_ttf 2.22.0
deps/sdl2_image/           SDL2_image 2.6.2
deps/.src/                 downloaded and extracted sources
```

The controller database is written to
`deps/sdl2-shared/share/gamecontrollerdb.txt` and is installed on the target as
`/usr/share/minui/gamecontrollerdb.txt`.

Environment overrides:

| variable | default |
|---|---|
| `CROSS_COMPILE` | the toolchain in the surrounding firmware tree (`arm-linux-musleabihf-`) |
| `SDL2_SDK` | the vendor MPP tree (`vendor/sdk/mpp`), providing `lib/libtde.a` and `include/` |
| `SDL2_TARBALL` | download `SDL2-2.32.10.tar.gz` |
| `DEPS` | the checkout's `deps/` |

Requirements: a POSIX shell, `curl`, `tar`, `patch`, `make`, autotools
(`autoconf`, `automake`, `libtool` for SDL's `configure`), and Python 3
(standard library only, for the controller database step).

## Integration with upstream SDL2

SDL's sources are not vendored. `build.sh` unpacks the pinned tarball into
`deps/.src/SDL2-2.32.10/` and integrates the driver in two steps.

**1. `hifb.patch`** (8 hunks over 6 files, applied once to the unpacked tree)
carries everything SDL itself has to know about the driver. All paths below are
relative to `deps/.src/SDL2-2.32.10/`:

- `configure.ac` — adds `--enable-video-hifb`, which compiles
  `src/video/hifb/*.c`, and calls the new check from the Linux video checks;
- `include/SDL_config.h.in` — declares `SDL_VIDEO_DRIVER_HIFB`;
- `src/video/SDL_sysvideo.h`, `src/video/SDL_video.c` — registers
  `HIFB_bootstrap` in the video driver list;
- `src/render/SDL_render.c` — registers `HIFB_RenderDriver` in the render driver
  list;
- `src/core/linux/SDL_evdev.c` — exports `SDL_EVDEV_translate_keycode` so the
  driver's keyboard pump shares SDL's keycode table.

**2. Driver sources.** Every build copies the eight files from this directory's
`hifb/` into `deps/.src/SDL2-2.32.10/src/video/hifb/` — SDL's per-driver source
directory, alongside upstream's `src/video/x11`, `src/video/offscreen` and so
on — where the configure hook picks them up. Keeping the sources separate from
the patch means the driver is edited as ordinary source: change `hifb/` and
rebuild, with no patch to regenerate. Anything written directly into the
unpacked `src/video/hifb/` is overwritten by the next build.

## TDE and vendor dependencies

The hifb renderer drives the SoC's TDE through the vendor MPP API
(`hi_tde_api.h`, the TDE2 entry points `HI_TDE2_*`, and `libtde.a`), which is
part of the vendor SDK and is not redistributable or included here. The static
SDL2 archive leaves TDE to its consumer; the shared build links `libtde.a` into
`libSDL2-2.0.so.0` (SDL links with `-no-undefined`), so consumers need only the
library. `libtde.a` is a soft-float archive, hence the
`-Wl,--no-warn-mismatch` link flag.

## Notes

- **In-tree build.** SDL's autotools setup cannot build out of tree:
  `SDL_stdinc.h` resolves `"SDL_config.h"` next to itself and would find the
  tarball's placeholder instead of the generated configuration. Both flavours
  therefore build inside `deps/.src/SDL2-2.32.10`.
- **Flavour switching.** The static and shared builds differ in
  `SDL_DYNAMIC_API`, so each run reconfigures and cleans; object files are
  never reused across the two.
- **SDL2_image** is configured with stb_image (its default) and the external
  codecs disabled: JPG and PNG decode in-library, which keeps the archive free
  of libpng/libjpeg at link time and prevents a host `pkg-config` from mixing
  build-machine headers into the cross build. Its test programs are not built
  because they link SDL2 directly and would need TDE.
- **Controller database.** Not pinned and not stored in the repository: it is
  fetched from SDL_GameControllerDB `master` on every build and trimmed to
  `platform:Linux` entries, with the source sha256 recorded in the file header.
  This trades reproducibility for freshness; the trimmed mapping rules change
  rarely enough that a build-time snapshot is adequate.
- **Test programs.** `hifb/tests/` holds two standalone programs that exercise
  the TDE and MMZ layers against the real driver (pattern blit, alpha fill,
  geometry and palette checks). They require the framebuffer to be free, so any
  application using the hifb layer must be stopped first.
