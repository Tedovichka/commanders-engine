#!/usr/bin/env bash
# The check of the native client on the Linux test machine in one command, with an exit code (the optional native tier of tools/test):
#   native-mvp.sh <shell exe> <engine exe, or "site" for the engine that the site serves> <lobby url> [custom map id]
# The shell may be the Linux one too (native-mvp-linux.sh): its bundle (.tar.gz) or its program.
# 1. when SHELL_SRC names the folder of the shell's sources: the unit tests of the Linux shell (linux-unit.sh) and the pin
#    of the direct way (pin-test.sh, Windows and Linux);
# 2. A: a match on a custom map, a Gamma of this run set, a line in the game's chat line, Esc, SURRENDER, the results;
# 3. B: a new start of the shell and its engine comes up with that Gamma (the settings in the game folder);
# 4. with NATIVE_GAME (contra) and NATIVE_CHECKSUM: C, a match in a room of that game; with KIT_GAME (<kit>/game), the
#    Linux server first: the patch ignores a mod's archives kept under CommandersOnlineData, and the mod's checksum;
# 5. with LINUX_SHELL (its bundle, or the program commanders-online), A and B again with the Linux shell;
# 6. W (WATCH=0 skips it), with each shell: a player in a headless browser (watch-host.mjs) plays a match with a bot, and
#    the shell WATCHes it through the relay of the lobby to Esc and STOP WATCHING; with WATCH_GAME (a mod's id) that player's
#    match is of the mod, and the shell, which loses it first, must be asked before its download;
# 7. K with a Linux bundle: window-order.sh, the order of the windows in KWin outside gamescope (the menu over the match);
# In A, W and Q, one window: the app's windows at the top of the display are counted at the lobby, the match, the menu over
# it, the results, a watched match and a benchmark (shell-run.sh); an app whose engine's window lives in the shell's
# (commandersNative.oneWindow) must have one at each.
# 8. Q (BENCH=0 skips it), with each shell: RUN THE BENCHMARK of the settings, a run that Esc stops, a run at BENCH_DETAIL
#    (low) to its result, shown and sent to the lobby as a report, the player's detail level the same after it, then a match.
# Each on a free slot of run-slot.sh. 0 when all passed.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
SHELL_EXE="$1"; ENGINE="$2"; URL="$3"; MAP="${4:-air-wars-modded}"
RUNSLOT=~/commanders-host/build-infra/bin/run-slot.sh
failed=()
if [ -n "${SHELL_SRC:-}" ]; then
	if grep -q " commanders-linux-kit " <<< "$(distrobox list 2> /dev/null)"; then
		echo "=== the unit tests of the Linux shell"
		"$RUNSLOT" bash "$HERE/linux-unit.sh" "$SHELL_SRC" 2>&1 | grep -E "^(PASS|FAIL)|error"
		[ "${PIPESTATUS[0]}" = 0 ] || failed+=(linux-unit)
	fi
	echo "=== the pin of the direct way"
	"$RUNSLOT" bash "$HERE/pin-test.sh" "$SHELL_SRC" 2>&1 | grep -E "PASS|FAIL|carried"
	[ "${PIPESTATUS[0]}" = 0 ] || failed+=(pin)
fi
# With KIT_GAME (the game folder of a kit: commanders-server, patch, mods/<id>), the engine's handling of mods in the Linux
# game server, of the same file systems, CPU only: the patch ignores the archives of a mod kept under CommandersOnlineData;
# with NATIVE_GAME, the mod's checksum with its mod.ini read and without.
if [ -n "${KIT_GAME:-}" ]; then
	MOD_ARCHIVES="$KIT_GAME/mods/${NATIVE_GAME:-contra}"
	echo "=== the patch with a mod's archives in the user data"
	"$RUNSLOT" bash "$HERE/server-userdata-archives.sh" "$KIT_GAME/commanders-server" "$KIT_GAME/patch" "$MOD_ARCHIVES" 2>&1 | tail -3
	[ "${PIPESTATUS[0]}" = 0 ] || failed+=(userdata-archives)
	if [ -n "${NATIVE_GAME:-}" ]; then
		echo "=== $NATIVE_GAME with its mod.ini and without"
		"$RUNSLOT" bash "$HERE/server-mod-checksum.sh" "$KIT_GAME/commanders-server" "$MOD_ARCHIVES" ${NATIVE_CHECKSUM:+"$NATIVE_CHECKSUM"} 2>&1 | tail -3
		[ "${PIPESTATUS[0]}" = 0 ] || failed+=(mod-checksum)
	fi
