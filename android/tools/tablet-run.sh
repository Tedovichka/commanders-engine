#!/bin/bash
# Tests of the Android app on a device (on build host): the APK of the last build installed, the app started with the
# engine's arguments, and after the given seconds the app's own log (its processes and tags only), the engine's output
# and a picture of the screen into ~/commanders-host/android-app/runs/<time>:
#   android/tools/tablet-run.sh <serial> <seconds> [engine arguments...]       INSTALL=0 keeps the installed APK
# The app stays running afterwards; STOP=1 ends it at the end.
set -uo pipefail
SERIAL="$1"
SECONDS_TO_RUN="$2"
shift 2
ADB=(/srv/games/commanders/android/sdk/platform-tools/adb -s "$SERIAL")
APP=net.commandersonline.app
RUN="$HOME/commanders-host/android-app/runs/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN"
if [ "${INSTALL:-1}" = 1 ]; then
	"${ADB[@]}" install -r "$HOME/buildroot/android/apk/CommandersOnline.apk" < /dev/null > "$RUN/install.txt" 2>&1 || { cat "$RUN/install.txt"; exit 1; }
fi
"${ADB[@]}" shell am force-stop $APP < /dev/null
START="$("${ADB[@]}" shell date '+%m-%d %H:%M:%S.000' < /dev/null | tr -d '\r')"
ARGS="$*"
if [ -n "$ARGS" ]; then
	"${ADB[@]}" shell am start -W -n $APP/.ShellActivity --es engineArgs "'$ARGS'" < /dev/null > "$RUN/start.txt" 2>&1
else
	"${ADB[@]}" shell am start -W -n $APP/.ShellActivity < /dev/null > "$RUN/start.txt" 2>&1
fi
sleep 3
SHELL_PID="$("${ADB[@]}" shell pidof $APP < /dev/null | tr -d '\r')"
ENGINE_PID="$("${ADB[@]}" shell pidof $APP:engine < /dev/null | tr -d '\r')"
echo "shell $SHELL_PID engine $ENGINE_PID" > "$RUN/pids.txt"
sleep "$SECONDS_TO_RUN"
"${ADB[@]}" exec-out screencap -p < /dev/null > "$RUN/screen.png" 2>/dev/null
for pid in $SHELL_PID $ENGINE_PID; do
	"${ADB[@]}" logcat -d -v time -T "$START" --pid="$pid" < /dev/null >> "$RUN/logcat.txt" 2>&1
done
"${ADB[@]}" logcat -d -v time -T "$START" -s CommandersEngine:V CommandersShell:V < /dev/null > "$RUN/tags.txt" 2>&1
"${ADB[@]}" shell cat /sdcard/Android/data/$APP/files/engine.log < /dev/null > "$RUN/engine.log" 2>&1
"${ADB[@]}" shell pidof $APP:engine < /dev/null > "$RUN/engine-alive.txt" 2>&1
[ "${STOP:-0}" = 1 ] && "${ADB[@]}" shell am force-stop $APP < /dev/null
echo "$RUN"
