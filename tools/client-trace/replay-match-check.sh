#!/usr/bin/env bash
# A match of the authoritative server with a player who gives orders, and the playback of its replay, both by the same
# Linux game server with the settings of a game node, then compare-replay-crc.py on their logs: the first logic frame where
# the playback goes otherwise than its match, and the first objects that differ.
#   tools/client-trace/replay-match-check.sh --native-server PATH [--exe generalszh.exe] [--actions FILE] [--frames N]
#                                            [--options "<game options>"] [--mod DIR] [--every N] [--cpus LIST] [--out DIR]
# The match: the client of the server (B of ab-client-test.sh, the same exe under Wine) plays the player of slot 0 by the
# actions of the file (see -clientTraceActions in ClientTrace.h), by default the scenario capture-building-upgrade.txt of the
# Laser general, against three hard computer players on Tournament Tundra, for --frames (180 s). The server finds its paths by
# time as a node does (deterministic=0), with pathSearch=classic, pathFollow=exact, groupSpots=point and
# projectilePairs=friends-pass, its autosaves, the CRC of the world every 150 logic frames (crcLog=1) and the state of every
# object every --every (300) frames (crcObjectsEvery).
# The playback: the same server plays the replay and its notes at 8 times its speed, with no snapshots, the CRC and the
# states on the same frames; it needs no spectator, the run gives it <config>.watched itself.
# --native-server PATH: the Linux game server on the test machine, built from the same commit as --exe.
# --mod DIR: the data of a mod on the test machine for the server and its client (-mod), like Contra.
# One game window (the client of the match) on the desktop of the test machine, its sound into a null sink.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$(cd "$HERE/../.." && pwd -P)"
EXE="$TREE/build/kit/GeneralsMD/generalszh.exe"
FPS=$(sed -n 's/^[[:space:]]*LOGICFRAMES_PER_SECOND = \([0-9]*\).*/\1/p' "$TREE/Core/GameEngine/Include/Common/GameCommon.h" | head -n 1)
FPS=${FPS:-30}
FRAMES=$((180 * FPS))
ACTIONS="$HERE/scenarios/capture-building-upgrade.txt"
NATIVE=""
MOD=""
OPTIONS=""
EVERY=300
CPUS=""
OUT=""
[ -f "$HOME/.config/commanders/local.env" ] && . "$HOME/.config/commanders/local.env"
HOST="${BUILD_HOST:-${BUILDHOST_HOST:?BUILDHOST_HOST=user@address of the Linux machine, in ~/.config/commanders/local.env}}"
KEY="${BUILD_KEY:-$HOME/.ssh/commanders_buildhost}"
PORT="${TRACE_PORT:-8510}"
while [ $# -gt 0 ]; do
	case "$1" in
		--exe) EXE="$2"; shift 2 ;;
		--frames) FRAMES="$2"; shift 2 ;;
		--actions) ACTIONS="$2"; shift 2 ;;
		--native-server) NATIVE="$2"; shift 2 ;;
		--mod) MOD="$2"; shift 2 ;;
		--options) OPTIONS="$2"; shift 2 ;;
		--every) EVERY="$2"; shift 2 ;;
		--cpus) CPUS="$2"; shift 2 ;;
		--out) OUT="$2"; shift 2 ;;
		*) echo "unknown option $1" >&2; exit 2 ;;
	esac
done
if [ -z "$NATIVE" ]; then
	echo "--native-server PATH: the Linux game server on the test machine" >&2
	exit 2
fi
RUN="replay-check-$(date +%Y%m%d-%H%M%S)"
OUT="${OUT:-$HERE/runs/$RUN}"
mkdir -p "$OUT"
SSH=(ssh -i "$KEY" -o IdentitiesOnly=yes "$HOST")

if [ -z "$OPTIONS" ]; then
	SEED=$((RANDOM * 32768 + RANDOM))
	OPTIONS="US=0;M=00maps/tournament tundra;MC=15E28524;MS=114428;SD=$SEED;C=100;SR=0;SC=10000;O=N;S=HTester,0,8088,TT,0,6,0,0,1:CH,1,3,1,1:CH,2,2,2,2:CH,3,9,3,3:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:;"
