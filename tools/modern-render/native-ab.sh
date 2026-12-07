#!/usr/bin/env bash
# Parts A, B and Q of the suite's native-linux case (native/buildhost/test/native-mvp.sh), by the tree's own shell-run.sh:
# the Linux app in a headless gamescope, its engine downloaded from the stand's site as a player's is.
# A: a match on a custom map, a Gamma of this run set, the chat line, Esc, SURRENDER, the results. B: a new start keeps
# that Gamma, and plays a match. Q: the benchmark of the settings at Low (a run that Esc stops, a run to its result),
# then a match. The suite runs them on a slot of run-slot.sh (its first slot first); here on the cores of CORES, and under
# the GPU lock.
#   tools/modern-render/native-ab.sh <label> <stand> [parts, "A B"]
# label: letters and digits; the runs are <test work folder>/native-client/runs/<time>-modern<label>.
# The app is the Linux bundle of the stand's kit; its engine is the one of the stand's site (for the tree's engine, put
# build/kit-native/engine into site/engine/<commit>/windows of the stand, as new files: the stand's kit is hard links
# of a kit that others read).
#   APP=tree            the bundle of the tree's build (tools/modern-render/build.sh WORKTREE shell-linux) in place of
#                       the kit's: a build of uncommitted changes does not update itself to the site's
#   LAYER=0             DISABLE_GAMESCOPE_WSI=1 for the whole run: gamescope's layer for Vulkan off by hand, as before
#                       the app turned it off for its engine itself
#   LAYER=on            DISABLE_GAMESCOPE_WSI=0 for the whole run, a player's own value, which the app leaves: the
#                       engine takes the layer as on and draws through d3d8.dll
#   DEVICE=d3d8|webgpu  COMMANDERS_DEVICE of the engine; without it the engine's own choice
#   FAIL=surface        COMMANDERS_DEVICE_FAIL: the start of the engine's own device fails at that step, d3d8.dll draws
#   SHOT=22             pictures of the app's window from the X server of the run's gamescope, so many seconds after
#                       the app came (several: "22 40"), x11-<seconds>.png in the run's folder: what the game's window
#                       inside the app's shows. Only while Vulkan goes through X11 (the layer off): with the layer
#                       the game's picture goes past the X server. 22 s is after the match shows and before the
#                       test types its chat line: with pictures at 30 and 36 s, while it typed, the line stayed
#                       empty and Esc brought no menu
#   CORES=<cores>       the cores of the runs (the measurement cores by default)
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 2 ] || { sed -n 2,28p "$0" >&2; exit 2; }
VARS="LABEL=$(printf %q "$1") STAND=$(printf %q "$2") PARTS=$(printf %q "${3:-A B}")"
for k in APP LAYER DEVICE FAIL SHOT CORES; do
	[ -n "${!k:-}" ] && VARS+=" $k=$(printf %q "${!k}")"
done
"${SSH[@]}" "$VARS bash -s" <<'REMOTE'
set -uo pipefail
LT="$HOME/commanders-host"
TOOL="$HOME/buildroot/modern/tree/native/buildhost/test"
S="$(readlink -f "$LT/test-runs/stands/$STAND")"
[ -f "$S/stand.json" ] || { echo "no stand $STAND: ~/commanders-host/test/stand.sh up $STAND auto <kit>" >&2; exit 2; }
URL="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["url"])' "$S/stand.json")"
# The lobby of the stand, which is under /app/.
URL="${URL%/}/app/"
if [ "${APP:-}" = tree ]; then
	BUNDLE="$HOME/buildroot/modern/tree/build/shell-linux/CommandersOnline-linux.tar.gz"
	[ -f "$BUNDLE" ] || { echo "no bundle of the tree: tools/modern-render/build.sh WORKTREE shell-linux" >&2; exit 2; }
else
	BUNDLE="$(ls "$S"/kit/site/download/commanders-online-linux-*.tar.gz 2>/dev/null | head -1)"
	[ -f "$BUNDLE" ] || { echo "the stand's kit has no Linux bundle in site/download" >&2; exit 2; }
