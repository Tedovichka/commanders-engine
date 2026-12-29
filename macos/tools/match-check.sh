#!/usr/bin/env bash
# A check of a match's way through the macOS app with no game server, no account of a lobby and nothing on the screen
# (the shell's --hidden, the engine's --window-hidden):
# - the lobby's page in the app starts a match with a made-up ticket of the tunnel (macos/tools/match-check/match.page.js:
#   Tournament Tundra against an easy computer), as the lobby does with a ticket of its own;
# - the shell writes the match's config and opens its tunnel, whose other end is a stand-in on the loopback
#   (match-check/tunnel-server.py) in place of the lobby (the shell's --tunnel-origin);
# - the engine loads the map and says hello to the game server: its datagrams must reach the stand-in (the engine's UDP,
#   the shell's tunnel, its WebSocket), and the stand-in's answer, the server's reject of an unknown token, must reach
#   the engine the other way; the match ends, and the page hears of it.
# - the lobby's direct way, past its proxy, which the shell takes first when the ticket names one: a stand-in of it behind
#   TLS with a certificate as the lobby's own (itself its issuer, twenty years, a name and nothing else), which the shell
#   takes by its hash; at the Mac's own address of its network, since the system treats the loopback apart. The game's
#   datagrams must go that way.
# A match itself (a server that welcomes, the view, the orders) is not in it: that needs a game server.
#   macos/tools/match-check.sh [staging | prod | <the address of a lobby>]     of the lobby only its page is asked
#   DIRECT  where the stand-in of the direct way listens: lan (the address of en0; no direct way without one), an
#           address of this Mac, or off. Or the direct way of a lobby itself, wss://<address>:<port>, with the hash of
#           its certificate in DIRECT_PIN: the lobby refuses the made-up match, so the way does not open, and the check
#           says how far it got (the system ends a connection whose certificate it does not take before any request:
#           "A TLS error"; a lobby that was asked answers with a refusal)
#   WRONG_PIN=1  with the stand-in: the ticket names another hash than its certificate has. The shell must end that
#           connection before any request goes out (the request carries the match's token), and go through the lobby
#   GAME    the folder of Zero Hour on this Mac (~/Games/zh-mac/zh)
#   APP     the app (build/macos/CommandersOnline.app of this worktree)
#   WAIT    the seconds the check gives the app (150)
# Its files go into build/macos-match-check of this worktree: the shell's data (shell.log, engine-out.log, the match's
# log in tickets), the game's settings, the stand-in's tunnel.log.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")"
WHERE="${1:-staging}"
GAME="${GAME:-$HOME/Games/zh-mac/zh}"
APP="${APP:-$TREE/build/macos/CommandersOnline.app}"
WAIT="${WAIT:-150}"
OUT="$TREE/build/macos-match-check"
case "$WHERE" in
prod) URL=https://play.commanders-online.net/app/ ;;
staging) URL=https://staging.commanders-online.net/app/ ;;
*) URL="$WHERE" ;;
esac
[ -x "$APP/Contents/MacOS/CommandersOnline" ] || { echo "no $APP: macos/build.sh" >&2; exit 2; }
[ -f "$GAME/INIZH.big" ] || { echo "no Zero Hour in $GAME" >&2; exit 2; }
rm -rf "$OUT"; mkdir -p "$OUT/data" "$OUT/user"

# The stand-in of the direct way: its certificate, the hash the ticket names, its address.
DIRECT="${DIRECT:-lan}"
DIRECT_URL=""
REAL_DIRECT=0
case "$DIRECT" in
off) DIRECT_HOST="" ;;
lan) DIRECT_HOST="$(ipconfig getifaddr en0 2> /dev/null || true)" ;;
wss://*) DIRECT_HOST=""; DIRECT_URL="$DIRECT"; REAL_DIRECT=1 ;;
*) DIRECT_HOST="$DIRECT" ;;
esac
DIRECT_PIN="${DIRECT_PIN:-}"
DIRECT_ARGS=()
if [ -n "$DIRECT_HOST" ]; then
	openssl ecparam -name prime256v1 -genkey -noout -out "$OUT/direct-key.pem" 2> /dev/null
	openssl req -new -key "$OUT/direct-key.pem" -subj "/CN=Commanders Online lobby" -out "$OUT/direct.csr" 2> /dev/null
	openssl x509 -req -in "$OUT/direct.csr" -signkey "$OUT/direct-key.pem" -days 7305 -out "$OUT/direct-cert.pem" 2> /dev/null
	DIRECT_PIN="$(openssl x509 -in "$OUT/direct-cert.pem" -outform der | shasum -a 256 | cut -d' ' -f1)"
	# Another hash: its first digit turned.
	if [ "${WRONG_PIN:-0}" = 1 ]; then
		case "$DIRECT_PIN" in
		0*) DIRECT_PIN="1${DIRECT_PIN#?}" ;;
		*) DIRECT_PIN="0${DIRECT_PIN#?}" ;;
		esac
	fi
	DIRECT_PORT=$(python3 -I -c 'import socket, sys; s = socket.socket(); s.bind((sys.argv[1], 0)); print(s.getsockname()[1])' "$DIRECT_HOST")
	DIRECT_URL="wss://$DIRECT_HOST:$DIRECT_PORT"
	DIRECT_ARGS=("$DIRECT_PORT" "$OUT/direct-cert.pem" "$OUT/direct-key.pem" "$DIRECT_HOST")
