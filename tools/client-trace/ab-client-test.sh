#!/usr/bin/env bash
# The A/B test of the client: one game, played twice on the Linux test machine, and what the client showed and
# played each time, compared.
#   A, the normal game: the replay of the game, which the server writes, played by the normal client
#      as the player of the test, with the shroud and the sounds of that player, as a lockstep client.
#   B, the game of the server: the client of the authoritative server, the puppet, as the same player.
# Both write the trace of ClientTrace.h; compare-client-trace.py reports every difference.
#   tools/client-trace/ab-client-test.sh [--exe generalszh.exe] [--frames N] [--slot S] [--observer]
#                                        [--play] [--res WxH] [--actions FILE] [--options "<game options>"] [--out DIR]
#                                        [--user-map MAPFOLDER] [--mod DIR] [--cpus LIST]
# Without --play computer players fight and both games follow the same camera script.
# --observer compares the spectator of the server with the observer of the replay instead; the
# spectator joins once it loaded the map, the comparison starts there.
# --play: a tester plays B against computer players, in a window with sound, as long as they like.
# The trace keeps the camera, the clicks and the commands of the tester. Then A follows that trace:
# the same camera frame by frame, and a click at the same point of the screen at each click of the
# tester, to see what the normal game would have picked there. A takes as long as the game did.
# --play with --frames is the check of the test itself: nobody plays, the game ends at that frame
# and B plays into the null sink as well.
# --actions: the client of the server plays a player by the script of the file, like the scenarios
# in tools/client-trace/scenarios (see -clientTraceActions in ClientTrace.h): it selects, presses the
# buttons of the command bar the way a click does, and builds.
# --native-server PATH: the game server is that native Linux server on the test machine, like the one of a kit,
# instead of the same exe under Wine.
# --user-map MAPFOLDER: the folder of a map that is not official, like an AOD map, goes to the user data
# of the game of the run (CommandersOnlineData next to the exe), where the replay finds it in its cache
# of maps; --options names it as M=00userdata/maps/<the folder, in small letters>;MC=0;MS=<bytes>.
# --cpus LIST: the whole run on the test machine keeps to those processors (taskset -c), so that it
# spares the measurements of others there.
# --mod DIR: the server, the client of the server and the replay load the BIG files of that folder on
# the test machine over the game data (-mod), like the Community Patch of tools/community-patch.
# The game server is the same exe under Wine. Nothing goes into the Zero Hour folder; the run lives
# in <test work folder>/trace/<run> on the test machine, in a Wine prefix of the test, and runs
# there on its own, so that a lost connection to it does not end the game.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$(cd "$HERE/../.." && pwd -P)"
EXE="$TREE/build/kit/GeneralsMD/generalszh.exe"
# The frames of the logic in a second of this game (Commanders Online steps 60, the original game 30).
FPS=$(sed -n 's/^[[:space:]]*LOGICFRAMES_PER_SECOND = \([0-9]*\).*/\1/p' "$TREE/Core/GameEngine/Include/Common/GameCommon.h" | head -n 1)
FPS=${FPS:-30}
FRAMES=$((180 * FPS))
FRAMES_SET=0
SLOT=0
OBSERVER=0
PLAY=0
RES=""
ACTIONS=""
NATIVE=""
CPUS=""
USER_MAP=""
MOD=""
OPTIONS=""
OUT=""
[ -f "$HOME/.config/commanders/local.env" ] && . "$HOME/.config/commanders/local.env"
HOST="${BUILD_HOST:-${BUILDHOST_HOST:?BUILDHOST_HOST=user@address of the Linux machine, in ~/.config/commanders/local.env}}"
KEY="${BUILD_KEY:-$HOME/.ssh/commanders_buildhost}"
PORT="${TRACE_PORT:-8510}"
while [ $# -gt 0 ]; do
	case "$1" in
		--exe) EXE="$2"; shift 2 ;;
		--frames) FRAMES="$2"; FRAMES_SET=1; shift 2 ;;
		--slot) SLOT="$2"; shift 2 ;;
		--observer) OBSERVER=1; shift ;;
		--play) PLAY=1; shift ;;
		--res) RES="$2"; shift 2 ;;
		--actions) ACTIONS="$2"; shift 2 ;;
		--native-server) NATIVE="$2"; shift 2 ;;
		--cpus) CPUS="$2"; shift 2 ;;
		--user-map) USER_MAP="$2"; shift 2 ;;
		--mod) MOD="$2"; shift 2 ;;
		--options) OPTIONS="$2"; shift 2 ;;
		--out) OUT="$2"; shift 2 ;;
		*) echo "unknown option $1" >&2; exit 2 ;;
	esac
