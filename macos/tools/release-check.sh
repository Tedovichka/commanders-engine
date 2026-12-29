#!/usr/bin/env bash
# Checks of the macOS app of the site with nothing on the screen (the shell's --hidden, the engine's --window-hidden),
# no account of a lobby and no match: the game as a player gives it to the app, and what the app names of itself.
#   macos/tools/release-check.sh [staging | prod | <the address of a lobby>]     of the lobby only its page is asked
# With the app of the site out of its zip (macos/tools/package.sh first), whose shell this script replaces by one of
# the same sources and version that has the hooks of the checks (--test-script); the last check is of the app as it is:
#   1. no game: the lobby's gate hears "not found" in the shell's words for macOS;
#   2. choices that are no game are refused, each with its reason: a file that is no zip, a zip without the game, a
#      compressed zip, a folder without the game, a folder of Zero Hour without Generals;
#   3. the player's zip of the game, made without compression: the engine starts on it, read in place, and is ready;
#      the page gets a file of the game out of the zip, the same bytes as the file of the folder;
#   4. the next start has the zip of before: ready with the same data, nothing chosen;
#   5. the folder of the game: the engine starts on it, with the same data as on the zip;
#   6. the version the app names to the lobby, and the lobby's line about it: none for the site's own version, and
#      for an app of another version (the same app with a shell that names one) the line that tells its player to
#      download the site's;
#   7. the app of the site itself, as it is in its zip: it opens the site's lobby, does not update itself, and its
#      engine comes up on a game folder given on its command line.
#   GAME    the folder of Zero Hour on this Mac, with Generals in its ZH_Generals (~/Games/zh-mac/zh)
#   RELEASE the build folder of the app of the site (build/macos-release of this worktree)
#   WAIT    the seconds a run gets (300)
# Its files go into build/macos-release-check of this worktree: each run's data of the shell (shell.log,
# engine-out.log), the zips of the check (ZeroHour.zip is 2.4 GB and stays for the next check), the Community Patch
# that the runs download (patch, once). The settings of the game that the owner's own runs keep in GAME are not
# touched: the runs on the folder keep theirs apart (--user-data).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")"
WHERE="${1:-staging}"
GAME="${GAME:-$HOME/Games/zh-mac/zh}"
RELEASE="${RELEASE:-$TREE/build/macos-release}"
WAIT="${WAIT:-300}"
OUT="$TREE/build/macos-release-check"
case "$WHERE" in
prod) URL=https://play.commanders-online.net/app/ ;;
staging) URL=https://staging.commanders-online.net/app/ ;;
*) URL="$WHERE" ;;
esac
[ -x "$RELEASE/CommandersOnline.app/Contents/MacOS/CommandersOnline" ] || { echo "no app of the site in $RELEASE: macos/tools/package.sh" >&2; exit 2; }
[ -f "$GAME/INIZH.big" ] && [ -f "$GAME/ZH_Generals/INI.big" ] || { echo "no Zero Hour with its ZH_Generals in $GAME" >&2; exit 2; }
mkdir -p "$OUT"

# The app of the checks: the app of the site itself, out of its zip (its engine, Dawn and all the rest as the players
# get them), with a shell of the same sources and the same version that has the hooks.
T="$HOME/work/toolchain"
export PATH="$T/cmake-4.4.5-macos-universal/CMake.app/Contents/bin:$T/ninja:$PATH"
SITE="$(grep '^SHELL_COMMIT:STRING=' "$RELEASE-shell/CMakeCache.txt" | cut -d= -f2)"
APP="$OUT/CommandersOnline.app"
{
	cmake -S "$TREE/macos/shell" -B "$OUT/shell" -G Ninja -DJSON_DIR="${JSON_DIR:-$T/shell-third-party/json-3.11.3}" -DCMAKE_BUILD_TYPE=Release \
		-DSHELL_COMMIT="$SITE" -DSHELL_TEST_HOOKS=ON && nice -n 19 ninja -C "$OUT/shell" -j 4 CommandersOnline
} > "$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log" >&2; exit 1; }
rm -rf "$APP" "$OUT/app-unpacked"
mkdir -p "$OUT/app-unpacked"
ditto -x -k "$RELEASE/CommandersOnline-mac.zip" "$OUT/app-unpacked" && mv "$OUT/app-unpacked/CommandersOnline.app" "$APP" || exit 1
rmdir "$OUT/app-unpacked"
cp "$OUT/shell/CommandersOnline" "$APP/Contents/MacOS/CommandersOnline"
codesign --force --sign - "$APP" 2> /dev/null || exit 1

