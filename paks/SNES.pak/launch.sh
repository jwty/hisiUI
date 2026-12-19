#!/bin/sh
# SNES.pak -- minarch with the snes9x2005 core.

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
exec "$CORES_PATH/minarch.elf" "$CORES_PATH/snes9x2005_libretro.so" "$ROM"