done
if [ "$PLAY" = 1 ] && [ "$OBSERVER" = 1 ]; then
	echo "--play and --observer do not go together" >&2
	exit 2
fi
# The screen of the clicks must be the same in both games, so both get the same window.
if [ -z "$RES" ]; then
	if [ "$PLAY" = 1 ]; then RES=2560x1080; else RES=1024x768; fi
fi
XRES="${RES%x*}"
YRES="${RES#*x}"
RUN="ab-$(date +%Y%m%d-%H%M%S)"
[ "$PLAY" = 1 ] && RUN="$RUN-play"
OUT="${OUT:-$HERE/runs/$RUN}"
mkdir -p "$OUT"
SSH=(ssh -i "$KEY" -o IdentitiesOnly=yes "$HOST")

# The game: the player of the test against computer players on Tournament Tundra, small, so that
# they fight soon. In observer mode four computer players and the observer. An official map: the
# replay takes only a map of the map cache, a map of the Maps folder of the game is not in it.
SEED=$((RANDOM * 32768 + RANDOM))
MAP="M=00maps/tournament tundra;MC=15E28524;MS=114428"
if [ -z "$OPTIONS" ]; then
	if [ "$OBSERVER" = 1 ]; then
		SLOTS="HObserver,0,8088,TT,0,-2,-1,-1,1:CH,1,3,0,1:CH,2,2,1,2:CH,3,9,2,3:CH,4,4,3,4:"
	elif [ "$PLAY" = 1 ]; then
		SLOTS="HTester,0,8088,TT,0,6,0,0,1:CM,1,3,1,1:CM,2,2,2,2:X:"
	else
		SLOTS="HTester,0,8088,TT,0,6,0,0,1:CH,1,3,1,1:CH,2,2,2,2:CH,3,9,3,3:"
	fi
	OPTIONS="US=0;$MAP;SD=$SEED;C=100;SR=0;SC=10000;O=N;S=${SLOTS}X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:X:;"
fi
TOKEN=5A17C0FFEE2B4D61

if "${SSH[@]}" 'pgrep -fa "[C]ommandersOnlineGame.exe" > /dev/null'; then
	echo "Zero Hour runs on the test machine: the test does not start game windows while someone plays." >&2
	exit 1
fi

REMOTE="commanders-host/trace/$RUN"
"${SSH[@]}" "mkdir -p ~/$REMOTE"
scp -q -i "$KEY" -o IdentitiesOnly=yes "$EXE" "$HOST:$REMOTE/generalszh.exe"
if [ -n "$USER_MAP" ]; then
	tar -C "$(dirname "$USER_MAP")" -cf - --exclude '._*' "$(basename "$USER_MAP")" \
		| "${SSH[@]}" "mkdir -p ~/$REMOTE/CommandersOnlineData/Maps && tar -C ~/$REMOTE/CommandersOnlineData/Maps -xf -"
fi
{
	echo "port=$PORT"
	echo "gameOptions=$OPTIONS"
	if [ "$OBSERVER" = 1 ]; then
		echo "spectator0=$TOKEN"
		echo "spectatorDelaySeconds=0"
		echo "waitForPlayersSeconds=1"
	else
		echo "slot$SLOT=$TOKEN"
		echo "waitForPlayersSeconds=300"
	fi
	# The server ends the game, then the client: a client that leaves first is a lost connection, for
	# which the server would wait. A player who leaves ends the game of --play.
	if [ "$PLAY" = 0 ] || [ "$FRAMES_SET" = 1 ]; then echo "testFrames=$FRAMES"; fi
	echo "testSpeed=1"
	echo "rejoinWindowSeconds=0"
	echo "replay=1"
	# The replay plays the game again only if the server finds its paths by the count of the work,
	# not by its time; with the CRC of the world in the log, which the replay checks.
	echo "deterministic=1"
} > "$OUT/server.cfg"
{
	echo "server=127.0.0.1:$PORT"
	echo "token=$TOKEN"
	echo "slot=$SLOT"
	echo "gameOptions=$OPTIONS"
	[ "$OBSERVER" = 1 ] && echo "spectator=1"
	echo "cameraHeight=100"
	echo "maxFps=60"
} > "$OUT/client.cfg"

