#!/usr/bin/env bash
# The native client on the Linux test machine: the shell under Proton in the prefix of the native client, in a headless gamescope at
# 1920x1080 with a null sink (nothing on the desktop, nothing on the speakers), against a lobby, with the
# driver native-match.page.js in its page (--test-script). When the page asks (PRESS-ESC), Esc goes to the window of the
# game by xdotool. Pictures of the page every 20 s (--screenshot).
#   run-slot.sh shell-run.sh <shell exe> <engine exe, or "site" for the engine of the site's build> <lobby url> <seconds of play> [map id]
# A shell that is no .exe is the one of Linux, with its data in the folder of the run's XDG_DATA_HOME, and the engine
# under WINE (Proton's) in WINEPREFIX, the prefix above (never Steam's prefix of Zero Hour):
# - its bundle for players (a .tar.gz of native/kit/bundle-shell-linux.sh) runs on the test machine itself,
#   unpacked into the run's folder, as a player has it;
# - the program alone (commanders-online) runs in the distrobox commanders-native, whose WebKitGTK it was built with. The
#   box has the NVIDIA libraries of the host (distrobox --nvidia) but no entry of its Vulkan driver:
#   vulkan/nvidia_icd.json of the folder of the native client names it.
# The exit code is 0 when the match went to its results and every check of the run passed (the settings it expected, the
# line of the chat), 1 otherwise.
# TEST_OPTIONS: more of window.__nativeTest, as "setGamma: 63", "expectGamma: 63", "bots: 7", "radar: true".
# TUNNEL_ORIGIN, TUNNEL_KEY_FILE: the tunnel of the match to another origin, with the key of its gate read from the file
# by the shell (the staging site behind Cloudflare), while the page comes from the lobby url. GAME_DIR: the folder of Zero Hour,
# by default the copy of symbolic links of the native client (zh), which the shell may write its CommandersOnlineData into.
# SELF_UPDATE=1: the shell may update itself to the lobby site's version (/download/index.json), as a player's does; by
# default it gets --no-update, so that the run tests the shell it was given (shells of before pass over the flag).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
. "$HERE/wine-env.sh"
SHELL_EXE="$1"; ENGINE_EXE="$2"; URL="$3"; SECS="${4:-60}"; MAP="${5:-tournament-desert}"
# Under Proton the prefix has no keys of Zero Hour and Steam is its stub: the folder is given, as the Linux shell will find it.
ZH="${GAME_DIR:-$HOME/commanders-host/native-client/zh}"
# Said on stdout as TEST-FAILED, which native-mvp.sh shows: on stderr alone the steps of the suite failed in a second with
# nothing in their log while an idle Steam app ran, and the app went untested for days.
# A Steam app idling is no game and does not stop the run. NATIVE_IGNORE_APPS adds others.
GAME_RUNS=$(pgrep -af "[C]ommandersOnlineGame.exe|[S]teamLaunch AppId|[s]team_app_[0-9]" | grep -vE "AppId=(250820${NATIVE_IGNORE_APPS:+|$NATIVE_IGNORE_APPS})( |$)" \
	| head -1 | cut -c1-160)
if [ -n "$GAME_RUNS" ]; then echo "TEST-FAILED not run: a game runs, someone plays ($GAME_RUNS)"; exit 3; fi
# The player's own app is a load of the GPU while it plays a match or its benchmark, not idling in the lobby, which
# does not stop the run: its engine runs outside the tests' folders, and the last start or end its shell.log
# tells is a start. Never two loads of the GPU at once.
OWN_APP=""
if pgrep -af "[C]ommandersEngine.exe" | grep -qv "commanders-host"; then
	OWN_APP=$(grep -E "the match .* starts with|the match ended:|the benchmark starts with|the benchmark is over|the benchmark stops|the engine is up" \
		"$HOME/.local/share/CommandersOnline/shell.log" 2>/dev/null | tail -1 | grep " starts with " | cut -c1-120)
