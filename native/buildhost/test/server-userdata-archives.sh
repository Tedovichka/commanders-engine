#!/usr/bin/env bash
# An engine on the Community Patch ignores the archives of the user data in the game folder: <ZH>/CommandersOnlineData
# holds the mods the native client and the browser keep (Mods/<id>/<version>/*.big), which the engine's recursive search
# of the game folder for *.big must not load (v138: an engine on the patch loaded Contra's and ended with code 1). The
# Linux game server, of the same file systems, loads the patch in a view of Steam's Zero Hour (read only) three times: with
# an empty CommandersOnlineData of the view's own, with a mod's archives under its Mods as <name>.big (as kept before), and
# as <name>.big.mod (as kept now); the data checksums must be the same, and the one given when given. Nothing is written
# into the Steam folder. CPU only, no GPU.
#   run-slot.sh server-userdata-archives.sh <commanders-server> <patch folder> <folder of a mod's .big archives> [expected, as B649B667]
set -uo pipefail
. "$HOME/commanders-host/test/lib/common.sh"
SERVER="$(readlink -f "$1")"; PATCH="$(readlink -f "$2")"; ARCHIVES="$(readlink -f "$3")"; EXPECTED="${4:-}"
OUT=$HOME/commanders-host/native-client/server-userdata-archives
rm -rf "$OUT"; mkdir -p "$OUT"
PIDS=()
trap 'kill "${PIDS[@]}" 2> /dev/null' EXIT
free_udp() { python3 -I -c 'import socket; s=socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'; }
# One run in a view of its own, with the mod's archives under its CommandersOnlineData or not: the checksum, or "none"
# (the server ended without one, or none within 4 minutes).
checksum() {
	local run="$OUT/$1" kept="$2" pid
	mkdir -p "$run/data" "$run/zh/Maps" "$run/zh/CommandersOnlineData"
	# A view of the game folder as the suite's zh_view, but with a CommandersOnlineData of its own: Steam's game folder may
	# have one (of the desktop client of before), and a link to it would put the archives into the Steam folder.
	for entry in "$ZH"/*; do
		case "$(basename "$entry")" in Maps|CommandersOnlineData) continue ;; esac
		ln -sT "$entry" "$run/zh/$(basename "$entry")"
	done
	[ -L "$run/zh/CommandersOnlineData" ] && { echo "the view's CommandersOnlineData is a link: nothing written" >&2; exit 2; }
	if [ "$kept" != no ]; then
		mkdir -p "$run/zh/CommandersOnlineData/Mods/testmod/1"
		for big in "$ARCHIVES"/*.big; do
			ln -s "$big" "$run/zh/CommandersOnlineData/Mods/testmod/1/$(basename "$big")$([ "$kept" = mod ] && echo .mod)"
		done
	fi
	printf 'port=%s\ngameOptions=US=0;M=00maps/none;MC=0;MS=0;SD=1;C=100;SR=0;SC=10000;O=N;S=HTest,0,8088,TT,0,6,0,0,1:X:X:X:X:X:X:X:;\nslot0=0123456789ABCDEF\nwaitForPlayersSeconds=1\nstatusFile=%s\n' \
		"$(free_udp)" "$run/status.json" > "$run/server.cfg"
	(cd "$run/zh" && guard env COMMANDERS_SERVER_DATA="$run/data" nice -n "$NICE" taskset -c "${CPUS}" "$SERVER" -setCwd "$run/zh" \
		-mod "$PATCH" -authoritativeServer "$run/server.cfg") > "$run/stdout.txt" 2>&1 &
	pid=$!
	PIDS+=("$pid")
	for _ in $(seq 1 240); do
		grep -q 'the data of the game have the checksum' "$run/server.cfg.log" 2>/dev/null && break
		kill -0 "$pid" 2> /dev/null || break
		sleep 1
	done
	kill "$pid" 2> /dev/null
	wait "$pid" 2> /dev/null
	grep -o 'the data of the game have the checksum [0-9A-Fa-f]*' "$run/server.cfg.log" 2> /dev/null | head -1 | awk '{print $NF}' | grep . || echo none
}
WITHOUT=$(checksum without no)
WITH=$(checksum with big)
WITH_MOD=$(checksum with-mod mod)
echo "the patch alone: $WITHOUT"
echo "the patch, a mod's archives under CommandersOnlineData/Mods as .big: $WITH"
echo "the patch, a mod's archives under CommandersOnlineData/Mods as .big.mod: $WITH_MOD"
RC=0
for got in "$WITH" "$WITH_MOD"; do
	[ "$got" = "$WITHOUT" ] && [ "$got" != none ] || RC=1
	[ -z "$EXPECTED" ] || [ "$got" = "$EXPECTED" ] || RC=1
done
echo "$([ $RC = 0 ] && echo PASS || echo FAIL)${EXPECTED:+ (expected $EXPECTED)}"
exit $RC