# The patch that this Mac's app has already, to begin with: copies that take no room (APFS), which the shell then checks
# against the site's index as any it kept.
mkdir -p "$OUT/patch"
KEPT="$HOME/Library/Application Support/CommandersOnline/patch"
[ -n "$(ls -A "$OUT/patch")" ] || [ ! -d "$KEPT" ] || cp -c -R "$KEPT/." "$OUT/patch/" 2> /dev/null || true
FAILED=0
check() { # check <what> <0 when it holds>
	if [ "$2" = 0 ]; then echo "ok      $1"; else echo "FAILED  $1"; FAILED=1; fi
}
# The engines of an app that run: by the app's real path, which is the one the system names its programs by.
engines() { ps -axo pid,comm | grep -F "$(cd "$1" && pwd -P)/Contents/MacOS/CommandersEngine" | awk '{ print $1 }' | sort | tr '\n' ' '; }

# run <name> <the steps of the page> [the choices, one a line] [more arguments of the shell]: a start of the app of the
# checks with the data of the shell in $OUT/<name> (kept from the run before when the name is the same).
run() {
	local name="$1" steps="$2" choices="${3:-}"
	shift 3 2> /dev/null || shift $#
	local data="$OUT/$name"
	mkdir -p "$data"
	rm -f "$data/shell.log" "$data/engine-out.log"
	# The Community Patch that the shell downloads for the engine, once for all the runs.
	[ -e "$data/patch" ] || ln -s "$OUT/patch" "$data/patch"
	sed "s/@STEPS@/$steps/" "$HERE/release-check/gate.page.js" > "$OUT/$name.page.js"
	COMMANDERS_SHELL_DATA="$data" COMMANDERS_TEST_CHOICE="$choices" nice -n 19 "$APP/Contents/MacOS/CommandersOnline" --hidden --url "$URL" \
		--engine-args "--window-hidden" --test-script "$OUT/$name.page.js" "$@" > "$OUT/$name.out" 2>&1 &
	local pid=$! late=0
	for i in $(seq 1 "$WAIT"); do
		kill -0 "$pid" 2> /dev/null || break
		sleep 1
	done
	if kill -0 "$pid" 2> /dev/null; then
		late=1
		kill "$pid"
	fi
	wait "$pid"
	local code=$?
	sleep 1
	[ "$late" = 0 ] && [ "$code" = 0 ]; check "$name: the app ends by itself when its page says so (exit $code)" $?
	[ -z "$(engines "$APP")" ]; check "$name: no engine of it is left" $?
}
probe() { grep -h "page: PROBE $2" "$OUT/$1/shell.log" 2> /dev/null | sed 's/^.*page: PROBE //'; }

# The zips of the check. The game's own, as the lobby's gate tells a player to make it (zip -0 -r), without the
# settings that this Mac's runs left in the folder; then three that are no game.
ZIPS="$OUT/zips"
mkdir -p "$ZIPS"
if [ ! -f "$ZIPS/ZeroHour.zip" ] || [ "$GAME/INIZH.big" -nt "$ZIPS/ZeroHour.zip" ]; then
	rm -f "$ZIPS/ZeroHour.zip"
	(cd "$(dirname "$GAME")" && nice -n 19 zip -0 -r -q "$ZIPS/ZeroHour.zip" "$(basename "$GAME")" -x '*/CommandersOnlineData/*' -x '*.DS_Store')
fi
rm -rf "$ZIPS/small" "$ZIPS/Compressed.zip" "$ZIPS/NoGame.zip" "$ZIPS/NotAZip.zip" "$ZIPS/EmptyFolder"
mkdir -p "$ZIPS/small/Game/ZH_Generals" "$ZIPS/small/OnlyZeroHour" "$ZIPS/EmptyFolder"
for file in INIZH.big WindowZH.big ZH_Generals/INI.big; do head -c 20000 /dev/zero > "$ZIPS/small/Game/$file"; done
for file in INIZH.big WindowZH.big; do head -c 20000 /dev/zero > "$ZIPS/small/OnlyZeroHour/$file"; done
(cd "$ZIPS/small" && zip -9 -r -q "$ZIPS/Compressed.zip" Game)
(cd "$ZIPS/small" && zip -0 -q "$ZIPS/NoGame.zip" Game/ZH_Generals/INI.big)
echo "no zip" > "$ZIPS/NotAZip.zip"