fi
if [ -n "$OWN_APP" ]; then echo "TEST-FAILED not run: the player's app plays ($OWN_APP)"; exit 3; fi
# A functional test: run it on a slot of run-slot.sh, which gives the cores in CPUS (not the cores of the measurements).
CPUS="${CPUS:-16-21}"
OUT="$T/runs/$(date +%Y%m%d-%H%M%S)${NATIVE_RUN_TAG:+-$NATIVE_RUN_TAG}"; mkdir -p "$OUT/app"
LINUX=0; [[ "$SHELL_EXE" != *.exe ]] && LINUX=1
BUNDLE=0; [[ "$SHELL_EXE" == *.tar.gz ]] && BUNDLE=1
# Paths as the shell takes them: of Windows (Z:) for the one of Windows, of Linux for the other.
p() { if [ "$LINUX" = 1 ]; then printf '%s' "$1"; else win "$1"; fi; }
if [ "$BUNDLE" = 1 ]; then tar -xzf "$SHELL_EXE" -C "$OUT/app" || exit 1
elif [ "$LINUX" = 1 ]; then cp "$SHELL_EXE" "$OUT/app/commanders-online"
else cp "$SHELL_EXE" "$OUT/app/CommandersOnline.exe"; fi
ENGINE_ARGS=()
if [ "$ENGINE_EXE" != site ]; then
	cp "$ENGINE_EXE" "$OUT/app/CommandersEngine.exe"
	ENGINE_ARGS=(--engine "$(p "$OUT/app/CommandersEngine.exe")")
fi
{ echo "window.__nativeTest = { seconds: $SECS, map: '$MAP'${TEST_OPTIONS:+, $TEST_OPTIONS} };"; cat "$HERE/native-match.page.js"; } > "$OUT/test.js"
DATA="$WINEPREFIX/drive_c/users/steamuser/AppData/Local/CommandersOnline"
LINUX_DATA="${NATIVE_LINUX_DATA:-$T/linux-data}"
LINUX_CACHE="${NATIVE_LINUX_CACHE:-$T/linux-cache}"
[ "$LINUX" = 1 ] && DATA="$LINUX_DATA/CommandersOnline"
SINK_MODULE=$(pactl load-module module-null-sink sink_name=commanders_nativeclient sink_properties=device.description=CommandersNativeClient)
GS=""
# The end of a run: the programs of Wine end, then gamescope ends by itself once its child is gone. gamescope is never
# signalled: killed while it composites, it once left the GPU wanting a reset (NVIDIA Xid 51 BAD_TSG).
end_gamescope() {
	local gs="$1" waited
	for waited in $(seq 1 30); do kill -0 "$gs" 2>/dev/null || return 0; sleep 1; done
	"$WINESERVER" -k 2>/dev/null
	for waited in $(seq 1 20); do kill -0 "$gs" 2>/dev/null || return 0; sleep 1; done
	# A service of Proton (winedevice.exe) may outlive wineserver -k: the programs under gamescope's reaper end by their PIDs,
	# gamescope and its reaper never.
	local reaper child
	for reaper in $(ps -o pid= --ppid "$gs"); do
		for child in $(ps -o pid= --ppid "$reaper"); do kill -9 "$child" 2>/dev/null && echo "ended $child under gamescope $gs"; done
	done
	for waited in $(seq 1 60); do kill -0 "$gs" 2>/dev/null || return 0; sleep 1; done
	echo "gamescope $gs did not end by itself: left as it is, for a person to look at" >&2
}
cleanup() {
	[ -n "$GS" ] && end_gamescope "$GS"
	pactl unload-module "$SINK_MODULE" 2>/dev/null
	cp "$DATA/shell.log" "$DATA/engine-out.log" "$OUT/" 2>/dev/null
	cp "$(ls -t "$DATA"/GameData/Logs/*.log 2>/dev/null | head -1)" "$OUT/engine-game.log" 2>/dev/null
}
trap cleanup EXIT
trap 'exit 130' INT TERM
TUNNEL_ARGS=()
if [ -n "${TUNNEL_ORIGIN:-}" ]; then
	TUNNEL_ARGS=(--tunnel-origin "$TUNNEL_ORIGIN")
	[ -n "${TUNNEL_KEY_FILE:-}" ] && TUNNEL_ARGS+=(--tunnel-key-file "$(p "$TUNNEL_KEY_FILE")")
