#!/usr/bin/env bash
# bench-gfx of the native engine: the recording of the browser benchmark (bench-gfx-p15.bin, its camera at 300%) played by
# the native Windows engine under Proton, in a headless gamescope at 1920x1080 without vsync (as the client-trace runs),
# on the cores reserved for measurements (BENCH_CPUS names others, as performance cores like a player's), a null sink. The engine measures as on the page (3 s of warm-up, then the rest) and writes its result.
#   bench-native.sh <engine exe> <name of the run> <Low|Medium|High|VeryHigh> [recording]
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
. "$HERE/wine-env.sh"
EXE="$1"; NAME="$2"; LOD="$3"; BIN="${4:-$HOME/commanders-host/bench/bench-gfx-p15.bin}"
ZH="$(readlink -f "$HOME/commanders-host/zh")"
# BENCH_PATCH: the Community Patch of a kit (its game/patch), for the data of a newer recording.
PATCH="${BENCH_PATCH:-$HOME/commanders-host/relcheck/kit/game/patch}"
# BENCH_WRAP: a command before Wine's under gamescope, as perf record … --: gamescope gives its child CAP_SYS_NICE, and
# a perf without it may not attach to the engine, only start it.
WRAP=()
[ -n "${BENCH_WRAP:-}" ] && read -ra WRAP <<< "$BENCH_WRAP"
if pgrep -f "[C]ommandersOnlineGame.exe|[S]teamLaunch AppId|[s]team_app_[0-9]" > /dev/null; then echo "a game runs: someone plays, not now" >&2; exit 3; fi
# The player's own app is a load of the GPU while it plays a match or its benchmark, not idling in the lobby, which
# does not stop the run: its engine runs outside the tests' folders, and the last start or end its shell.log
# tells is a start. Never two loads of the GPU at once.
OWN_APP=""
if pgrep -af "[C]ommandersEngine.exe" | grep -qv "commanders-host"; then
	OWN_APP=$(grep -E "the match .* starts with|the match ended:|the benchmark starts with|the benchmark is over|the benchmark stops|the engine is up" \
		"$HOME/.local/share/CommandersOnline/shell.log" 2>/dev/null | tail -1 | grep " starts with " | cut -c1-120)