fi
TOKEN=5A17C0FFEE2B4D61

if "${SSH[@]}" 'pgrep -fa "[C]ommandersOnlineGame.exe" > /dev/null'; then
	echo "Zero Hour runs on the test machine: the run does not start game windows while someone plays." >&2
	exit 1
fi

REMOTE="commanders-host/trace/$RUN"
"${SSH[@]}" "mkdir -p ~/$REMOTE/match ~/$REMOTE/playback"
scp -q -i "$KEY" -o IdentitiesOnly=yes "$EXE" "$HOST:$REMOTE/generalszh.exe"
# The settings of a game node, which the notes of the replay name and the playback must have too.
NODE_SETTINGS=$'pathSearch=classic\npathFollow=exact\ngroupSpots=point\nprojectilePairs=friends-pass'
CHECKS=$'crcLog=1\ncrcEvery=150\ncrcObjectsEvery='"$EVERY"
{
	echo "port=$PORT"
	echo "gameOptions=$OPTIONS"
	echo "slot0=$TOKEN"
	echo "waitForPlayersSeconds=300"
	echo "testFrames=$FRAMES"
	echo "testSpeed=1"
	echo "rejoinWindowSeconds=0"
	echo "replay=1"
	echo "$NODE_SETTINGS"
	echo "$CHECKS"
} > "$OUT/match.cfg"
{
	echo "server=127.0.0.1:$PORT"
	echo "token=$TOKEN"
	echo "slot=0"
	echo "gameOptions=$OPTIONS"
	echo "cameraHeight=100"
	echo "maxFps=60"
} > "$OUT/client.cfg"
printf '%s\n' "$CHECKS" > "$OUT/checks.cfg"
cp "$ACTIONS" "$OUT/actions.txt"

cat > "$OUT/run.sh" <<'REMOTE_EOF'
#!/usr/bin/env bash
set -uo pipefail
REMOTE="$1"; FRAMES="$2"; NATIVE="$3"; FPS="$4"; MOD="$5"; PORT="$6"
ZH="$(readlink -f "$HOME/commanders-host/zh")"
WINE="$HOME/.local/share/Steam/steamapps/common/Proton - Experimental/files/bin/wine"
export WINEPREFIX="$HOME/commanders-host/trace/pfx" WINEDEBUG=-all
if [ ! -d "$WINEPREFIX/drive_c" ]; then
	cp -a "$(readlink -f "$ZH")/../../compatdata/2732960/pfx" "$WINEPREFIX"
	rm -rf "$WINEPREFIX/drive_c/users/steamuser/Documents/Command and Conquer Generals Zero Hour Data"
fi
export XDG_RUNTIME_DIR=/run/user/1000
while IFS= read -r setting; do export "$setting"; done < <(systemctl --user show-environment | grep -E '^(DISPLAY|XAUTHORITY|WAYLAND_DISPLAY|DBUS_SESSION_BUS_ADDRESS)=')
SINK_MODULE=$(pactl load-module module-null-sink sink_name=commanders_trace sink_properties=device.description=CommandersTrace)
trap 'pactl unload-module "$SINK_MODULE" 2>/dev/null; touch "$REMOTE/done"' EXIT
win() { printf 'Z:%s' "${1//\//\\}"; }
MOD_WIN=()
MOD_NATIVE=()
if [ -n "$MOD" ]; then
	MOD_WIN=(-mod "$(win "$MOD")")
	MOD_NATIVE=(-mod "$MOD")
fi
watchdog() { local seconds="$1"; shift; ( sleep "$seconds" && kill "$@" ) > /dev/null 2>&1 & WATCHDOG=$!; }
stop_watchdog() { pkill -P "$WATCHDOG" 2>/dev/null; kill "$WATCHDOG" 2>/dev/null; }
EXE="$REMOTE/generalszh.exe"

