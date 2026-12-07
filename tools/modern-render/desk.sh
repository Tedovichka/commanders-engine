#!/usr/bin/env bash
# A match of the native Linux app on a desktop as a player has it, with the engine of this tree: the tree's own
# native/buildhost/test/desktop-run.sh (a KWin of its own with two outputs, the app over the whole screen, an
# easy bot, the chat line, Esc, SURRENDER, the results, screenshots at its steps), against a test stand of the suite
# (<test work folder>/test/stand.sh up <name> auto <kit>, TIME_SCALE=1 for a match to look at).
#   tools/modern-render/desk.sh <label> <stand> [seconds of play, 300]
# label: letters and digits; the run's folder is <test work folder>/native-client/runs/desk-<label>-<time>.
# The app is the Linux bundle of the stand's kit, and it downloads the engine from the stand's site as a player's
# does: put the tree's engine there first (build/kit-native/engine into site/engine/<commit>/windows of the stand,
# as new files: the stand's kit is hard links of a kit that others read).
#   ENGINE=tree         the engine of the tree's build by the shell's --engine instead, no download
#   APP=windows         the app for Windows of the stand's kit (its test build, test/CommandersOnline-test.exe, which
#                       takes the test's script) under Wine, in place of the Linux bundle
#   APP=tree            the Linux bundle of the tree's build (tools/modern-render/build.sh WORKTREE shell-linux) in
#                       place of the kit's: a build of uncommitted changes does not update itself to the site's
#   BENCH=low           the app's benchmark of the settings at that detail before the match (DESK_BENCH)
#   DEVICE=d3d8|webgpu  COMMANDERS_DEVICE of the engine; without it the engine's own choice (its own device)
#   LOSE_AFTER=200      COMMANDERS_DEVICE_LOSE_AFTER: the device is lost on purpose so many seconds after its start
#   CMDS="wait 40; shot play; toturned; wait 20; shot turned; geometry; towide"
#                       commands of the desk (desktop-session.sh: shot, toturned, towide, geometry, key, click...) given
#                       once the match shows; "wait <seconds>" waits here. toturned and towide move the app to the
#                       other output, of another size: the game's window and its resolution follow
#   MAP                 the map of the match (tournament-desert)
# One GPU workload at a time on the test machine: the run holds <test work folder>/gpu.lock; the tree's script takes the
# lock of the native runs and does not start while someone plays a game there.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 2 ] || { sed -n 2,22p "$0" >&2; exit 2; }
VARS="LABEL=$(printf %q "$1") STAND=$(printf %q "$2") SECS=$(printf %q "${3:-300}")"
for k in ENGINE APP DEVICE LOSE_AFTER CMDS MAP BENCH; do
	[ -n "${!k:-}" ] && VARS+=" $k=$(printf %q "${!k}")"
done
"${SSH[@]}" "$VARS bash -s" <<'REMOTE'
set -uo pipefail
TREE="$HOME/buildroot/modern/tree"
S="$(readlink -f "$HOME/commanders-host/test-runs/stands/$STAND")"
[ -f "$S/stand.json" ] || { echo "no stand $STAND: ~/commanders-host/test/stand.sh up $STAND auto <kit>" >&2; exit 2; }
URL="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["url"])' "$S/stand.json")"
if [ "${APP:-}" = windows ]; then
	APP="$S/kit/test/CommandersOnline-test.exe"
	[ -f "$APP" ] || { echo "the stand's kit has no test/CommandersOnline-test.exe" >&2; exit 2; }
elif [ "${APP:-}" = tree ]; then
	APP="$TREE/build/shell-linux/CommandersOnline-linux.tar.gz"
	[ -f "$APP" ] || { echo "no bundle of the tree: tools/modern-render/build.sh WORKTREE shell-linux" >&2; exit 2; }
else
	APP="$(ls "$S"/kit/site/download/commanders-online-linux-*.tar.gz 2>/dev/null | head -1)"
	[ -f "$APP" ] || { echo "the stand's kit has no Linux bundle in site/download" >&2; exit 2; }
