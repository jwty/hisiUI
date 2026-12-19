#!/bin/sh
# MinUI session supervisor for the KG-NVR2018L.
#
# Started by /etc/init.d/minui (supervise-daemon). Owns the things MinUI assumes
# are already true: a holder of /dev/fb0, HDMI audio enabled, the loop that runs
# a pak after the launcher exits (openRom() writes /run/minui/next and exits — the
# launcher is half of a pair), and the hardware watchdog.
#
# Watchdog policy:
#   L1  a child exits            -> the loop restarts it (below)
#   L2  heartbeat stale          -> kill the frontend, keep the box up
#   L3  L2 keeps happening       -> log only for now
#   L4  this script stops petting -> hardware reset (kernel/petter wedged)
# The heartbeat is written from the present path inside the apps (one writer,
# common/api.c), so "stale" means "the app stopped making progress", not "no
# bytes arrived on some file".
#
# Children are started in the background and waited on. A POSIX shell defers
# traps while a foreground child runs, so a plain `minui.elf` in the foreground
# makes the service unstoppable (OpenRC then kills only this shell and orphans
# the launcher — learned the hard way).
#
# Logs go to tmpfs and are size-capped: a failing loop must not fill RAM.

SYSTEM_PATH=/opt/minui
DATA_PATH=/data
export SYSTEM_PATH DATA_PATH
LOG=/tmp/minui.log
LOG_MAX=524288          # 512 KiB
RUN_DIR=/run/minui
NEXT_PATH=$RUN_DIR/next
EXEC_PATH=$RUN_DIR/exec
ACTIVE_PID=$RUN_DIR/active.pid
KEEPER=/usr/local/sbin/hisi-vo-init
USERDATA="$DATA_PATH/.userdata/shared/.minui"
SLEEP_PATH=$RUN_DIR/sleep
AUTO_RESUME_PATH=$RUN_DIR/auto_resume
WATCHDOG=/dev/watchdog
HB=$RUN_DIR/hb
HB_STALE=20             # seconds without a flip -> restart the frontend
HB_QUIET=3              # log heartbeat gaps larger than this
PET_INTERVAL=10         # effective timeout is ~2.1x the module margin (66 s)

log() {
	printf '%s %s\n' "$(date '+%H:%M:%S')" "$*" >> "$LOG"
}

cap_log() {
	[ -f "$LOG" ] || return 0
	[ "$(wc -c < "$LOG")" -gt "$LOG_MAX" ] && : > "$LOG"
}

# Mount the removable data partition (labelled MINUIDATA) at DATA_PATH.
# Init must not depend on it; if absent, use a volatile tmpfs so the launcher
# still starts with an empty library instead of crash-looping.
mount_data() {
	if grep -q " $DATA_PATH " /proc/mounts 2>/dev/null; then
		return 0
	fi
	mkdir -p "$DATA_PATH" 2>/dev/null || true
	dev=$(findfs LABEL=MINUIDATA 2>/dev/null || true)
	if [ -n "$dev" ]; then
		if mount -t ext4 -o rw,noatime "$dev" "$DATA_PATH" 2>/dev/null; then
			log "data: mounted $dev on $DATA_PATH"
		elif mount -t vfat -o rw,noatime,utf8=1 "$dev" "$DATA_PATH" 2>/dev/null; then
			log "data: mounted $dev on $DATA_PATH"
		fi
	fi
	if ! grep -q " $DATA_PATH " /proc/mounts 2>/dev/null; then
		mount -t tmpfs -o size=16M,mode=0755 tmpfs "$DATA_PATH" 2>/dev/null || true
		log "data: no MINUIDATA device; using volatile $DATA_PATH"
	fi
	mkdir -p "$DATA_PATH/Roms" "$DATA_PATH/Saves" "$DATA_PATH/Bios" \
		"$DATA_PATH/.userdata/shared/.minui" "$DATA_PATH/.userdata/hisi/logs" \
		"$DATA_PATH/Emus/hisi" "$DATA_PATH/Tools/hisi" 2>/dev/null || true
}

# Best-effort clean stop: flush and unmount DATA_PATH without hanging shutdown.
# Abrupt power loss relies on the filesystem journal; mount_data() falls back to
# volatile DATA_PATH if the device is left unmountable.
stop_data() {
	grep -q " $DATA_PATH " /proc/mounts 2>/dev/null || return 0
	sync
	if timeout 3 umount "$DATA_PATH" 2>/dev/null; then
		log "data: unmounted $DATA_PATH"
		return 0
	fi
	sleep 1
	sync
	if timeout 3 umount "$DATA_PATH" 2>/dev/null; then
		log "data: unmounted $DATA_PATH"
		return 0
	fi
	log "data: unmount $DATA_PATH timed out/busy"
}

heartbeat_age() {
	now=$(date +%s)
	m=$(stat -c %Y "$HB" 2>/dev/null) || { echo 999; return; }
	echo $((now - m))
}