fi
echo "run $OUT"
# The log of an earlier run would answer the waits below; its sign-in (Remember me) would skip the new account.
rm -f "$DATA/shell.log"
rm -rf "$WINEPREFIX/drive_c/users/steamuser/AppData/Roaming/CommandersOnline.exe"
# The Linux shell: the data of its WebKit (the sign-in of the run before) beside its own, which stays (the patch, engines).
# The bundles up to v141 had WebKit's data in the shell's own folder (their program's name, CommandersOnline, named it):
# B then started signed in, on A's results (v141's native-linux, 4 Nov).
if [ "$LINUX" = 1 ]; then
	mkdir -p "$LINUX_DATA"
	find "$LINUX_DATA" -mindepth 1 -maxdepth 1 ! -name CommandersOnline -exec rm -rf {} +
	rm -rf "$DATA"/{localstorage,storage,databases,indexeddb,mediakeys,deviceidhashsalts,itp,serviceworkers,hsts-storage.sqlite,cookies.sqlite}
	rm -rf "$LINUX_CACHE"
fi
START=$(date +%s)
SHELL_ARGS=(--url "$URL" "${ENGINE_ARGS[@]}" --game "$(p "$ZH")" --resolution 1920x1080 --test-script "$(p "$OUT/test.js")" \
	--screenshot "$(p "$OUT/page")" 20 "${TUNNEL_ARGS[@]}")
[ "${SELF_UPDATE:-0}" = 1 ] || SHELL_ARGS+=(--no-update)
if [ "$BUNDLE" = 1 ]; then
	# The bundle on the test machine, with its own WebKitGTK, on X11 of the gamescope; the engine under Proton's Wine.
	taskset -c "$CPUS" gamescope --backend headless -W 1920 -H 1080 -- env PULSE_SINK=commanders_nativeclient \
		GDK_BACKEND=x11 XDG_DATA_HOME="$LINUX_DATA" XDG_CACHE_HOME="$LINUX_CACHE" WINE="$WINE" WINEPREFIX="$WINEPREFIX" WINEDEBUG=-all \
		"$OUT/app/CommandersOnline/CommandersOnline" "${SHELL_ARGS[@]}" > "$OUT/gamescope.log" 2>&1 8>&- 9>&- &
elif [ "$LINUX" = 1 ]; then
	# The shell of Linux in its box (WebKitGTK of debian), on X11 of the gamescope; the engine under Proton's Wine.
	taskset -c "$CPUS" gamescope --backend headless -W 1920 -H 1080 -- distrobox enter commanders-native -- env PULSE_SINK=commanders_nativeclient \
		GDK_BACKEND=x11 XDG_DATA_HOME="$LINUX_DATA" XDG_CACHE_HOME="$LINUX_CACHE" WINE="$WINE" WINEPREFIX="$WINEPREFIX" WINEDEBUG=-all \
		VK_DRIVER_FILES="$T/vulkan/nvidia_icd.json" \
		"$OUT/app/commanders-online" "${SHELL_ARGS[@]}" > "$OUT/gamescope.log" 2>&1 8>&- 9>&- &
else
	taskset -c "$CPUS" gamescope --backend headless -W 1920 -H 1080 -- env PULSE_SINK=commanders_nativeclient \
		"$WINE" "$OUT/app/CommandersOnline.exe" "${SHELL_ARGS[@]}" > "$OUT/gamescope.log" 2>&1 8>&- 9>&- &
