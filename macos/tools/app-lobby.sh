#!/usr/bin/env bash
# Says what the macOS app opens with from the Finder: which lobby, and where the game is. It writes the arguments of the
# shell into the app (Contents/Resources/arguments.txt) and signs the app again. Without it the app opens the site's
# lobby and asks for the folder of the game.
#   macos/tools/app-lobby.sh [prod | staging | <the address of a lobby>]     then open the app
#   macos/tools/app-lobby.sh off                                             the app without arguments again
#   GAME    the folder of Zero Hour on this Mac, with Generals in its ZH_Generals (~/Games/zh-mac/zh)
#   APP     the app (build/macos/CommandersOnline.app of this worktree)
#   VSYNC=1 the engine draws the display's frames and no more (COMMANDERS_GPU_VSYNC=1); by default as fast as it can
#   DEBUG=1 the page's inspector (the shell's --debug)
# The shell's own data (its log shell.log, the engine's output engine-out.log, the patch it downloads) are in
# ~/Library/Application Support/CommandersOnline; the game's settings in <GAME>/CommandersOnlineData.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
WHERE="${1:-prod}"
GAME="${GAME:-$HOME/Games/zh-mac/zh}"
APP="${APP:-$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")/build/macos/CommandersOnline.app}"
[ -d "$APP" ] || { echo "no $APP: macos/build.sh" >&2; exit 2; }
ARGUMENTS="$APP/Contents/Resources/arguments.txt"
case "$WHERE" in
off) rm -f "$ARGUMENTS" ;;
*)
	case "$WHERE" in
	prod) URL=https://play.commanders-online.net/app/ ;;
	staging) URL=https://staging.commanders-online.net/app/ ;;
	*) URL="$WHERE" ;;
	esac
	[ -f "$GAME/INIZH.big" ] || { echo "no Zero Hour in $GAME" >&2; exit 2; }
	{
		printf '%s\n' "# The arguments of the app opened from the Finder, one a line (macos/tools/app-lobby.sh)."
		printf '%s\n' --url "$URL" --game "$GAME"
		[ "${DEBUG:-0}" = 1 ] && printf '%s\n' --debug
		[ "${VSYNC:-0}" = 1 ] && printf '%s\n' --engine-args "--env COMMANDERS_GPU_VSYNC=1"
	} > "$ARGUMENTS"
	;;
esac
codesign --force --sign - "$APP" 2> /dev/null
echo "$APP"
