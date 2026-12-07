#!/usr/bin/env bash
# The Linux half of pin-test.sh, in the distrobox commanders-native: pin-test.cpp built with PlatformLinux.cpp (and
# GameFiles.cpp, which it calls), run while the authority of the run is among the box's (its key is gone already; it
# leaves the box when this ends).
#   pin-test-linux.sh <tree> <out folder> <json folder> <self-signed wss url> <its pin> <wss url of the authority's certificate> <authority pem>
set -uo pipefail
D="$1"; OUT="$2"; J="$3"
g++ -std=c++17 -O1 -I"$D/native/shell/src" -I"$J" "$(dirname "$0")/pin-test.cpp" "$D/native/shell/src/PlatformLinux.cpp" "$D/native/shell/src/GameFiles.cpp" \
	-o "$OUT/pin-test-linux" $(pkg-config --cflags --libs libsoup-3.0 gio-2.0) -pthread || exit 1
ANCHOR=/usr/local/share/ca-certificates/commanders-pin-test.crt
trap 'sudo rm -f "$ANCHOR"; sudo update-ca-certificates --fresh > /dev/null 2>&1' EXIT
sudo cp "$7" "$ANCHOR" && sudo update-ca-certificates > /dev/null 2>&1 || exit 1
"$OUT/pin-test-linux" "$4" "$5" "$6"
