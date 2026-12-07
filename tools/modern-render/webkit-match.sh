#!/usr/bin/env bash
# A case of the suite's browser driver (<work folder>/tools/test/qa/qa.mjs: bot-surrender, bench-local, ...) played in
# Playwright's WebKit as an iPad, against a test stand of the suite: the engine of Safari and of every browser of an
# iPhone and iPad, which the driver's Chromium does not show.
#   tools/modern-render/webkit-match.sh <label> <stand> [case, bot-surrender]
# On the Linux test machine the case stops at the lobby's gate, "Starting the game..." (17 Nov 2026): the lobby takes the archive, the
# engine loads, and its worker gets no WebGL2 context from this WebKit (tools/modern-render/webkit-bench.sh says how
# that was seen). The tool is here for a WebKit that has one.
# label: letters and digits; the run's folder is <test work folder>/modern/results/webkit-<label>.
# The driver is a copy of the suite's with three changes: WebKit in place of Chromium; the context of an iPad (its
# user agent and touch), to which the lobby offers its gate of phones and tablets; and the game as that gate takes it,
# the zip archive of its folder (Playwright's WebKit gives a page no folder), ZIP below.
#   ZIP                 the archive (<test work folder>/ipad/CommandersOnline-ZeroHour.zip, stored, not compressed)
#   VIEWPORT            the size of the page (1280x720)
#   IDLE_MS             how long the driver lets a match run where it only waits (3000)
# WebKit has no flag that mutes it: it runs with no sound server at all.
# One GPU workload at a time on the test machine: the run holds <test work folder>/gpu.lock.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 2 ] || { sed -n 2,18p "$0" >&2; exit 2; }
VARS="LABEL=$(printf %q "$1") STAND=$(printf %q "$2") CASE=$(printf %q "${3:-bot-surrender}")"
for k in ZIP VIEWPORT IDLE_MS; do
	[ -n "${!k:-}" ] && VARS+=" $k=$(printf %q "${!k}")"
done
# The driver as the tools have it now, into the run's own folder on the test machine.
"${SSH[@]}" 'mkdir -p ~/commanders-host/modern/webkit && cat > ~/commanders-host/modern/webkit/qa.mjs' < "$HOME/work/tools/test/qa/qa.mjs"
"${SSH[@]}" "$VARS bash -s" <<'REMOTE'
set -uo pipefail
R="$HOME/commanders-host/modern"
S="$(readlink -f "$HOME/commanders-host/test-runs/stands/$STAND")"
[ -f "$S/stand.json" ] || { echo "no stand $STAND: ~/commanders-host/test/stand.sh up $STAND auto <kit>" >&2; exit 2; }
URL="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["url"])' "$S/stand.json")"
ZIP="${ZIP:-$HOME/commanders-host/ipad/CommandersOnline-ZeroHour.zip}"
[ -f "$ZIP" ] || { echo "no archive of the game $ZIP (ZIP)" >&2; exit 2; }
QA="$R/webkit/qa.mjs"
mkdir -p "$R/results"
OUT="$R/results/webkit-$LABEL"
rm -rf "$OUT"; mkdir -p "$OUT"
python3 - "$QA" "$R/webkit/qa-webkit.mjs" <<'EOF'
import re, sys
text = open(sys.argv[1]).read()
def one(old, new, count=1):
    global text
    assert text.count(old) == count, f"the suite's driver changed: {old[:60]!r} is there {text.count(old)} times"
    text = text.replace(old, new)
one("import { chromium } from 'playwright';", "import { webkit, devices } from 'playwright';")
launch = re.compile(r"const browser = await chromium\.launch\(\{.*?\}\);", re.S)
assert len(launch.findall(text)) == 1, "the suite's driver changed: its launch"
text = launch.sub("const browser = await webkit.launch({ headless: true });", text)
one("const context = await browser.newContext({ viewport: { width: viewportWidth || 1280, height: viewportHeight || 720 } });",
    "const context = await browser.newContext({ ...devices['iPad Pro 11 landscape'], deviceScaleFactor: 1, viewport: { width: viewportWidth || 1280, height: viewportHeight || 720 } });")
# The gate of phones and tablets asks for the archive.
gate = "{ name: 'CHOOSE THE FOLDER', exact: true }"
assert text.count(gate) >= 1, "the suite's driver changed: the gate's button"
text = text.replace(gate, "{ name: /^CHOOSE THE (FOLDER|ZIP ARCHIVE)$/ }")
open(sys.argv[2], "w").write(text)
EOF
[ -e "$R/webkit/node_modules" ] || ln -s "$HOME/commanders-host/web/engine-work/node_modules" "$R/webkit/node_modules"
ENVS=(QA_ZH="$ZIP" PULSE_SERVER=unix:/nonexistent-commanders-webkit PIPEWIRE_REMOTE=nonexistent-commanders-webkit)
[ -n "${VIEWPORT:-}" ] && ENVS+=(QA_VIEWPORT="$VIEWPORT")
[ -n "${IDLE_MS:-}" ] && ENVS+=(QA_IDLE_MS="$IDLE_MS")
vms() { top -b -n 2 -d 1 -o %CPU | awk '/^top/ {n++} n==2 && /qemu/ {printf "%s%s%%", (seen++ ? ", " : ""), $9} END {if (!seen) printf "none runs"}'; }
echo "the stand $URL, the case $CASE in WebKit as an iPad, the game from $(basename "$ZIP"); the virtual machines' CPU before the run: $(vms)"
exec 8> "$HOME/commanders-host/gpu.lock"
flock -x -w 3600 8 || { echo "the GPU lock was held for an hour" >&2; exit 4; }
status=0
cd "$R/webkit"
distrobox enter commanders-web -- env "${ENVS[@]}" nice -n 10 taskset -c 16-21 timeout -k 10 1500 node qa-webkit.mjs "$CASE" "$URL" "$OUT" 8>&- < /dev/null > "$OUT/run.log" 2>&1 || status=$?
exec 8>&-
echo "the virtual machines' CPU after the run: $(vms)"
tail -40 "$OUT/run.log" | cut -c1-260
python3 - "$OUT/record.json" <<'EOF' 2>/dev/null || true
import json, sys
r = json.load(open(sys.argv[1]))
print(f"{len(r.get('steps', []))} steps, {len(r.get('findings', []))} findings")
for f in r.get('findings', []):
    print('  FINDING: ' + f['text'][:300])
EOF
ls "$OUT" | tr '\n' ' '; echo
journalctl -k --since "-40 min" 2>/dev/null | grep -i xid || echo "no Xid in the kernel log of the last 40 minutes"
exit $status
REMOTE