fi
ENVS=(DESK_EASY=1 DESK_DXVK=1)
[ "${ENGINE:-}" = tree ] && ENVS+=(DESK_ENGINE="$TREE/build/kit-native/engine/CommandersEngine.exe")
[ -n "${DEVICE:-}" ] && ENVS+=(COMMANDERS_DEVICE="$DEVICE")
[ -n "${LOSE_AFTER:-}" ] && ENVS+=(COMMANDERS_DEVICE_LOSE_AFTER="$LOSE_AFTER")
[ -n "${BENCH:-}" ] && ENVS+=(DESK_BENCH="$BENCH")
vms() { top -b -n 2 -d 1 -o %CPU | awk '/^top/ {n++} n==2 && /qemu/ {printf "%s%s%%", (seen++ ? ", " : ""), $9} END {if (!seen) printf "none runs"}'; }
echo "the stand $URL, the app $(basename "$APP"); the virtual machines' CPU before the run: $(vms)"
exec 7> "$HOME/commanders-host/gpu.lock"
flock -x -w 3600 7 || { echo "the GPU lock was held for an hour" >&2; exit 4; }
LOG="$(mktemp "$HOME/commanders-host/modern/desk-$LABEL.XXXXXX.log")"
env "${ENVS[@]}" bash "$TREE/native/buildhost/test/desktop-run.sh" "modern$LABEL" "$APP" "$URL" "$SECS" ${MAP:+"$MAP"} > "$LOG" 2>&1 7>&- < /dev/null &
RUN=$!
OUT=""
for i in $(seq 1 60); do
	OUT="$(sed -n 's/^run //p' "$LOG" | head -1)"
	[ -n "$OUT" ] && break
	kill -0 "$RUN" 2>/dev/null || break
	sleep 1
done
echo "the run's folder: ${OUT:-none}"
# The commands of CMDS, once the match shows.
if [ -n "${CMDS:-}" ] && [ -n "$OUT" ]; then
	(
		while kill -0 "$RUN" 2>/dev/null && ! grep -q "shot match" "$OUT/steps.txt" 2>/dev/null; do sleep 1; done
		IFS=';' read -ra LIST <<< "$CMDS"
		for c in "${LIST[@]}"; do
			c="$(echo "$c" | sed 's/^ *//; s/ *$//')"
			[ -z "$c" ] && continue
			kill -0 "$RUN" 2>/dev/null || break
			case "$c" in
				wait\ *) sleep "${c#wait }" ;;
				*) echo "$c" >> "$OUT/cmd" ;;
			esac
		done
	) 7>&- &
fi
# The log of the app for Windows lives in the case's prefix, which goes with the run: a copy of it while the run goes,
# for a run that does not come to its end.
if [ -n "$OUT" ]; then
	(
		while kill -0 "$RUN" 2>/dev/null; do
			cp -f "$HOME/commanders-host/native-client/cases/desk-modern$LABEL/pfx/drive_c/users/steamuser/AppData/Local/CommandersOnline/shell.log" "$OUT/shell-so-far.log" 2>/dev/null
			sleep 5
		done
	) 7>&- &
fi
wait "$RUN"
status=$?
exec 7>&-
echo "the virtual machines' CPU after the run: $(vms)"
tail -25 "$LOG" | cut -c1-240
if [ -n "$OUT" ]; then
	echo "--- the shell"
	LOG="$OUT/shell.log"; [ -f "$LOG" ] || LOG="$OUT/shell-so-far.log"
	grep -E "the engine [0-9a-f]+: |the engine runs under|the app runs under gamescope|the update: the shell .* (does not update|updates) itself|the engine is up|the engine stopped|crashed|Release crash|the match .* starts|the match ended|the benchmark (starts with|is over)|the game's place|page: TEST .*(PRESS|CLICK|REAL-CLICK|BENCHMARK|TEST-DONE|TEST-FAILED|CHAT|menu)" "$LOG" 2>/dev/null | cut -c1-230 | tail -34
	echo "--- the engine"
	grep -E "Direct3D 8 from|own device|Render thread:|Address space|resolution|Release crash|places the game's window" "$OUT/engine-game.log" 2>/dev/null | cut -c1-230 | tail -30
	grep -h -E "NativeDevice|WebD3D8" "$OUT"/app/*/engine-out.log "$OUT"/../../cases/*/data/CommandersOnline/engine-out.log 2>/dev/null | cut -c1-230 | tail -12
	ls "$OUT"/*.png 2>/dev/null | tr '\n' ' '
	echo
fi
journalctl -k --since "-40 min" 2>/dev/null | grep -i xid || echo "no Xid in the kernel log of the last 40 minutes"
exit $status
REMOTE
