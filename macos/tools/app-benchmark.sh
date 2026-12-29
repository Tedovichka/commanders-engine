#!/usr/bin/env bash
# Makes an app of the engine alone that plays the melee benchmark (bench-gfx-p17-v2) in a window when it is opened from
# the Finder: the whole recording, with sound, at the game's 1920x1080 in a window that fits the screen. It is
# build/macos/CommandersBenchmark.app, beside the app with the lobby, of the same engine: the engine and Dawn's library
# of that app, with the arguments of the run (Contents/Resources/arguments.txt). macos/tools/bench.sh is the headless
# run of the same benchmark, for numbers.
#   macos/tools/app-benchmark.sh [Low|Medium|High|VeryHigh]     then open build/macos/CommandersBenchmark.app
# The run's folder is $GAME/runs/app-<detail>: result.json when the recording ends (the app closes then), engine.out.
#   GAME   the folder of the game on this Mac (~/Games/zh-mac: zh, patch, bench)
#   APP    the app with the lobby (build/macos/CommandersOnline.app of this worktree), whose engine it takes
#   VSYNC=1  the engine draws the display's frames and no more (COMMANDERS_GPU_VSYNC=1); by default as fast as it can
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")"
DETAIL="${1:-VeryHigh}"
GAME="${GAME:-$HOME/Games/zh-mac}"
APP="${APP:-$TREE/build/macos/CommandersOnline.app}"
[ -x "$APP/Contents/MacOS/CommandersEngine" ] || { echo "no engine in $APP: macos/build.sh" >&2; exit 2; }
BIN="${BENCH_BIN:-$GAME/bench/bench-gfx-p17-v2.bin}"
[ -f "$BIN" ] || { echo "no recording $BIN" >&2; exit 2; }
BENCH="$(dirname "$APP")/CommandersBenchmark.app"
rm -rf "$BENCH"
mkdir -p "$BENCH/Contents/MacOS" "$BENCH/Contents/Frameworks" "$BENCH/Contents/Resources"
cp "$APP/Contents/MacOS/CommandersEngine" "$BENCH/Contents/MacOS/"
cp "$APP/Contents/Frameworks/libwebgpu_dawn.dylib" "$BENCH/Contents/Frameworks/"
sed -e "s/@VERSION@/0.2-test/" -e "s/@BUILD@/1/" -e "s/@EXECUTABLE@/CommandersEngine/" -e "s/@IDENTIFIER@/net.commandersonline.app.test.benchmark/" \
	-e "s/@NAME@/Commanders Benchmark/" "$TREE/macos/app/Info.plist" > "$BENCH/Contents/Info.plist"
OUT="$GAME/runs/app-$DETAIL"
rm -rf "$OUT"
mkdir -p "$OUT/data"
printf 'Resolution = 1920 1080\nStaticGameLOD = %s\nIdealStaticGameLOD = %s\n' "$DETAIL" "$DETAIL" > "$OUT/data/Options.ini"
cp "$OUT/data/Options.ini" "$OUT/data/Options_Instance02.ini"
{ echo "benchmarkResult=$OUT/result.json"; cat "$BIN"; } > "$OUT/bench.cfg"
{
	printf '%s\n' "# The arguments of the app opened from the Finder, one a line (macos/tools/app-benchmark.sh)."
	printf '%s\n' --zh "$GAME/zh" --log "$OUT/engine.out" --window 1920x1080 --modern 1
	[ "${VSYNC:-0}" = 1 ] && printf '%s\n' --env COMMANDERS_GPU_VSYNC=1
	printf '%s\n' -mod "$GAME/patch" -userDataDir "$OUT/data" -authoritativeClient "$OUT/bench.cfg" -win -xres 1920 -yres 1080 -quickstart
} > "$BENCH/Contents/Resources/arguments.txt"
codesign --force --sign - "$BENCH/Contents/Frameworks/libwebgpu_dawn.dylib" 2> /dev/null
codesign --force --sign - "$BENCH" 2> /dev/null
echo "$BENCH"
