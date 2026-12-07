#!/usr/bin/env bash
# The melee benchmark (bench-gfx-p17-v2) of the page that tools/modern-render/build.sh built, on the Linux test machine, with the
# modern renderer or, from the same page, without it (MODERN=0): the two sides of the measurement of a step.
#   tools/modern-render/bench.sh <label> [setup...]
# label: letters and digits, the folder of the results; setups as bench-gfx.mjs has them (webgl-veryhigh by default):
# webgl-high webgl-veryhigh webgpu-high webgpu-veryhigh, also -low and -medium.
#   MODERN=0|1|parts    the page's ?modern= (1): 0 the classic path, else the sum of the parts that are on
#   POOL=0..3           the page's ?pool=: the threads of the engine's pool beside its own
#   BENCH_SECONDS       the result after so many seconds of the recording (13)
#   SHOTS=5,12          the frames at those seconds, <setup>-<s>s.png
#   PAGE                another page dir on the test machine (the tree's build/web/page)
#   CORES=16-19         the cores of the run (the measurement cores by default). A virtual machine that shares some of
#                       them makes a run measure 10-12% low while it is busy. Then compare two builds side by side on
#                       the cores it leaves free; numbers of fewer cores are not those of all of them
#   RENDER_THREAD TIMELINE PROFILE LOG_GREP WIDTH HEIGHT ISOLATION   as bench-gfx.mjs takes them (ISOLATION=0: the
#                       page without COOP and COEP, the engine without threads)
# Results on the test machine: <test work folder>/modern/results/<label>/<setup>.json. The runner is a copy of the shared one
# (<test work folder>/bench/runner) that also passes ?modern= and mutes the browser.
# One GPU workload at a time on the test machine: the run holds <test work folder>/gpu.lock, and the lock of the
# measurements (bench/server/.lock) for the measurement cores.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 1 ] || { sed -n 2,13p "$0" >&2; exit 2; }
LABEL="$1"
shift
SETUPS="${*:-webgl-veryhigh}"
VARS="MODERN=$(printf %q "${MODERN:-1}") BENCH_SECONDS=$(printf %q "${BENCH_SECONDS:-13}")"
for k in SHOTS PAGE RENDER_THREAD TIMELINE PROFILE LOG_GREP WIDTH HEIGHT POOL CORES ISOLATION; do
	[ -n "${!k:-}" ] && VARS+=" $k=$(printf %q "${!k}")"
done
"${SSH[@]}" "$VARS LABEL=$(printf %q "$LABEL") SETUPS=$(printf %q "$SETUPS") bash -s" <<'REMOTE'
set -euo pipefail
R="$HOME/commanders-host/modern"
SHARED="$HOME/commanders-host/bench/runner"
PAGE="${PAGE:-$HOME/buildroot/modern/tree/build/web/page}"
mkdir -p "$R/runner" "$R/results"
# The runner: the shared one, with the page's ?modern= and a muted browser.
python3 - "$SHARED/bench-gfx.mjs" "$R/runner/bench-gfx.mjs" <<'EOF'
import sys
text = open(sys.argv[1]).read()
goto = "    await page.goto(`${BASE}/engine/${commit}/index.html?${query}`);"
assert text.count(goto) == 1, "the shared runner changed: its page.goto line"
text = text.replace(goto, "    if (process.env.MODERN)\n      query.set('modern', process.env.MODERN);\n"
    "    if (process.env.POOL)\n      query.set('pool', process.env.POOL);\n" + goto)
if "--mute-audio" not in text:
    flag = "'--autoplay-policy=no-user-gesture-required'"
    assert text.count(flag) == 1, "the shared runner changed: its launch flags"
    text = text.replace(flag, flag + ", '--mute-audio'")
open(sys.argv[2] + ".new", "w").write(text)
EOF
mv "$R/runner/bench-gfx.mjs.new" "$R/runner/bench-gfx.mjs"
[ -e "$R/runner/node_modules" ] || ln -s "$HOME/commanders-host/web/engine-work/node_modules" "$R/runner/node_modules"
CORES="${CORES:-16-21}"
# What the virtual machines of the test machine take of its CPU now (one may share the run's cores): a busy one spoils the run.
vms() { top -b -n 2 -d 1 -o %CPU | awk '/^top/ {n++} n==2 && /qemu/ {printf "%s%s%%", (seen++ ? ", " : ""), $9} END {if (!seen) printf "none runs"}'; }
echo "the virtual machines' CPU before the run: $(vms)"
ENVS=(CPUS="$CORES" BENCH=bench-gfx-p17-v2 OUT_DIR="$R/results" MODERN="$MODERN" BENCH_SECONDS="$BENCH_SECONDS")
for k in SHOTS RENDER_THREAD TIMELINE PROFILE LOG_GREP WIDTH HEIGHT POOL ISOLATION; do
	[ -n "${!k:-}" ] && ENVS+=("$k=${!k}")
done
# One GPU workload of ours at a time, then the cores of the measurements. Nothing waits while it holds them.
exec 8> "$HOME/commanders-host/gpu.lock"
flock -x -w 3600 8 || { echo "the GPU lock was held for an hour" >&2; exit 4; }
exec 9> "$HOME/commanders-host/bench/server/.lock"
flock -w 1800 9 || { echo "the lock of the measurements was held for 30 minutes" >&2; exit 4; }
status=0
cd "$R/runner"
# The browser and its children do not inherit the locks.
# A run with PROFILE writes its profile and then does not end by itself (the trace of the browser): it gets 5 minutes.
LIMIT=()
[ -n "${PROFILE:-}" ] && LIMIT=(timeout -k 10 300)
distrobox enter commanders-web -- env "${ENVS[@]}" nice -n 10 taskset -c "$CORES" "${LIMIT[@]}" node bench-gfx.mjs "$PAGE" "$LABEL" $SETUPS 8>&- 9>&- < /dev/null || status=$?
echo "the virtual machines' CPU after the run: $(vms)"
for setup in $SETUPS; do
	f="$R/results/$LABEL/$setup.json"
	if [ -f "$f" ]; then
		python3 - "$f" <<'EOF'
import json, sys
r = json.load(open(sys.argv[1]))
keys = ['setup', 'fps', 'low1', 'onePercentLow', 'p99', 'cpuMs', 'gpuMs', 'draws', 'seconds', 'frames', 'loadavg']
print(sys.argv[1])
print('  ' + (r.get('text') or ''))
print('  ' + ', '.join(f'{k}={r[k]}' for k in keys if k in r))
for line in (r.get('log') or [])[-12:]:
    print('  | ' + line)
EOF
	else
		echo "$setup: no result"; [ -f "$R/results/$LABEL/$setup.failed.txt" ] && tail -25 "$R/results/$LABEL/$setup.failed.txt"
	fi
done
journalctl -k --since "-20 min" 2>/dev/null | grep -i xid || echo "no Xid in the kernel log of the last 20 minutes"
exit $status
REMOTE
