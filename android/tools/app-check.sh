#!/usr/bin/env bash
# The app for Android as its player uses it, on a device or an emulator (on the build host), with a lobby for tests: the
# same steps as macos/tools/app-check.sh has for the app for macOS: an account, a match, Save and exit, RESUME, a replay with a
# jump in it, C&C Generals. The game is the player's zip, read in place.
#   android/tools/app-check.sh <serial> <debuggable APK> <zip of the game> <lobby, https://.../app/> [steps...]
#   REPLAY, BAR     as macos/tools/app-check.sh has them
#   WAIT            the seconds it gets (3600: an emulator that draws in software is slow)
# Its files go into ~/commanders-host/android-app/check: out.txt, the pictures of the screen, the app's log.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
SERIAL="$1"; APK="$2"; ZIP="$3"; URL="$4"; shift 4
STEPS="${*:-account match save resume surrender replay generals}"
case "$URL" in *play.commanders-online.net*) echo "not on the lobby of the players" >&2; exit 2 ;; esac
ADB=(/srv/games/commanders/android/sdk/platform-tools/adb -s "$SERIAL")
APP=net.commandersonline.app
FILES=/storage/emulated/0/Android/data/$APP/files
OUT="$HOME/commanders-host/android-app/check"
rm -rf "$OUT"; mkdir -p "$OUT"
sh_() { "${ADB[@]}" shell "$@" < /dev/null; }
if [ -z "${REPLAY:-}" ]; then
	REPLAY="$(curl -fsS "${URL%/app/}/api/replays?sort=new" | python3 -I -c 'import json, sys
r = [r for r in json.load(sys.stdin)["replays"] if r["canWatch"]]
print(max(r, key=lambda r: r["seconds"])["matchId"] if r else "")')"
fi
sed -e "s|@STEPS@|$STEPS|" -e "s|@REPLAY@|$REPLAY|" -e "s|@BAR@|${BAR:-628 668}|" -e "s|n.log('PROBE ' + t)|console.log('PROBE ' + t)|" \
	"$HERE/../../macos/tools/app-check/app.page.js" > "$OUT/app.page.js"
"${ADB[@]}" install -r "$APK" < /dev/null | tail -1
sh_ am force-stop $APP
sh_ mkdir -p $FILES
[ "$(sh_ stat -c %s $FILES/zh.zip 2> /dev/null | tr -d '\r')" = "$(stat -c %s "$ZIP")" ] || "${ADB[@]}" push "$ZIP" $FILES/zh.zip < /dev/null | tail -1
PREFS="$(printf '%s\n' "<?xml version='1.0' encoding='utf-8' standalone='yes' ?>" '<map>' "    <string name=\"zip\">file://$FILES/zh.zip</string>" '</map>' | base64 -w0)"
sh_ "echo $PREFS | base64 -d | run-as $APP sh -c 'mkdir -p shared_prefs && cat > shared_prefs/game.xml'"
# A run signs in for itself: the page of the run before may have an account in it whose match goes on.
sh_ "run-as $APP rm -rf app_webview cache"
sh_ logcat -c
sh_ am start -n $APP/.ShellActivity --es url "$URL" | tail -1
for i in $(seq 1 30); do PID="$(sh_ pidof $APP | tr -d '\r')"; [ -n "$PID" ] && break; sleep 1; done
sleep 5
PORT=9377
"${ADB[@]}" forward tcp:$PORT "localabstract:webview_devtools_remote_$PID" < /dev/null
read -r W H <<< "$(sh_ wm size | tail -1 | sed 's/.*: //; s/x/ /' | tr -d '\r')"
[ "$W" -ge "$H" ] || { T=$W; W=$H; H=$T; }
distrobox enter commanders-web -- node --experimental-websocket "$HERE/app-check.mjs" $PORT "$OUT/app.page.js" "${WAIT:-3600}" > "$OUT/out.txt" 2>&1 < /dev/null &
NODE=$!
SHOT=0
SEEN=0
while kill -0 $NODE 2> /dev/null; do
	COUNT="$(wc -l < "$OUT/out.txt")"
	if [ "$COUNT" -gt "$SEEN" ]; then
		while IFS= read -r line; do
			case "$line" in
			"PROBE order esc") sh_ input keyevent 111 ;;
			"PROBE order click "*) read -r _ _ _ x y <<< "$line"; sh_ input tap $((W * x / 1000)) $((H * y / 1000)) ;;
			*" shows" | *" plays" | "PROBE replay "* | "PROBE results"* | *FAILED*)
				SHOT=$((SHOT + 1)); "${ADB[@]}" exec-out screencap -p < /dev/null > "$OUT/$(printf %02d $SHOT).png"; echo "$(printf %02d $SHOT).png: $line" >> "$OUT/shots.txt" ;;
			esac
		done < <(sed -n "$((SEEN + 1)),${COUNT}p" "$OUT/out.txt")
		SEEN="$COUNT"
	fi
	sleep 0.5
done
wait $NODE
sh_ logcat -d -v time > "$OUT/logcat.txt"
sh_ cat $FILES/shell/shell.log > "$OUT/shell.log" 2> /dev/null
sh_ am force-stop $APP
FAILED=0
for step in $STEPS; do
	if grep -q "PROBE step $step done" "$OUT/out.txt"; then echo "ok      $step"; else echo "FAILED  $step"; FAILED=1; fi
done
grep "PROBE step .* FAILED" "$OUT/out.txt" | cut -c1-600
# What the page does not see: an engine that crashed on its way out, and one whose frames reach no screen.
for bad in "CRASH: signal" "EGL: no window surface"; do
	if grep -q "$bad" "$OUT/logcat.txt"; then echo "FAILED  the log of the engine: $(grep -m1 "$bad" "$OUT/logcat.txt" | cut -c1-200)"; FAILED=1; fi
done
exit $FAILED
