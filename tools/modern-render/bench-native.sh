#!/usr/bin/env bash
# The melee benchmark (bench-gfx-p17-v2) of the Windows engine that tools/modern-render/build.sh built (windows), on
# the Linux test machine under Proton, by the tree's own native/buildhost/test/bench-native.sh: a headless gamescope at
# 1920x1080, on the cores reserved for measurements. The engine draws as a player's does under Proton: through its own device on WebGPU, whose library
# build/kit-native/engine has beside it, with all of the modern renderer.
#   tools/modern-render/bench-native.sh <label> [Low|Medium|High|VeryHigh]
# label: letters and digits; the run's folder is <test work folder>/native-client/bench/modern-<label>-<detail>.
#   MODERN=0|1|parts    COMMANDERS_MODERN of the engine (1)
#   DEVICE=d3d8|webgpu  COMMANDERS_DEVICE of the engine: d3d8 for d3d8.dll through DXVK, which has no instanced draws
#                       (of the modern renderer only the pass over the visible objects serves it); webgpu for the
#                       engine's device whatever the default is. Without it the engine's own choice
#   NO_LIBRARY=1        the engine without libwebgpu_dawn.dll beside it: what it does when the library is missing
#   LOSE_AFTER=20       COMMANDERS_DEVICE_LOSE_AFTER: the device is lost on purpose so many seconds after its start
#   LOST_BEFORE=1       device-lost.txt beside the engine, as a run that lost its device leaves it
#   STARTED_BEFORE=1    device-starting.txt beside the engine, as a start of the device that never ended leaves it
#   FAIL=<step>         COMMANDERS_DEVICE_FAIL: the device's start fails at that step (library, instance, adapter,
#                       software, device, proof, surface, texture), or the engine ends in the middle of it (crash),
#                       or stops there (hang: the engine ends itself after START_SECONDS, 30 by itself)
#   SNAPSHOTS=20,24     the engine's device: the frames at those seconds after the device started, as
#                       snapshot-<seconds>.bmp in the run's folder (COMMANDERS_SNAPSHOT_SECONDS)
#   GPU_BACKEND         COMMANDERS_GPU_BACKEND: vulkan, d3d12, d3d11
#   CORES=16-19         the cores of the run (the measurement cores by default), as tools/modern-render/bench.sh has
#                       it: for while a virtual machine of the test machine is busy on some of them
#   POOL=<threads>      COMMANDERS_POOL_THREADS: the threads of the pool beside the engine's (3 at most by itself)
#   RENDER_THREAD=0|1   COMMANDERS_RENDER_THREAD (1, as the Linux app sets it)
#   BENCH_SECONDS       the result after so many seconds of the recording (13)
#   BENCH_PATCH         the Community Patch folder of a kit, for the data of the recording (the newest test kit's)
# One GPU workload at a time on the test machine: the run holds <test work folder>/gpu.lock; the tree's script takes the
# lock of the measurements and the prefix's, and does not start while someone plays a game there.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 1 ] || { sed -n 2,14p "$0" >&2; exit 2; }
LABEL="$1"
DETAIL="${2:-VeryHigh}"
VARS="LABEL=$(printf %q "$LABEL") DETAIL=$(printf %q "$DETAIL") MODERN=$(printf %q "${MODERN:-1}")"
VARS+=" RENDER_THREAD=$(printf %q "${RENDER_THREAD:-1}") BENCH_SECONDS=$(printf %q "${BENCH_SECONDS:-13}")"
for k in POOL BENCH_PATCH DEVICE NO_LIBRARY LOSE_AFTER LOST_BEFORE STARTED_BEFORE FAIL START_SECONDS SNAPSHOTS GPU_BACKEND CORES; do
	[ -n "${!k:-}" ] && VARS+=" $k=$(printf %q "${!k}")"
done
"${SSH[@]}" "$VARS bash -s" <<'REMOTE'
set -uo pipefail
TREE="$HOME/buildroot/modern/tree"
EXE="$TREE/build/kit-native/engine/CommandersEngine.exe"
[ -f "$EXE" ] || { echo "no $EXE: tools/modern-render/build.sh WORKTREE windows" >&2; exit 2; }
if [ -z "${BENCH_PATCH:-}" ]; then
	BENCH_PATCH="$(ls -dt "$HOME"/commanders-host/test-kits/*/game/patch 2>/dev/null | head -1)"