# Pets while the foreground app is making progress. A job that never touches
# the heartbeat (a non-drawing tool) is logged once and left alone; a job that
# touches it and then goes stale is killed by process group.
pet_loop() {
	stale_kills=0
	job=""
	job_started=0
	monitored=0
	unmonitored_logged=0
	while :; do
		# 3>&- matters: a child that inherits the watchdog fd would keep the
		# device open after this loop is killed, delaying the V-close disarm.
		sleep "$PET_INTERVAL" 3>&-
		now=$(date +%s)
		pid=$(cat "$ACTIVE_PID" 2>/dev/null)
		case "$pid" in
		''|*[!0-9]*) pid="" ;;
		esac
		if [ -z "$pid" ]; then
			job=""
		elif [ "$pid" != "$job" ]; then
			job=$pid
			job_started=$now
			monitored=0
			unmonitored_logged=0
		fi
		if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
			[ -e "$HB" ] && monitored=1
			if [ "$monitored" = 1 ]; then
				age=$(heartbeat_age)
				if [ "$age" -gt "$HB_STALE" ]; then
					log "watchdog: heartbeat ${age}s stale, killing job $pid"
					[ "$pid" -gt 1 ] && kill -9 -"$pid" 2>/dev/null
					rm -f "$HB"
					stale_kills=$((stale_kills + 1))
					if [ "$stale_kills" -ge 3 ]; then
						log "watchdog: ${stale_kills} staleness restarts (L3: would reboot here)"
						stale_kills=0
					fi
					job=""
				elif [ "$age" -gt "$HB_QUIET" ]; then
					log "watchdog: heartbeat gap ${age}s"
				fi
			elif [ "$unmonitored_logged" = 0 ] &&
			     [ $((now - job_started)) -ge "$HB_STALE" ]; then
				log "watchdog: job $pid does not pet the heartbeat; not monitored"
				unmonitored_logged=1
			fi
		fi
		printf '.' >&3 2>/dev/null || { log "watchdog: pet failed"; return; }
	done
}

wd_open=0
pet_pid=""
watchdog_start() {
	# Loaded here because Alpine's watchdog service used to do it. open_wdt is the
	# Hisilicon source implementation, whose magic close actually disarms; the
	# vendor wdt.ko inverts it (V keeps the dog running), so it is only a fallback.
	modprobe open_wdt 2>/dev/null || modprobe wdt 2>/dev/null
	if [ ! -e "$WATCHDOG" ]; then
		log "watchdog: $WATCHDOG absent, not watching"
		return 0
	fi
	# Only the source implementation implements the documented magic close; the
	# vendor module inverts it, so on that one the V-close below must not be used.
	wd_magic=0
	lsmod 2>/dev/null | grep -q '^open_wdt' && wd_magic=1
	exec 3>"$WATCHDOG" || { log "watchdog: cannot open $WATCHDOG"; return 0; }
	wd_open=1
	printf '.' >&3
	: > "$HB"
	pet_loop &
	pet_pid=$!
	log "watchdog: armed (pet ${PET_INTERVAL}s, stale ${HB_STALE}s)"
}

watchdog_stop() {
	if [ -n "$pet_pid" ]; then
		# SIGKILL, then reap: a TERM would be deferred while the loop sits in
		# sleep, and a pet landing after the V clears the magic-close marker --
		# the final close then leaves the watchdog running and the board resets.
		kill -9 "$pet_pid" 2>/dev/null
		wait "$pet_pid" 2>/dev/null
		pet_pid=""
	fi
	if [ "$wd_open" = 1 ]; then
		if [ "$wd_magic" = 1 ]; then
			printf 'V' >&3 2>/dev/null
			log "watchdog: disarmed"
		else
			# Vendor module: V keeps the dog running. Closing without it hands
			# the device to the kernel feeder, so at least the box does not
			# reset on a clean stop (loses protection until the next boot).
			log "watchdog: vendor module, cannot disarm (left fed)"
		fi
		exec 3>&-
		wd_open=0
	fi
}

child=""
on_stop() {
	log "stopping"
	p=$(cat "$ACTIVE_PID" 2>/dev/null)
	case "$p" in ''|*[!0-9]*) p="" ;; esac
	[ -n "$p" ] && [ "$p" -gt 1 ] && kill -9 -"$p" 2>/dev/null
	[ -n "$child" ] && kill -9 "$child" 2>/dev/null
	kill -9 $(pidof minui.elf) $(pidof minarch.elf) 2>/dev/null
	rm -f "$ACTIVE_PID"
	stop_data
	watchdog_stop
	# The canvas holder outlives the session: it belongs to hisi-media, or was
	# started here as a fallback. Killing it would blank the panel until
	# something opened fb0 again.
	exit 0
}
trap on_stop TERM INT

