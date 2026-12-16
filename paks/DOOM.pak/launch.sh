#!/bin/sh

PLATFORM=hisi
SDCARD_PATH=${SDCARD_PATH:-/opt/minui}   # override for offline testing
PAK_DIR=$(cd "$(dirname "$0")" && pwd)
ROMS_PATH="$SDCARD_PATH/Roms/Doom (DOOM)"
SAVES_PATH="$SDCARD_PATH/Saves/Doom (DOOM)"
LOGS_PATH="$SDCARD_PATH/.userdata/$PLATFORM/logs"
DEFAULT_IWAD=freedoom2.wad
LOG="$LOGS_PATH/doom.log"

mkdir -p "$SAVES_PATH" "$LOGS_PATH"
[ -f "$LOG" ] && [ "$(wc -c < "$LOG")" -gt 524288 ] && : > "$LOG"

die() {
	echo "DOOM: $*" >> "$LOG"
	echo "DOOM: $*" >&2
	exit 1
}

resolve() {
	case "$1" in
	/*) printf '%s' "$1" ;;
	*)  printf '%s/%s' "$ROMS_PATH" "$1" ;;
	esac
}

trim() {
	printf '%s' "$1" | sed 's/^[[:space:]]*//; s/[[:space:]]*$//'
}

# --- parse a descriptor -------------------------------------------------------

IWAD=
ENGINE=
DIFF=
MAP=
NAME=
COMPLEVEL=
MODS=
DEHS=

parse_descriptor() {
	while IFS= read -r line || [ -n "$line" ]; do
		line=$(printf '%s' "$line" | tr -d '\r')
		line=${line%%#*}
		line=$(trim "$line")
		case "$line" in
		''|'-- end --'|'--end--') [ -z "$line" ] && continue || break ;;
		esac
		key=$(trim "${line%%=*}")
		val=$(trim "${line#*=}")
		case "$key" in
		IWAD)   IWAD=$val ;;
		ENGINE) ENGINE=$val ;;
		DIFF)   DIFF=$val ;;
		MAP)    MAP=$val ;;
		NAME)   NAME=$val ;;
		COMPLEVEL) COMPLEVEL=$val ;;
		MOD)    MODS="$MODS
$val" ;;
		DEH)    DEHS="$DEHS
$val" ;;
		esac
	done < "$1"
}

# --- single-file mode: IWAD or PWAD? ------------------------------------------

wad_magic() {
	dd if="$1" bs=1 count=4 2>/dev/null
}

# --- main ---------------------------------------------------------------------

ROM="$1"
[ -n "$ROM" ] || die "no file given"

case "$ROM" in
*.doom)
	[ -f "$ROM" ] || die "descriptor not found: $ROM"
	parse_descriptor "$ROM"
	slug=${NAME:-$(basename "$ROM" .doom)}
	;;
*)
	[ -f "$ROM" ] || die "file not found: $ROM"
	slug=$(basename "$ROM")
	slug=${slug%.*}
	case "$(wad_magic "$ROM")" in
	IWAD)  IWAD=$ROM ;;
	PWAD)  IWAD=$DEFAULT_IWAD
	       MODS="$MODS
$ROM" ;;
	*)     die "not a WAD: $ROM" ;;
	esac
	;;
esac

# slug must be a safe directory name
slug=$(printf '%s' "$slug" | tr ' /' '__')
[ -n "$slug" ] || slug=default

[ -n "$IWAD" ] || IWAD=$DEFAULT_IWAD
IWAD=$(resolve "$IWAD")
[ -f "$IWAD" ] || die "IWAD not found: $IWAD (put it in $ROMS_PATH)"

case "$ENGINE" in
''|woof) ENGINE=woof ;;
*) die "unsupported ENGINE=$ENGINE" ;;
esac

STATE="$SAVES_PATH/$slug"
mkdir -p "$STATE/savegames" "$STATE/shots"

# --- assemble arguments -------------------------------------------------------

set -- -iwad "$IWAD" \
	-config "$STATE/woof.cfg" \
	-save "$STATE/savegames" \
	-shotdir "$STATE/shots"

if [ -n "$MODS" ]; then
	OLDIFS=$IFS
	IFS='
'
	for m in $MODS; do
		[ -n "$m" ] || continue
		set -- "$@" -file "$(resolve "$m")"
	done
	IFS=$OLDIFS
fi

if [ -n "$DEHS" ]; then
	OLDIFS=$IFS
	IFS='
'
	for d in $DEHS; do
		[ -n "$d" ] || continue
		set -- "$@" -deh "$(resolve "$d")"
	done
	IFS=$OLDIFS
fi

# Both keys imply autostart: give both, or neither.  A two-digit MAP ("23")
# works for Doom 1 as well as commercial (-warp 23 is parsed as E2M3).
[ -n "$COMPLEVEL" ] && set -- "$@" -complevel "$COMPLEVEL"
[ -n "$DIFF" ] && set -- "$@" -skill "$DIFF"
if [ -n "$MAP" ]; then
	set -- "$@" -warp $MAP
fi

# --- environment --------------------------------------------------------------

export SDL_VIDEODRIVER=hifb
export WOOF_TDE=1
export ALSOFT_DRIVERS=alsa
export ALSOFT_HRTF=0
export DOOMWADDIR="$ROMS_PATH"
export HOME="$STATE"

cd "$STATE" || die "cannot enter $STATE"

echo "$(date '+%Y-%m-%d %H:%M:%S') DOOM start: $ROM (iwad $(basename "$IWAD"), slug $slug)" >> "$LOG"

# Arm the session heartbeat; Woof keeps it fresh from its frame loop.
: > /run/minui/hb 2>/dev/null
exec "$PAK_DIR/$ENGINE" "$@" >> "$LOG" 2>&1