fi
if [ -n "$OWN_APP" ]; then echo "not now: the player's app plays ($OWN_APP)"; exit 3; fi
OUT="$T/bench/$NAME-$LOD"; rm -rf "$OUT"; mkdir -p "$OUT/data"
cp "$EXE" "$OUT/CommandersEngine.exe"
# The library of WebGPU of the engine's own device (libwebgpu_dawn.dll, docs/modern-render/PLAN.md) comes with the
# engine when its folder has it, as a kit's site/engine/<commit>/windows and a build's build/kit-native/engine have:
# under Proton the engine then draws through its own device, as a player's does, and through d3d8.dll without the
# library. COMMANDERS_DEVICE=d3d8 or webgpu in the environment of this script names the device.
# BENCH_BESIDE: more files that go beside the engine, as source=name pairs or plain paths, separated by spaces.
[ -f "$(dirname "$EXE")/libwebgpu_dawn.dll" ] && cp "$(dirname "$EXE")/libwebgpu_dawn.dll" "$OUT/"
for beside in ${BENCH_BESIDE:-}; do
	cp "${beside%%=*}" "$OUT/$(basename "${beside##*=}")"
done
# BENCH_DXVK=1: d3d8 through DXVK, its d3d8.dll and d3d9.dll of Proton beside the engine, as PROTON_DXVK_D3D8=1 gives a
# game of Steam. Without it Wine's builtin d3d8 draws through wined3d and OpenGL: on 10 Nov 2026 a profile of this
# benchmark spent 46% of the engine's cycles in wined3d.dll and 24% more in OpenGL and NVIDIA's GL driver.
# The engine takes d3d8.dll of the system's folder only (Load_D3D8_Library leaves out one beside it, made for GenTool):
# DXVK goes into a copy of the prefix, pfx-dxvk, as Proton puts it into a game's prefix.
DLLS=()
if [ "${BENCH_DXVK:-0}" = 1 ]; then
	DXPFX="$T/pfx-dxvk"
	[ -d "$DXPFX" ] || cp -a --reflink=auto "$WINEPREFIX" "$DXPFX"
	cp -f "$(dirname "$WINE")/../lib/wine/dxvk/i386-windows/"{d3d8,d3d9}.dll "$DXPFX/drive_c/windows/syswow64/"
	export WINEPREFIX="$DXPFX"
	DLLS=("WINEDLLOVERRIDES=d3d8,d3d9=n,b")
fi
printf 'Resolution = 1920 1080\nStaticGameLOD = %s\nIdealStaticGameLOD = %s\n' "$LOD" "$LOD" > "$OUT/data/Options.ini"
cp "$OUT/data/Options.ini" "$OUT/data/Options_Instance02.ini"
{ echo "benchmarkResult=$(win "$OUT/result.json")"; [ -n "${BENCH_SECONDS:-}" ] && echo "benchmarkSeconds=$BENCH_SECONDS"; cat "$BIN"; } > "$OUT/bench.cfg"
SINK_MODULE=$(pactl load-module module-null-sink sink_name=commanders_nativebench sink_properties=device.description=CommandersNativeBench)
START=$(date +%s)
# The lock of bench-server, held for the run: no bench-server starts meanwhile (TESTING.md).
exec 9> ~/commanders-host/bench/server/.lock
# In the queue of the lock, as the others: the run starts when the one before it ends.
flock -w 3600 9 || { echo "no turn at the lock within an hour" >&2; exit 3; }
taskset -c "${BENCH_CPUS:-16-21}" gamescope --backend headless -W 1920 -H 1080 -w 1920 -h 1080 -r 1000 -- "${WRAP[@]}" env PULSE_SINK=commanders_nativebench DXVK_FRAME_RATE=0 \
	"DXVK_CONFIG=d3d9.presentInterval = 0" "${DLLS[@]}" "$WINE" "$OUT/CommandersEngine.exe" -setCwd "$(win "$ZH")" -mod "$(win "$PATCH")" \
	-userDataDir "$(win "$OUT/data")" -authoritativeClient "$(win "$OUT/bench.cfg")" -win -xres 1920 -yres 1080 -quickstart > "$OUT/engine.out" 2>&1 8>&- 9>&- &
GS=$!
# The end of a run: the programs of Wine end, then gamescope ends by itself once its child is gone. gamescope is never
# signalled: killed while it composites, it once left the GPU wanting a reset (NVIDIA Xid 51 BAD_TSG).
end_gamescope() {
	local gs="$1" waited
	for waited in $(seq 1 30); do kill -0 "$gs" 2>/dev/null || return 0; sleep 1; done
	"$WINESERVER" -k 2>/dev/null
	for waited in $(seq 1 20); do kill -0 "$gs" 2>/dev/null || return 0; sleep 1; done
	# A service of Proton (winedevice.exe) may outlive wineserver -k: the programs under gamescope's reaper end by their PIDs,
	# gamescope and its reaper never.
	local reaper child
	for reaper in $(ps -o pid= --ppid "$gs"); do
		for child in $(ps -o pid= --ppid "$reaper"); do kill -9 "$child" 2>/dev/null && echo "ended $child under gamescope $gs"; done
	done
	for waited in $(seq 1 60); do kill -0 "$gs" 2>/dev/null || return 0; sleep 1; done
	echo "gamescope $gs did not end by itself: left as it is, for a person to look at" >&2
}
stop() { "$WINESERVER" -k 2>/dev/null; end_gamescope "$GS"; pactl unload-module "$SINK_MODULE" 2>/dev/null; }
trap 'stop; exit 130' INT TERM
# The result, or the engine's end without one (a release crash, which its ReleaseCrashInfo.txt names), whichever first.
for i in $(seq 1 300); do
	[ -s "$OUT/result.json" ] && break
	if ! kill -0 "$GS" 2> /dev/null; then
		echo "the engine ended without a result after $i s: $(head -1 "$OUT/data/ReleaseCrashInfo.txt" 2> /dev/null)" >&2
		break
	fi
	sleep 1
done
sleep 2
# The engine of a benchmark does not quit by itself: Wine ends it, and gamescope ends after it.
"$WINESERVER" -k 2>/dev/null
end_gamescope "$GS"
pactl unload-module "$SINK_MODULE" 2>/dev/null
exec 9>&-
echo "$NAME $LOD: $(( $(date +%s) - START )) s"
cp "$(ls -t "$OUT"/data/Logs/*.log 2>/dev/null | head -1)" "$OUT/engine-game.log" 2>/dev/null
cat "$OUT/result.json" 2>/dev/null | head -c 600; echo
grep -E "benchmark|Frames|frames a second|Adapter|Device|Direct3D 8 from|own device" "$OUT/engine-game.log" 2>/dev/null | tail -12 | cut -c1-240
