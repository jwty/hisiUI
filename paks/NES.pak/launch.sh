#!/bin/sh
# NES.pak -- minarch, MinUI's own libretro frontend, with the QuickNES core.

PLATFORM=hisi
SDCARD_PATH=/opt/minui

BIOS_PATH="$SDCARD_PATH/Bios"
ROMS_PATH="$SDCARD_PATH/Roms"
SAVES_PATH="$SDCARD_PATH/Saves"
SYSTEM_PATH="$SDCARD_PATH/.system/$PLATFORM"
CORES_PATH="$SYSTEM_PATH/cores"
USERDATA_PATH="$SDCARD_PATH/.userdata/$PLATFORM"
SHARED_USERDATA_PATH="$SDCARD_PATH/.userdata/shared"
LOGS_PATH="$USERDATA_PATH/logs"

mkdir -p "$BIOS_PATH" "$SAVES_PATH" "$LOGS_PATH"

ROM="$1"

cd "$USERDATA_PATH" || exit 1
HOME="$USERDATA_PATH"
export HOME

: > /run/minui/hb 2>/dev/null
exec "$CORES_PATH/minarch.elf" "$CORES_PATH/quicknes_libretro.so" "$ROM"