fi
echo "the stand $URL, the app $BUNDLE ($(stat -c %y "$BUNDLE" | cut -c1-16))"
# The case's own prefix, game folder and data, as the suite gives each of its app cases: copies that share their blocks.
CASE="$(mktemp -d "$LT/native-client/cases/modern-ab.XXXXXX")"
cp -a --reflink=auto "$LT/native-client/pfx" "$CASE/pfx"
cp -a --reflink=auto "$LT/native-client/zh" "$CASE/zh"
export GAME_DIR="$CASE/zh" NATIVE_PREFIX="$CASE/pfx" NATIVE_LINUX_DATA="$CASE/linux-data" NATIVE_LINUX_CACHE="$CASE/linux-cache"
export NATIVE_RUN_TAG="modern$LABEL" CPUS="${CORES:-16-21}"
[ "${LAYER:-1}" = 0 ] && export DISABLE_GAMESCOPE_WSI=1
[ "${LAYER:-1}" = on ] && export DISABLE_GAMESCOPE_WSI=0
[ -n "${DEVICE:-}" ] && export COMMANDERS_DEVICE="$DEVICE"
[ -n "${FAIL:-}" ] && export COMMANDERS_DEVICE_FAIL="$FAIL"
now=$(sed -n 's/^Gamma *= *\([0-9]*\).*/\1/p' "$GAME_DIR/CommandersOnlineData/Options.ini" 2>/dev/null)
gamma=$((51 + RANDOM % 40))
while [ "$gamma" = "${now:-}" ]; do gamma=$((51 + RANDOM % 40)); done
exec 7> "$LT/gpu.lock"
flock -x -w 3600 7 || { echo "the GPU lock was held for an hour" >&2; exit 4; }
failed=""
# The pictures of SHOT, of the run that began after the marker: the display of its gamescope from a process of the app
# (gamescope's own command line names the app too, and its environment cannot be read).
shots() {
	local marker="$1" run="" pid d="" a="" i t top start
	for i in $(seq 1 240); do
		run="$(find "$LT/native-client/runs" -maxdepth 1 -name "*-$NATIVE_RUN_TAG" -newer "$marker" | sort | tail -1)"
		if [ -n "$run" ]; then
			for pid in $(pgrep -u "$USER" -f "$run/app/CommandersOnline/CommandersOnline "); do
				d="$({ tr '\0' '\n' < "/proc/$pid/environ"; } 2>/dev/null | sed -n 's/^DISPLAY=//p')"
				a="$({ tr '\0' '\n' < "/proc/$pid/environ"; } 2>/dev/null | sed -n 's/^XAUTHORITY=//p')"
				[ -n "$d" ] && break
			done
			[ -n "$d" ] && break
		fi
		sleep 0.5
	done
	[ -n "$d" ] || return 0
	start=$(date +%s)
	for t in $SHOT; do
		while [ $(( $(date +%s) - start )) -lt "$t" ]; do sleep 0.5; done
		top="$(env DISPLAY="$d" ${a:+XAUTHORITY="$a"} xwininfo -root -tree 2>/dev/null | awk '/"Commanders Online": \("commanders-online"/ {print $1; exit}')"
		[ -n "$top" ] && env DISPLAY="$d" ${a:+XAUTHORITY="$a"} import -window "$top" "$run/x11-$t.png" 2>/dev/null
	done
}
part() {
	local name="$1" options="$2" seconds="$3" map="$4" out
	echo "=== $name: $options, $map"
	: > "$CASE/part-$name"
	[ -n "${SHOT:-}" ] && shots "$CASE/part-$name" 7>&- &
	out="$(TEST_OPTIONS="$options" bash "$TOOL/shell-run.sh" "$BUNDLE" site "$URL" "$seconds" "$map" 7>&- 2>&1)" || failed="$failed $name"
	wait
	echo "$out" | grep -E "page: TEST .*(SETTINGS|CHAT-|no menu|RESULTS|BENCHMARK|TEST-DONE|TEST-FAILED)|TEST-FAILED|RESULT |run |the match ended|^WINDOWS " | cut -c1-260
	local run
	run="$(echo "$out" | sed -n 's/^run //p' | head -1)"
	# What the app gave its engine, and which device drew: the engine's own logs of this run, each start's.
	[ -n "$run" ] && grep -h -E "the app runs under gamescope|the update: the shell .* (does not update|updates) itself|the benchmark (starts with|is over)" "$run/shell.log" 2>/dev/null | cut -c1-230 | head -8
	[ -n "$run" ] && find "$GAME_DIR/CommandersOnlineData/Logs" -name '*.log' -newer "$run/test.js" 2>/dev/null | sort | while read -r log; do
		grep -h -E "Direct3D 8 from|own device is not used|did not start" "$log" | cut -c1-260 | head -2
	done
	[ -n "$run" ] && grep -h -E "NativeDevice: (the device is lost|the device drew)|Release crash" "$run/engine-out.log" 2>/dev/null | sort -u | cut -c1-200 | head -4
	[ -n "$run" ] && ls "$run"/x11-*.png 2>/dev/null | tr '\n' ' '
	return 0
}
for p in $PARTS; do
	case "$p" in
		A) part A "setGamma: $gamma" 30 air-wars-modded ;;
		# B by itself has no Gamma of an A to expect: a match alone.
		B) if [[ " $PARTS " == *" A "* ]]; then part B "expectGamma: $gamma" 10 tournament-desert; else part B "" 10 tournament-desert; fi ;;
		Q) part Q "benchmark: 'low'" 10 tournament-desert ;;
	esac
done
exec 7>&-
case "$CASE" in "$LT"/native-client/cases/modern-ab.*) rm -rf -- "$CASE" ;; esac
if [ -n "$failed" ]; then echo "FAILED:$failed"; else echo "all parts passed"; fi
journalctl -k --since "-20 min" 2>/dev/null | grep -i xid || echo "no Xid in the kernel log of the last 20 minutes"
[ -z "$failed" ]
REMOTE
