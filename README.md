# MinUI on the KG-NVR2018L

A fork of [MinUI](https://github.com/shauninman/MinUI) with a platform layer for
the KG-NVR2018L, a 2018 NVR board on a HiSilicon Hi3536DV100 (Cortex-A7, 256 MB
RAM, 16 MB SPI flash, SATA root), used as an emulation station. Display is `hifb`
at 1280x720; input comes from evdev (F310 and compatible pads).

The appliance side lives outside this repository and will be contributed here as
it reaches completion.

## Building

Needs a musl armhf cross toolchain and a `deps/` tree:

```sh
scripts/build-deps.sh                       # SDL 1.2, SDL_image, SDL_ttf, FreeType,
                                            # libpng/alsa-lib, libretro.h
make CROSS_COMPILE=arm-linux-musleabihf-    # -> build/hisi/{minui,minarch}.elf
```

`CROSS_COMPILE` is the toolchain prefix (`<triple>-`), found on `PATH` or given
as an absolute prefix. `DEPS` relocates the dependency tree; `DEBUG=1` adds
symbols. The platform owns the build in `workspace/hisi/makefile`; upstream's
per-app makefiles assume its Docker toolchains and are not used here. `msettings`
is compiled in rather than shipped as a shared library.

At runtime the platform reads its files from `SDCARD_PATH`, defined in
`workspace/hisi/platform/platform.h`. `workspace/hisi/deploy/` holds the session
scripts that start it.

---

> **README in progress.** Everything below is upstream MinUI's README, kept for
> reference; its device list does not describe this fork.

# MinUI

MinUI is a focused, custom launcher and libretro frontend for [a variety of retro handhelds](#supported-devices).

<img src="github/minui-main.png" width=320 /> <img src="github/minui-menu-gbc.png" width=320 /> 

## Features

- Simple launcher, simple SD card
- No settings or configuration
- No boxart, themes, or distractions
- Automatically hides hidden files
  and extension and region/version 
  cruft in display names
- Consistent in-emulator menu with
  quick access to save states, disc
  changing, and emulator options
- Automatically sleeps after 30 seconds 
  or press POWER to sleep (and wake)
- Automatically powers off while asleep
  after two minutes or hold POWER for
  one second
- Automatically resumes right where
  you left off if powered off while
  in-game, manually or while asleep
- Resume from manually created, last 
  used save state by pressing X in 
  the launcher instead of A
- Streamlined emulator frontend 
  (minarch + libretro cores)
- Single SD card compatible with
  multiple devices from different
  manufacturers

You can [grab the latest version here](https://github.com/shauninman/MinUI/releases).

> Devices with a physical power switch
> use MENU to sleep and wake instead of
> POWER. Once asleep the device can safely
> be powered off manually with the switch.

## Supported consoles

Base:

- Game Boy
- Game Boy Color
- Game Boy Advance
- Nintendo Entertainment System
- Super Nintendo Entertainment System
- Sega Genesis
- PlayStation

Extras:

- Neo Geo Pocket (and Color)
- Pico-8
- Pokémon mini
- Sega Game Gear
- Sega Master System
- Super Game Boy
- TurboGrafx-16 (and TurboGrafx-CD)
- Virtual Boy

## Supported Devices

| Device | Added | Status |
| -- | -- | -- |
| Anbernic RG28xx | MinUI-20240429b-2 | Legacy |
| Anbernic RG34xx | MinUI-20241227-0 | Legacy |
| Anbernic RG34xxSP | MinUI-20250920-0 | Legacy |
| Anbernic RG35xx | MinUI-20230922b-2 | Legacy |
| Anbernic RG35xx Plus | MinUI-20240106b-0 | Legacy |
| Anbernic RG35xxH | MinUI-20240120b-1 | Legacy |
| Anbernic RG35xxSP | MinUI-20240525-0 | Legacy |
| Anbernic RG40xxH | MinUI-20240717-1 | Legacy |
| Anbernic RG40xxV | MinUI-20240831-0 | Legacy | 
| Anbernic RG CubeXX | MinUI-202401028-0 | Legacy | 
| GKD Pixel | MinUI-20240120b-1 | Legacy |
| M17 | MinUI-20231126b-2 | Legacy |
| MagicX XU Mini M | MinUI-20240831-0 | Legacy | 
| MagicX Mini Zero 28 | MinUI-20250111-0 | Legacy |
| Miyoo A30 | MinUI-20240705-0 | Legacy |
| Miyoo Flip | MinUI-20250111-0 | Legacy |
| Miyoo Mini | MinUI-20230922b-2 | Legacy |
| Miyoo Mini Flip | MinUI-20251023-0 | Legacy |
| Miyoo Mini Plus | MinUI-20230922b-2 | Legacy |
| Powkiddy RGB30 | MinUI-20231014b-1 | Legacy |
| Trimui Brick | MinUI-20241028-0 | Legacy |
| Trimui Smart | MinUI-20230922b-2 | Legacy |
| Trimui Smart Pro | MinUI-20231111b-2 | Legacy |

> [!NOTE]
> **Active** actively working on compatibility and improvements specific to this device  
> **Maintained** inheriting improvements to common functionality  
> **Legacy** will be retired in a future update  
> **Retired** removed from repo, no longer updated or packaged with new releases

## Legacy versions

The original Trimui Model S version of MinUI (2021/04/03-2021/08/06) has been archived [here](https://github.com/shauninman/MinUI-Legacy-Trimui-Model-S).

The sequel, MiniUI for the Miyoo Mini (2022/04/20-2022/10/23), has been archived [here](https://github.com/shauninman/MiniUI-Legacy-Miyoo-Mini).

The return of MinUI for the original Anbernic RG35XX (2023/02/26-2023/03/26) has been archived [here](https://github.com/shauninman/MinUI-Legacy-RG35XX).

The current MinUI which introduced support for multiple devices starting with the Trimui Smart, Miyoo Mini (and Plus), and the original Anbernic RG35XX was released on [2023/09/22][init-release] with the initial functional commit 6 months earlier on [2023/03/27][init-commit].

[init-release]:https://github.com/shauninman/MinUI/releases/tag/v20230922b-2
[init-commit]:https://github.com/shauninman/MinUI/commit/53e0296ea5a2794290fb5783765af6cee0063445#diff-b993e61ab6e66a19b67c88cfb98261aa9267d250de8bb56463662f67aae1a558