# Run a command in the background and wait, so signals are handled while it runs.
# Its process group is recorded for the stale watchdog and on_stop.
run_bg() {
	rm -f "$HB" "$ACTIVE_PID"
	: > "$HB"
	setsid "$@" >> "$LOG" 2>&1 3>&- &
	child=$!
	echo "$child" > "$ACTIVE_PID"
	wait "$child"
	rc=$?
	rm -f "$ACTIVE_PID"
	child=""
	return $rc
}

# A holder is a hisi-vo-init that still owns the framebuffer; the display owner
# also holds the HDMI transmitter, which is what makes audio setup and AVMUTE
# possible. A pid alone is not proof: a holder on its way out still matches
# pidof but no longer owns the device.
owns_fd() {
	ls -l "/proc/$1/fd" 2>/dev/null | grep -q "$2"
}
holder_ok() {
	for pid in $(pidof hisi-vo-init 2>/dev/null); do
		owns_fd "$pid" fb0 && return 0
	done
	return 1
}
keeper_ok() {
	for pid in $(pidof hisi-vo-init 2>/dev/null); do
		owns_fd "$pid" fb0 && owns_fd "$pid" hdmi && return 0
	done
	return 1
}

start_keeper() {
	# hisi-media's holder normally owns both. Wait briefly for it, then take
	# over: a holder that lost HDMI is replaced, not kept.
	i=0
	while [ "$i" -lt 20 ]; do
		keeper_ok && return 0
		sleep 0.25
		i=$((i + 1))
	done
	if holder_ok; then
		log "keeper: holder without HDMI, replacing it"
		kill $(pidof hisi-vo-init) 2>/dev/null
		sleep 1
	fi
	log "keeper: starting display owner"
	"$KEEPER" --init --hold /dev/fb0 >> "$LOG" 2>&1 3>&- &
	sleep 2
}

# Clear anything a previous (killed) session left behind, so a restart cannot end
# up with two launchers or two games.
kill_strays() {
	p=$(cat "$ACTIVE_PID" 2>/dev/null)
	case "$p" in ''|*[!0-9]*) p="" ;; esac
	if [ -n "$p" ] && [ "$p" -gt 1 ]; then
		log "stray job group $p: killing"
		kill -9 -"$p" 2>/dev/null
	fi
	rm -f "$ACTIVE_PID"
	for p in $(pidof minui.elf) $(pidof minarch.elf); do
		log "stray pid $p: killing"
		kill -9 "$p" 2>/dev/null
	done
}

# AudioEnable is off after boot and a killed emulator leaves AO claimed (next
# open fails with AO_SetPubAttr=0xa0168009). Ask the keeper to re-assert the
# link: it owns /dev/hdmi, and the ack keeps a pak from starting before SetAttr's
# SCDC round trip (seconds) has finished.
enable_audio() {
	req=$(( $(cat /run/hisi/vo-audio 2>/dev/null || echo 0) + 1 ))
	echo "$req" > /run/hisi/vo-audio
	i=0
	while [ "$i" -lt 150 ]; do
		ack=$(cat /run/hisi/vo-audio-done 2>/dev/null || echo 0)
		[ "$ack" -ge "$req" ] && return 0
		sleep 0.1
		i=$((i+1))
	done
	log "audio: request $req not acknowledged"
}

quick_exits=0
audio_dirty=1           # force the first re-assert

cap_log
mkdir -p /run/hisi "$RUN_DIR"
kill_strays
mount_data
# Runtime state lives in /run and dies with a reboot; what survives is a
# mid-sleep service restart, which is not a wake either. The userdata paths are
# the pre-move location and are cleared once.
if [ -e "$SLEEP_PATH" ] || [ -e "$AUTO_RESUME_PATH" ] ||
   [ -e "$USERDATA/sleep" ] || [ -e "$USERDATA/auto_resume.txt" ]; then
	log "session: dropping stale sleep state"
	rm -f "$SLEEP_PATH" "$AUTO_RESUME_PATH" "$USERDATA/sleep" "$USERDATA/auto_resume.txt"
fi
log "session: start (kernel $(uname -r))"

start_keeper
i=0
while [ ! -e /dev/fb0 ] && [ $i -lt 20 ]; do
	sleep 0.5; i=$((i + 1))
done
enable_audio
audio_dirty=0
watchdog_start

touch "$EXEC_PATH"
while [ -f "$EXEC_PATH" ]; do
	cap_log
	started=$(date +%s)
	log "menu: start"
	run_bg "$SYSTEM_PATH/bin/minui.elf"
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
		rm -f "$HB" "$ACTIVE_PID"
		setsid sh -c "$cmd" >> "$LOG" 2>&1 3>&- &
		child=$!
		echo "$child" > "$ACTIVE_PID"
		wait "$child"
		pak_rc=$?
		rm -f "$ACTIVE_PID"
		child=""
		log "pak: exit $pak_rc"
		# Re-assert AO before every launch: a crash or kill leaves it claimed,
		# and a clean exit can still leave the next open on a stale configuration.
		audio_dirty=1
	fi
done
