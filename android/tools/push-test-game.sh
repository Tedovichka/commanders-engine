#!/bin/bash
# Tests of the Android app: the game's archives of a Zero Hour folder of build host into the app's storage on a device, by
# adb, as the player's import will copy them (docs/android/PLAN.md, The game files), and the Community Patch of a lobby:
#   android/tools/push-test-game.sh <serial> [Zero Hour folder] [lobby]     (on build host)
# Only the .big archives (of Zero Hour and of ZH_Generals) go; each is pushed again only when its size differs.
set -euo pipefail
SERIAL="$1"
ZH="${2:-/srv/games/SteamLibrary/steamapps/common/Command & Conquer Generals - Zero Hour}"
LOBBY="${3:-https://play.commanders-online.net}"
ADB=(/srv/games/commanders/android/sdk/platform-tools/adb -s "$SERIAL")
APP=/sdcard/Android/data/net.commandersonline.app/files
"${ADB[@]}" shell mkdir -p "$APP/game/ZH_Generals" "$APP/patch"
push() {
	local from="$1" to="$2" size there
	size=$(stat -c %s "$from")
	# adb reads its standard input: not the lines of the loop that calls this.
	there=$("${ADB[@]}" shell stat -c %s "'$to'" < /dev/null 2>/dev/null | tr -d '\r' || true)
	[ "$there" = "$size" ] && return 0
	"${ADB[@]}" push "$from" "$to" < /dev/null > /dev/null
	echo "pushed $(basename "$from") ($size bytes)"
}
for file in "$ZH"/*.big; do push "$file" "$APP/game/$(basename "$file")"; done
for file in "$ZH"/ZH_Generals/*.big; do push "$file" "$APP/game/ZH_Generals/$(basename "$file")"; done
# The Community Patch of the lobby: the archives for every language, and the English ones.
PATCH="$(mktemp -d)"
curl -sSf "$LOBBY/patch/index.json" -o "$PATCH/index.json"
python3 -I - "$PATCH/index.json" <<'PY' | while read -r name url; do curl -sSf "$LOBBY/patch/$url" -o "$PATCH/$name"; push "$PATCH/$name" "$APP/patch/$name"; done
import json, re, sys
languages = 'Arabic|Brazilian|Chinese|French|German|Italian|Korean|Polish|Russian|Spanish|Swedish|Ukrainian|Japanese|Czech'
for archive in json.load(open(sys.argv[1]))['archives']:
    name = archive['name'] if isinstance(archive, dict) else archive
    url = archive['url'] if isinstance(archive, dict) else archive
    if not re.search('(' + languages + r')\.big$', name):
        print(name, url)
PY
rm -rf "$PATCH"
echo PUSH-DONE