fi
sed -e "s|@DIRECT_URL@|$DIRECT_URL|g" -e "s|@DIRECT_PIN@|$DIRECT_PIN|g" "$HERE/match-check/match.page.js" > "$OUT/match.page.js"

PORT=$(python3 -I -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
python3 -I "$HERE/match-check/tunnel-server.py" "$PORT" "$OUT/tunnel.log" ${DIRECT_ARGS[@]+"${DIRECT_ARGS[@]}"} > "$OUT/tunnel.out" 2>&1 &
SERVER=$!
trap 'kill "$SERVER" 2> /dev/null' EXIT
for i in 1 2 3 4 5 6 7 8 9 10; do grep -q listening "$OUT/tunnel.out" 2> /dev/null && break; sleep 0.2; done

ENGINES_BEFORE="$(pgrep -f "$APP/Contents/MacOS/CommandersEngine" | sort | tr '\n' ' ')"
COMMANDERS_SHELL_DATA="$OUT/data" nice -n 19 "$APP/Contents/MacOS/CommandersOnline" --hidden --url "$URL" --game "$GAME" \
	--user-data "$OUT/user" --engine-args "--window-hidden" --tunnel-origin "http://127.0.0.1:$PORT" \
	--test-script "$OUT/match.page.js" --no-update > "$OUT/shell.out" 2>&1 &
SHELL_PID=$!
for i in $(seq 1 "$WAIT"); do
	kill -0 "$SHELL_PID" 2> /dev/null || break
	sleep 1
done
LATE=0
if kill -0 "$SHELL_PID" 2> /dev/null; then
	LATE=1
	kill "$SHELL_PID"
fi
wait "$SHELL_PID"
CODE=$?
sleep 1
ENGINES_AFTER="$(pgrep -f "$APP/Contents/MacOS/CommandersEngine" | sort | tr '\n' ' ')"

FAILED=0
check() { # check <what> <0 when it holds>
	if [ "$2" = 0 ]; then echo "ok      $1"; else echo "FAILED  $1"; FAILED=1; fi
}
MATCH_LOG="$(ls "$OUT"/data/tickets/*.log 2> /dev/null | head -1)"
grep -q "PROBE ready: data" "$OUT/data/shell.log" 2> /dev/null; check "the page has the bridge and an engine that is ready" $?
grep -q "PROBE startMatch: {" "$OUT/data/shell.log" 2> /dev/null; check "the page's ticket starts a match" $?
if [ "$REAL_DIRECT" = 1 ]; then
	# The direct way of a lobby itself: no match of this check is its, so it does not open; how far it got.
	grep -h "direct way\|reaches its server" "$OUT/data/shell.log" 2> /dev/null | cut -c1-240
	! grep -q "did not open, the game goes through the lobby: A TLS error" "$OUT/data/shell.log" 2> /dev/null
	check "the system takes the lobby's own certificate on its direct way ($DIRECT_URL): no TLS error" $?
elif [ -n "$DIRECT_URL" ] && [ "${WRONG_PIN:-0}" = 1 ]; then
	grep -h "direct way\|reaches its server" "$OUT/data/shell.log" 2> /dev/null | cut -c1-200
	grep -q "did not open, the game goes through the lobby: the direct way showed another certificate than the lobby's" "$OUT/data/shell.log" 2> /dev/null
	check "a certificate of another hash than the ticket's ends the direct way" $?
	! grep -q "direct: request" "$OUT/tunnel.log" 2> /dev/null; check "no request, and so no token, went to the server of that certificate" $?
elif [ -n "$DIRECT_URL" ]; then
	grep -h "direct way\|reaches its server" "$OUT/data/shell.log" 2> /dev/null | cut -c1-200
	grep -q "the game reaches its server the direct way" "$OUT/data/shell.log" 2> /dev/null
	check "the direct way of the lobby opens, by the hash of its own certificate ($DIRECT_URL)" $?
	grep -Eq "direct: datagram 1 of the game: [0-9]+ bytes, 4753[0-9a-f]{2}01" "$OUT/tunnel.log" 2> /dev/null
	check "the game's datagrams go the direct way" $?
fi
grep -q "loading the map" "${MATCH_LOG:-/dev/null}" 2> /dev/null && grep -q "map loaded" "${MATCH_LOG:-/dev/null}" 2> /dev/null
check "the engine loads the map of the ticket" $?
grep -Eq "datagram 1 of the game: [0-9]+ bytes, 4753[0-9a-f]{2}01" "$OUT/tunnel.log" 2> /dev/null
check "the engine's hello reaches the other end of the tunnel" $?
grep -q "the server rejected the connection, reason 1" "${MATCH_LOG:-/dev/null}" 2> /dev/null
check "the answer of the other end reaches the engine" $?
grep -q "PROBE event matchended" "$OUT/data/shell.log" 2> /dev/null; check "the page hears of the match's end" $?
[ "$LATE" = 0 ] && [ "$CODE" = 0 ]; check "the app ends by itself when the page says so (exit $CODE)" $?
[ "$ENGINES_BEFORE" = "$ENGINES_AFTER" ]; check "no engine of the check is left" $?
if [ "$FAILED" != 0 ]; then
	echo "see $OUT/data/shell.log, $OUT/data/engine-out.log, ${MATCH_LOG:-no log of the match}, $OUT/tunnel.log" >&2
	exit 1
fi
echo "the match's way: all checks passed"
