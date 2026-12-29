#!/usr/bin/env bash
# The melee benchmark (bench-gfx-p17-v2) of the macOS app's engine, engine-only, as native/buildhost/test/bench-native.sh
# runs it for the Windows engine: the recording played by the engine at 1920x1080, which measures as on the page (3 s
# of warm-up, then the rest) and writes its result.
#   macos/tools/bench.sh <label> [Low|Medium|High|VeryHigh]
# Headless by default: no app, no window and no sound on this Mac; the frames end in the back buffer of the device,
# and SNAPSHOTS reads some back as PNG files. The run's folder is $GAME/runs/<label>-<detail>.
#   WINDOW=1            with the app's window (and its sound): for a person to look at, not for an automated check
#   WINDOW=hidden       with the app's window made and never shown, and no sound: the window's surface and its presents
#                       are exercised, nothing shows on the screen
#   VSYNC=0|1           with a window: the engine as fast as it can, as the app (0), or at the display's pace (1)
#   MODERN=0|1|parts    --modern of the engine: 0 draws as Direct3D 8 does, 1 has every part of the modern renderer (1)
#   RENDER_THREAD=0|1   COMMANDERS_RENDER_THREAD (1)
#   POOL=<threads>      COMMANDERS_POOL_THREADS: the threads of the pool beside the engine's
#   BENCH_SECONDS       the result after so many seconds of the recording (13); 0 for all of it
#   SNAPSHOTS=9,14      the frames at those seconds after the device started, as snapshot-<seconds>.png in the run's folder
#   RESOLUTION=WxH      the size of the game's picture (1920x1080)
#   GAME                the folder of the game on this Mac (~/Games/zh-mac: zh, patch, bench)
#   APP                 the app, whose engine runs (build/macos/CommandersOnline.app of this worktree)
set -uo pipefail
[ $# -ge 1 ] || { sed -n 2,20p "$0" >&2; exit 2; }
HERE="$(cd "$(dirname "$0")" && pwd -P)"
LABEL="$1"
DETAIL="${2:-VeryHigh}"
GAME="${GAME:-$HOME/Games/zh-mac}"
APP="${APP:-$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")/build/macos/CommandersOnline.app}"
ENGINE="$APP/Contents/MacOS/CommandersEngine"
RESOLUTION="${RESOLUTION:-1920x1080}"
BIN="${BENCH_BIN:-$GAME/bench/bench-gfx-p17-v2.bin}"
[ -x "$ENGINE" ] || { echo "no $ENGINE: macos/build.sh" >&2; exit 2; }
[ -f "$BIN" ] || { echo "no recording $BIN" >&2; exit 2; }
OUT="$GAME/runs/$LABEL-$DETAIL"
rm -rf "$OUT"
mkdir -p "$OUT/data"
printf 'Resolution = %s\nStaticGameLOD = %s\nIdealStaticGameLOD = %s\n' "${RESOLUTION/x/ }" "$DETAIL" "$DETAIL" > "$OUT/data/Options.ini"
cp "$OUT/data/Options.ini" "$OUT/data/Options_Instance02.ini"
SECONDS_OF_RUN="${BENCH_SECONDS:-13}"
{ echo "benchmarkResult=$OUT/result.json"; [ "$SECONDS_OF_RUN" != 0 ] && echo "benchmarkSeconds=$SECONDS_OF_RUN"; cat "$BIN"; } > "$OUT/bench.cfg"

ARGS=(--zh "$GAME/zh" --log "$OUT/engine.out" --snapshots "$OUT" --modern "${MODERN:-1}"
	--env "COMMANDERS_RENDER_THREAD=${RENDER_THREAD:-1}")
case "${WINDOW:-0}" in
1) ARGS+=(--env "COMMANDERS_GPU_VSYNC=${VSYNC:-0}") ;;
hidden) ARGS+=(--window-hidden --window "$RESOLUTION" --env "COMMANDERS_GPU_VSYNC=${VSYNC:-0}") ;;
*) ARGS+=(--headless) ;;
esac
[ -n "${POOL:-}" ] && ARGS+=(--pool "$POOL")
[ -n "${SNAPSHOTS:-}" ] && ARGS+=(--env "COMMANDERS_SNAPSHOT_SECONDS=$SNAPSHOTS")
ARGS+=(-mod "$GAME/patch" -userDataDir "$OUT/data" -authoritativeClient "$OUT/bench.cfg" -win
	-xres "${RESOLUTION%x*}" -yres "${RESOLUTION#*x}" -quickstart)
START=$(date +%s)
"$ENGINE" "${ARGS[@]}" < /dev/null > /dev/null 2>&1 &
PID=$!
trap 'kill "$PID" 2>/dev/null; exit 130' INT TERM
# The result, or the engine's end without one, whichever first.
for i in $(seq 1 600); do
	[ -s "$OUT/result.json" ] && break
	if ! kill -0 "$PID" 2>/dev/null; then
		echo "the engine ended without a result after $i s: $(head -1 "$OUT/data/ReleaseCrashInfo.txt" 2>/dev/null)" >&2
		break
	fi
	sleep 1
done
# A snapshot asked for after the result still gets its time.
if [ -n "${SNAPSHOTS:-}" ]; then
	for i in $(seq 1 20); do
		[ "$(ls "$OUT"/snapshot-*.png 2>/dev/null | wc -l)" -ge "$(echo "$SNAPSHOTS" | tr ',' '\n' | wc -l)" ] && break
		kill -0 "$PID" 2>/dev/null || break
		sleep 1
	done
fi
sleep 1
# The engine of a benchmark does not quit by itself: this run's own engine is ended, and nothing else.
kill "$PID" 2>/dev/null
wait "$PID" 2>/dev/null
echo "$LABEL $DETAIL: $(( $(date +%s) - START )) s"
cp "$(ls -t "$OUT"/data/Logs/*.log 2>/dev/null | head -1)" "$OUT/engine-game.log" 2>/dev/null
head -c 700 "$OUT/result.json" 2>/dev/null; echo
grep -E "MacDevice|WebD3D8|Render thread|Frames:|CRASH|error" "$OUT/engine.out" 2>/dev/null | head -30 | cut -c1-240
ls "$OUT"/snapshot-*.png 2>/dev/null
[ -s "$OUT/result.json" ]
