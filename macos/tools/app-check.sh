#!/usr/bin/env bash
# The macOS app as its player uses it, with a lobby for tests and nothing on the screen (the shell's --hidden, the engine's
# --window-hidden): an account of that lobby, a match against a computer player, Save and exit, RESUME, a replay with a
# jump in it, C&C Generals (app-check/app.page.js names the steps). It makes accounts and matches: never on the lobby of
# the players.
#   macos/tools/app-check.sh [staging | <the address of a lobby>] [steps...]     (all of them, in their order)
#   REPLAY  the match of the replay to watch, by its id at /api/replays (the longest one that can be watched)
#   BAR     where the line of the playback bar is clicked, in thousandths of the picture ("628 668", where it is over the control bar)
#   GAME    the folder of Zero Hour on this Mac, with Generals in its ZH_Generals (~/Games/zh-mac/zh)
#   APP     the app, with the hooks of the checks (build/macos/CommandersOnline.app of this worktree, macos/build.sh)
#   SNAPSHOTS  the seconds of the engine whose frames it keeps, 40,60,...
#   WAIT    the seconds it gets (1500)
# Its files go into build/macos-app-check of this worktree: shell.log, engine-out.log, the frames.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")"
[ -d "$TREE/macos" ] || TREE="$(cd "$HERE/../.." && pwd -P)"
WHERE="${1:-staging}"
shift 2> /dev/null || true
STEPS="${*:-account match save resume surrender replay generals}"
GAME="${GAME:-$HOME/Games/zh-mac/zh}"
APP="${APP:-$TREE/build/macos/CommandersOnline.app}"
OUT="${OUT:-$TREE/build/macos-app-check}"
case "$WHERE" in
staging) URL=https://staging.commanders-online.net/app/ ;;
prod | *play.commanders-online.net*) echo "not on the lobby of the players" >&2; exit 2 ;;
*) URL="$WHERE" ;;
esac
[ -x "$APP/Contents/MacOS/CommandersOnline" ] || { echo "no $APP: macos/build.sh" >&2; exit 2; }
[ -f "$GAME/INIZH.big" ] || { echo "no Zero Hour in $GAME" >&2; exit 2; }
mkdir -p "$OUT"
rm -rf "$OUT/data/shell.log" "$OUT/data/engine-out.log" "$OUT/user"
mkdir -p "$OUT/data" "$OUT/user"
if [ -z "${REPLAY:-}" ]; then
	REPLAY="$(curl -fsS "${URL%/app/}/api/replays?sort=new" | python3 -I -c 'import json, sys
r = [r for r in json.load(sys.stdin)["replays"] if r["canWatch"]]
print(max(r, key=lambda r: r["seconds"])["matchId"] if r else "")')"
fi
sed -e "s|@STEPS@|$STEPS|" -e "s|@REPLAY@|$REPLAY|" -e "s|@BAR@|${BAR:-628 668}|" "$HERE/app-check/app.page.js" > "$OUT/app.page.js"
: > "$OUT/orders"
[ -n "${SNAPSHOTS:-}" ] && export COMMANDERS_SNAPSHOT_SECONDS="$SNAPSHOTS"
COMMANDERS_TEST_ORDERS="$OUT/orders" COMMANDERS_SHELL_DATA="$OUT/data" nice -n 19 "$APP/Contents/MacOS/CommandersOnline" --hidden --url "$URL" --game "$GAME" \
	--user-data "$OUT/user" --engine-args "--window-hidden --snapshots $OUT" --test-script "$OUT/app.page.js" --no-update > "$OUT/shell.out" 2>&1 &
PID=$!
GIVEN=0
LATE=0
END=$((SECONDS + ${WAIT:-1500}))
while kill -0 "$PID" 2> /dev/null; do
	# What the page asks of the game's window: each order once.
	ORDERS="$(grep -h "page: PROBE order " "$OUT/data/shell.log" 2> /dev/null | sed 's/^.*PROBE order //')"
	COUNT="$(printf '%s' "$ORDERS" | grep -c '' || true)"
	if [ "$COUNT" -gt "$GIVEN" ]; then
		printf '%s\n' "$ORDERS" | tail -n +$((GIVEN + 1)) >> "$OUT/orders"
		GIVEN="$COUNT"
	fi
	if [ "$SECONDS" -ge "$END" ]; then LATE=1; kill "$PID"; break; fi
	sleep 0.3
done
wait "$PID" 2> /dev/null
FAILED=0
for step in $STEPS; do
	if grep -q "PROBE step $step done" "$OUT/data/shell.log" 2> /dev/null; then echo "ok      $step"; else echo "FAILED  $step"; FAILED=1; fi
done
grep -h "PROBE step .* FAILED" "$OUT/data/shell.log" 2> /dev/null | cut -c1-600
[ "$LATE" = 0 ] || { echo "FAILED  the app did not end by itself"; FAILED=1; }
[ "$FAILED" = 0 ] || { echo "see $OUT/data/shell.log and $OUT/data/engine-out.log" >&2; exit 1; }
echo "the app with the lobby: all checks passed"