fi
GS=$!
# The X display of the gamescope of the run and its authority, from a process of the shell (gamescope has none of its own;
# its command line names the Linux shell too, but its environment, of a program with capabilities, cannot be read).
DISPLAY_OF_RUN=""; XAUTH_OF_RUN=""
for i in $(seq 1 30); do
	for p in $(pgrep -u "$USER" -f "app/CommandersOnline.exe|app/commanders-online |app/CommandersOnline/CommandersOnline "); do
		DISPLAY_OF_RUN=$({ tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | sed -n 's/^DISPLAY=//p')
		XAUTH_OF_RUN=$({ tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | sed -n 's/^XAUTHORITY=//p')
		[ -n "$DISPLAY_OF_RUN" ] && break
	done
	[ -n "$DISPLAY_OF_RUN" ] && break; sleep 1
done
echo "display $DISPLAY_OF_RUN, authority $XAUTH_OF_RUN"
pressed=0
# One window: the app's windows at the top of the display, those with a window named Commanders Online in them (the shell's
# window, and the engine's while it has one of its own), that show, at each WINDOWS-CHECK of the driver.
count_windows() {
	local tree ids id n=0 list=""
	tree=$(env DISPLAY="$DISPLAY_OF_RUN" XAUTHORITY="$XAUTH_OF_RUN" xwininfo -root -tree 2>/dev/null) || { echo "? (no xwininfo)"; return; }
	ids=$(python3 -I -c '
import re, sys
top, current, found = None, None, []
for line in sys.stdin.read().splitlines():
    m = re.match(r"^( +)(0x[0-9a-f]+) (.*)$", line)
    if not m:
        continue
    if top is None:
        top = len(m.group(1))
    if len(m.group(1)) == top:
        current = m.group(2)
    if current and "\"Commanders Online\"" in m.group(3) and current not in found:
        found.append(current)
print(" ".join(found))
' <<< "$tree")
	for id in $ids; do
		if env DISPLAY="$DISPLAY_OF_RUN" XAUTHORITY="$XAUTH_OF_RUN" xwininfo -id "$id" 2>/dev/null | grep -q "Map State: IsViewable"; then
			n=$((n + 1))
			list="$list $id"
		fi
	done
	echo "$n$list"
}
CHECKED=0
WINDOW_COUNTS=()
# Until the test says it ended, or it cannot, whichever comes first:
# - the engine stopped or never started (the shell's log says so; the driver fails on it too, as soon as the page hears);
# - the shell gone (gamescope's child shut down);
# - no step of the test within 60 s (a page that is not the lobby, /app/, runs no test);
# - no step for 120 s after one (the driver's longest wait is the engine's start, 90 s; a mod's download says its
#   progress every 10 s);
# - 600 s in all (a green run takes about a minute, and the seconds of play).
ENDED=""
STEPS=0
STEP_AT=$(date +%s)
while [ $(( $(date +%s) - START )) -lt 600 ]; do
	sleep 1
	grep -q "TEST-DONE\|TEST-FAILED" "$DATA/shell.log" 2>/dev/null && break
	stopped=$(grep -m1 "the engine stopped by itself\|the engine did not come up\|the engine cannot start\|nothing runs the engine" "$DATA/shell.log" 2>/dev/null)
	if [ -n "$stopped" ]; then
		sleep 2
		grep -q "TEST-FAILED" "$DATA/shell.log" 2>/dev/null && break
		ENDED="${stopped:13}"
		break
	fi
	steps=$(grep -c "page: TEST" "$DATA/shell.log" 2>/dev/null)
	if [ "${steps:-0}" != "$STEPS" ]; then
		STEPS=${steps:-0}
		STEP_AT=$(date +%s)
	elif [ "$STEPS" -gt 0 ] && [ $(( $(date +%s) - STEP_AT )) -gt 120 ]; then
		ENDED="no step of the test for 120 s after: $(grep "page: TEST" "$DATA/shell.log" | tail -1 | cut -c1-200)"
		break
	fi
	if ! kill -0 "$GS" 2>/dev/null; then
		ENDED="the shell ended before the test did (gamescope's last line: $(grep -v '^ *$' "$OUT/gamescope.log" | tail -1 | cut -c1-160))"
		break
	fi
	if [ $(( $(date +%s) - START )) -gt 60 ] && ! grep -q "page: TEST" "$DATA/shell.log" 2>/dev/null; then
		ENDED="no step of the test in 60 s: the page at $URL is not the lobby (/app/), or it did not load"
		break
	fi
	checks=$(grep -c "WINDOWS-CHECK" "$DATA/shell.log" 2>/dev/null)
	if [ "${checks:-0}" -gt "$CHECKED" ]; then
		CHECKED=$checks
		moment=$(grep "WINDOWS-CHECK" "$DATA/shell.log" | tail -1 | sed 's/.*WINDOWS-CHECK //')
		windows=$(count_windows)
		echo "WINDOWS $moment: $windows"
		WINDOW_COUNTS+=("$moment=${windows%% *}")
	fi
	if [ "${typed:-0}" = 0 ] && grep -q "PRESS-CHAT" "$DATA/shell.log" 2>/dev/null; then
		typed=1
		X=(env DISPLAY="$DISPLAY_OF_RUN" XAUTHORITY="$XAUTH_OF_RUN" xdotool)
		echo "a line in the game's chat line, in the active window $("${X[@]}" getactivewindow 2>&1)"
		"${X[@]}" key --clearmodifiers Return; sleep 0.5
		"${X[@]}" type --delay 40 "hello from the native client"; sleep 0.3
		"${X[@]}" key --clearmodifiers Return
	fi
	if [ "${radar:-0}" = 0 ] && grep -q "PRESS-RADAR" "$DATA/shell.log" 2>/dev/null; then
		radar=1
		# The middle of the radar at 1920x1080, as 289,1247 of 2560x1440: the camera over the middle of the map.
		X=(env DISPLAY="$DISPLAY_OF_RUN" XAUTHORITY="$XAUTH_OF_RUN" xdotool)
		"${X[@]}" mousemove 217 935 click 1
		echo "the camera to the middle of the map"
	fi
	# Esc into a benchmark that plays, which ends it.
	if [ "${benchEsc:-0}" = 0 ] && grep -q "PRESS-BENCH-ESC" "$DATA/shell.log" 2>/dev/null; then
		benchEsc=1
		X=(env DISPLAY="$DISPLAY_OF_RUN" XAUTHORITY="$XAUTH_OF_RUN" xdotool)
		ACTIVE=$("${X[@]}" getactivewindow 2>&1)
		echo "Esc into the benchmark, to the active window $ACTIVE: $("${X[@]}" getwindowname "$ACTIVE" 2>&1)"
		"${X[@]}" key --clearmodifiers Escape 2>&1 | head -2
	fi
	if [ "$pressed" = 0 ] && grep -q "PRESS-ESC" "$DATA/shell.log" 2>/dev/null; then
		pressed=1
		X=(env DISPLAY="$DISPLAY_OF_RUN" XAUTHORITY="$XAUTH_OF_RUN" xdotool)
		# The window of the game is the active one while its match shows (the engine takes the front): Esc goes there.
		ACTIVE=$("${X[@]}" getactivewindow 2>&1)
		echo "Esc to the active window $ACTIVE: $("${X[@]}" getwindowname "$ACTIVE" 2>&1), pid $("${X[@]}" getwindowpid "$ACTIVE" 2>&1) (the engine: $(pgrep -u "$USER" -f "app/CommandersEngine.exe" | tr '\n' ' '))"
		# The class of the game's window under Wine, which the Linux shell finds it by (WindowGtk.cpp, GAME_WINDOW_CLASS).
		echo "the windows of the run: $(env DISPLAY="$DISPLAY_OF_RUN" XAUTHORITY="$XAUTH_OF_RUN" xwininfo -root -children 2>/dev/null | grep '^ *0x' | grep -v '(has no name)' | head -8 | tr -s ' ' | tr '\n' ';')"
		"${X[@]}" key --clearmodifiers Escape 2>&1 | head -2
	fi
done
sleep 3
echo "--- $(( $(date +%s) - START )) s"
grep "page: TEST\|the engine\|the match\|tunnel\|the game reaches\|lobby gave\|window of the game\|crash\|stopped\|relay\|game's window\|benchmark" "$DATA/shell.log" | cut -c1-400
RESULT=1
[ -n "$ENDED" ] && echo "TEST-FAILED $ENDED"
# One window, for an app that says whether it has it (an app of before says nothing): one at each moment.
ONE_WINDOW=$(sed -n 's/.*page: TEST.*ONE-WINDOW \([a-z]*\).*/\1/p' "$DATA/shell.log" | head -1)
WINDOW_FAIL=""
if [ "$ONE_WINDOW" = true ] || [ "$ONE_WINDOW" = false ]; then
	for count in "${WINDOW_COUNTS[@]}"; do
		[ "${count#*=}" = 1 ] || WINDOW_FAIL="$WINDOW_FAIL $count"
	done
	[ -n "$WINDOW_FAIL" ] && echo "TEST-FAILED not one window (oneWindow $ONE_WINDOW): windows at the top at$WINDOW_FAIL"
fi
if [ -z "$ENDED" ] && [ -z "$WINDOW_FAIL" ] && grep -q "TEST-DONE" "$DATA/shell.log" && ! grep -q "TEST-FAILED\|SETTINGS-LOST\|CHAT-MISSING" "$DATA/shell.log" \
	&& { [[ "${TEST_OPTIONS:-}" != *expectGamma* ]] || grep -q "SETTINGS-KEPT" "$DATA/shell.log"; }; then
	RESULT=0
fi
echo "RESULT $([ $RESULT = 0 ] && echo PASS || echo FAIL) $OUT"
exit $RESULT
