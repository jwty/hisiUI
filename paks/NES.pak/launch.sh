#!/bin/sh
# NES.pak -- minarch, MinUI's own libretro frontend, with the QuickNES core.

PLATFORM=hisi
SYSTEM_PATH=${SYSTEM_PATH:-/opt/minui}
DATA_PATH=${DATA_PATH:-/data}

BIOS_PATH="$DATA_PATH/Bios"
ROMS_PATH="$DATA_PATH/Roms"
SAVES_PATH="$DATA_PATH/Saves"
CORES_PATH="$SYSTEM_PATH/cores"
USERDATA_PATH="$DATA_PATH/.userdata/$PLATFORM"
SHARED_USERDATA_PATH="$DATA_PATH/.userdata/shared"
LOGS_PATH="$USERDATA_PATH/logs"

mkdir -p "$BIOS_PATH" "$SAVES_PATH" "$LOGS_PATH"

ROM="$1"

cd "$USERDATA_PATH" || exit 1
HOME="$USERDATA_PATH"
export HOME

: > /run/minui/hb 2>/dev/null
exec "$CORES_PATH/minarch.elf" "$CORES_PATH/quicknes_libretro.so" "$ROM"
