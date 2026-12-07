#!/usr/bin/env bash
# The engine under the shell's flags, with frontend-stub.py in place of the shell: Proton in the prefix of the native
# client, a headless gamescope at 1920x1080.  engine-smoke.sh <engine exe> <seconds> [stub actions...]
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
. "$HERE/wine-env.sh"
EXE="$1"; SECS="$2"; shift 2
ZH="$(readlink -f "$HOME/commanders-host/zh")"
PATCH="$HOME/commanders-host/relcheck/kit/game/patch"
OUT="$T/smoke"; mkdir -p "$OUT/data"; rm -f "$OUT"/*.log
cp "$EXE" "$OUT/CommandersEngine.exe"
coproc STUB { python3 -u "$HERE/frontend-stub.py" "$SECS" "$@" 2>&1; }
read -r _ PORT <&"${STUB[0]}"
echo "stub on $PORT"
taskset -c 16-21 gamescope --backend headless -W 1920 -H 1080 -- env PULSE_SINK=nowhere "$WINE" "$OUT/CommandersEngine.exe" \
	-setCwd "$(win "$ZH")" -mod "$(win "$PATCH")" -userDataDir "$(win "$OUT/data")" -lobbyFrontend "$PORT" -lobbyShell \
	-win -xres 1920 -yres 1080 > "$OUT/engine.out" 2>&1 8>&- &
GS=$!
# An engine that ends (a release crash under -lobbyShell, which says why in engine.out) ends the stub's wait at once.
( while kill -0 "$GS" 2> /dev/null && kill -0 "$STUB_PID" 2> /dev/null; do sleep 1; done; kill "$STUB_PID" 2> /dev/null ) &
cat <&"${STUB[0]}"
kill -0 "$GS" 2> /dev/null || echo "the engine ended before the stub: $(grep -a 'Release crash' "$OUT/engine.out" | tail -1)"
# gamescope ends by itself once Wine's programs are gone: never signalled (see shell-run.sh).
"$WINESERVER" -k 2>/dev/null
for i in $(seq 1 60); do kill -0 "$GS" 2>/dev/null || break; sleep 1; done
echo "--- the game log"; ls "$OUT/data"; tail -25 "$OUT/data/"*.log 2>/dev/null | cut -c1-220