echo "--- 1 to 3: no game, choices that are none, the player's zip"
rm -rf "$OUT/zip"
run zip "gate refuse refuse refuse refuse refuse choose file version" "$ZIPS/NotAZip.zip
$ZIPS/NoGame.zip
$ZIPS/Compressed.zip
$ZIPS/EmptyFolder
$ZIPS/small/OnlyZeroHour
$ZIPS/ZeroHour.zip"
probe zip ""
probe zip "gate: " | grep -q "found false; Command & Conquer Generals Zero Hour was not found. Choose its folder (with ZH_Generals), or a zip"
check "the gate hears that the app has no game, and that a folder or a zip gives it one" $?
REFUSED="$(probe zip "refuse: " | sed 's/^refuse: //')"
[ "$(printf '%s\n' "$REFUSED" | sed -n 1p)" = "found false; This file is no zip." ]; check "a file that is no zip is refused" $?
printf '%s\n' "$REFUSED" | sed -n 2p | grep -q "^found false; This zip has no Zero Hour"; check "a zip without the game is refused" $?
printf '%s\n' "$REFUSED" | sed -n 3p | grep -q "^found false; This zip is compressed"; check "a compressed zip is refused, with how to make one that is not" $?
printf '%s\n' "$REFUSED" | sed -n 4p | grep -q "^found false; This folder holds no Zero Hour"; check "a folder without the game is refused" $?
printf '%s\n' "$REFUSED" | sed -n 5p | grep -q "^found false; This folder has Zero Hour, and Generals was not found"
check "a folder of Zero Hour without Generals is refused" $?
probe zip "choose: found" | grep -q "found true, folder $OUT/zip/GameZip, Generals $OUT/zip/GameZip/ZH_Generals"
check "the zip is the game: Zero Hour and Generals in the folder that stands for it" $?
grep -q "The game is read from the player's zip in place" "$OUT/zip/engine-out.log" 2> /dev/null; check "the engine reads the game from the zip in place" $?
ZIP_DATA="$(probe zip "choose: ready" | sed -n 's/^choose: ready, data \([0-9A-Fa-f]*\).*/\1/p')"
[ -n "$ZIP_DATA" ]; check "the engine is ready on the zip (data $ZIP_DATA)" $?
for pair in "MapsZH.big:$GAME/MapsZH.big" "generals/INI.big:$GAME/ZH_Generals/INI.big"; do
	path="${pair%%:*}"; file="${pair#*:}"
	whole="$(shasum -a 256 "$file" | cut -d' ' -f1)"
	part="$(tail -c +1001 "$file" | head -c 1000 | shasum -a 256 | cut -d' ' -f1)"
	line="$(probe zip "file: $path")"
	echo "$line" | grep -q "$(stat -f %z "$file") bytes, sha256 $whole; its bytes 1000-1999: status 206, 1000 bytes, sha256 $part"
	check "the page gets $path out of the zip, whole and a part of it, as the file of the folder" $?
done

echo "--- 4: the next start has the zip of before"
run zip "ready"
probe zip ""
probe zip "ready: data" | grep -q "^ready: data $ZIP_DATA, .* folder $OUT/zip/GameZip (settings)"; check "ready on the kept zip with the same data, nothing chosen" $?
grep -q "The game is read from the player's zip in place" "$OUT/zip/engine-out.log" 2> /dev/null; check "the engine reads the game from the zip again" $?

echo "--- 5: the folder of the game"
rm -rf "$OUT/folder"
run folder "gate choose" "$GAME" --user-data "$OUT/folder/user"
probe folder ""
probe folder "choose: found" | grep -q "found true, folder $GAME, Generals $GAME/ZH_Generals"; check "the folder is the game" $?
FOLDER_DATA="$(probe folder "choose: ready" | sed -n 's/^choose: ready, data \([0-9A-Fa-f]*\).*/\1/p')"
[ -n "$FOLDER_DATA" ] && [ "$FOLDER_DATA" = "$ZIP_DATA" ]; check "the engine is ready on the folder, with the data it has on the zip ($FOLDER_DATA)" $?
! grep -q "player's zip" "$OUT/folder/engine-out.log" 2> /dev/null; check "an engine on the folder hears of no zip" $?

