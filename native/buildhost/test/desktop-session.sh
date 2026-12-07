#!/usr/bin/env bash
# Inside the KWin of desktop-run.sh: two outputs (a wide one and a turned one), the app full screen, its test driver's presses (the chat line,
# Esc), screenshots at the match, the menu and the results, the places of the windows, and the commands of <out>/cmd:
#   shot <name> | click <x> <y> | rclick <x> <y> | move <x> <y> | key <keys> | keydown <key> | keyup <key> | type <text>
#   | geometry | towide | toturned | size <width> <height> | size full | sleep <seconds> | done
# towide and toturned move the app to the other output, of another size; size takes its window out of the whole screen
# at that size, and "size full" puts it back: the game's window and its resolution follow each of them.
set -u
OUT="$DESK_OUT"; ZH="$DESK_ZH"; DATA="$DESK_DATA"
export KSCREEN_BACKEND_INPROCESS=1
step() { echo "$(date +%T) $*" >> "$OUT/steps.txt"; }
shot() { spectacle -b -n -f -p -o "$OUT/$1.png" > /dev/null 2>&1; step "shot $1"; }
kscreen-doctor -o 2>&1 | sed 's/\x1b\[[0-9;]*m//g' > "$OUT/outputs-start.txt"
A=$(grep -o '^Output: [0-9]* [^ ]*' "$OUT/outputs-start.txt" | awk 'NR==1{print $3}')
B=$(grep -o '^Output: [0-9]* [^ ]*' "$OUT/outputs-start.txt" | awk 'NR==2{print $3}')
# The primary output is the wide one, at 0,531 (DESK_PRIMARY=turned makes the turned one the primary).
kscreen-doctor "output.$B.rotation.right" "output.$B.position.3440,0" "output.$A.position.0,531" > "$OUT/kscreen.txt" 2>&1
sleep 2
if [ "${DESK_PRIMARY:-wide}" = wide ]; then P1=$A; P2=$B; else P1=$B; P2=$A; fi
kscreen-doctor "output.$P1.priority.1" "output.$P2.priority.2" >> "$OUT/kscreen.txt" 2>&1
sleep 3
kscreen-doctor -o 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -E "^Output|Geometry|priority" > "$OUT/outputs.txt"
xrandr --listmonitors > "$OUT/xrandr.txt" 2>&1
step "layout: $(tr '\n' ' ' < "$OUT/xrandr.txt")"
win() { printf 'Z:%s' "${1//\//\\}"; }
# KWin opens a new window on the output under the pointer: the pointer to the middle of the primary first.
if [ "${DESK_PRIMARY:-wide}" = wide ]; then xdotool mousemove 1720 1251; else xdotool mousemove 4160 1720; fi
if [ "$DESK_LINUX" = 1 ]; then
	mkdir -p "$DATA/CommandersOnline"
	printf '{"fullscreen": true, "gameFolder": "%s"}\n' "$ZH" > "$DATA/CommandersOnline/shell.json"
	LOG="$DATA/CommandersOnline/shell.log"
	XDG_DATA_HOME="$DATA" XDG_CACHE_HOME="$DATA/cache" "$DESK_PROGRAM" --url "$DESK_URL" --game "$ZH" --test-script "$OUT/test.js" \
		${DESK_ENGINE:+--engine "$DESK_ENGINE"} > "$OUT/shell.out" 2>&1 &
else
	D="$WINEPREFIX/drive_c/users/steamuser/AppData/Local/CommandersOnline"
	mkdir -p "$D"
	printf '{"fullscreen": true, "gameFolder": "%s"}\n' "$(win "$ZH" | sed 's/\\/\\\\/g')" > "$D/shell.json"
	LOG="$D/shell.log"
	"$WINE" "$DESK_PROGRAM" --url "$DESK_URL" --game "$(win "$ZH")" --test-script "$(win "$OUT/test.js")" \
		${DESK_ENGINE:+--engine "$(win "$DESK_ENGINE")"} > "$OUT/shell.out" 2>&1 &
