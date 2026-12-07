#!/usr/bin/env bash
# The unit tests that the suite's cases engine-page and lobby run (tools/test/unit/unit.sh), of this tree's page and of
# the lobby's worktree beside it, as they are (uncommitted changes too), on the build machine: Node of the toolchain in the box
# of the web builds, on the build cores at the lowest priority, under the lock of that slot.
#   tools/modern-render/unit.sh [page] [lobby] [lobby-build]      (page and lobby by default)
# page: web/tests/page of this tree (modern/tree of the build host's work folder there).
# lobby: web/tests of the lobby's worktree, Lobby-modern of the work folder (LOBBY names another), in modern/lobby
# there; the tests of the lobby's server are not run.
# lobby-build: the web lobby built as a kit builds it (tsc, then vite), which checks its types; the site comes out in
# deploy/site/app of the tree there, for the engine page at ENGINE_PATH (/engine/index.html by default).
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
TREE="$(cd "$(dirname "$0")/../.." && pwd -P)"
LOBBY="${LOBBY:-$HOME/work/Lobby-modern}"
WHAT="${*:-page lobby}"
case " $WHAT " in *" page "*) sync_tree "$TREE" WORKTREE buildroot/modern/tree ;; esac
case " $WHAT " in *" lobby "*|*" lobby-build "*) sync_tree "$LOBBY" WORKTREE buildroot/modern/lobby ;; esac
"${SSH[@]}" "WHAT='$WHAT' ENGINE_PATH='${ENGINE_PATH:-}' flock -o ~/commanders-host/bench/slots/b.lock \
	env CPUS=8-15,22-27 SLOT=b nice -n 19 taskset -c 8-15,22-27 bash -s" <<'REMOTE'
set -uo pipefail
NODE="$HOME/work/toolchain/node/bin/node"
status=0
summary() { grep -E "^✖|^ℹ (tests|pass|fail)|^not ok" | cut -c1-240; }
for what in $WHAT; do
	echo "=== $what"
	case "$what" in
	page)
		distrobox enter commanders-webbuild -- bash -c "cd ~/buildroot/modern/tree && nice -n 19 taskset -c '$CPUS' '$NODE' --import ./web/tests/page/harness.mjs \
			--test web/tests/page/*.test.mjs" > ~/buildroot/modern/tree/unit-page.log 2>&1 < /dev/null || status=1
		summary < ~/buildroot/modern/tree/unit-page.log
		grep -B2 -A25 "^✖" ~/buildroot/modern/tree/unit-page.log | head -80 | cut -c1-240 ;;
	lobby)
		distrobox enter commanders-webbuild -- bash -c "cd ~/buildroot/modern/lobby/web && nice -n 19 taskset -c '$CPUS' '$NODE' --import ./tests/harness.mjs \
			--test tests/*.test.ts" > ~/buildroot/modern/lobby/unit-lobby.log 2>&1 < /dev/null || status=1
		summary < ~/buildroot/modern/lobby/unit-lobby.log
		grep -B2 -A25 "^✖" ~/buildroot/modern/lobby/unit-lobby.log | head -80 | cut -c1-240 ;;
	lobby-build)
		${ENGINE_PATH:+env ENGINE_PATH="$ENGINE_PATH"} bash ~/commanders-host/build-infra/bin/lobby.sh web ~/buildroot/modern/lobby 2>&1 | tail -30 | cut -c1-240 || status=1
		[ "${PIPESTATUS[0]}" = 0 ] || status=1
		ls ~/buildroot/modern/lobby/deploy/site/app 2>/dev/null | head -5 ;;
	*) echo "no $what"; status=2 ;;
	esac
done
exit $status
REMOTE