# Both games on the test machine: Proton's own Wine, a prefix of the test (a copy of the prefix of Zero
# Hour without its user data, so that the options and replays of that install stay as they are), the
# machine's desktop, and a null sink for the sound, except for the game that the tester plays.
cat > "$OUT/run.sh" <<'REMOTE_EOF'
#!/usr/bin/env bash
set -uo pipefail
REMOTE="$1"; FRAMES="$2"; SLOT="$3"; OBSERVER="$4"; PLAY="$5"; XRES="$6"; YRES="$7"; SILENT="$8"; NATIVE="${9:-}"; FPS="${10:-30}"; MOD="${11:-}"
ZH="$(readlink -f "$HOME/commanders-host/zh")"
WINE="$HOME/.local/share/Steam/steamapps/common/Proton - Experimental/files/bin/wine"
export WINEPREFIX="$HOME/commanders-host/trace/pfx" WINEDEBUG=-all
if [ ! -d "$WINEPREFIX/drive_c" ]; then
	cp -a "$(readlink -f "$ZH")/../../compatdata/2732960/pfx" "$WINEPREFIX"
	rm -rf "$WINEPREFIX/drive_c/users/steamuser/Documents/Command and Conquer Generals Zero Hour Data"
fi
# The display of the desktop session, with its X authority: without it Wine makes no window.
export XDG_RUNTIME_DIR=/run/user/1000
while IFS= read -r setting; do export "$setting"; done < <(systemctl --user show-environment | grep -E '^(DISPLAY|XAUTHORITY|WAYLAND_DISPLAY|DBUS_SESSION_BUS_ADDRESS)=')
SINK_MODULE=$(pactl load-module module-null-sink sink_name=commanders_trace sink_properties=device.description=CommandersTrace)
trap 'pactl unload-module "$SINK_MODULE" 2>/dev/null; touch "$REMOTE/done"' EXIT
win() { printf 'Z:%s' "${1//\//\\}"; }
# The data on top of the game, for every game of the run.
MOD_WIN=()
MOD_NATIVE=()
if [ -n "$MOD" ]; then
	MOD_WIN=(-mod "$(win "$MOD")")
	MOD_NATIVE=(-mod "$MOD")
fi
# A process that ends the others after a while, and that holds nothing open.
watchdog() { local seconds="$1"; shift; ( sleep "$seconds" && kill "$@" ) > /dev/null 2>&1 & WATCHDOG=$!; }
stop_watchdog() { pkill -P "$WATCHDOG" 2>/dev/null; kill "$WATCHDOG" 2>/dev/null; }
cd "$REMOTE"
# The status file of the server goes here, not into the Zero Hour folder, the working folder of the game.
if [ -n "$NATIVE" ]; then echo "statusFile=$REMOTE/server.status.json" >> server.cfg; else echo "statusFile=$(win "$REMOTE/server.status.json")" >> server.cfg; fi
EXE="$REMOTE/generalszh.exe"
WINDOW=(-win -xres "$XRES" -yres "$YRES" -quickstart -setCwd "$(win "$ZH")")
# The actions of the scenario go to the client of the server, the replay has them from the server;
# the replay gets the file too, for the actions of the trace itself, like watch.
ACTION_ARGS=()
[ -s actions.txt ] && ACTION_ARGS=(-clientTraceActions "$(win "$REMOTE/actions.txt")")

echo "server and the client of the server (B)"
if [ -n "$NATIVE" ]; then
	"$NATIVE" -setCwd "$ZH" -authoritativeServer "$REMOTE/server.cfg" "${MOD_NATIVE[@]}" > server.out 2>&1 &
else
	PULSE_SINK=commanders_trace "$WINE" "$EXE" -setCwd "$(win "$ZH")" -authoritativeServer "$(win "$REMOTE/server.cfg")" "${MOD_WIN[@]}" > server.out 2>&1 &
fi
SERVER=$!
sleep 2
if [ "$PLAY" = 1 ]; then
	# The tester plays with sound, as long as they like; leaving the game ends it.
	SINK=()
	[ "$SILENT" = 1 ] && SINK=(env PULSE_SINK=commanders_trace)
	"${SINK[@]}" "$WINE" "$EXE" -authoritativeClient "$(win "$REMOTE/client.cfg")" -clientTrace "$(win "$REMOTE/server-client.trace")" \
		-clientTracePlay "${ACTION_ARGS[@]}" "${MOD_WIN[@]}" "${WINDOW[@]}" > client.out 2>&1 &
	CLIENT=$!
	wait "$CLIENT"
	watchdog 120 "$SERVER"
	wait "$SERVER"
	stop_watchdog