fi
APP=$!
step "app $APP: $DESK_PROGRAM"
# The app's window to the output a player has it on (KWin opens it on another here): a script of KWin, once its window is
# there, and again whenever a command asks (towide).
# A script of KWin, loaded and started. The command of Qt for it is qdbus, or qdbus6, or qdbus-qt6 (Fedora and its
# variants): with none of them the scripts did nothing and said nothing.
QDBUS="$(command -v qdbus || command -v qdbus6 || command -v qdbus-qt6 || true)"
kwin_script() {
	[ -n "$QDBUS" ] || { step "no qdbus, qdbus6 or qdbus-qt6: the script of KWin $(basename "$1") did not run"; return 1; }
	"$QDBUS" org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript "$1" "desk-$RANDOM" > /dev/null 2>&1
	"$QDBUS" org.kde.KWin /Scripting org.kde.kwin.Scripting.start > /dev/null 2>&1
}
to_screen() {
	local y="${1:-531}" file="$OUT/to-screen-$RANDOM.js"
	sed "s/TARGET_Y/$y/" "$(dirname "$0")/to-screen.js" > "$file"
	kwin_script "$file" && step "the app's windows to the output at y $y"
}
# The app's window out of the whole screen at a size, or back over it ("full").
window_size() {
	local file="$OUT/window-size-$RANDOM.js"
	if [ "${1:-full}" = full ]; then
		sed "s/FULL/true/g; s/WIDTH/0/g; s/HEIGHT/0/g" "$(dirname "$0")/window-size.js" > "$file"
		kwin_script "$file" && step "the app's window over the whole screen"
	else
		sed "s/FULL/false/g; s/WIDTH/$1/g; s/HEIGHT/$2/g" "$(dirname "$0")/window-size.js" > "$file"
		kwin_script "$file" && step "the app's window at $1x$2"
	fi
}
for i in $(seq 1 60); do
	xdotool search --name "Commanders Online" > /dev/null 2>&1 && break
	sleep 1
