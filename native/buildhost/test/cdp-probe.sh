#!/usr/bin/env bash
# Whether the WebView2 of the shell opens its DevTools port under Proton: the shell alone (an engine that does not
# exist), the arguments that reach msedgewebview2, and what listens.  cdp-probe.sh <shell exe> <url>
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
. "$HERE/wine-env.sh"
exec 9> ~/commanders-host/bench/server/.lock
flock -w 3600 9 || exit 3
OUT="$T/probe"; rm -rf "$OUT"; mkdir -p "$OUT/app"
cp "$1" "$OUT/app/CommandersOnline.exe"
cp ~/buildroot/native/third_party/webview2-1.0.4314.35/build/native/x64/WebView2Loader.dll "$OUT/app/"
taskset -c 16-21 gamescope --backend headless -W 1280 -H 800 -- env WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--remote-debugging-port=8651" \
	"$WINE" "$OUT/app/CommandersOnline.exe" --url "$2" --engine 'Z:\none.exe' --game 'Z:\none' > "$OUT/gamescope.log" 2>&1 8>&- &
GS=$!
sleep 25
echo "--- the environment of the shell:"
for p in $(pgrep -u "$USER" -f "probe/app/CommandersOnline.exe"); do tr '\0' '\n' < /proc/$p/environ 2>/dev/null | grep -i webview2; done | sort -u
echo "--- msedgewebview2:"
for p in $(pgrep -u "$USER" -f "msedgewebview2.exe"); do tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null | grep -o "remote-debugging[^ ]*\|--type=[a-z-]*" | head -2 | tr '\n' ' '; echo; done | sort | uniq -c
echo "--- listening on 8651:"; ss -ltnp 2>/dev/null | grep 8651
curl -s -m 3 http://127.0.0.1:8651/json/version | head -c 200; echo
"$WINESERVER" -k 2>/dev/null; sleep 2; kill "$GS" 2>/dev/null; sleep 1; kill -9 "$GS" 2>/dev/null
