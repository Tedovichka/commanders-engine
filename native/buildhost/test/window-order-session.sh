#!/usr/bin/env bash
# Inside the KWin of window-order.sh: the shell at a blank page whose script opens a page over the match and goes back to
# it (frontendSend 5, as the lobby does), the game's window beside it; at each step the active window, as KWin gives it
# to X11 (_NET_ACTIVE_WINDOW), by its class.
# KWin starts it with no arguments: they come in WINDOW_ORDER_PROGRAM, _URL, _SCRIPT, _DATA and _OUT.
set -u
PROGRAM="$WINDOW_ORDER_PROGRAM"; URL="$WINDOW_ORDER_URL"; SCRIPT="$WINDOW_ORDER_SCRIPT"; DATA="$WINDOW_ORDER_DATA"; OUT="$WINDOW_ORDER_OUT"
HERE="$(cd "$(dirname "$0")" && pwd -P)"
LOG="$DATA/CommandersOnline/shell.log"
active() {
	local a
	a=$(xprop -root _NET_ACTIVE_WINDOW | awk '{print $NF}')
	if [ "$a" = "0x0" ] || [ -z "$a" ]; then echo "(none of X11)"; else xprop -id "$a" WM_CLASS | sed 's/.*= //'; fi
}
waitFor() {
	local i
	for i in $(seq 1 ${2:-60}); do grep -q "$1" "$LOG" 2>/dev/null && return 0; sleep 1; done
	return 1
}
check() {
	local what="$1" want="$2" got
	got=$(active)
	if [[ "$got" == *"$want"* ]]; then echo "PASS $what: $got"; else echo "FAIL $what: the active window is $got, not $want"; fi
}
XDG_DATA_HOME="$DATA" XDG_CACHE_HOME="$DATA/cache" "$PROGRAM" --url "$URL" --test-script "$SCRIPT" --no-update > "$OUT/shell.out" 2>&1 &
SHELL_PID=$!
waitFor "TEST READY" 60 || { echo "FAIL the shell's page did not start (see $OUT/shell.out)"; kill "$SHELL_PID"; exit 1; }
GDK_BACKEND=x11 python3 "$HERE/window-order-game.py" 40 > "$OUT/game.out" 2>&1 &
sleep 3
check "the game's window in front" steam_proton
waitFor "TEST PAGE-OVER" 30 && sleep 2
check "a page over the match: the shell's window in front" commanders-online
waitFor "TEST PAGE-OFF" 30 && sleep 2
check "back in the match: the game's window in front" steam_proton
grep -h "the game's window\|no window of the game" "$LOG" | cut -c1-160
waitFor "TEST DONE" 30
wait "$SHELL_PID"
