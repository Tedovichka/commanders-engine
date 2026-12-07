#!/usr/bin/env bash
# The engine page that tools/modern-render/build.sh built, looked at in Playwright's WebKit on the Linux test machine (the engine of
# Safari and of every browser of an iPhone and iPad): the melee benchmark by the page's own address, the game given
# as the lobby gives it, by tools/modern-render/webkit-probe.mjs. Not a measurement: it shows whether the page
# starts, draws and ends the recording there.
# What it showed on 17 Nov 2026 (Playwright 1.56.1, WebKit 26.0 for Debian 13, headless): the engine starts and loads
# the game, and then its worker gets no WebGL2 context for its canvas ("WebD3D8: this browser gives no WebGL2 context"),
# with the modern renderer and with ?modern=0 alike; a canvas of the page itself gets one. The engine draws in a worker
# always, so this WebKit cannot show the game at all: the check needs a WebKit whose workers have WebGL2 (Safari, or
# Playwright's WebKit on a Mac).
#   tools/modern-render/webkit-bench.sh <label> [seconds to wait, 180] [more of the page's query, as modern=0]
# label: letters and digits; the run's folder is <test work folder>/modern/results/webkit-<label>, with
# run.log, page-log.txt, result.json when the benchmark ended, snapshot.png of the game and page.png of the page.
#   ISOLATION=0         the page without COOP and COEP: the engine without threads, as a browser of an iPhone runs it
#   DETAIL BENCH_SECONDS SHOT_AFTER_MS   the detail (veryhigh), the length of the recording's run (13 s), when the
#                       snapshot is taken after the match shows (9000 ms)
# WebKit has no flag that mutes it: it runs with no sound server at all (the benchmark is silent by itself).
# One GPU workload at a time on the test machine: the run holds <test work folder>/gpu.lock.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 1 ] || { sed -n 2,18p "$0" >&2; exit 2; }
HERE="$(cd "$(dirname "$0")" && pwd -P)"
VARS="LABEL=$(printf %q "$1") SECS=$(printf %q "${2:-180}") QUERY=$(printf %q "${3:-}")"
for k in ISOLATION DETAIL BENCH_SECONDS SHOT_AFTER_MS; do
	[ -n "${!k:-}" ] && VARS+=" $k=$(printf %q "${!k}")"
done
"${SSH[@]}" 'mkdir -p ~/commanders-host/modern/webkit && cat > ~/commanders-host/modern/webkit/webkit-probe.mjs' < "$HERE/webkit-probe.mjs"
"${SSH[@]}" "$VARS bash -s" <<'REMOTE'
set -uo pipefail
R="$HOME/commanders-host/modern"
PAGE="$HOME/buildroot/modern/tree/build/web/page"
OUT="$R/results/webkit-$LABEL"
mkdir -p "$OUT"
[ -e "$R/webkit/node_modules" ] || ln -s "$HOME/commanders-host/web/engine-work/node_modules" "$R/webkit/node_modules"
ENVS=(PULSE_SERVER=unix:/nonexistent-commanders-webkit PIPEWIRE_REMOTE=nonexistent-commanders-webkit)
for k in ISOLATION DETAIL BENCH_SECONDS SHOT_AFTER_MS; do
	[ -n "${!k:-}" ] && ENVS+=("$k=${!k}")
done
exec 8> "$HOME/commanders-host/gpu.lock"
flock -x -w 3600 8 || { echo "the GPU lock was held for an hour" >&2; exit 4; }
status=0
cd "$R/webkit"
distrobox enter commanders-web -- env "${ENVS[@]}" nice -n 10 taskset -c 16-21 timeout -k 10 $((SECS + 240)) \
	node webkit-probe.mjs "$PAGE" "$OUT" "$SECS" "$QUERY" 8>&- < /dev/null > "$OUT/run.log" 2>&1 || status=$?
exec 8>&-
grep -v "^\s*$" "$OUT/run.log" | cut -c1-300 | tail -60
ls "$OUT" | tr '\n' ' '; echo
journalctl -k --since "-20 min" 2>/dev/null | grep -i xid || echo "no Xid in the kernel log of the last 20 minutes"
exit $status
REMOTE