echo "the match: the server and its client, who plays by the actions"
cd "$REMOTE/match"
cp ../match.cfg server.cfg
echo "statusFile=$REMOTE/match/server.status.json" >> server.cfg
"$NATIVE" -setCwd "$ZH" -authoritativeServer "$REMOTE/match/server.cfg" "${MOD_NATIVE[@]}" > server.out 2>&1 &
SERVER=$!
sleep 2
PULSE_SINK=commanders_trace "$WINE" "$EXE" -authoritativeClient "$(win "$REMOTE/client.cfg")" \
	-clientTrace "$(win "$REMOTE/match/client.trace")" -clientTraceFrames "$((FRAMES + 30 * FPS))" \
	-clientTraceActions "$(win "$REMOTE/actions.txt")" "${MOD_WIN[@]}" -win -xres 1024 -yres 768 -quickstart -setCwd "$(win "$ZH")" \
	> client.out 2>&1 &
CLIENT=$!
watchdog $((FRAMES / FPS + 300)) "$CLIENT" "$SERVER"
wait "$CLIENT"
wait "$SERVER"
stop_watchdog
if [ ! -s server.cfg.rep ] || [ ! -s server.cfg.rep.notes ]; then
	echo "the match wrote no replay with notes, see match/server.cfg.log" >&2
	exit 1
fi

echo "the playback of its replay, 8 times as fast"
cd "$REMOTE/playback"
cp ../match/server.cfg.rep replay.rep
cp ../match/server.cfg.rep.notes replay.rep.notes
{
	echo "port=$((PORT + 1))"
	grep '^gameOptions=' ../match.cfg
	echo "spectatorDelaySeconds=0"
	echo "waitForPlayersSeconds=300"
	echo "playReplay=$REMOTE/playback/replay.rep"
	echo "playbackSnapshotSeconds=0"
	echo "statusFile=$REMOTE/playback/server.status.json"
	# The settings of the logic as the notes name them, which the playback checks.
	sed -n 's/^setting //p' replay.rep.notes
	cat ../checks.cfg
} > server.cfg
touch server.cfg.watched
printf 'paused 0\nspeed 8\nseek 0 0\n' > server.cfg.control
"$NATIVE" -setCwd "$ZH" -authoritativeServer "$REMOTE/playback/server.cfg" "${MOD_NATIVE[@]}" > server.out 2>&1 &
PLAYBACK=$!
watchdog $((FRAMES / FPS + 300)) "$PLAYBACK"
wait "$PLAYBACK"
stop_watchdog
grep -c "crc of logic frame" "$REMOTE/match/server.cfg.log" "$REMOTE/playback/server.cfg.log"
REMOTE_EOF
scp -q -i "$KEY" -o IdentitiesOnly=yes "$OUT/match.cfg" "$OUT/client.cfg" "$OUT/checks.cfg" "$OUT/actions.txt" "$OUT/run.sh" "$HOST:$REMOTE/"
"${SSH[@]}" "cd ~/$REMOTE && setsid nohup ${CPUS:+taskset -c $CPUS} bash run.sh \"\$HOME/$REMOTE\" $FRAMES \"$NATIVE\" $FPS \"$MOD\" $PORT > run.log 2>&1 < /dev/null &"
while ! "${SSH[@]}" "test -e ~/$REMOTE/done"; do
	sleep 15
done
"${SSH[@]}" "cat ~/$REMOTE/run.log"
mkdir -p "$OUT/match" "$OUT/playback"
scp -q -i "$KEY" -o IdentitiesOnly=yes "$HOST:$REMOTE/match/server.cfg.log" "$HOST:$REMOTE/match/server.cfg.rep" \
	"$HOST:$REMOTE/match/server.cfg.rep.notes" "$HOST:$REMOTE/match/client.trace" "$OUT/match/"
scp -q -i "$KEY" -o IdentitiesOnly=yes "$HOST:$REMOTE/playback/server.cfg" "$HOST:$REMOTE/playback/server.cfg.log" "$OUT/playback/"
python3 "$HERE/compare-replay-crc.py" "$OUT/match/server.cfg.log" "$OUT/playback/server.cfg.log" --out "$OUT/report.txt"
