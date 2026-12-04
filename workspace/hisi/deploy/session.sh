#!/bin/sh
# MinUI session supervisor for the KG-NVR2018L.
#
# Started by /etc/init.d/minui (supervise-daemon). Owns the things MinUI assumes
# are already true: a holder of /dev/fb0, HDMI audio enabled, and the loop that
# runs a pak after the launcher exits (openRom() writes /tmp/next and exits —
# the launcher is half of a pair).
#
# Children are started in the background and waited on. A POSIX shell defers
# traps while a foreground child runs, so a plain `minui.elf` in the foreground
# makes the service unstoppable (OpenRC then kills only this shell and orphans
# the launcher — learned the hard way).
#
# Logs go to tmpfs and are size-capped: a failing loop must not fill RAM.

SDCARD_PATH=/opt/minui
LOG=/tmp/minui.log
LOG_MAX=524288          # 512 KiB
NEXT_PATH=/tmp/next
EXEC_PATH=/tmp/minui_exec
AUDIO=/usr/local/sbin/hdmi-audio-test
KEEPER=/usr/local/sbin/hisi-vo-init

log() {
	printf '%s %s\n' "$(date '+%H:%M:%S')" "$*" >> "$LOG"
}

cap_log() {
	[ -f "$LOG" ] || return 0
	[ "$(wc -c < "$LOG")" -gt "$LOG_MAX" ] && : > "$LOG"
}

child=""
on_stop() {
	log "stopping"
	[ -n "$child" ] && kill -9 "$child" 2>/dev/null
	kill -9 $(pidof minui.elf) $(pidof minarch.elf) 2>/dev/null
	# The canvas holder outlives the session: it belongs to hisi-media, or was
	# started here as a fallback. Killing it would blank the panel until
	# something opened fb0 again.
	exit 0
}
trap on_stop TERM INT

# Run a command in the background and wait, so signals are handled while it runs.
run_bg() {
	"$@" >> "$LOG" 2>&1 &
	child=$!
	wait "$child"
	rc=$?
	child=""
	return $rc
}

# hisi-media starts the canvas holder with `hisi-vo-init --init --hold`; closing
# the last fd blanks the layer (docs/10-media.md), so a --keep holder here is the
# fallback for when none is running. A pid alone is not proof: a holder that is
# on its way out still matches pidof but no longer owns the framebuffer.
holder_ok() {
	for pid in $(pidof hisi-vo-init 2>/dev/null); do
		ls -l "/proc/$pid/fd" 2>/dev/null | grep -q fb0 && return 0
	done
	return 1
}

start_keeper() {
	holder_ok && return 0
	log "keeper: no holder running, starting --keep fallback"
	"$KEEPER" --keep /dev/fb0 >> "$LOG" 2>&1 &
	sleep 2
}

# Clear anything a previous (killed) session left behind, so a restart cannot end
# up with two launchers or two games.
kill_strays() {
	for p in $(pidof minui.elf) $(pidof minarch.elf); do
		log "stray pid $p: killing"
		kill -9 "$p" 2>/dev/null
	done
}

# The HDMI transmitter's AudioEnable is off after boot, and a killed emulator
# leaves AO claimed (next open fails with AO_SetPubAttr=0xa0168009). --secs 0
# sets the attribute without playing a tone.
enable_audio() {
	"$AUDIO" --secs 0 >> "$LOG" 2>&1
}

quick_exits=0
audio_dirty=1           # force the first re-assert

cap_log
kill_strays
log "session: start (kernel $(uname -r))"

start_keeper
i=0
while [ ! -e /dev/fb0 ] && [ $i -lt 20 ]; do
	sleep 0.5; i=$((i + 1))
done
enable_audio
audio_dirty=0

touch "$EXEC_PATH"
while [ -f "$EXEC_PATH" ]; do
	cap_log
	started=$(date +%s)
	log "menu: start"
	run_bg "$SDCARD_PATH/.system/hisi/bin/minui.elf"
	rc=$?
	elapsed=$(( $(date +%s) - started ))
	log "menu: exit $rc after ${elapsed}s"

	if [ "$elapsed" -lt 3 ]; then
		quick_exits=$((quick_exits + 1))
		if [ "$quick_exits" -ge 3 ]; then
			log "menu: 3 exits under 3 s, backing off"
			sleep 5
			quick_exits=0
		fi
	else
		quick_exits=0
	fi

	if [ -f "$NEXT_PATH" ]; then
		cmd=$(cat "$NEXT_PATH")
		rm -f "$NEXT_PATH"
		log "pak: $cmd"
		if [ "$audio_dirty" = 1 ]; then
			enable_audio
			audio_dirty=0
		fi
		eval "$cmd" >> "$LOG" 2>&1 &
		child=$!
		wait "$child"
		pak_rc=$?
		child=""
		log "pak: exit $pak_rc"
		# A clean exit releases AO; a crash or kill leaves it claimed, so the
		# next launch would be silent without a re-assert.
		[ "$pak_rc" -ne 0 ] && audio_dirty=1
	fi
done