fi
[ -d "${BENCH_PATCH:-}" ] || { echo "no Community Patch folder of a kit (BENCH_PATCH)" >&2; exit 2; }
echo "the data of $BENCH_PATCH"
ENVS=(COMMANDERS_MODERN="$MODERN" COMMANDERS_RENDER_THREAD="$RENDER_THREAD" BENCH_SECONDS="$BENCH_SECONDS" BENCH_PATCH="$BENCH_PATCH")
[ -n "${POOL:-}" ] && ENVS+=(COMMANDERS_POOL_THREADS="$POOL")
[ -n "${CORES:-}" ] && ENVS+=(BENCH_CPUS="$CORES")
# What the virtual machines of the test machine take of its CPU now: a busy one on the cores of the run spoils it.
vms() { top -b -n 2 -d 1 -o %CPU | awk '/^top/ {n++} n==2 && /qemu/ {printf "%s%s%%", (seen++ ? ", " : ""), $9} END {if (!seen) printf "none runs"}'; }
echo "the virtual machines' CPU before the run: $(vms)"
# d3d8.dll is DXVK's, as Proton gives it to a player's game: what draws when the engine's device does not.
ENVS+=(BENCH_DXVK=1)
[ -n "${DEVICE:-}" ] && ENVS+=(COMMANDERS_DEVICE="$DEVICE")
[ -n "${SNAPSHOTS:-}" ] && ENVS+=(COMMANDERS_SNAPSHOT_SECONDS="$SNAPSHOTS")
[ -n "${GPU_BACKEND:-}" ] && ENVS+=(COMMANDERS_GPU_BACKEND="$GPU_BACKEND")
[ -n "${LOSE_AFTER:-}" ] && ENVS+=(COMMANDERS_DEVICE_LOSE_AFTER="$LOSE_AFTER")
[ -n "${FAIL:-}" ] && ENVS+=(COMMANDERS_DEVICE_FAIL="$FAIL")
[ -n "${START_SECONDS:-}" ] && ENVS+=(COMMANDERS_DEVICE_START_SECONDS="$START_SECONDS")
BESIDE=""
if [ "${LOST_BEFORE:-0}" = 1 ]; then
	echo "a test of tools/modern-render/bench-native.sh: the device was lost in a run before" > "$TREE/build/kit-native/device-lost.txt"
	BESIDE+=" $TREE/build/kit-native/device-lost.txt"
fi
if [ "${STARTED_BEFORE:-0}" = 1 ]; then
	echo "a test of tools/modern-render/bench-native.sh: a start of the device before did not end" > "$TREE/build/kit-native/device-starting.txt"
	BESIDE+=" $TREE/build/kit-native/device-starting.txt"
fi
[ -n "$BESIDE" ] && ENVS+=(BENCH_BESIDE="${BESIDE# }")
# The engine without its library: a copy of the exe alone, in a folder of its own.
if [ "${NO_LIBRARY:-0}" = 1 ]; then
	mkdir -p "$TREE/build/kit-native/engine-alone"
	cp -f "$EXE" "$TREE/build/kit-native/engine-alone/CommandersEngine.exe"
	EXE="$TREE/build/kit-native/engine-alone/CommandersEngine.exe"
fi
# One GPU workload of ours at a time. What the run starts does not inherit the lock.
exec 7> "$HOME/commanders-host/gpu.lock"
flock -x -w 3600 7 || { echo "the GPU lock was held for an hour" >&2; exit 4; }
OUT="$HOME/commanders-host/native-client/bench/modern-$LABEL-$DETAIL"
# An engine that lost its device ends as a release crash, whose box nobody answers here (no shell took the crash):
# the tree's script would wait its five minutes for a result. Once the engine has left its file of the loss, the
# run gets a result that says so, and the script ends the engine.
if [ -n "${LOSE_AFTER:-}" ]; then
	(
		for i in $(seq 1 180); do [ -f "$OUT/device-lost.txt" ] && break; sleep 1; done
		sleep 5
		[ -s "$OUT/result.json" ] || echo '{"benchmark": "none: the device was lost on purpose"}' > "$OUT/result.json"
	) 7>&- &
fi
status=0
env "${ENVS[@]}" bash "$TREE/native/buildhost/test/bench-native.sh" "$EXE" "modern-$LABEL" "$DETAIL" \
	"$HOME/commanders-host/bench/bench-gfx-p17-v2.bin" 7>&- < /dev/null || status=$?
echo "the virtual machines' CPU after the run: $(vms)"
grep -E "Render thread|pass over|pool|Direct3D 8 from|own device|Address space|Release crash" "$OUT/engine-game.log" 2>/dev/null | tail -8 | cut -c1-240
for left in "$OUT"/device-lost.txt "$OUT"/device-starting.txt; do
	[ -f "$left" ] && { echo "left beside the engine: $(basename "$left")"; head -3 "$left" | cut -c1-200; }
done
grep -E "NativeDevice|WebD3D8" "$OUT/engine.out" 2>/dev/null | head -30 | cut -c1-240
ls "$OUT"/snapshot-*.bmp 2>/dev/null
journalctl -k --since "-20 min" 2>/dev/null | grep -i xid || echo "no Xid in the kernel log of the last 20 minutes"
exit $status
REMOTE