else
	PULSE_SINK=commanders_trace "$WINE" "$EXE" -authoritativeClient "$(win "$REMOTE/client.cfg")" \
		-clientTrace "$(win "$REMOTE/server-client.trace")" -clientTraceFrames "$((FRAMES + 30 * FPS))" "${ACTION_ARGS[@]}" "${MOD_WIN[@]}" "${WINDOW[@]}" > client.out 2>&1 &
	CLIENT=$!
	watchdog $((FRAMES / FPS + 300)) "$CLIENT" "$SERVER"
	wait "$CLIENT"
	wait "$SERVER"
	stop_watchdog
fi
if [ ! -s server.cfg.rep ]; then
	echo "the server wrote no replay, see server.cfg.log" >&2
	exit 1
fi
# A client of the server that did not see the game start counts the frames of the server, which
# began with the wait for the players (frames=server); the replay counts the frames of the game.
# Such a trace of B goes over to those, before A follows it.
START_FRAME=$(sed -n 's/.*game started .* at server frame \([0-9]*\).*/\1/p' server.cfg.log | head -n 1)
echo "the game started at server frame ${START_FRAME:-unknown}"
if grep -q "^[0-9]* START .*frames=server" server-client.trace; then
	mv server-client.trace server-client.raw.trace
	awk -v start="${START_FRAME:-0}" '{ frame = $1 - start; sub(/^[0-9]+/, frame); print }' server-client.raw.trace > server-client.trace
	echo "the trace of B moved to the frames of the game"
fi

echo "the normal game, the replay of the same game (A)"
TRACE_ARGS=(-clientTraceServerRules)
[ "$OBSERVER" = 1 ] || TRACE_ARGS+=(-clientTraceSlot "$SLOT")
if [ "$PLAY" = 1 ]; then
	TRACE_ARGS+=(-clientTraceFollow "$(win "$REMOTE/server-client.trace")")
	LAST=$(tail -n 1 server-client.trace | cut -d' ' -f1)
	LIMIT=$((${LAST:-0} / FPS + 300))
else
	TRACE_ARGS+=(-clientTraceFrames "$FRAMES")
	LIMIT=$((FRAMES / FPS + 300))
fi
PULSE_SINK=commanders_trace "$WINE" "$EXE" -loadreplay "$(win "$REMOTE/server.cfg.rep")" -clientTrace "$(win "$REMOTE/normal.trace")" \
	"${TRACE_ARGS[@]}" "${ACTION_ARGS[@]}" "${MOD_WIN[@]}" "${WINDOW[@]}" > replay.out 2>&1 &
REPLAY=$!
watchdog "$LIMIT" "$REPLAY"
wait "$REPLAY"
stop_watchdog
wc -l normal.trace server-client.trace
REMOTE_EOF
scp -q -i "$KEY" -o IdentitiesOnly=yes "$OUT/server.cfg" "$OUT/client.cfg" "$OUT/run.sh" "$HOST:$REMOTE/"
if [ -n "$ACTIONS" ]; then
	cp "$ACTIONS" "$OUT/actions.txt"
	scp -q -i "$KEY" -o IdentitiesOnly=yes "$OUT/actions.txt" "$HOST:$REMOTE/actions.txt"
fi
# The run goes on by itself on the test machine; this side only waits for it.
"${SSH[@]}" "cd ~/$REMOTE && setsid nohup ${CPUS:+taskset -c $CPUS} bash run.sh \"\$HOME/$REMOTE\" $FRAMES $SLOT $OBSERVER $PLAY $XRES $YRES $FRAMES_SET \"$NATIVE\" $FPS \"$MOD\" > run.log 2>&1 < /dev/null &"
[ "$PLAY" = 1 ] && [ "$FRAMES_SET" = 0 ] && echo "the game runs on the test machine: play, and leave the game when done; then the replay follows, as long as the game"
while ! "${SSH[@]}" "test -e ~/$REMOTE/done"; do
	sleep 15
done
"${SSH[@]}" "cat ~/$REMOTE/run.log"

scp -q -i "$KEY" -o IdentitiesOnly=yes "$HOST:$REMOTE/normal.trace" "$HOST:$REMOTE/server-client.trace" "$HOST:$REMOTE/server.cfg.log" "$OUT/"
python3 "$HERE/compare-client-trace.py" "$OUT/normal.trace" "$OUT/server-client.trace" --source "$TREE" --server-log "$OUT/server.cfg.log" \
	--out "$OUT/report.md"
echo "$OUT/report.md"
