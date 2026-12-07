#!/usr/bin/env bash
# The order of the windows on a desktop as a player has it, outside gamescope: KWin 6 of the host (Plasma's), headless
# (--virtual), with its own XWayland, a private D-Bus and an empty config, so nothing of the desktop session or its
# settings is touched; its focus stealing prevention as Plasma's by default. The shell's bundle at a blank page of the loopback,
# whose script opens a page over the match and goes back to it, beside a stand-in of the game's window (a fullscreen
# window of X11 as the engine's under Proton: its title, Proton's class). The shell's window must come in front for the page, the game's when back.
# gamescope gives the front to any window that asks, so native-mvp's A cannot see this (v149: the menu behind the game).
# Run it under native-client/.suite-native.lock, never while someone plays a game there; native-mvp.sh's caller holds the lock.
#   window-order.sh <the bundle's .tar.gz>
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
BUNDLE="$1"
T=$HOME/commanders-host/native-client
OUT="$T/runs/window-order-$(date +%Y%m%d-%H%M%S)"; mkdir -p "$OUT/app" "$OUT/page/app" "$OUT/data"
tar -xzf "$BUNDLE" -C "$OUT/app" || exit 1
echo '<!doctype html><title>window order</title><body style="background:#123">window order' > "$OUT/page/app/index.html"
cat > "$OUT/test.js" <<'JS'
(async () => {
  if (window.top !== window || !location.pathname.startsWith('/app'))
    return;
  const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
  for (let i = 0; i < 100 && !window.commandersNative; i++)
    await sleep(100);
  const log = (text) => window.commandersNative.log('TEST ' + text);
  log('READY');
  await sleep(6000);
  window.commandersNative.frontendSend(5, [1]);
  log('PAGE-OVER');
  await sleep(5000);
  window.commandersNative.frontendSend(5, [0]);
  log('PAGE-OFF');
  await sleep(5000);
  log('DONE');
  window.commandersNative.quit();
})();
JS
PORT=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
python3 -m http.server "$PORT" --bind 127.0.0.1 --directory "$OUT/page" > "$OUT/server.log" 2>&1 8>&- &
SERVER=$!
CONFIG=$(mktemp -d "$OUT/kwin-config.XXXXXX")
trap 'kill "$SERVER" 2>/dev/null; rm -rf "$CONFIG"' EXIT
sleep 1
echo "run $OUT"
XDG_CONFIG_HOME="$CONFIG" WINDOW_ORDER_PROGRAM="$OUT/app/CommandersOnline/CommandersOnline" WINDOW_ORDER_URL="http://127.0.0.1:$PORT/app/" \
	WINDOW_ORDER_SCRIPT="$OUT/test.js" WINDOW_ORDER_DATA="$OUT/data" WINDOW_ORDER_OUT="$OUT" timeout 180 dbus-run-session -- kwin_wayland --virtual \
	--xwayland --socket "kwin-window-order-$$" --width 1920 --height 1080 --no-lockscreen --no-global-shortcuts --no-kactivities \
	--exit-with-session "$HERE/window-order-session.sh" > "$OUT/kwin.log" 2>&1 8>&-
grep -E "^(PASS|FAIL) |the game's window|no window of the game" "$OUT/kwin.log"
cp "$OUT/data/CommandersOnline/shell.log" "$OUT/" 2>/dev/null
if grep -q "^PASS a page over" "$OUT/kwin.log" && grep -q "^PASS back in the match" "$OUT/kwin.log" && ! grep -q "^FAIL" "$OUT/kwin.log"; then
	echo "RESULT PASS $OUT"; exit 0
fi
echo "RESULT FAIL $OUT"; exit 1