fi
# A and B with one shell; the name of the shell in the names of the failures.
match_and_settings() {
	local shell="$1" name="$2"
	# A Gamma that differs from the one the game folder has now (and from 50, the game's own): B shows that A's value stayed.
	local now gamma
	now=$(sed -n 's/^Gamma *= *\([0-9]*\).*/\1/p' "${GAME_DIR:-$HOME/commanders-host/native-client/zh}/CommandersOnlineData/Options.ini" 2>/dev/null)
	gamma=$((51 + RANDOM % 40))
	while [ "$gamma" = "${now:-}" ]; do gamma=$((51 + RANDOM % 40)); done
	echo "=== A$name: $MAP, Gamma set to $gamma, the chat line, Esc, SURRENDER, the results"
	TEST_OPTIONS="setGamma: $gamma" "$RUNSLOT" bash "$HERE/shell-run.sh" "$shell" "$ENGINE" "$URL" 30 "$MAP" 2>&1 \
		| grep "page: TEST\|TEST-FAILED\|RESULT\|run \|the match ended\|^WINDOWS " | cut -c1-220
	[ "${PIPESTATUS[0]}" = 0 ] || failed+=("A$name")
	echo "=== B$name: a new start keeps Gamma $gamma"
	TEST_OPTIONS="expectGamma: $gamma" "$RUNSLOT" bash "$HERE/shell-run.sh" "$shell" "$ENGINE" "$URL" 10 tournament-desert 2>&1 \
		| grep "SETTINGS\|TEST-FAILED\|RESULT\|run " | cut -c1-220
	[ "${PIPESTATUS[0]}" = 0 ] || failed+=("B$name")
}
match_and_settings "$SHELL_EXE" ""
# W: the match of a player in a headless browser, watched by the shell.
watch_match() {
	local shell="$1" name="$2" runs="$HOME/commanders-host/native-client/runs" stop log host login="" i
	stop="$runs/watch-stop-$$-$RANDOM"
	log="$runs/watch-host-$(date +%Y%m%d-%H%M%S).log"
	echo "=== W$name: WATCH the match of a player in a browser${WATCH_GAME:+ of $WATCH_GAME, asked first}, Esc, STOP WATCHING"
	# The player's browser as the suite runs its own (qa/run-case.sh): Playwright and Chromium of the box commanders-web.
	local folder
	folder=$(mktemp -d "$runs/watch-host.XXXXXX")
	cp "$HERE/watch-host.mjs" "$folder/"
	ln -s "$HOME/commanders-host/web/pw/node_modules" "$folder/node_modules"
	distrobox enter commanders-web -- node "$folder/watch-host.mjs" "$URL" 900 "$stop" ${WATCH_GAME:+"$WATCH_GAME"} > "$log" 2>&1 8>&- &
	host=$!
	for i in $(seq 1 600); do
		login=$(sed -n 's/^HOST-MATCH //p' "$log")
		[ -n "$login" ] || grep -q "^HOST-FAILED" "$log" || ! kill -0 "$host" 2>/dev/null && break
		sleep 1
	done
	# A mod the shell keeps is watched at once: the question before its download needs it gone before the page looks at
	# what is kept, as removeGame would do it. Only in the test's own game folder, never one of Steam's.
	local mods
	mods=$(readlink -f "${GAME_DIR:-$HOME/commanders-host/native-client/zh}/CommandersOnlineData/Mods")
	[ -n "${WATCH_GAME:-}" ] && [[ "$mods" == "$(readlink -f "$HOME/commanders-host")"/* ]] && rm -rf "${mods:?}/${WATCH_GAME:?}"
	if [ -z "$login" ]; then
		echo "TEST-FAILED the player's match did not start: $(grep -m1 "^HOST-FAILED" "$log")"
		failed+=("W$name")
	else
		TEST_OPTIONS="watch: '$login'${WATCH_GAME:+, watchAsk: true}" "$RUNSLOT" bash "$HERE/shell-run.sh" "$shell" "$ENGINE" "$URL" 20 2>&1 \
			| grep "page: TEST\|TEST-FAILED\|RESULT\|run \|relay gave\|^WINDOWS " | cut -c1-220
		[ "${PIPESTATUS[0]}" = 0 ] || failed+=("W$name")
	fi
	touch "$stop"
	wait "$host" 2>/dev/null
	rm -rf "$stop" "$folder"
}
[ "${WATCH:-1}" = 0 ] || watch_match "$SHELL_EXE" ""
# K: the menu over the match on a desktop of KDE (KWin, outside gamescope), for a Linux bundle.
window_order() {
	echo "=== K$2: the order of the windows in KWin, a page over the match and back"
	"$RUNSLOT" bash "$HERE/window-order.sh" "$1" 2>&1 | grep "^PASS\|^FAIL\|RESULT\|game's window" | cut -c1-220
	[ "${PIPESTATUS[0]}" = 0 ] || failed+=("K$2")
}
[[ "$SHELL_EXE" == *.tar.gz ]] && window_order "$SHELL_EXE" ""
# Q: the benchmark of the settings, then a match of the same engine.
benchmark_run() {
	echo "=== Q$2: BENCHMARK at ${BENCH_DETAIL:-low}: Esc stops a run, the next one's result shows and goes as a report, then a match"
	TEST_OPTIONS="benchmark: '${BENCH_DETAIL:-low}'" "$RUNSLOT" bash "$HERE/shell-run.sh" "$1" "$ENGINE" "$URL" 10 tournament-desert 2>&1 \
		| grep "BENCHMARK\|TEST-FAILED\|TEST-DONE\|RESULT\|run \|the benchmark\|Esc into\|^WINDOWS " | cut -c1-260
	[ "${PIPESTATUS[0]}" = 0 ] || failed+=("Q$2")
}
[ "${BENCH:-1}" = 0 ] || benchmark_run "$SHELL_EXE" ""
# A version of NATIVE_GAME that is not whole, in the test's own game folder: the index's version with its smallest archive
# cut short and no mark of the shell that it prepared it whole (v157: the Linux app took a Contra of one archive). Prints
# the version, or nothing when the site's index of the mod did not come.
plant_broken_version() {
	local mods
	mods=$(readlink -f "${GAME_DIR:-$HOME/commanders-host/native-client/zh}/CommandersOnlineData/Mods")
	[[ "$mods" == "$(readlink -f "$HOME/commanders-host")"/* ]] || return 0
	curl -s -m 30 "${URL%%/app*}/mods/$NATIVE_GAME/index.json" | python3 -I -c '
import json, os, sys
mods, game = sys.argv[1], sys.argv[2]
try:
    index = json.load(sys.stdin)
    version = index["version"]
    smallest = min(index["archives"], key=lambda a: a["size"])["name"]
except Exception:
    sys.exit(0)
if "/" in version or "/" in smallest or version.startswith("."):
    sys.exit(0)
folder = os.path.join(mods, game, version)
os.makedirs(folder, exist_ok=True)
with open(os.path.join(folder, smallest + ".mod"), "wb") as f:
    f.write(b"\0" * 1024)
whole = os.path.join(folder, ".whole.json")
if os.path.exists(whole):
    os.remove(whole)
print(version)
' "$mods" "$NATIVE_GAME"
}
# C, with NATIVE_GAME (as contra, and NATIVE_CHECKSUM its data checksum, A8EBCFA4): a match in a room of that game, the
# engine on its archives (downloaded by the shell the first time) with that checksum. A version of the game that is not
# whole is there first: the app must not list it as kept, must complete it, and must run the match on the game's data,
# never on the patch's before it is up with the game (v157's race: the view said "ready" with the game chosen and the
# engine of before).
mod_match() {
	local broken
	broken=$(plant_broken_version)
	echo "=== C$2: a match of $NATIVE_GAME${NATIVE_CHECKSUM:+, data $NATIVE_CHECKSUM}${broken:+, its version $broken not whole}"
	TEST_OPTIONS="game: '$NATIVE_GAME'${NATIVE_CHECKSUM:+, expectChecksum: '$NATIVE_CHECKSUM'}${broken:+, notKept: '$broken'}" \
		"$RUNSLOT" bash "$HERE/shell-run.sh" "$1" "$ENGINE" "$URL" 30 "${NATIVE_GAME_MAP:-none}" 2>&1 \
		| grep "page: TEST\|TEST-FAILED\|RESULT\|run \|the match ended\|the mod\|^WINDOWS " | cut -c1-220
	[ "${PIPESTATUS[0]}" = 0 ] || failed+=("C$2")
}
[ -n "${NATIVE_GAME:-}" ] && mod_match "$SHELL_EXE" ""
if [ -n "${LINUX_SHELL:-}" ]; then
	match_and_settings "$LINUX_SHELL" " (Linux)"
	[ "${WATCH:-1}" = 0 ] || watch_match "$LINUX_SHELL" " (Linux)"
	[[ "$LINUX_SHELL" == *.tar.gz ]] && window_order "$LINUX_SHELL" " (Linux)"
	[ "${BENCH:-1}" = 0 ] || benchmark_run "$LINUX_SHELL" " (Linux)"
	[ -n "${NATIVE_GAME:-}" ] && mod_match "$LINUX_SHELL" " (Linux)"
fi
if [ ${#failed[@]} = 0 ]; then
	echo "NATIVE-MVP PASS"
	exit 0
fi
echo "NATIVE-MVP FAIL: ${failed[*]}"
exit 1