echo "--- 6: the version the app names, and the lobby's line"
run folder "ready version" "" --user-data "$OUT/folder/user"
probe folder "version"
probe folder "version: platform" | grep -q "platform macos, bridge 3, the app names \"$SITE\", update null"; check "the app names the site's engine it is for ($SITE), and no update of its own" $?
grep -q "does not update itself (--no-update)" "$OUT/folder/shell.log" 2> /dev/null; check "the app does not update itself" $?

# An app of another version than any site has: the lobby's own page must tell its player so (its UpdateBanner, which
# compares what the app names with the site's /download/index.json). Whether the site's version is the app's own
# depends on the day; this one never is. No game is needed for it.
{
	cmake -S "$TREE/macos/shell" -B "$OUT/shell-other" -G Ninja -DJSON_DIR="${JSON_DIR:-$T/shell-third-party/json-3.11.3}" -DCMAKE_BUILD_TYPE=Release \
		-DSHELL_COMMIT=0123abcd -DSHELL_TEST_HOOKS=ON && nice -n 19 ninja -C "$OUT/shell-other" -j 4 CommandersOnline
} > "$OUT/build-other.log" 2>&1 || { tail -30 "$OUT/build-other.log" >&2; exit 1; }
rm -rf "$OUT/other-app" "$OUT/other"
mkdir -p "$OUT/other-app"
cp -R "$APP" "$OUT/other-app/CommandersOnline.app"
cp "$OUT/shell-other/CommandersOnline" "$OUT/other-app/CommandersOnline.app/Contents/MacOS/CommandersOnline"
codesign --force --sign - "$OUT/other-app/CommandersOnline.app" 2> /dev/null || exit 1
SITE_APP_OF_CHECKS="$APP"
APP="$OUT/other-app/CommandersOnline.app"
run other "gate version"
APP="$SITE_APP_OF_CHECKS"
probe other "version"
probe other "version: platform" | grep -q "the app names \"0123abcd\""; check "an app of another version names it" $?
LINE="$(probe other "version: the lobby's line: ")"
[ -n "$LINE" ] && [ "$LINE" != "version: the lobby's line: none" ]; check "the lobby's page tells an app of another version than the site's to download the site's" $?

echo "--- 7: the app of the site, as it is in its zip"
REAL="$OUT/site-app"
rm -rf "$REAL"; mkdir -p "$REAL/data" "$REAL/unpacked"
ln -s "$OUT/patch" "$REAL/data/patch"
ditto -x -k "$RELEASE/CommandersOnline-mac.zip" "$REAL/unpacked"
SITE_APP="$REAL/unpacked/CommandersOnline.app"
codesign --verify --deep --strict "$SITE_APP" 2> /dev/null; check "the app out of the zip has its signature whole" $?
COMMANDERS_SHELL_DATA="$REAL/data" nice -n 19 "$SITE_APP/Contents/MacOS/CommandersOnline" --hidden --game "$GAME" --user-data "$REAL/user" \
	--engine-args "--window-hidden" > "$REAL/shell.out" 2>&1 &
PID=$!
for i in $(seq 1 "$WAIT"); do
	grep -q "the engine is up" "$REAL/data/shell.log" 2> /dev/null && break
	kill -0 "$PID" 2> /dev/null || break
	sleep 1
done
sleep 3
grep -h "Commanders Online, the shell\|the update:\|the engine is up\|Zero Hour (" "$REAL/data/shell.log" 2> /dev/null | cut -c1-200
grep -q "the shell of the native client $SITE; the lobby at https://play.commanders-online.net/app/" "$REAL/data/shell.log" 2> /dev/null
check "it opens the site's lobby, as the app for the site's engine $SITE" $?
grep -q "does not update itself (--no-update)" "$REAL/data/shell.log" 2> /dev/null; check "it does not update itself" $?
grep -q "the engine is up" "$REAL/data/shell.log" 2> /dev/null; check "its engine comes up on the game folder" $?
grep -h "The engine starts: build\|MacDevice: Apple\|The engine is ready" "$REAL/data/engine-out.log" 2> /dev/null | cut -c1-200
kill "$PID" 2> /dev/null
wait "$PID" 2> /dev/null
sleep 2
[ -z "$(engines "$SITE_APP")" ]; check "no engine of it is left when it ends" $?

if [ "$FAILED" != 0 ]; then
	echo "see $OUT/<run>/shell.log and engine-out.log" >&2
	exit 1
fi
echo "the app of the site: all checks passed"
