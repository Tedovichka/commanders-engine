#!/usr/bin/env bash
# The data checksum of a mod in the Linux game server, with the mod's own mod.ini read (the one beside its archives, else
# "Hide = Data/Scripts") and without it, and with its archives named <name>.big.mod as the native client keeps them: all
# the same (mod.ini hides loose files, which the INIs' checksum does not count; the engine loads the *.big.mod of the folder
# of -mod), and the one given when given. A mod whose mod.ini hides archives of the game (C&C World War II replaces them)
# does not load without it: for it, no run without. CPU only, no GPU:
# the server loads the game in a view of Steam's Zero Hour (read only, the suite's zh_view and guard), says its checksum
# in its log, and is ended by its PID.
#   run-slot.sh server-mod-checksum.sh <commanders-server> <folder of the mod's .big archives> [expected checksum, as A8EBCFA4]
set -uo pipefail
. "$HOME/commanders-host/test/lib/common.sh"
SERVER="$(readlink -f "$1")"; ARCHIVES="$(readlink -f "$2")"; EXPECTED="${3:-}"
OUT=$HOME/commanders-host/native-client/server-mod-checksum
rm -rf "$OUT"; mkdir -p "$OUT"
zh_view "$OUT/zh"
PIDS=()
trap 'kill "${PIDS[@]}" 2> /dev/null' EXIT
free_udp() { python3 -I -c 'import socket; s=socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'; }
# One run: the mod's archives (links), with mod.ini or without; the checksum from the log, or "none" within 3 minutes.
checksum() {
	local run="$OUT/$1" config="$2" suffix="${3:-}" pid
	mkdir -p "$run/mod" "$run/data"
	for big in "$ARCHIVES"/*.big; do ln -s "$big" "$run/mod/$(basename "$big")$suffix"; done
	[ -n "$config" ] && printf '%s\n' "; Commanders Online: how the engine runs the mod (a test of server-mod-checksum.sh)" "$config" > "$run/mod/mod.ini"
	# One player who never comes: the server loads the game (and says its checksum), then waits for him a second.
	printf 'port=%s\ngameOptions=US=0;M=00maps/none;MC=0;MS=0;SD=1;C=100;SR=0;SC=10000;O=N;S=HTest,0,8088,TT,0,6,0,0,1:X:X:X:X:X:X:X:;\nslot0=0123456789ABCDEF\nwaitForPlayersSeconds=1\nstatusFile=%s\n' \
		"$(free_udp)" "$run/status.json" > "$run/server.cfg"
	(cd "$OUT/zh" && guard env COMMANDERS_SERVER_DATA="$run/data" nice -n "$NICE" taskset -c "${CPUS}" "$SERVER" -setCwd "$OUT/zh" \
		-mod "$run/mod" -authoritativeServer "$run/server.cfg") > "$run/stdout.txt" 2>&1 &
	pid=$!
	PIDS+=("$pid")
	for _ in $(seq 1 180); do
		grep -q 'the data of the game have the checksum' "$run/server.cfg.log" 2>/dev/null && break
		kill -0 "$pid" 2> /dev/null || break
		sleep 1
	done
	kill "$pid" 2> /dev/null
	wait "$pid" 2> /dev/null
	grep -o 'the data of the game have the checksum [0-9A-Fa-f]*' "$run/server.cfg.log" 2> /dev/null | head -1 | awk '{print $NF}' | grep . || echo none
}
CONFIG="Hide = Data/Scripts"
[ -f "$ARCHIVES/mod.ini" ] && CONFIG="$(grep -v '^[[:space:]]*;' "$ARCHIVES/mod.ini")"
REPLACES=false
grep -qiE '^[[:space:]]*Hide[[:space:]]*=[[:space:]]*[^/\\]+\.big[[:space:]]*$' <<< "$CONFIG" && REPLACES=true
WITH=$(checksum with "$CONFIG")
KEPT=$(checksum kept "$CONFIG" .mod)
if [ "$REPLACES" = true ]; then
	WITHOUT="$WITH"
	echo "without mod.ini: not run (the mod hides archives of the game: it replaces them)"
else
	WITHOUT=$(checksum without "")
	echo "without mod.ini: $WITHOUT"
fi
echo "with its mod.ini ($(grep -c . <<< "$CONFIG") lines): $WITH"
echo "with its mod.ini, the archives as <name>.big.mod: $KEPT"
RC=0
for got in "$WITH" "$KEPT"; do
	[ "$got" = "$WITHOUT" ] && [ "$got" != none ] || RC=1
	[ -z "$EXPECTED" ] || [ "$got" = "$EXPECTED" ] || RC=1
done
echo "$([ $RC = 0 ] && echo PASS || echo FAIL)${EXPECTED:+ (expected $EXPECTED)}"
exit $RC