done
sleep 2
[ "${DESK_PRIMARY:-wide}" = wide ] && to_screen 531
geometry() {
	{
		echo "== $(date +%T) $1"
		local game
		game=$(grep -o "the engine's window of X11 0x[0-9a-f]*" "$LOG" 2>/dev/null | tail -1 | grep -o "0x[0-9a-f]*$")
		[ -n "$game" ] && { echo "the game's window $game:"; xwininfo -id "$game" 2>&1 | grep -E "Absolute|Relative|Width|Height|Map State"; }
		for w in $(xdotool search --name "Commanders Online" 2>/dev/null); do
			echo "window $w ($(xdotool getwindowname "$w" 2>/dev/null)):"
			xwininfo -id "$w" 2>&1 | grep -E "Absolute|Width|Height|Map State"
		done
		grep -h "the game's place\|places the game's window" "$LOG" "$(ls -t "$ZH"/CommandersOnlineData/Logs/*.log 2>/dev/null | head -1)" 2>/dev/null | tail -4
	} >> "$OUT/geometry.txt"
}
done_cmds=0; shown=0; chat=0; esc=0; bench=0; results=0; quit=0; seen_lines=0
START=$(date +%s)
# The app of Windows that updated itself starts its new version as another process (restartShell) and ends: the run goes
# on with that one (the one of Linux takes the same process, execve).
app_alive() {
	kill -0 "$APP" 2>/dev/null && return 0
	[ "$DESK_LINUX" = 1 ] && return 1
	local next
	# The program of Wine, whose command line starts with its path of Windows (not a wrapper that names the file).
	next=$(pgrep -f "^[A-Z]:.*CommandersOnline\.exe" | head -1)
	[ -n "$next" ] || { sleep 3; next=$(pgrep -f "^[A-Z]:.*CommandersOnline\.exe" | head -1); }
	[ -n "$next" ] || return 1
	step "the app is process $next now (it started again)"
	APP=$next
	return 0
}
while app_alive; do
	sleep 1
	[ $(( $(date +%s) - START )) -gt 1800 ] && { step "30 minutes: the end"; break; }
	if [ "$shown" = 0 ] && grep -q "TEST.*match on the screen\|TEST.*the match shows\|PRESS-CHAT" "$LOG" 2>/dev/null; then
		shown=1; sleep 4; shot match; geometry "the match"
	fi
	if [ "$chat" = 0 ] && grep -q "PRESS-CHAT" "$LOG" 2>/dev/null; then
		chat=1; xdotool key --clearmodifiers Return; sleep 0.5; xdotool type --delay 40 "hello from the native client"; sleep 0.3
		xdotool key --clearmodifiers Return; step "the chat line typed"
	fi
	if [ "$bench" = 0 ] && grep -q "PRESS-BENCH-ESC" "$LOG" 2>/dev/null; then
		bench=1; shot benchmark; xdotool key --clearmodifiers Escape; step "Esc into the benchmark"
	fi
	# The presses of the page's test, each once, in their order: the pointer over the game, Esc, the real clicks.
	lines=$(wc -l < "$LOG" 2>/dev/null || echo 0)
	# The shell starts its log afresh (the one before goes to shell.log.prev): its lines from the first again.
	[ "$lines" -lt "$seen_lines" ] && seen_lines=0
	while [ "$seen_lines" -lt "$lines" ]; do
		seen_lines=$((seen_lines + 1))
		line=$(sed -n "${seen_lines}p" "$LOG")
		case "$line" in
			*"TEST "*" PRESS-POINTER"*)
				# Over the middle of the game's window, a few moves and a click on the ground, as a player's hand.
				game=$(grep -o "the engine's window of X11 0x[0-9a-f]*" "$LOG" | tail -1 | grep -o "0x[0-9a-f]*$")
				# The app of Windows has the game in its own window under Wine (its X11 window unknown, 0x0): the shell's.
				if [ -z "$game" ] || [ "$game" = 0x0 ]; then
					for w in $(xdotool search --name "Commanders Online" 2>/dev/null); do
						xprop -id "$w" WM_CLASS 2>/dev/null | grep -qiE "commanders-online|commandersonline" && { game=$w; break; }
					done
				fi
				gx=""; gy=""; gw=""; gh=""
				read -r gx gy gw gh < <(xwininfo -id "$game" 2>/dev/null | awk '/Absolute upper-left X/{x=$4} /Absolute upper-left Y/{y=$4} /Width:/{w=$2} /Height:/{h=$2} END{print x, y, w, h}')
				if [ -n "${gw:-}" ] && [ "${gw:-0}" -gt 1 ]; then
					# The focus of X11 on the game's window, which the shell asks for while the match shows ("the keys go to
					# the game's window"): a desktop's own KWin gives it, this nested one keeps it on the shell. With it, Wine holds
					# the cursor of a game that captures it (ClipCursor: a grab of the pointer of X11), on a desktop.
					[ "${DESK_GAME_FOCUS:-1}" = 1 ] && xdotool windowfocus "$game" 2>/dev/null
					cx=$((gx + gw / 2)); cy=$((gy + gh / 3))
					for d in 0 40 80 40 0; do xdotool mousemove $((cx + d)) $((cy + d)); sleep 0.3; done
					xdotool click 1
					step "the pointer over the game at $cx,$cy and a click"
				else
					step "the pointer over the game: no window of the game ($game)"
				fi ;;
			*"TEST "*" PRESS-ESC"*)
				esc=$((esc + 1)); shot before-esc-$esc; xdotool key --clearmodifiers Escape; sleep 3; shot esc-menu-$esc; geometry "the menu"
				step "Esc ($esc)" ;;
			*"TEST "*" CLICK-AT "*)
				# CLICK-AT <label...> <x> <y>: x, y in pixels of the shell's window, whose place on the screen xwininfo gives.
				set -- ${line##* CLICK-AT }
				n=$#; cx=${!n}; m=$((n - 1)); cy=${!m}; label="${*:1:$((n - 2))}"
				tmp=$cx; cx=$cy; cy=$tmp
				shell_window=""
				for w in $(xdotool search --name "Commanders Online" 2>/dev/null); do
					xprop -id "$w" WM_CLASS 2>/dev/null | grep -qiE "commanders-online|commandersonline" && { shell_window=$w; break; }
				done
				sx=""; sy=""
				read -r sx sy < <(xwininfo -id "$shell_window" 2>/dev/null | awk '/Absolute upper-left X/{x=$4} /Absolute upper-left Y/{y=$4} END{print x, y}')
				if [ -z "$sx" ] || [ -z "$sy" ]; then step "real click on $label: no window of the shell"; continue; fi
				xdotool mousemove $((sx + cx)) $((sy + cy)) click 1
				sleep 1; shot "click-$(echo "$label" | tr -c 'A-Za-z0-9\n' '-' | tr 'A-Z' 'a-z')"
				step "real click on $label at $((sx + cx)),$((sy + cy)) (the shell's window $shell_window at $sx,$sy)" ;;
		esac
	done
	if [ "$results" = 0 ] && grep -qi "TEST.*result" "$LOG" 2>/dev/null; then
		results=1; sleep 2; shot results; geometry "the results"
	fi
	total=$(wc -l < "$OUT/cmd")
	while [ "$done_cmds" -lt "$total" ]; do
		done_cmds=$((done_cmds + 1))
		line=$(sed -n "${done_cmds}p" "$OUT/cmd")
		set -- $line
		case "${1:-}" in
			shot) shot "$2" ;;
			click) xdotool mousemove "$2" "$3" click 1; step "click $2 $3" ;;
			rclick) xdotool mousemove "$2" "$3" click 3; step "right click $2 $3" ;;
			move) xdotool mousemove "$2" "$3"; step "move $2 $3" ;;
			key) xdotool key --clearmodifiers "$2"; step "key $2" ;;
			keydown) xdotool keydown "$2"; step "keydown $2" ;;
			keyup) xdotool keyup "$2"; step "keyup $2" ;;
			type) shift; xdotool type --delay 40 "$*"; step "type $*" ;;
			geometry) geometry "asked" ;;
			focus)
				f=$(xdotool getwindowfocus 2>/dev/null); a=$(xdotool getactivewindow 2>/dev/null)
				step "focus $f ($(xdotool getwindowname "$f" 2>/dev/null); $(xprop -id "$f" WM_CLASS 2>/dev/null | sed 's/.*= //')), active $a ($(xdotool getwindowname "$a" 2>/dev/null))" ;;
			towide) to_screen 531 ;;
			toturned) to_screen 0 ;;
			size) window_size "${2:-full}" "${3:-}" ;;
			sleep) sleep "$2" ;;
			done) quit=1 ;;
		esac
	done
	[ "$quit" = 1 ] && { step "done asked"; break; }
	# DESK_UPDATE_ONLY=1: the run is the update of an app of before; once its new version runs, it is over (the players'
	# app of Windows has no --test-script to play the match after it: the kit's test build plays it in a run of its own).
	if [ "${DESK_UPDATE_ONLY:-0}" = 1 ] && grep -q "the update: the shell was updated from" "$LOG" 2>/dev/null \
		&& grep -q "the update: the shell is the site's version" "$LOG" 2>/dev/null; then
		sleep 3; shot updated; step "the update: $(grep -o 'the shell was updated from .*' "$LOG" | tail -1)"; break
	fi
	grep -q "TEST-DONE\|TEST-FAILED" "$LOG" 2>/dev/null && { sleep 2; shot end; step "the test: $(grep -o 'TEST-DONE.*\|TEST-FAILED.*' "$LOG" | tail -1 | cut -c1-200)"; break; }
done
cp "$LOG" "$OUT/shell.log" 2>/dev/null
L=$(ls -t "$ZH"/CommandersOnlineData/Logs/*.log 2>/dev/null | head -1)
[ -z "$L" ] && L=$(ls -t "$WINEPREFIX"/drive_c/users/steamuser/AppData/Local/CommandersOnline/GameData/Logs/*.log 2>/dev/null | head -1)
[ -n "$L" ] && cp "$L" "$OUT/engine-game.log"
find "$DATA" "$WINEPREFIX/drive_c/users/steamuser/AppData/Local/CommandersOnline" -path "*patch*" -type f 2>/dev/null | sed "s|^|patch file: |" >> "$OUT/files.txt"
kill "$APP" 2>/dev/null
sleep 2
"$DESK_WINESERVER" -k 2>/dev/null
sleep 2
