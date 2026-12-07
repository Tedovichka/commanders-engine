#!/usr/bin/env bash
# This tree's engine page and the lobby worktree's web lobby into the site of a test stand of the suite
# (<test work folder>/test/stand.sh up <name> auto <kit>), in place of the kit's, to look at both in a browser as a
# player has them: the lobby is built for the engine folder the stand's kit has, and the page's files go there.
#   tools/modern-render/stand-web.sh <stand> [page] [lobby]      (both by default; page after build.sh WORKTREE web)
# The lobby's worktree is <work folder>/Lobby-modern (LOBBY names another), taken as it is, uncommitted changes too.
# The stand's kit is hard links of a kit that others read: its files are taken away and new ones put, never written
# over. The lobby's server of the stand stays the kit's.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
[ $# -ge 1 ] || { sed -n 2,9p "$0" >&2; exit 2; }
STAND="$1"; shift
WHAT="${*:-page lobby}"
LOBBY="${LOBBY:-$HOME/work/Lobby-modern}"
case " $WHAT " in *" lobby "*) sync_tree "$LOBBY" WORKTREE buildroot/modern/lobby ;; esac
"${SSH[@]}" "STAND=$(printf %q "$STAND") WHAT='$WHAT' flock -o ~/commanders-host/bench/slots/b.lock \
	env CPUS=8-15,22-27 SLOT=b nice -n 19 taskset -c 8-15,22-27 bash -s" <<'REMOTE'
set -euo pipefail
S="$(readlink -f "$HOME/commanders-host/test-runs/stands/$STAND")"
[ -f "$S/stand.json" ] || { echo "no stand $STAND: ~/commanders-host/test/stand.sh up $STAND auto <kit>" >&2; exit 2; }
ENGINE="$(ls "$S/kit/site/engine" | head -1)"
[ -n "$ENGINE" ] || { echo "the stand's kit has no engine page" >&2; exit 2; }
for what in $WHAT; do
	case "$what" in
	page)
		PAGE="$HOME/buildroot/modern/tree/build/web/page"
		DEST="$S/kit/site/engine/$ENGINE"
		for f in commanders.js commanders.wasm commanders-mt.js commanders-mt.wasm engine-worker.js index.html main.js; do
			[ -f "$PAGE/$f" ] || { echo "no $PAGE/$f: tools/modern-render/build.sh WORKTREE web" >&2; exit 2; }
			cp --remove-destination "$PAGE/$f" "$DEST/$f"
		done
		# The sizes of the page's files, as a kit writes them beside the page, for the progress of its downloads.
		rm -f "$DEST/files.json"
		python3 -I - "$DEST" <<'PY'
import json, os, sys
folder = sys.argv[1]
names = sorted(n for n in os.listdir(folder) if os.path.isfile(os.path.join(folder, n)) and n != 'files.json')
with open(os.path.join(folder, 'files.json'), 'w') as f:
    json.dump({'files': {n: os.path.getsize(os.path.join(folder, n)) for n in names}}, f, indent=1)
    f.write('\n')
PY
		echo "the page of $(sed -n 's/^SOURCE_SHORT=//p' "$HOME/buildroot/modern/tree/.source")$([ "$(sed -n 's/^SOURCE_DIRTY=//p' "$HOME/buildroot/modern/tree/.source")" = true ] && echo ' with uncommitted changes') in $DEST" ;;
	lobby)
		ENGINE_PATH="/engine/$ENGINE/index.html" RELEASE=Test KIT_VERSION="$STAND" bash "$HOME/commanders-host/build-infra/bin/lobby.sh" web "$HOME/buildroot/modern/lobby"
		rm -rf "$S/kit/site/app"
		cp -r "$HOME/buildroot/modern/lobby/deploy/site/app" "$S/kit/site/app"
		echo "the lobby in $S/kit/site/app: $(ls "$S/kit/site/app/assets" | grep -c .) assets, for /engine/$ENGINE/index.html" ;;
	*) echo "no $what" >&2; exit 2 ;;
	esac
done
REMOTE
