#!/usr/bin/env bash
# The native app on a desktop as a player has it, outside gamescope: a headless KWin of its own (its XWayland, D-Bus and
# config), two outputs (a wide primary and a turned one beside it),
# the app over the whole screen as the player has it, driven by native-match.page.js of the kit's tree (a match with a
# bot, the chat line, Esc, SURRENDER, the results). Screenshots of the whole desktop with the pointer at its steps, the
# places of the windows, and commands read from <out>/cmd while it runs (desktop-session.sh).
#   desktop-run.sh <name> <the Linux bundle .tar.gz | CommandersOnline.exe> <lobby url> [seconds of play, 300] [map]
# Under native-client/.suite-native.lock: one app on the GPU at a time.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
NAME="$1"; APP="$2"; URL="${3%/}/app/"; SECS="${4:-300}"; MAP="${5:-tournament-desert}"
T=$HOME/commanders-host/native-client
# The player's own app is a load of the GPU while it plays a match or its benchmark, not idling in the lobby, which
# does not stop the run: its engine runs outside the tests' folders, and the last start or end its shell.log
# tells is a start. Never two loads of the GPU at once.
OWN_APP=""
if pgrep -af "[C]ommandersEngine.exe" | grep -qv "commanders-host"; then
	OWN_APP=$(grep -E "the match .* starts with|the match ended:|the benchmark starts with|the benchmark is over|the benchmark stops|the engine is up" \
		"$HOME/.local/share/CommandersOnline/shell.log" 2>/dev/null | tail -1 | grep " starts with " | cut -c1-120)
fi
if [ -n "$OWN_APP" ]; then echo "not run: the player's app plays ($OWN_APP)"; exit 3; fi
TOOL="${DESK_TOOL:-$HERE}"
OUT="$T/runs/desk-$NAME-$(date +%Y%m%d-%H%M%S)"; mkdir -p "$OUT/app"
CASE="$T/cases/desk-$NAME"; rm -rf "$CASE"; mkdir -p "$CASE"
cp -a --reflink=auto "$T/pfx" "$CASE/pfx"
# The log of the app of Windows lives in the prefix: no lines of the runs before in it (the session reads its presses there).
rm -f "$CASE/pfx/drive_c/users/steamuser/AppData/Local/CommandersOnline/"shell.log*
cp -a --reflink=auto "$T/zh" "$CASE/zh"
trap 'rm -rf "$CASE"' EXIT
LINUX=0
if [[ "$APP" == *.tar.gz ]]; then
	LINUX=1
	tar -xzf "$APP" -C "$OUT/app" || exit 1
	PROGRAM="$OUT/app/CommandersOnline/CommandersOnline"
else
	cp "$APP" "$OUT/app/CommandersOnline.exe"
	PROGRAM="$OUT/app/CommandersOnline.exe"
fi
# DESK_BENCH=<low|medium|high|veryhigh>: the app's benchmark at that detail before the match (BENCHMARK-RESULT in the log).
# realClicks: the menu over the match is clicked with the real pointer (desktop-session.sh, CLICK-AT); DESK_GAME: a match of
# that game of the site (contra).
{ echo "window.__nativeTest = { seconds: $SECS, map: '$MAP', realClicks: true${DESK_BENCH:+, benchmark: '$DESK_BENCH'}${DESK_GAME:+, game: '$DESK_GAME'}${DESK_EXPECT_BANNER:+, expectBanner: true} };"
	cat "$TOOL/native-match.page.js"; } > "$OUT/test.js"
# DESK_EASY=1: an easy bot (the room's "+ Easy"), whose attack leaves time to build and look around in the match.
[ "${DESK_EASY:-0}" = 1 ] && sed -i "s/button('+ Bot')/button('+ Easy')/" "$OUT/test.js"
: > "$OUT/cmd"
WINE="$HOME/.local/share/Steam/steamapps/common/Proton - Experimental/files/bin/wine"
# DESK_DXVK=1: Direct3D 8 through DXVK, as the Linux app gives it by PROTON_DXVK_D3D8 under Steam's Proton: DXVK's d3d8.dll
# and d3d9.dll into the case's prefix (the engine takes d3d8.dll of the system's folder only) and the override for them.
DLLS=""
if [ "${DESK_DXVK:-0}" = 1 ]; then
	cp -f "$(dirname "$WINE")/../lib/wine/dxvk/i386-windows/"{d3d8,d3d9}.dll "$CASE/pfx/drive_c/windows/syswow64/"
	DLLS="d3d8,d3d9=n,b"
