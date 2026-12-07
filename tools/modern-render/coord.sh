#!/usr/bin/env bash
# A browser check of the suite (<work folder>/tools/test/coord/coord-*.mjs, or test/qa/qa.mjs), as the script is in the
# local working copy, against a test stand on the Linux test machine: it goes into the run's folder there and runs in the box of the suite's
# browsers (Playwright's headless Chromium), as tools/test/coord/run-coord.sh and qa/run-case.sh run it. With
# tools/modern-render/stand-web.sh before it, the stand has this tree's page and the lobby worktree's web lobby.
#   tools/modern-render/coord.sh <label> <stand> <script, as coord-renderer-default.mjs> [its arguments after the stand's address and the run's folder]
#   ENVS="PARTS=none"         variables for the script (QA_STAND, the stand's folder, is given)
#   BEFORE=renderer-change    an argument before the stand's address, as the case of qa.mjs
# label: letters and digits; the run's folder is <test work folder>/modern/results/coord-<label>, with run.out.
# One GPU workload at a time on the test machine: the run holds <test work folder>/gpu.lock, on the measurement cores.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 3 ] || { sed -n 2,11p "$0" >&2; exit 2; }
LABEL="$1"; STAND="$2"; SCRIPT="$3"; shift 3
SOURCE="$HOME/work/tools/test/coord/$SCRIPT"
[ -f "$SOURCE" ] || SOURCE="$HOME/work/tools/test/qa/$SCRIPT"
[ -f "$SOURCE" ] || { echo "no $SCRIPT in ~/work/tools/test/coord or test/qa" >&2; exit 2; }
ARGS=""
for a in "$@"; do ARGS+=" $(printf %q "$a")"; done
"${SSH[@]}" "mkdir -p ~/commanders-host/modern/results/coord-$LABEL && cat > ~/commanders-host/modern/results/coord-$LABEL/$SCRIPT" < "$SOURCE"
"${SSH[@]}" "LABEL=$(printf %q "$LABEL") STAND=$(printf %q "$STAND") SCRIPT=$(printf %q "$SCRIPT") ENVS=$(printf %q "${ENVS:-}") BEFORE=$(printf %q "${BEFORE:-}") ARGS=$(printf %q "$ARGS") bash -s" <<'REMOTE'
set -uo pipefail
LT="$HOME/commanders-host"
S="$(readlink -f "$LT/test-runs/stands/$STAND")"
[ -f "$S/stand.json" ] || { echo "no stand $STAND: ~/commanders-host/test/stand.sh up $STAND auto <kit>" >&2; exit 2; }
URL="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["url"])' "$S/stand.json")"
OUT="$LT/modern/results/coord-$LABEL"
ln -sfn "$LT/web/pw/node_modules" "$OUT/node_modules"
exec 7> "$LT/gpu.lock"
flock -x -w 3600 7 || { echo "the GPU lock was held for an hour" >&2; exit 4; }
status=0
# The cores again inside the box: `distrobox enter` keeps the priority and drops them.
eval "distrobox enter commanders-web -- env QA_STAND='$S' $ENVS nice -n 10 taskset -c 16-21 timeout -k 10 1800 node '$OUT/$SCRIPT' $BEFORE '$URL' '$OUT' $ARGS" > "$OUT/run.out" 2>&1 7>&- < /dev/null || status=$?
exec 7>&-
grep -v "^\s*$" "$OUT/run.out" | cut -c1-420 | tail -90
ls "$OUT" | grep -v node_modules | tr '\n' ' '; echo
journalctl -k --since "-30 min" 2>/dev/null | grep -i xid || echo "no Xid in the kernel log of the last 30 minutes"
exit $status
REMOTE
