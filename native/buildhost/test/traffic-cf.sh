#!/usr/bin/env bash
# The game's traffic of the native client in a big battle, through Cloudflare and without it, on the staging stand
# (lobby 127.0.0.1:8880, https://staging.commanders-online.net behind its key gate): the page and the lobby from a proxy
# of the native client (stand-proxy.mjs on 8653), the tunnel of the match through Cloudflare with the key of the gate
# (read by the shell from its file), then the same battle with the tunnel on the loopback. China in slot 0 against 7
# Hard bots on Twilight Flame, the camera over the middle of the map; with ARM=1 the 8x500 attack scenario of the stand
# is armed for each match (as scene-native.sh on the scenes stand). The tunnel's lines of every 10 s are summarized.
#   traffic-cf.sh <shell exe> <engine exe> [seconds of play, 240]
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
SHELL_EXE="$1"; ENGINE="$2"; SECS="${3:-240}"
T=$HOME/commanders-host/native-client
STAGING=$HOME/commanders-host/staging
RUNSLOT=~/commanders-host/build-infra/bin/run-slot.sh
APP=$HOME/buildroot/lobby/Lobby-native/deploy/site/app
arm() { [ "${ARM:-0}" = 1 ] && cp "$STAGING/scenario-8x500-attack.txt" "$STAGING/data/matches/next-game-scenario.txt" && echo "the 8x500 scenario armed"; }
if ! pgrep -f "[s]tand-proxy.mjs 8653" > /dev/null; then
	(cd "$T" && setsid -f nohup ~/work/toolchain/node/bin/node tool/stand-proxy.mjs 8653 "$APP" http://127.0.0.1:8880 > proxy-8653.log 2>&1 < /dev/null)
	sleep 2
fi
head -1 "$T/proxy-8653.log"
summary() {
	local run="$1" name="$2"
	echo "== $name: $run"
	grep "the tunnel" "$run/shell.log" | sed 's/^[0-9:.]* //' | cut -c1-200
	grep "connects again\|did not open\|broke\|the match ended" "$run/shell.log" | cut -c1-160
}
arm
TUNNEL_ORIGIN=https://staging.commanders-online.net TUNNEL_KEY_FILE=$HOME/.config/commanders-staging/key \
	TEST_OPTIONS="bots: 7, radar: true" "$RUNSLOT" bash "$HERE/shell-run.sh" "$SHELL_EXE" "$ENGINE" http://127.0.0.1:8653/app/ "$SECS" twilight-flame \
	> "$T/traffic-cf.out" 2>&1
CF=$(sed -n 's/^run //p' "$T/traffic-cf.out" | head -1)
arm
TEST_OPTIONS="bots: 7, radar: true" "$RUNSLOT" bash "$HERE/shell-run.sh" "$SHELL_EXE" "$ENGINE" http://127.0.0.1:8653/app/ "$SECS" twilight-flame \
	> "$T/traffic-local.out" 2>&1
LOCAL=$(sed -n 's/^run //p' "$T/traffic-local.out" | head -1)
summary "$CF" "through Cloudflare"
summary "$LOCAL" "on the loopback"
grep "RESULT" "$T/traffic-cf.out" "$T/traffic-local.out"