fi
# Silent: the app's sound goes to a sink of nothing of its own, never to the speakers.
# Without that sink, no sound server at all for the app.
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
SINK="commanders-desk-$$"
SINK_MODULE=$(pactl load-module module-null-sink "sink_name=$SINK" "sink_properties=device.description=$SINK" 2>/dev/null || true)
if [ -n "$SINK_MODULE" ]; then
	export PULSE_SINK="$SINK"
	trap 'rm -rf "$CASE"; pactl unload-module "$SINK_MODULE" 2>/dev/null' EXIT
else
	export PULSE_SERVER="unix:/nonexistent-commanders-desk"
fi
CONFIG=$(mktemp -d "$OUT/kwin-config.XXXXXX")
# The input of xdotool (XTEST of XWayland) without KWin's question "xdotool is asking to control input devices", which
# took the first click: in this KWin's own config only, never the desktop's own.
printf '[Xwayland]\nXwaylandEisNoPrompt=true\n' > "$CONFIG/kwinrc"
echo "run $OUT"
DESK_OUT="$OUT" DESK_ENGINE="${DESK_ENGINE:-}" DESK_PRIMARY="${DESK_PRIMARY:-wide}" DESK_LINUX="$LINUX" DESK_PROGRAM="$PROGRAM" DESK_URL="$URL" DESK_ZH="$CASE/zh" DESK_DATA="$CASE/data" \
	DESK_WINESERVER="$(dirname "$WINE")/wineserver" WINE="$WINE" WINEPREFIX="$CASE/pfx" WINEDEBUG=-all XDG_CONFIG_HOME="$CONFIG" \
	WINEDLLOVERRIDES="$DLLS" \
	KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 KWIN_SCREENSHOT_NO_PERMISSION_CHECKS=1 \
	timeout $((SECS + 900)) dbus-run-session -- kwin_wayland --virtual --output-count 2 --width 3440 --height 1440 --xwayland \
	--socket "kwin-desk-$$" --no-lockscreen --no-global-shortcuts --no-kactivities \
	--exit-with-session "$HERE/desktop-session.sh" > "$OUT/kwin.log" 2>&1 8>&-
rm -rf "$CONFIG"
cat "$OUT/steps.txt" 2>/dev/null
# DESK_EXPECT_UPDATE=<version>: an app of before that has to update itself to the site's version first, at its start,
# and then play the test as that version (apps of before must update themselves).
UPDATED=PASS
if [ -n "${DESK_EXPECT_UPDATE:-}" ]; then
	if grep -q "the update: .* is in place of" "$OUT/shell.log" 2>/dev/null \
		&& grep -q "the update: the shell was updated from .* to ${DESK_EXPECT_UPDATE}" "$OUT/shell.log" 2>/dev/null; then
		echo "UPDATED to $DESK_EXPECT_UPDATE: $(grep -o 'the update: the shell was updated from .*' "$OUT/shell.log" | tail -1)"
	else
		UPDATED=FAIL
		echo "NOT UPDATED to $DESK_EXPECT_UPDATE: $(grep 'the update:' "$OUT/shell.log" 2>/dev/null | tail -3 | tr '\n' ' ')"
	fi
fi
if [ "${DESK_UPDATE_ONLY:-0}" = 1 ]; then
	# The update alone: the new version runs and says it is the site's.
	echo "RESULT $([ -n "${DESK_EXPECT_UPDATE:-}" ] && [ "$UPDATED" = PASS ] && echo PASS || echo FAIL) $OUT"
else
	echo "RESULT $(grep -q 'TEST-DONE' "$OUT/shell.log" 2>/dev/null && ! grep -q 'TEST-FAILED' "$OUT/shell.log" && [ "$UPDATED" = PASS ] && echo PASS || echo FAIL) $OUT"
fi
